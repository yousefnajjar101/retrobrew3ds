#include "art.h"

#include <3ds.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "imgutil.h"
#include "net.h"

#define ART_DIR    "sdmc:/3ds/RetroBrew/art"
#define MAX_BYTES  (3 * 1024 * 1024)  /* skip giant source images */
#define DEBOUNCE_MS 120               /* don't fetch while the user is scrolling fast */
#define TEX_SIZE   256

/* ---- shared between threads (guarded by lock) */
static LightLock lock;
static LightEvent wake;
static volatile bool quit = false;
static char req_id[96], req_url[512];
static u32 req_serial = 0;
static bool res_ready = false, res_ok = false;
static char res_id[96];
static u8 *res_px = NULL;
static int res_w, res_h;

/* ---- worker */
static Thread worker_thread = NULL;
static bool net_ok = false;

/* ---- main thread only */
static char want_id[96], want_url[512];
static ArtState state = ART_NONE;
static u64 want_time = 0;
static bool requested = false;
static C3D_Tex tex[2];
static bool tex_init[2] = { false, false };
static int tex_cur = 0;
static Tex3DS_SubTexture sub;
static C2D_Image img;
static int img_w, img_h;

/* ------------------------------------------------------------ helpers */

static bool still_wanted(u32 serial) {
    LightLock_Lock(&lock);
    bool b = serial == req_serial;
    LightLock_Unlock(&lock);
    return b;
}

static bool fetch_progress(double now, double total, void *user) {
    (void)now; (void)total;
    return !quit && still_wanted((u32)(uintptr_t)user);
}

/* ------------------------------------------------------------ worker */

static void worker(void *arg) {
    (void)arg;
    void *session = net_ok ? net_session_new() : NULL;
    while (!quit) {
        LightEvent_Wait(&wake);
        if (quit) break;

        char id[96], url[512];
        LightLock_Lock(&lock);
        memcpy(id, req_id, sizeof id);
        memcpy(url, req_url, sizeof url);
        u32 serial = req_serial;
        LightLock_Unlock(&lock);
        if (!id[0]) continue;

        char name[96], path[160];
        img_safe_name(id, name, sizeof name);
        snprintf(path, sizeof path, ART_DIR "/%s.png", name);

        unsigned char *data = NULL;
        size_t len = 0;
        bool cached = img_read_file(path, MAX_BYTES, &data, &len);
        if (!cached && session && url[0]) {
            char err[96];
            if (net_fetch_mem(session, url, MAX_BYTES, &data, &len, fetch_progress,
                              (void *)(uintptr_t)serial, err, sizeof err) != NET_OK)
                data = NULL;
        }
        if (!still_wanted(serial)) { free(data); continue; } /* user moved on */

        u8 *px = NULL;
        int w = 0, h = 0;
        if (data) {
            px = img_decode_fit(data, len, ART_BOX_W, ART_BOX_H, &w, &h);
            free(data);
            if (px && !cached) img_save_png(path, px, w, h);
        }

        LightLock_Lock(&lock);
        if (serial == req_serial) {
            free(res_px);
            res_px = px;
            res_w = w;
            res_h = h;
            res_ok = px != NULL;
            memcpy(res_id, id, sizeof res_id);
            res_ready = true;
        } else {
            free(px);
        }
        LightLock_Unlock(&lock);
    }
    net_session_free(session);
}

/* ------------------------------------------------------------ main thread */

void art_init(bool have_net) {
    net_ok = have_net;
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/RetroBrew", 0777);
    mkdir(ART_DIR, 0777);
    LightLock_Init(&lock);
    LightEvent_Init(&wake, RESET_ONESHOT);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* lower priority than the UI so decoding never makes scrolling stutter;
       big stack because the TLS handshake (mbedtls) is stack hungry */
    worker_thread = threadCreate(worker, NULL, 128 * 1024, prio + 1, -1, false);
}

void art_exit(void) {
    if (worker_thread) {
        quit = true;
        LightLock_Lock(&lock);
        req_serial++; /* cancels a running download */
        LightLock_Unlock(&lock);
        LightEvent_Signal(&wake);
        threadJoin(worker_thread, U64_MAX);
        threadFree(worker_thread);
        worker_thread = NULL;
    }
    free(res_px);
    res_px = NULL;
    for (int i = 0; i < 2; i++)
        if (tex_init[i]) { C3D_TexDelete(&tex[i]); tex_init[i] = false; }
}

static void post_request(const char *id, const char *url) {
    LightLock_Lock(&lock);
    snprintf(req_id, sizeof req_id, "%s", id);
    snprintf(req_url, sizeof req_url, "%s", url);
    req_serial++;
    LightLock_Unlock(&lock);
    if (worker_thread) LightEvent_Signal(&wake);
}

void art_want(const char *id, const char *url) {
    if (!id || !url || !url[0]) {
        if (want_id[0]) {
            want_id[0] = 0;
            if (requested) post_request("", ""); /* cancel */
            requested = false;
        }
        state = ART_NONE;
        return;
    }
    if (strcmp(id, want_id) == 0) return;
    snprintf(want_id, sizeof want_id, "%s", id);
    snprintf(want_url, sizeof want_url, "%s", url);
    state = ART_LOADING;
    want_time = osGetTime();
    requested = false;
}

static inline u32 tile_offset(u32 x, u32 y) {
    return ((((y >> 3) * (TEX_SIZE >> 3)) + (x >> 3)) << 6) +
           ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) |
            ((y & 4) << 3));
}

static void upload(const u8 *px, int w, int h) {
    int t = tex_cur ^ 1; /* the other texture may still be in use by the GPU */
    if (!tex_init[t]) {
        if (!C3D_TexInit(&tex[t], TEX_SIZE, TEX_SIZE, GPU_RGBA8)) return;
        tex_init[t] = true;
    }
    u32 *d = (u32 *)tex[t].data;
    memset(d, 0, TEX_SIZE * TEX_SIZE * 4);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const u8 *p = px + ((size_t)y * w + x) * 4;
            d[tile_offset(x, y)] = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
        }
    C3D_TexFlush(&tex[t]);
    C3D_TexSetFilter(&tex[t], GPU_NEAREST, GPU_NEAREST); /* drawn at whole-number scale */
    tex_cur = t;
    sub.width = (u16)w;
    sub.height = (u16)h;
    sub.left = 0.0f;
    sub.top = 1.0f;
    sub.right = (float)w / TEX_SIZE;
    sub.bottom = 1.0f - (float)h / TEX_SIZE;
    img.tex = &tex[t];
    img.subtex = &sub;
    img_w = w;
    img_h = h;
}

void art_update(void) {
    if (state == ART_LOADING && !requested && osGetTime() - want_time >= DEBOUNCE_MS) {
        post_request(want_id, want_url);
        requested = true;
    }
    LightLock_Lock(&lock);
    if (res_ready) {
        if (want_id[0] && strcmp(res_id, want_id) == 0) {
            if (res_ok) { upload(res_px, res_w, res_h); state = ART_READY; }
            else state = ART_FAILED;
        }
        free(res_px);
        res_px = NULL;
        res_ready = false;
    }
    LightLock_Unlock(&lock);
}

ArtState art_state(void) { return state; }

const C2D_Image *art_image(int *w, int *h) {
    if (w) *w = img_w;
    if (h) *h = img_h;
    return &img;
}
