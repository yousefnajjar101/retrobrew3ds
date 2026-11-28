#include "thumbs.h"

#include <3ds.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "imgutil.h"
#include "net.h"

#define THUMB_DIR   "sdmc:/3ds/RetroBrew/thumbs"
#define ART_DIR     "sdmc:/3ds/RetroBrew/art"
#define MAX_BYTES   (3 * 1024 * 1024)
#define TEX_SIZE    512
#define GRID        (TEX_SIZE / THUMB_W) /* 8 */
#define SLOTS       (GRID * GRID)        /* 64 */
#define MAX_REQ     16
#define RES_N       8   /* finished-but-not-uploaded ring */
#define MAX_UPLOADS 4   /* per frame */
#define FAILED_N    256
#define FIT_W      (THUMB_W - 2) /* 1px transparent gutter all round */
#define FIT_H      (THUMB_H - 2)
#define ID_LEN      96
#define URL_LEN     512

typedef struct {
    char id[ID_LEN];
    u8 *px;
    int w, h;
} ThumbRes;

/* ---- shared between threads: everything below is guarded by `lock` */
static LightLock lock;
static LightEvent wake;
static volatile bool quit = false;
static char req_ids[MAX_REQ][ID_LEN], req_urls[MAX_REQ][URL_LEN];
static int req_n = 0;
static u32 req_serial = 0;
static u32 cache_gen = 0; /* bumped by thumbs_clear_cache; stale worker results are dropped */
static ThumbRes ring[RES_N];
static int ring_head = 0, ring_count = 0;
static u32 failed[FAILED_N]; /* hashes of ids that failed this session */
static int failed_n = 0, failed_next = 0;

/* ---- worker only (static to keep the 128 KB stack free for TLS) */
static Thread worker_thread = NULL;
static bool net_ok = false;
static char w_ids[MAX_REQ][ID_LEN], w_urls[MAX_REQ][URL_LEN];

/* ---- main thread only */
static bool enabled = true;
static bool inited = false;
static C3D_Tex atlas;
static bool atlas_ok = false;
static Tex3DS_SubTexture subs[SLOTS];
typedef struct {
    bool used;
    char id[ID_LEN];
    u32 hash;
    u32 last; /* frame number of the last thumbs_get/thumbs_want hit */
    int w, h;
} Slot;
static Slot slots[SLOTS];
static u32 frame = 1;
static char want_ids[MAX_REQ][ID_LEN], want_urls[MAX_REQ][URL_LEN];
static int want_n = 0;
static char pub_ids[MAX_REQ][ID_LEN];
static int pub_n = -1; /* -1 forces the next publish */

static u32 hash_id(const char *s) {
    u32 h = 2166136261u;
    for (; *s; s++) h = (h ^ (u8)*s) * 16777619u;
    return h;
}

/* ------------------------------------------------------------ shared helpers */

static bool is_failed_locked(u32 h) {
    for (int i = 0; i < failed_n; i++)
        if (failed[i] == h) return true;
    return false;
}

static void mark_failed(const char *id, u32 gen) {
    u32 h = hash_id(id);
    LightLock_Lock(&lock);
    if (gen == cache_gen && !is_failed_locked(h)) {
        failed[failed_next] = h;
        failed_next = (failed_next + 1) % FAILED_N;
        if (failed_n < FAILED_N) failed_n++;
    }
    LightLock_Unlock(&lock);
}

static bool in_ring_locked(const char *id) {
    for (int i = 0; i < ring_count; i++)
        if (strcmp(ring[(ring_head + i) % RES_N].id, id) == 0) return true;
    return false;
}

/* Cancel a running download when the newest request list no longer wants that id. */
static bool fetch_progress(double now, double total, void *user) {
    (void)now; (void)total;
    if (quit) return false;
    const char *id = (const char *)user;
    bool keep = false;
    LightLock_Lock(&lock);
    for (int i = 0; i < req_n; i++)
        if (strcmp(req_ids[i], id) == 0) { keep = true; break; }
    LightLock_Unlock(&lock);
    return keep;
}

/* ------------------------------------------------------------ worker */

enum { PASS_DONE, PASS_RESTART, PASS_FULL };

static int process_pass(void *session) {
    LightLock_Lock(&lock);
    int n = req_n;
    u32 serial = req_serial, gen = cache_gen;
    memcpy(w_ids, req_ids, sizeof w_ids);
    memcpy(w_urls, req_urls, sizeof w_urls);
    LightLock_Unlock(&lock);

    for (int i = 0; i < n; i++) {
        if (quit) return PASS_DONE;
        const char *id = w_ids[i], *url = w_urls[i];

        LightLock_Lock(&lock);
        bool changed = serial != req_serial;
        bool skip = is_failed_locked(hash_id(id)) || in_ring_locked(id);
        bool full = ring_count >= RES_N;
        LightLock_Unlock(&lock);
        if (changed) return PASS_RESTART;
        if (skip) continue;
        if (full) return PASS_FULL;

        char name[ID_LEN], path[160];
        img_safe_name(id, name, sizeof name);
        snprintf(path, sizeof path, THUMB_DIR "/%s.png", name);

        unsigned char *data = NULL;
        size_t len = 0;
        u8 *px = NULL;
        int w = 0, h = 0;
        bool cached = img_read_file(path, MAX_BYTES, &data, &len);
        if (cached) {
            px = img_decode_fit(data, len, FIT_W, FIT_H, &w, &h);
            free(data);
            data = NULL;
            if (!px) { remove(path); cached = false; } /* corrupt cache file: refetch */
        }
        bool cancelled = false;
        if (!px && session && url[0]) {
            char err[96];
            NetResult r = net_fetch_mem(session, url, MAX_BYTES, &data, &len, fetch_progress,
                                        (void *)id, err, sizeof err);
            if (r != NET_OK) { data = NULL; cancelled = r == NET_CANCELLED; }
        }
        if (cancelled || quit) { free(data); free(px); continue; }
        if (!px && data) {
            px = img_decode_fit(data, len, FIT_W, FIT_H, &w, &h);
            free(data);
            if (px) img_save_png(path, px, w, h);
        }
        if (!px) { mark_failed(id, gen); continue; }

        LightLock_Lock(&lock);
        if (gen == cache_gen && ring_count < RES_N) {
            ThumbRes *r = &ring[(ring_head + ring_count) % RES_N];
            snprintf(r->id, sizeof r->id, "%.95s", id);
            r->px = px;
            r->w = w;
            r->h = h;
            ring_count++;
            px = NULL;
        }
        LightLock_Unlock(&lock);
        free(px); /* only still set if the cache was cleared meanwhile */
    }
    return PASS_DONE;
}

static void worker(void *arg) {
    (void)arg;
    void *session = net_ok ? net_session_new() : NULL;
    while (!quit) {
        LightEvent_Wait(&wake);
        while (!quit) {
            int r = process_pass(session);
            if (r == PASS_DONE) break;
            if (r == PASS_FULL) svcSleepThread(30 * 1000 * 1000LL);
        }
    }
    net_session_free(session);
}

/* ------------------------------------------------------------ main thread */

static void reset_atlas(void) {
    memset(slots, 0, sizeof slots);
    if (atlas_ok) {
        memset(atlas.data, 0, TEX_SIZE * TEX_SIZE * 4);
        C3D_TexFlush(&atlas);
    }
}

void thumbs_init(bool have_net) {
    if (inited) return;
    net_ok = have_net;
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/RetroBrew", 0777);
    mkdir(THUMB_DIR, 0777);
    LightLock_Init(&lock);
    LightEvent_Init(&wake, RESET_ONESHOT);
    quit = false;
    req_n = 0;
    ring_count = ring_head = 0;
    failed_n = failed_next = 0;
    want_n = 0;
    pub_n = -1;
    frame = 1;

    atlas_ok = C3D_TexInit(&atlas, TEX_SIZE, TEX_SIZE, GPU_RGBA8);
    if (atlas_ok) {
        C3D_TexSetFilter(&atlas, GPU_LINEAR, GPU_LINEAR);
        reset_atlas();
    }
    for (int i = 0; i < SLOTS; i++) {
        subs[i].width = THUMB_W;
        subs[i].height = THUMB_H;
    }

    if (!atlas_ok) { inited = true; return; } /* no texture: stay inert, no worker */

    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* lower priority than the UI so decoding never stutters scrolling;
       big stack because the TLS handshake (mbedtls) is stack hungry */
    worker_thread = threadCreate(worker, NULL, 128 * 1024, prio + 1, -1, false);
    inited = true;
}

void thumbs_exit(void) {
    if (!inited) return;
    if (worker_thread) {
        quit = true;
        LightLock_Lock(&lock);
        req_serial++;
        req_n = 0; /* cancels a running download */
        LightLock_Unlock(&lock);
        LightEvent_Signal(&wake);
        threadJoin(worker_thread, U64_MAX);
        threadFree(worker_thread);
        worker_thread = NULL;
    }
    for (int i = 0; i < ring_count; i++) free(ring[(ring_head + i) % RES_N].px);
    ring_count = 0;
    if (atlas_ok) { C3D_TexDelete(&atlas); atlas_ok = false; }
    memset(slots, 0, sizeof slots);
    inited = false;
}

static int find_slot(const char *id, u32 h) {
    for (int i = 0; i < SLOTS; i++)
        if (slots[i].used && slots[i].hash == h && strcmp(slots[i].id, id) == 0) return i;
    return -1;
}

void thumbs_want(const char *id, const char *url) {
    if (!inited || !atlas_ok || !enabled || !id || !id[0] || !url || !url[0]) return;
    u32 h = hash_id(id);
    int s = find_slot(id, h);
    if (s >= 0) { slots[s].last = frame; return; } /* loaded: keep it from being evicted */
    if (want_n >= MAX_REQ) return;
    for (int i = 0; i < want_n; i++)
        if (strcmp(want_ids[i], id) == 0) return;
    LightLock_Lock(&lock);
    bool bad = is_failed_locked(h);
    LightLock_Unlock(&lock);
    if (bad) return;
    snprintf(want_ids[want_n], ID_LEN, "%s", id);
    snprintf(want_urls[want_n], URL_LEN, "%s", url);
    want_n++;
}

/* Slot to write into: a free one, else the least recently used one that was not drawn
   this or the previous frame (the GPU may still be reading that one). -1 if none. */
static int pick_slot(void) {
    int best = -1;
    for (int i = 0; i < SLOTS; i++) {
        if (!slots[i].used) return i;
        if (slots[i].last + 1 >= frame) continue;
        if (best < 0 || slots[i].last < slots[best].last) best = i;
    }
    return best;
}

static inline u32 tile_offset(u32 x, u32 y) {
    return ((((y >> 3) * (TEX_SIZE >> 3)) + (x >> 3)) << 6) +
           ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) |
            ((y & 4) << 3));
}

static void write_slot(int s, const u8 *px, int w, int h) {
    u32 *d = (u32 *)atlas.data;
    u32 gx = (u32)(s % GRID) * THUMB_W, gy = (u32)(s / GRID) * THUMB_H;
    for (u32 y = 0; y < THUMB_H; y++)
        for (u32 x = 0; x < THUMB_W; x++) d[tile_offset(gx + x, gy + y)] = 0;
    u32 sx = gx + (u32)(THUMB_W - w) / 2, sy = gy + (u32)(THUMB_H - h) / 2; /* centred */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const u8 *p = px + ((size_t)y * w + x) * 4;
            d[tile_offset(sx + x, sy + y)] =
                ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
        }
    Tex3DS_SubTexture *t = &subs[s];
    t->width = (u16)w;
    t->height = (u16)h;
    t->left = (float)sx / TEX_SIZE;
    t->right = (float)(sx + w) / TEX_SIZE;
    t->top = 1.0f - (float)sy / TEX_SIZE;
    t->bottom = 1.0f - (float)(sy + h) / TEX_SIZE;
}

void thumbs_update(void) {
    if (!inited || !atlas_ok) return;
    frame++;

    /* publish this frame's wanted list if it differs from the last one */
    bool same = want_n == pub_n;
    for (int i = 0; same && i < want_n; i++)
        if (strcmp(want_ids[i], pub_ids[i]) != 0) same = false;
    if (!same) {
        LightLock_Lock(&lock);
        req_n = want_n;
        memcpy(req_ids, want_ids, sizeof req_ids);
        memcpy(req_urls, want_urls, sizeof req_urls);
        req_serial++;
        LightLock_Unlock(&lock);
        memcpy(pub_ids, want_ids, sizeof pub_ids);
        pub_n = want_n;
        if (worker_thread) LightEvent_Signal(&wake);
    }
    want_n = 0;

    /* upload finished thumbs (texture memory is only ever touched here, on the main thread) */
    bool dirty = false;
    for (int up = 0; up < MAX_UPLOADS && atlas_ok;) {
        ThumbRes r = { {0}, NULL, 0, 0 };
        int slot = -1;
        bool have = false;
        LightLock_Lock(&lock);
        if (ring_count > 0) {
            ThumbRes *head = &ring[ring_head];
            u32 h = hash_id(head->id);
            bool dup = find_slot(head->id, h) >= 0; /* raced with an earlier upload */
            if (!dup) slot = pick_slot();
            if (dup || slot >= 0) {
                r = *head;
                head->px = NULL;
                ring_head = (ring_head + 1) % RES_N;
                ring_count--;
                have = true;
                if (!dup) { /* claim the slot before unlocking */
                    Slot *sl = &slots[slot];
                    sl->used = true;
                    snprintf(sl->id, sizeof sl->id, "%s", r.id);
                    sl->hash = h;
                    sl->last = frame;
                    sl->w = r.w;
                    sl->h = r.h;
                }
            }
        }
        LightLock_Unlock(&lock);
        if (!have) break;
        if (slot >= 0) {
            write_slot(slot, r.px, r.w, r.h);
            dirty = true;
            up++;
        }
        free(r.px);
    }
    if (dirty) C3D_TexFlush(&atlas);
}

bool thumbs_get(const char *id, C2D_Image *img, int *w, int *h) {
    if (!inited || !enabled || !atlas_ok || !id || !id[0]) return false;
    int s = find_slot(id, hash_id(id));
    if (s < 0) return false;
    slots[s].last = frame;
    img->tex = &atlas;
    img->subtex = &subs[s];
    if (w) *w = slots[s].w;
    if (h) *h = slots[s].h;
    return true;
}

void thumbs_set_enabled(bool on) { enabled = on; }

static void delete_dir_files(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char path[320];
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        remove(path);
    }
    closedir(d);
}

void thumbs_clear_cache(void) {
    if (inited) {
        LightLock_Lock(&lock);
        cache_gen++;  /* a result being decoded right now will be dropped */
        req_n = 0;
        req_serial++; /* cancels a running download */
        for (int i = 0; i < ring_count; i++) {
            free(ring[(ring_head + i) % RES_N].px);
            ring[(ring_head + i) % RES_N].px = NULL;
        }
        ring_count = 0;
        failed_n = failed_next = 0;
        LightLock_Unlock(&lock);
        reset_atlas();
        want_n = 0;
        pub_n = -1;
    }
    delete_dir_files(THUMB_DIR);
    delete_dir_files(ART_DIR);
}
