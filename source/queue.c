#include "queue.h"

#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "net.h"

typedef struct {
    QItem q;
    bool reported; /* DONE/FAILED already handed out by queue_take_finished */
    bool removed;  /* cancelled after the file completed: file deleted, main must re-stat */
} Entry;

/* ---- shared between threads: everything below is guarded by `lock` */
static LightLock lock;
static LightEvent wake;
static volatile bool quit = false;
static Entry items[QUEUE_MAX];
static int count = 0;
static char act_id[128]; /* id of the item being downloaded ("" = none) */
static double act_now = 0, act_total = 0;
static bool act_cancel = false;

/* ---- lifecycle */
static Thread worker_thread = NULL;
static bool inited = false;

/* ------------------------------------------------------------ helpers (call with lock held) */

static int find_locked(const char *id) {
    for (int i = 0; i < count; i++)
        if (strcmp(items[i].q.id, id) == 0) return i;
    return -1;
}

static bool pending(const Entry *e) { return e->q.state == Q_WAITING || e->q.state == Q_ACTIVE; }

static void remove_locked(int i) {
    memmove(&items[i], &items[i + 1], (size_t)(count - i - 1) * sizeof items[0]);
    count--;
}

static bool path_taken_locked(const char *id, const char *path) {
    for (int i = 0; i < count; i++)
        if (pending(&items[i]) && strcmp(items[i].q.id, id) != 0 &&
            strcmp(items[i].q.path, path) == 0)
            return true;
    return false;
}

/* Create the parent folder of path, one component at a time. */
static void mkparents(const char *path) {
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s", path);
    char *slash = strrchr(tmp, '/');
    if (!slash) return;
    *slash = 0;
    char *start = tmp;
    if (strncmp(tmp, "sdmc:/", 6) == 0) start = tmp + 6;
    else if (tmp[0] == '/') start = tmp + 1;
    for (char *p = start; *p; p++) {
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

/* ------------------------------------------------------------ worker */

static bool dl_progress(double now, double total, void *user) {
    (void)user;
    if (quit) return false;
    LightLock_Lock(&lock);
    act_now = now;
    act_total = total;
    bool keep = !act_cancel;
    LightLock_Unlock(&lock);
    return keep;
}

/* Claims the first waiting item. Returns false if there is none. */
static bool take_next(QItem *job) {
    bool got = false;
    LightLock_Lock(&lock);
    for (int i = 0; i < count; i++) {
        if (items[i].q.state != Q_WAITING) continue;
        items[i].q.state = Q_ACTIVE;
        items[i].q.now = items[i].q.total = 0;
        items[i].q.err[0] = 0;
        snprintf(act_id, sizeof act_id, "%s", items[i].q.id);
        act_now = act_total = 0;
        act_cancel = false;
        *job = items[i].q;
        got = true;
        break;
    }
    LightLock_Unlock(&lock);
    return got;
}

static void worker(void *arg) {
    (void)arg;
    static QItem job; /* static: keep the 128 KB stack free for TLS */
    while (!quit) {
        LightEvent_Wait(&wake);
        while (!quit && take_next(&job)) {
            mkparents(job.path);
            char err[96] = "";
            /* no lock held while downloading */
            NetResult r = net_download(job.url, job.path, dl_progress, NULL, err, sizeof err);

            LightLock_Lock(&lock);
            int i = find_locked(job.id);
            bool removed = false;
            /* explicit cancel raced with completion: honour it. Never delete because of
               quit: a finished download is kept at shutdown. */
            if (r == NET_OK && act_cancel) {
                remove(job.path);
                r = NET_CANCELLED;
                removed = true;
            }
            if (i >= 0) {
                Entry *e = &items[i];
                e->removed = removed;
                e->q.now = act_now;
                e->q.total = act_total;
                if (r == NET_OK) {
                    e->q.state = Q_DONE;
                    if (e->q.total <= 0) e->q.total = e->q.now;
                    e->q.now = e->q.total;
                } else if (r == NET_CANCELLED) {
                    e->q.state = Q_CANCELLED;
                    e->reported = !removed; /* only a removed file needs the main thread */
                } else {
                    e->q.state = Q_FAILED;
                    snprintf(e->q.err, sizeof e->q.err, "%s", err[0] ? err : "Unknown error");
                }
            }
            act_id[0] = 0;
            act_cancel = false;
            LightLock_Unlock(&lock);
        }
    }
}

/* ------------------------------------------------------------ API */

void queue_init(bool have_net) {
    if (inited) return;
    LightLock_Init(&lock);
    LightEvent_Init(&wake, RESET_ONESHOT);
    quit = false;
    count = 0;
    act_id[0] = 0;
    act_cancel = false;
    if (have_net) {
        s32 prio = 0x30;
        svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
        /* below the UI thread; big stack because the TLS handshake is stack hungry */
        worker_thread = threadCreate(worker, NULL, 128 * 1024, prio + 1, -1, false);
    }
    inited = true;
}

void queue_stop(void) {
    if (!inited) return;
    if (worker_thread) {
        quit = true; /* makes dl_progress return false: the active download stops */
        LightEvent_Signal(&wake);
        threadJoin(worker_thread, U64_MAX);
        threadFree(worker_thread);
        worker_thread = NULL;
    }
}

void queue_exit(void) {
    if (!inited) return;
    queue_stop();
    count = 0;
    inited = false;
}

bool queue_add(const char *id, const char *title, const char *url, const char *path) {
    if (!inited || !worker_thread || !id || !id[0] || !url || !path) return false;
    bool ok = false;
    LightLock_Lock(&lock);
    int i = find_locked(id);
    if (i >= 0 && pending(&items[i])) goto out;
    if (path_taken_locked(id, path)) goto out;
    if (i >= 0) remove_locked(i); /* a finished entry of this id: replace it */
    if (count >= QUEUE_MAX) {     /* full: drop the oldest finished entry, if any */
        int f = -1;
        for (int k = 0; k < count && f < 0; k++) /* already-reported entries first */
            if (!pending(&items[k]) && items[k].reported) f = k;
        for (int k = 0; k < count && f < 0; k++)
            if (!pending(&items[k])) f = k;
        if (f < 0) goto out;
        remove_locked(f);
    }
    Entry *e = &items[count++];
    memset(e, 0, sizeof *e);
    snprintf(e->q.id, sizeof e->q.id, "%s", id);
    snprintf(e->q.title, sizeof e->q.title, "%s", title ? title : "");
    snprintf(e->q.url, sizeof e->q.url, "%s", url);
    snprintf(e->q.path, sizeof e->q.path, "%s", path);
    e->q.state = Q_WAITING;
    ok = true;
out:
    LightLock_Unlock(&lock);
    if (ok) LightEvent_Signal(&wake);
    return ok;
}

void queue_cancel(const char *id) {
    if (!inited || !id) return;
    LightLock_Lock(&lock);
    int i = find_locked(id);
    if (i >= 0) {
        if (items[i].q.state == Q_WAITING) {
            items[i].q.state = Q_CANCELLED;
            items[i].reported = true;
        } else if (items[i].q.state == Q_ACTIVE && strcmp(act_id, id) == 0) {
            act_cancel = true; /* the worker finishes the item as CANCELLED */
        }
    }
    LightLock_Unlock(&lock);
}

void queue_retry(const char *id) {
    if (!inited || !id) return;
    bool ok = false;
    LightLock_Lock(&lock);
    int i = find_locked(id);
    if (i >= 0 && (items[i].q.state == Q_FAILED || items[i].q.state == Q_CANCELLED) &&
        !path_taken_locked(id, items[i].q.path)) {
        items[i].q.state = Q_WAITING;
        items[i].q.now = items[i].q.total = 0;
        items[i].q.err[0] = 0;
        items[i].reported = false;
        items[i].removed = false;
        ok = true;
    }
    LightLock_Unlock(&lock);
    if (ok) LightEvent_Signal(&wake);
}

void queue_clear_finished(void) {
    if (!inited) return;
    LightLock_Lock(&lock);
    for (int i = count - 1; i >= 0; i--)
        if (!pending(&items[i])) remove_locked(i);
    LightLock_Unlock(&lock);
}

int queue_snapshot(QItem *out, int max) {
    if (!inited || !out) return 0;
    LightLock_Lock(&lock);
    int n = count < max ? count : max;
    for (int i = 0; i < n; i++) {
        out[i] = items[i].q;
        if (items[i].q.state == Q_ACTIVE && strcmp(act_id, items[i].q.id) == 0) {
            out[i].now = act_now;
            out[i].total = act_total;
        }
    }
    LightLock_Unlock(&lock);
    return n;
}

int queue_active_count(void) {
    if (!inited) return 0;
    int n = 0;
    LightLock_Lock(&lock);
    for (int i = 0; i < count; i++)
        if (pending(&items[i])) n++;
    LightLock_Unlock(&lock);
    return n;
}

bool queue_is_pending(const char *id) {
    if (!inited || !id) return false;
    LightLock_Lock(&lock);
    int i = find_locked(id);
    bool p = i >= 0 && pending(&items[i]);
    LightLock_Unlock(&lock);
    return p;
}

int queue_take_finished(QItem *out, int max) {
    if (!inited || !out) return 0;
    int n = 0;
    LightLock_Lock(&lock);
    for (int i = 0; i < count && n < max; i++) {
        Entry *e = &items[i];
        if (e->reported) continue;
        if (e->q.state == Q_DONE || e->q.state == Q_FAILED ||
            (e->q.state == Q_CANCELLED && e->removed)) {
            out[n++] = e->q;
            e->reported = true;
        }
    }
    LightLock_Unlock(&lock);
    return n;
}
