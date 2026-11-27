#include "ui.h"

#include <stdio.h>
#include <string.h>

static C3D_RenderTarget *t_top, *t_bot;
static C2D_TextBuf tbuf; /* glyphs drawn this frame */
static C2D_TextBuf mbuf; /* scratch for measuring */

#define Z 0.5f

void ui_init(void) {
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS * 2);
    C2D_Prepare();
    t_top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    t_bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    tbuf = C2D_TextBufNew(8192);
    mbuf = C2D_TextBufNew(1024);
}

void ui_exit(void) {
    C2D_TextBufDelete(mbuf);
    C2D_TextBufDelete(tbuf);
    C2D_Fini();
    C3D_Fini();
}

void ui_frame_begin(void) {
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TextBufClear(tbuf);
}

void ui_frame_end(void) { C3D_FrameEnd(0); }

void ui_target_top(void) {
    C2D_TargetClear(t_top, COL_BG_TOP2);
    C2D_SceneBegin(t_top);
}

void ui_target_bottom(void) {
    C2D_TargetClear(t_bot, COL_BG_BOT);
    C2D_SceneBegin(t_bot);
}

/* ------------------------------------------------------------ shapes */

void ui_rect(float x, float y, float w, float h, u32 col) {
    C2D_DrawRectSolid(x, y, Z, w, h, col);
}

void ui_vgrad(float x, float y, float w, float h, u32 top, u32 bottom) {
    C2D_DrawRectangle(x, y, Z, w, h, top, top, bottom, bottom);
}

void ui_circle(float x, float y, float r, u32 col) {
    C2D_DrawCircleSolid(x, y, Z, r, col);
}

void ui_rrect(float x, float y, float w, float h, float r, u32 col) {
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    if (r < 1) { ui_rect(x, y, w, h, col); return; }
    C2D_DrawRectSolid(x + r, y, Z, w - 2 * r, h, col);
    C2D_DrawRectSolid(x, y + r, Z, r, h - 2 * r, col);
    C2D_DrawRectSolid(x + w - r, y + r, Z, r, h - 2 * r, col);
    C2D_DrawCircleSolid(x + r, y + r, Z, r, col);
    C2D_DrawCircleSolid(x + w - r, y + r, Z, r, col);
    C2D_DrawCircleSolid(x + r, y + h - r, Z, r, col);
    C2D_DrawCircleSolid(x + w - r, y + h - r, Z, r, col);
}

void ui_check(float x, float y, float s, u32 col) {
    float t = s * 0.16f;
    C2D_DrawLine(x + s * 0.12f, y + s * 0.52f, col, x + s * 0.40f, y + s * 0.80f, col, t, Z);
    C2D_DrawLine(x + s * 0.40f, y + s * 0.80f, col, x + s * 0.90f, y + s * 0.20f, col, t, Z);
}

/* ------------------------------------------------------------ text */

static u32 align_flag(int align) {
    return align == 1 ? C2D_AlignCenter : align == 2 ? C2D_AlignRight : C2D_AlignLeft;
}

void ui_text(float x, float y, float size, u32 col, int align, const char *s) {
    if (!s || !s[0]) return;
    C2D_Text t;
    C2D_TextParse(&t, tbuf, s);
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor | align_flag(align), x, y, Z, size, size, col);
}

float ui_text_width(const char *s, float size) {
    if (!s || !s[0]) return 0;
    C2D_Text t;
    float w, h;
    C2D_TextBufClear(mbuf);
    C2D_TextParse(&t, mbuf, s);
    C2D_TextGetDimensions(&t, size, size, &w, &h);
    return w;
}

/* step back to the start of a UTF-8 character */
static size_t utf8_floor(const char *s, size_t n) {
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    return n;
}

static u32 hash_str(const char *s) {
    u32 h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

/* Cache of "how many bytes fit" so we don't re-measure every frame. */
typedef struct {
    const char *s;
    u32 hash;
    float size, maxw;
    size_t len; /* (size_t)-1 = fits completely */
} FitEntry;
static FitEntry fit_cache[64];
static int fit_next = 0;

static size_t fit_len(const char *s, float size, float maxw) {
    u32 hs = hash_str(s);
    for (int i = 0; i < 64; i++)
        if (fit_cache[i].s == s && fit_cache[i].hash == hs &&
            fit_cache[i].size == size && fit_cache[i].maxw == maxw)
            return fit_cache[i].len;

    size_t n = strlen(s), len;
    float full = ui_text_width(s, size);
    if (full <= maxw) {
        len = (size_t)-1;
    } else {
        char buf[300];
        len = (size_t)(n * (maxw / full));
        if (len > 290) len = 290;
        for (;;) {
            len = utf8_floor(s, len);
            while (len > 0 && s[len - 1] == ' ') len--;
            snprintf(buf, sizeof buf, "%.*s...", (int)len, s);
            if (len == 0 || ui_text_width(buf, size) <= maxw) break;
            len--;
        }
    }
    fit_cache[fit_next] = (FitEntry){ s, hs, size, maxw, len };
    fit_next = (fit_next + 1) % 64;
    return len;
}

void ui_text_fit(float x, float y, float size, u32 col, int align, const char *s, float maxw) {
    if (!s || !s[0]) return;
    size_t len = fit_len(s, size, maxw);
    if (len == (size_t)-1) { ui_text(x, y, size, col, align, s); return; }
    char buf[300];
    snprintf(buf, sizeof buf, "%.*s...", (int)len, s);
    ui_text(x, y, size, col, align, buf);
}

/* Word-wrap cache: line start offsets for one string at a time per slot. */
#define WRAP_MAX 12
typedef struct {
    const char *s;
    u32 hash;
    float size, maxw;
    int lines;
    unsigned short start[WRAP_MAX], len[WRAP_MAX];
} WrapEntry;
static WrapEntry wrap_cache[6];
static int wrap_next = 0;

static const WrapEntry *wrap_get(const char *s, float size, float maxw) {
    u32 hs = hash_str(s);
    for (int i = 0; i < 6; i++)
        if (wrap_cache[i].s == s && wrap_cache[i].hash == hs &&
            wrap_cache[i].size == size && wrap_cache[i].maxw == maxw)
            return &wrap_cache[i];

    WrapEntry *e = &wrap_cache[wrap_next];
    wrap_next = (wrap_next + 1) % 6;
    memset(e, 0, sizeof *e);
    e->s = s; e->hash = hs; e->size = size; e->maxw = maxw;

    char buf[300];
    size_t pos = 0, n = strlen(s);
    while (pos < n && e->lines < WRAP_MAX) {
        while (pos < n && s[pos] == ' ') pos++;
        if (pos >= n) break;
        /* grow word by word while it fits */
        size_t best = 0, cur = pos;
        while (cur < n) {
            size_t end = cur;
            while (end < n && s[end] == ' ') end++;
            while (end < n && s[end] != ' ') end++;
            size_t l = end - pos;
            if (l > 290) break;
            snprintf(buf, sizeof buf, "%.*s", (int)l, s + pos);
            if (ui_text_width(buf, size) > maxw) break;
            best = l;
            cur = end;
        }
        if (best == 0) { /* single word wider than the line: hard cut */
            size_t l = fit_len(s + pos, size, maxw);
            best = (l == (size_t)-1 || l == 0) ? (n - pos < 40 ? n - pos : 40) : l;
            best = utf8_floor(s + pos, best);
            if (best == 0) best = 1;
        }
        e->start[e->lines] = (unsigned short)pos;
        e->len[e->lines] = (unsigned short)best;
        e->lines++;
        pos += best;
    }
    if (pos < n) e->lines = -e->lines; /* negative = text was cut */
    return e;
}

int ui_text_wrap(float x, float y, float size, float line_h, u32 col, const char *s,
                 float maxw, int max_lines) {
    if (!s || !s[0] || max_lines <= 0) return 0;
    const WrapEntry *e = wrap_get(s, size, maxw);
    int total = e->lines < 0 ? -e->lines : e->lines;
    bool cut = e->lines < 0 || total > max_lines;
    int shown = total < max_lines ? total : max_lines;
    char buf[300];
    for (int i = 0; i < shown; i++) {
        if (i == shown - 1 && cut) {
            /* last visible line: add "..." and make sure it still fits */
            snprintf(buf, sizeof buf, "%.*s", (int)e->len[i], s + e->start[i]);
            size_t l = strlen(buf);
            for (;;) {
                char tmp[310];
                snprintf(tmp, sizeof tmp, "%.*s...", (int)l, buf);
                if (l == 0 || ui_text_width(tmp, size) <= maxw) { ui_text(x, y, size, col, 0, tmp); break; }
                l = utf8_floor(buf, l - 1);
            }
        } else {
            snprintf(buf, sizeof buf, "%.*s", (int)e->len[i], s + e->start[i]);
            ui_text(x, y, size, col, 0, buf);
        }
        y += line_h;
    }
    return shown;
}

void ui_button(float x, float y, float w, float h, const char *label, float size,
               u32 bg, u32 fg) {
    ui_rrect(x, y, w, h, 7, bg);
    /* system font: ~30 px tall at scale 1.0; centre vertically */
    ui_text(x + w / 2, y + (h - 30.0f * size) / 2 - 1, size, fg, 1, label);
}
