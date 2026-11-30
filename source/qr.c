/* QR scanning: outer camera (cam:u) -> greyscale for quirc, colour copy on the top screen. */
#include "qr.h"

#include <3ds.h>
#include <citro2d.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

#include "app.h"
#include "quirc.h"

#define CAM_W      400
#define CAM_H      240
#define TEX_W      512
#define TEX_H      256
#define FRAME_BYTES (CAM_W * CAM_H * 2) /* YUV422: 2 bytes per pixel */
#define DECODE_EVERY 2                  /* decode every 2nd new frame */
#define WAIT_FRAME_NS 1000000000LL      /* capture thread: no frame for 1 s -> restart capture */
#define SLOW_MS    1500                 /* main loop: show "Waiting for the camera..." */
#define GIVE_UP_MS 8000                 /* main loop: no frame for this long -> give up */
#define MSG_MS     3000

#define CANCEL_X 96
#define CANCEL_Y 186
#define CANCEL_W 128
#define CANCEL_H 36

#define NOT_WEB "That QR code isn't a web address"

/* The camera keeps capturing in real time. If the next transfer isn't armed quickly, its buffer
   overflows and it stops sending frames (on hardware this froze the picture after about a second,
   because QR decoding in the same loop is slow). So a capture thread does nothing but re-arm
   transfers, restart capture after a buffer error, and copy each finished frame to `shared`.
   The main loop decodes and draws from its own copy, `frame`, at whatever pace it manages.
   static: a DMA still in flight on exit never lands in freed memory; 64-byte aligned for the
   camera DMA (cache-line sized). */
static u8 dma_buf[FRAME_BYTES] __attribute__((aligned(64)));
static u8 shared[FRAME_BYTES];
static u8 frame[FRAME_BYTES];
static LightLock frame_lock;
static volatile u32 frame_seq;
static Handle cancel_ev;
static u32 cam_max_bytes;
static struct quirc_code qcode;
static struct quirc_data qdata;

/* Morton-tiled offset into a TEX_W-wide texture (same pattern as art.c / thumbs.c) */
static inline u32 tile_offset(u32 x, u32 y) {
    return ((((y >> 3) * (TEX_W >> 3)) + (x >> 3)) << 6) +
           ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) |
            ((y & 4) << 3));
}

static inline int clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static inline u16 rgb565(int y, int cu, int cv) {
    int r = clamp8(y + ((359 * cv) >> 8));
    int g = clamp8(y - ((88 * cu + 183 * cv) >> 8));
    int b = clamp8(y + ((454 * cu) >> 8));
    return (u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* frame is Y0 U Y1 V per pixel pair */
static void upload_frame(C3D_Tex *tex) {
    u16 *d = (u16 *)tex->data;
    for (int y = 0; y < CAM_H; y++) {
        const u8 *row = frame + (size_t)y * CAM_W * 2;
        for (int x = 0; x < CAM_W; x += 2) {
            int y0 = row[x * 2], cu = row[x * 2 + 1] - 128;
            int y1 = row[x * 2 + 2], cv = row[x * 2 + 3] - 128;
            d[tile_offset((u32)x, (u32)y)] = rgb565(y0, cu, cv);
            d[tile_offset((u32)x + 1, (u32)y)] = rgb565(y1, cu, cv);
        }
    }
    C3D_TexFlush(tex);
}

static void grey_frame(uint8_t *dst) {
    for (int i = 0; i < CAM_W * CAM_H; i++) dst[i] = frame[i * 2];
}

static bool is_web(const char *s) {
    return strncasecmp(s, "http://", 7) == 0 || strncasecmp(s, "https://", 8) == 0;
}

static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

/* Decodes whatever quirc found. Returns true with a web address in out. *other is set when a QR code
   was read but isn't usable. */
static bool try_decode(struct quirc *q, char *out, size_t n, const char **other) {
    int cnt = quirc_count(q);
    for (int i = 0; i < cnt; i++) {
        quirc_extract(q, i, &qcode);
        if (quirc_decode(&qcode, &qdata) != QUIRC_SUCCESS) continue;
        char tmp[512];
        size_t len = (size_t)qdata.payload_len;
        if (len == 0 || len >= sizeof tmp || memchr(qdata.payload, 0, len)) { *other = NOT_WEB; continue; }
        memcpy(tmp, qdata.payload, len);
        tmp[len] = 0;
        char *s = tmp;
        while (is_space(*s)) s++;
        size_t sl = strlen(s);
        while (sl && is_space(s[sl - 1])) s[--sl] = 0;
        if (!is_web(s) || sl >= n) { *other = NOT_WEB; continue; }
        memcpy(out, s, sl + 1);
        return true;
    }
    return false;
}

static bool cam_start(u32 *max_bytes) {
    if (R_FAILED(camInit())) return false;
    bool ok = R_SUCCEEDED(CAMU_SetSize(SELECT_OUT1, SIZE_CTR_TOP_LCD, CONTEXT_A)) &&
              R_SUCCEEDED(CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_YUV_422, CONTEXT_A)) &&
              R_SUCCEEDED(CAMU_SetNoiseFilter(SELECT_OUT1, true)) &&
              R_SUCCEEDED(CAMU_SetAutoExposure(SELECT_OUT1, true)) &&
              R_SUCCEEDED(CAMU_SetAutoWhiteBalance(SELECT_OUT1, true)) &&
              R_SUCCEEDED(CAMU_SetTrimming(PORT_CAM1, false)) &&
              R_SUCCEEDED(CAMU_GetMaxBytes(max_bytes, CAM_W, CAM_H)) &&
              R_SUCCEEDED(CAMU_SetTransferBytes(PORT_CAM1, *max_bytes, CAM_W, CAM_H)) &&
              R_SUCCEEDED(CAMU_Activate(SELECT_OUT1)) &&
              R_SUCCEEDED(CAMU_ClearBuffer(PORT_CAM1)) &&
              R_SUCCEEDED(CAMU_StartCapture(PORT_CAM1));
    if (!ok) {
        CAMU_Activate(SELECT_NONE);
        camExit();
    }
    return ok;
}

static void cam_stop(void) {
    CAMU_StopCapture(PORT_CAM1);
    bool busy = true;
    for (int i = 0; i < 100 && busy; i++) {
        if (R_FAILED(CAMU_IsBusy(&busy, PORT_CAM1))) break;
        if (busy) svcSleepThread(10 * 1000 * 1000LL);
    }
    CAMU_ClearBuffer(PORT_CAM1);
    CAMU_Activate(SELECT_NONE);
    camExit();
}

static void restart_capture(Handle *recv) {
    if (*recv) { svcCloseHandle(*recv); *recv = 0; }
    CAMU_ClearBuffer(PORT_CAM1);
    CAMU_StartCapture(PORT_CAM1);
}

static void capture_thread(void *arg) {
    (void)arg;
    Handle ev[3] = { cancel_ev, 0, 0 }; /* cancel, buffer error, transfer done */
    if (R_FAILED(CAMU_GetBufferErrorInterruptEvent(&ev[1], PORT_CAM1))) ev[1] = 0;
    for (;;) {
        if (!ev[2] &&
            R_FAILED(CAMU_SetReceiving(&ev[2], dma_buf, PORT_CAM1, FRAME_BYTES, (s16)cam_max_bytes))) {
            ev[2] = 0;
            if (svcWaitSynchronization(cancel_ev, 50 * 1000 * 1000LL) == 0) break;
            restart_capture(&ev[2]);
            continue;
        }
        s32 idx = -1;
        Handle wait[3];
        int nw = 0;
        wait[nw++] = ev[0];
        int err_i = -1, recv_i;
        if (ev[1]) { err_i = nw; wait[nw++] = ev[1]; }
        recv_i = nw; wait[nw++] = ev[2];
        Result r = svcWaitSynchronizationN(&idx, wait, nw, false, WAIT_FRAME_NS);
        if (R_FAILED(r) || idx < 0) { restart_capture(&ev[2]); continue; } /* timeout */
        if (idx == 0) break;
        if (idx == err_i) { restart_capture(&ev[2]); continue; }
        if (idx == recv_i) {
            svcCloseHandle(ev[2]);
            ev[2] = 0;
            LightLock_Lock(&frame_lock);
            memcpy(shared, dma_buf, FRAME_BYTES);
            frame_seq++;
            LightLock_Unlock(&frame_lock);
        }
    }
    if (ev[2]) svcCloseHandle(ev[2]);
    if (ev[1]) svcCloseHandle(ev[1]);
}

static void draw_ui(C3D_Tex *tex, Tex3DS_SubTexture *sub, const char *msg) {
    ui_target_top();
    C2D_Image im = { tex, sub };
    C2D_DrawImageAt(im, 0, 0, 0.5f, NULL, 1.0f, 1.0f);
    ui_rect(0, 0, TOP_W, 26, COL_SHADE);
    ui_text(TOP_W / 2, 4, 0.5f, COL_TEXT, 1, "Scanning for a QR code...");

    ui_target_bottom();
    ui_text(BOT_W / 2, 70, 0.55f, COL_TEXT, 1, "Point the camera at a QR code");
    ui_text(BOT_W / 2, 98, 0.42f, COL_DIM, 1, "Hold it steady, about a hand's length away.");
    if (msg) ui_text(BOT_W / 2, 140, 0.47f, COL_WARN, 1, msg);
    ui_button(CANCEL_X, CANCEL_Y, CANCEL_W, CANCEL_H, GLYPH_B " Cancel", 0.5f, COL_PANEL_HI, COL_TEXT);
}

bool qr_scan(char *out, size_t n) {
    if (!out || n < 16) return false;
    out[0] = 0;

    if (!cam_start(&cam_max_bytes)) {
        app_status(COL_ERR, "Camera not available");
        return false;
    }

    struct quirc *q = quirc_new();
    C3D_Tex tex;
    bool tex_ok = C3D_TexInit(&tex, TEX_W, TEX_H, GPU_RGB565);
    Thread th = NULL;
    LightLock_Init(&frame_lock);
    frame_seq = 0;
    cancel_ev = 0;
    bool ok = q && tex_ok && quirc_resize(q, CAM_W, CAM_H) >= 0 &&
              R_SUCCEEDED(svcCreateEvent(&cancel_ev, RESET_ONESHOT));
    if (ok) {
        s32 prio = 0x30;
        svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
        /* higher priority than the main loop, same core: it preempts decoding as soon as a frame lands */
        th = threadCreate(capture_thread, NULL, 0x4000, prio > 0x18 ? prio - 1 : prio, -2, false);
        ok = th != NULL;
    }
    if (!ok) {
        if (cancel_ev) svcCloseHandle(cancel_ev);
        if (q) quirc_destroy(q);
        if (tex_ok) C3D_TexDelete(&tex);
        cam_stop();
        app_status(COL_ERR, "Camera not available");
        return false;
    }
    C3D_TexSetFilter(&tex, GPU_NEAREST, GPU_NEAREST);
    memset(tex.data, 0, TEX_W * TEX_H * 2);
    Tex3DS_SubTexture sub = { CAM_W, CAM_H, 0.0f, 1.0f, (float)CAM_W / TEX_W, 1.0f - (float)CAM_H / TEX_H };

    bool found = false;
    u32 seen = 0, frames = 0;
    u64 last_frame = osGetTime();
    u64 msg_until = 0;
    const char *msg = NULL;

    while (aptMainLoop()) {
        bool got = false;
        if (frame_seq != seen) {
            LightLock_Lock(&frame_lock);
            memcpy(frame, shared, FRAME_BYTES);
            seen = frame_seq;
            LightLock_Unlock(&frame_lock);
            got = true;
            last_frame = osGetTime();
            if (frames++ % DECODE_EVERY == 0) {
                int w, h;
                uint8_t *buf = quirc_begin(q, &w, &h);
                if (buf && w == CAM_W && h == CAM_H) {
                    grey_frame(buf);
                    quirc_end(q);
                    const char *other = NULL;
                    if (try_decode(q, out, n, &other)) { found = true; break; }
                    if (other) { msg = other; msg_until = osGetTime() + MSG_MS; }
                } else {
                    quirc_end(q);
                }
            }
        } else {
            u64 idle = osGetTime() - last_frame;
            if (idle >= GIVE_UP_MS) { app_status(COL_ERR, "Camera not available"); break; }
            if (idle >= SLOW_MS) { msg = "Waiting for the camera..."; msg_until = osGetTime() + MSG_MS; }
        }

        hidScanInput();
        u32 k = hidKeysDown();
        if (k & KEY_B) break;
        if (k & KEY_TOUCH) {
            touchPosition t;
            hidTouchRead(&t);
            if (ui_hit(CANCEL_X, CANCEL_Y, CANCEL_W, CANCEL_H, t.px, t.py)) break;
        }

        if (msg && osGetTime() >= msg_until) msg = NULL;
        ui_frame_begin(); /* waits for the previous frame, so the texture is free to rewrite */
        if (got) upload_frame(&tex);
        draw_ui(&tex, &sub, msg);
        ui_frame_end();
    }

    svcSignalEvent(cancel_ev);
    threadJoin(th, U64_MAX);
    threadFree(th);
    svcCloseHandle(cancel_ev);
    cancel_ev = 0;
    cam_stop();
    quirc_destroy(q);
    C3D_TexDelete(&tex);
    if (!found) out[0] = 0;
    return found;
}
