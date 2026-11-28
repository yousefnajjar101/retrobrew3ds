/*
 * RetroBrew 3DS - a homebrew store for free retro homebrew games.
 * Browse Homebrew Hub (Game Boy / Color / Advance) plus curated sources,
 * download straight to sdmc:/roms/<system>/ and play in mGBA / RetroArch.
 *
 * Top screen: information. Bottom screen: everything you can touch.
 * Every action also works with the buttons.
 */
#include <3ds.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "art.h"
#include "catalog.h"
#include "net.h"
#include "queue.h"
#include "thumbs.h"
#include "ui.h"

#define APP_VERSION "1.2.0"

/* .3dsx only: main thread stack (default 32 KB is tight for curl + mbedtls) */
u32 __stacksize__ = 0x40000;
#ifndef CATALOG_URL
#define CATALOG_URL "https://raw.githubusercontent.com/YOUR_GITHUB_NAME/retrobrew3ds/main/catalog/catalog.json"
#endif

#define APP_DIR      "sdmc:/3ds/RetroBrew"
#define CACHE_PATH   APP_DIR "/catalog.json"
#define URL_OVERRIDE APP_DIR "/catalog_url.txt"
#define ROM_ROOT     "sdmc:/roms"

/* bottom screen layout */
#define HEADER_H   34
#define FOOTER_Y   200
#define LIST_Y     HEADER_H
#define LIST_H     (FOOTER_Y - HEADER_H)
#define ROW_H      38
#define TILE_W     148
#define TILE_H     42
#define TILE_GAP   6
#define TILE_PITCH (TILE_H + TILE_GAP)
#define GRID_Y     (HEADER_H + 6)
#define GRID_H     (SCR_H - GRID_Y)

static Catalog cat;
static bool net = false;

typedef enum { SCR_MENU, SCR_LIST } Screen;
static Screen scr = SCR_MENU;

/* menu entries: -1 = "All games", otherwise index into SYSTEMS */
static int menu_items[32];
static int menu_count = 0;
static int menu_sel = 0;

static int *view = NULL; /* indices into cat.games after filtering */
static int view_count = 0;
static int list_sel = 0;
static const char *cur_sys = NULL; /* NULL = all */
static char search[64] = "";

static signed char *installed = NULL; /* per game: -1 unknown, 0 no, 1 yes */

static char status[128] = "";
static u32 status_col = 0;
static u64 status_time = 0;
static char queue_line[96] = ""; /* "Downloading (2 in queue) - 45%", refreshed each frame */

/* scrolling (pixels) with drag + momentum */
typedef struct { float pos, vel, goal; } Scroll;
static Scroll menu_scroll = { 0, 0, -1 }, list_scroll = { 0, 0, -1 };

/* touch tracking */
static bool touching = false, touch_moved = false;
static int touch_x0, touch_y0, touch_last_y;

/* download progress overlay */
static struct {
    bool active;
    const char *title, *label;
    double now, total;
    u64 last_draw;
} prog;

/* ------------------------------------------------------------ helpers */

static void set_status(u32 col, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void set_status(u32 col, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(status, sizeof status, fmt, ap);
    va_end(ap);
    status_col = col;
    status_time = osGetTime();
}

static bool status_visible(void) {
    return status[0] && osGetTime() - status_time < 6000;
}

static void mkdirs(const char *path) {
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 6; *p; p++) { /* skip "sdmc:/" */
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

static bool file_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

static void rom_path(const Game *g, char *out, size_t n) {
    snprintf(out, n, ROM_ROOT "/%s/%s", g->sys, g->file);
}

static bool is_installed(int gi) {
    if (!installed) return false;
    if (installed[gi] < 0) {
        char path[256];
        rom_path(&cat.games[gi], path, sizeof path);
        installed[gi] = file_exists(path) ? 1 : 0;
    }
    return installed[gi] == 1;
}

static bool ci_contains(const char *hay, const char *needle) {
    if (!needle[0]) return true;
    size_t nl = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

static const char *sys_name(const char *id) {
    const SystemInfo *s = system_find(id);
    return s ? s->name : id;
}

static u32 sys_color(const char *id) {
    if (!id) return COL_BRAND;
    if (!strcmp(id, "gb"))   return RGBA(0x9b, 0xbc, 0x0f, 0xff);
    if (!strcmp(id, "gbc"))  return RGBA(0xb0, 0x5c, 0xe0, 0xff);
    if (!strcmp(id, "gba"))  return RGBA(0x5b, 0x6c, 0xf0, 0xff);
    if (!strcmp(id, "nes"))  return RGBA(0xe2, 0x4a, 0x3b, 0xff);
    if (!strcmp(id, "snes")) return RGBA(0x8e, 0x7c, 0xe8, 0xff);
    if (!strcmp(id, "md"))   return RGBA(0x2f, 0x86, 0xeb, 0xff);
    if (!strcmp(id, "sms") || !strcmp(id, "gg")) return RGBA(0x24, 0xb5, 0xc9, 0xff);
    return RGBA(0x4c, 0xc2, 0x9a, 0xff);
}

static void sys_short(const char *id, char *out, size_t n) {
    snprintf(out, n, "%s", id);
    for (char *p = out; *p; p++) *p = (char)toupper((unsigned char)*p);
}

static u32 dim_color(u32 c, float f) {
    u8 r = c & 0xff, g = (c >> 8) & 0xff, b = (c >> 16) & 0xff;
    return RGBA((u8)(r * f), (u8)(g * f), (u8)(b * f), 0xff);
}

static void fmt_count(int n, char *out, size_t sz) {
    if (n >= 1000) snprintf(out, sz, "%d,%03d", n / 1000, n % 1000);
    else snprintf(out, sz, "%d", n);
}

/* ------------------------------------------------------------ catalog */

static void get_catalog_url(char *out, size_t n) {
    snprintf(out, n, "%s", CATALOG_URL);
    FILE *f = fopen(URL_OVERRIDE, "r");
    if (!f) return;
    char line[400];
    if (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n ")] = 0;
        if (strncmp(line, "http", 4) == 0) snprintf(out, n, "%s", line);
    }
    fclose(f);
}

static void build_menu(void) {
    menu_count = 0;
    menu_items[menu_count++] = -1;
    for (int i = 0; i < SYSTEM_COUNT && menu_count < 32; i++)
        if (catalog_count_sys(&cat, SYSTEMS[i].id) > 0) menu_items[menu_count++] = i;
    if (menu_sel >= menu_count) menu_sel = 0;
}

static void build_view(void) {
    free(view);
    view = (int *)malloc(sizeof(int) * (cat.count ? cat.count : 1));
    view_count = 0;
    for (int i = 0; i < cat.count; i++) {
        Game *g = &cat.games[i];
        if (cur_sys && strcmp(g->sys, cur_sys) != 0) continue;
        if (search[0] && !ci_contains(g->title, search) && !ci_contains(g->dev, search))
            continue;
        view[view_count++] = i;
    }
    list_sel = 0;
    list_scroll = (Scroll){ 0, 0, -1 };
}

static bool load_best_catalog(void) {
    catalog_free(&cat);
    bool ok = catalog_load(&cat, CACHE_PATH) || catalog_load(&cat, "romfs:/catalog.json");
    free(installed);
    installed = (signed char *)malloc(cat.count ? cat.count : 1);
    if (installed) memset(installed, -1, cat.count ? cat.count : 1);
    return ok;
}

/* ------------------------------------------------------------ drawing */

static void draw_app_bar(void) {
    ui_vgrad(0, 0, TOP_W, 30, COL_BAR, RGBA(0x15, 0x18, 0x24, 0xff));
    ui_text(12, 4, 0.62f, COL_BRAND, 0, "Retro");
    float w = ui_text_width("Retro", 0.62f);
    ui_text(12 + w, 4, 0.62f, COL_TEXT, 0, "Brew");
    float w2 = ui_text_width("Brew", 0.62f);
    ui_rrect(18 + w + w2, 8, 30, 15, 4, COL_PANEL_HI);
    ui_text(33 + w + w2, 8, 0.42f, COL_DIM, 1, "3DS");

    char info[64], n[16];
    fmt_count(cat.count, n, sizeof n);
    snprintf(info, sizeof info, "%s games  |  %s", n, cat.updated[0] ? cat.updated : "built-in");
    if (!net) {
        ui_rrect(TOP_W - 64, 7, 54, 16, 5, RGBA(0x5a, 0x23, 0x27, 0xff));
        ui_text(TOP_W - 37, 8, 0.42f, COL_ERR, 1, "Offline");
        ui_text(TOP_W - 72, 9, 0.42f, COL_DIM, 2, info);
    } else {
        ui_text(TOP_W - 12, 9, 0.42f, COL_DIM, 2, info);
    }
    ui_rect(0, 30, TOP_W, 1, COL_LINE);
}

static void draw_top_footer(const char *hint) {
    ui_rect(0, 212, TOP_W, 28, COL_BAR);
    ui_rect(0, 212, TOP_W, 1, COL_LINE);
    if (status_visible()) ui_text_fit(TOP_W / 2, 218, 0.5f, status_col, 1, status, TOP_W - 20);
    else if (queue_line[0]) ui_text_fit(TOP_W / 2, 218, 0.5f, COL_OK, 1, queue_line, TOP_W - 20);
    else ui_text(TOP_W / 2, 219, 0.45f, COL_DIM, 1, hint);
}

static void draw_top_menu(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    draw_app_bar();

    int si = menu_items[menu_sel];
    const char *id = si < 0 ? NULL : SYSTEMS[si].id;
    u32 acc = sys_color(id);
    int n = catalog_count_sys(&cat, id);
    char cnt[32], num[16];
    fmt_count(n, num, sizeof num);
    snprintf(cnt, sizeof cnt, "%s game%s", num, n == 1 ? "" : "s");

    /* hero card */
    ui_rrect(14, 44, TOP_W - 28, 116, 12, COL_PANEL);
    ui_rrect(14, 44, 8, 116, 4, acc);
    ui_rect(18, 44, 4, 116, acc);
    ui_text(36, 54, 0.95f, COL_TEXT, 0, si < 0 ? "All games" : SYSTEMS[si].name);
    ui_text(36, 88, 0.6f, acc, 0, cnt);
    if (si < 0) {
        ui_text(36, 116, 0.47f, COL_DIM, 0, "Free, legal homebrew from indie developers.");
        ui_text(36, 134, 0.47f, COL_DIM, 0, "Pick a console below, or search everything.");
    } else {
        ui_text(36, 116, 0.45f, COL_FAINT, 0, "PLAYS IN");
        ui_text_fit(36, 132, 0.5f, COL_TEXT, 0, SYSTEMS[si].player, TOP_W - 70);
    }

    ui_text(TOP_W / 2, 176, 0.45f, COL_FAINT, 1, "Games are saved to sd:/roms/<console>/");
    draw_top_footer(GLYPH_A " Open    " GLYPH_Y " Search    " GLYPH_X " Update list    START Exit");
}

/* chip that wraps to the next line when it would pass max_x */
static void draw_chip(float *x, float *y, float x0, float max_x, const char *txt, u32 bg, u32 fg) {
    float w = ui_text_width(txt, 0.42f) + 14;
    if (w > max_x - x0) w = max_x - x0;
    if (*x + w > max_x && *x > x0) { *x = x0; *y += 21; }
    ui_rrect(*x, *y, w, 17, 6, bg);
    ui_text_fit(*x + w / 2, *y + 1, 0.42f, fg, 1, txt, w - 10);
    *x += w + 6;
}

static void draw_art_frame(float x, float y) {
    float fw = ART_BOX_W + 6, fh = ART_BOX_H + 6;
    ui_rrect(x, y, fw, fh, 8, COL_BAR);
    ArtState st = art_state();
    if (st == ART_READY) {
        int w, h;
        const C2D_Image *im = art_image(&w, &h);
        float s = fminf((float)ART_BOX_W / w, (float)ART_BOX_H / h);
        s = s >= 1.0f ? floorf(s) : s; /* whole-number zoom keeps pixel art crisp */
        float dw = w * s, dh = h * s;
        C2D_DrawImageAt(*im, x + (fw - dw) / 2, y + (fh - dh) / 2, 0.5f, NULL, s, s);
    } else if (st == ART_LOADING) {
        int phase = (int)(osGetTime() / 250 % 4);
        for (int i = 0; i < 3; i++)
            ui_circle(x + fw / 2 - 14 + i * 14, y + fh / 2, 4, i == phase % 3 ? COL_BRAND : COL_FAINT);
    } else {
        ui_text(x + fw / 2, y + fh / 2 - 8, 0.45f, COL_FAINT, 1, net ? "No image" : "Offline");
    }
}

static void draw_top_list(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    draw_app_bar();

    if (view_count == 0) {
        ui_text(TOP_W / 2, 90, 0.8f, COL_TEXT, 1, "No games found");
        ui_text(TOP_W / 2, 124, 0.5f, COL_DIM, 1,
                search[0] ? "Try a different search word." : "Nothing here yet.");
        draw_top_footer(GLYPH_Y " Search    " GLYPH_B " Back");
        return;
    }

    int gi = view[list_sel];
    Game *g = &cat.games[gi];
    u32 acc = sys_color(g->sys);
    bool have = is_installed(gi);

    /* console badge + position */
    char sh[12], pos[32];
    sys_short(g->sys, sh, sizeof sh);
    float bw = ui_text_width(sh, 0.45f) + 16;
    ui_rrect(14, 40, bw, 18, 6, acc);
    ui_text(14 + bw / 2, 41, 0.45f, RGBA(0x10, 0x10, 0x16, 0xff), 1, sh);
    if (strcasecmp(sh, sys_name(g->sys)) != 0)
        ui_text_fit(22 + bw, 41, 0.45f, COL_DIM, 0, sys_name(g->sys), 200);
    snprintf(pos, sizeof pos, "%d / %d", list_sel + 1, view_count);
    ui_text(TOP_W - 14, 41, 0.45f, COL_FAINT, 2, pos);

    if (g->art[0]) {
        /* art on the left, text column on the right */
        draw_art_frame(14, 64);
        float cx0 = 14 + ART_BOX_W + 6 + 12, cw = TOP_W - cx0 - 12;
        int tl = ui_text_wrap(cx0, 62, 0.64f, 20, COL_TEXT, g->title, cw, 3);
        float y = 62 + tl * 20 + 2;
        char by[80];
        snprintf(by, sizeof by, "by %s", g->dev);
        ui_text_fit(cx0, y, 0.45f, COL_DIM, 0, by, cw);
        y += 20;
        float cx = cx0;
        if (have) draw_chip(&cx, &y, cx0, cx0 + cw, "Installed", RGBA(0x1d, 0x4d, 0x37, 0xff), COL_OK);
        else draw_chip(&cx, &y, cx0, cx0 + cw, "Not downloaded", COL_PANEL_HI, COL_DIM);
        if (g->date[0]) draw_chip(&cx, &y, cx0, cx0 + cw, g->date, COL_PANEL, COL_DIM);
        if (g->license[0]) draw_chip(&cx, &y, cx0, cx0 + cw, g->license, COL_PANEL, COL_DIM);
        y += 24;
        int max_lines = (int)((208 - y) / 14);
        ui_text_wrap(cx0, y, 0.43f, 14, RGBA(0xc9, 0xcf, 0xdc, 0xff),
                     g->desc[0] ? g->desc : "No description yet.", cw, max_lines);
    } else {
        /* no artwork: full-width layout */
        int tl = ui_text_wrap(14, 62, 0.78f, 24, COL_TEXT, g->title, TOP_W - 28, 2);
        float y = 62 + tl * 24 + 2;
        char by[80];
        snprintf(by, sizeof by, "by %s", g->dev);
        ui_text_fit(14, y, 0.5f, COL_DIM, 0, by, TOP_W - 28);
        y += 22;
        float cx = 14;
        if (have) draw_chip(&cx, &y, 14, TOP_W - 14, "Installed", RGBA(0x1d, 0x4d, 0x37, 0xff), COL_OK);
        else draw_chip(&cx, &y, 14, TOP_W - 14, "Not downloaded", COL_PANEL_HI, COL_DIM);
        if (g->date[0]) draw_chip(&cx, &y, 14, TOP_W - 14, g->date, COL_PANEL, COL_DIM);
        if (g->license[0]) draw_chip(&cx, &y, 14, TOP_W - 14, g->license, COL_PANEL, COL_DIM);
        y += 26;
        int max_lines = (int)((206 - y) / 16);
        ui_text_wrap(14, y, 0.48f, 16, RGBA(0xc9, 0xcf, 0xdc, 0xff),
                     g->desc[0] ? g->desc : "No description yet.", TOP_W - 28, max_lines);
    }

    const SystemInfo *s = system_find(g->sys);
    char hint[96];
    snprintf(hint, sizeof hint, "Plays in %s", s ? s->player : "?");
    if (status_visible() || queue_line[0]) draw_top_footer("");
    else {
        ui_rect(0, 212, TOP_W, 28, COL_BAR);
        ui_rect(0, 212, TOP_W, 1, COL_LINE);
        ui_text_fit(TOP_W / 2, 219, 0.45f, COL_DIM, 1, hint, TOP_W - 20);
    }
}

static void draw_bottom_header(const char *title, bool back, bool search_btn, bool update_btn) {
    ui_rect(0, 0, BOT_W, HEADER_H, COL_BAR);
    ui_rect(0, HEADER_H - 1, BOT_W, 1, COL_LINE);
    float tx = 12, tw = BOT_W - 24;
    if (back) {
        ui_button(6, 5, 62, 24, "< Back", 0.47f, COL_PANEL_HI, COL_TEXT);
        tx = 76; tw -= 64;
    }
    if (search_btn) {
        ui_button(BOT_W - 72, 5, 66, 24, "Search", 0.47f, COL_PANEL_HI, COL_TEXT);
        tw -= 72;
    }
    if (update_btn) {
        ui_button(BOT_W - 144, 5, 66, 24, "Update", 0.47f, COL_PANEL_HI, COL_TEXT);
        tw -= 72;
    }
    ui_text_fit(tx, 8, 0.55f, COL_TEXT, 0, title, tw);
}

static float menu_max_scroll(void) {
    int rows = (menu_count + 1) / 2;
    float content = rows * TILE_PITCH;
    return content > GRID_H ? content - GRID_H : 0;
}

static float list_max_scroll(void) {
    float content = view_count * ROW_H;
    return content > LIST_H ? content - LIST_H : 0;
}

static void tile_rect(int i, float *x, float *y) {
    *x = (i % 2) ? 8 + TILE_W + 8 : 8;
    *y = GRID_Y + (i / 2) * TILE_PITCH - menu_scroll.pos;
}

static void draw_bottom_menu(void) {
    for (int i = 0; i < menu_count; i++) {
        float x, y;
        tile_rect(i, &x, &y);
        if (y + TILE_H < HEADER_H || y > SCR_H) continue;
        int si = menu_items[i];
        const char *id = si < 0 ? NULL : SYSTEMS[si].id;
        u32 acc = sys_color(id);
        bool sel = i == menu_sel;
        if (sel) ui_rrect(x - 2, y - 2, TILE_W + 4, TILE_H + 4, 10, acc);
        ui_rrect(x, y, TILE_W, TILE_H, 8, sel ? COL_PANEL_HI : COL_PANEL);
        ui_rrect(x + 6, y + 8, 5, TILE_H - 16, 2, acc);
        ui_text_fit(x + 18, y + 5, 0.5f, COL_TEXT, 0, si < 0 ? "All games" : SYSTEMS[si].name,
                    TILE_W - 24);
        char num[16], cnt[32];
        fmt_count(catalog_count_sys(&cat, id), num, sizeof num);
        int nsys = catalog_count_sys(&cat, id);
        snprintf(cnt, sizeof cnt, "%s game%s", num, nsys == 1 ? "" : "s");
        ui_text(x + 18, y + 23, 0.42f, sel ? acc : COL_DIM, 0, cnt);
    }
    draw_bottom_header("Consoles", false, true, net);
}

static void draw_bottom_list(void) {
    /* rows */
    int first = (int)(list_scroll.pos / ROW_H);
    for (int r = first; r < view_count; r++) {
        float y = LIST_Y + r * ROW_H - list_scroll.pos;
        if (y > FOOTER_Y) break;
        int gi = view[r];
        Game *g = &cat.games[gi];
        bool sel = r == list_sel;
        u32 acc = sys_color(g->sys);
        if (sel) {
            ui_rrect(4, y + 2, BOT_W - 12, ROW_H - 4, 7, COL_PANEL_HI);
            ui_rrect(4, y + 6, 4, ROW_H - 12, 2, acc);
        } else {
            ui_rect(14, y + ROW_H - 1, BOT_W - 28, 1, COL_LINE);
        }
        float right = BOT_W - 16;
        if (is_installed(gi)) {
            ui_circle(right - 8, y + ROW_H / 2, 9, RGBA(0x1d, 0x4d, 0x37, 0xff));
            ui_check(right - 15, y + ROW_H / 2 - 7, 14, COL_OK);
            right -= 24;
        }
        if (!cur_sys) {
            char sh[12];
            sys_short(g->sys, sh, sizeof sh);
            ui_text(right, y + 11, 0.4f, dim_color(acc, 0.9f), 2, sh);
            right -= ui_text_width(sh, 0.4f) + 8;
        }
        ui_text_fit(16, y + 4, 0.5f, COL_TEXT, 0, g->title, right - 20);
        ui_text_fit(16, y + 20, 0.4f, COL_DIM, 0, g->dev, right - 20);
    }

#ifdef THUMBS_DEMO
    { /* demo: thumbnails of the first 8 visible rows, in a strip over the list */
        int f = (int)(list_scroll.pos / ROW_H);
        for (int i = 0; i < 8 && f + i < view_count; i++) {
            C2D_Image im;
            int tw, th;
            ui_rect(i * 40 + 3, LIST_Y + 1, 34, 34, COL_PANEL_HI);
            if (thumbs_get(cat.games[view[f + i]].id, &im, &tw, &th))
                C2D_DrawImageAt(im, i * 40 + 4, LIST_Y + 2, 0.6f, NULL, 0.5f, 0.5f);
        }
    }
#endif

    /* scrollbar */
    float maxs = list_max_scroll();
    if (maxs > 0) {
        float bar_h = LIST_H * LIST_H / (view_count * (float)ROW_H);
        if (bar_h < 16) bar_h = 16;
        float by = LIST_Y + (LIST_H - bar_h) * (list_scroll.pos / maxs);
        ui_rrect(BOT_W - 5, by, 3, bar_h, 1.5f, COL_FAINT);
    }

    if (view_count == 0)
        ui_text(BOT_W / 2, LIST_Y + 60, 0.5f, COL_DIM, 1, "No games found");

    /* header */
    char title[96];
    if (search[0]) snprintf(title, sizeof title, "\"%s\"", search);
    else snprintf(title, sizeof title, "%s", cur_sys ? sys_name(cur_sys) : "All games");
    draw_bottom_header(title, true, true, false);
    if (search[0]) { /* clear-search pill next to the title */
        ui_rrect(BOT_W - 98, 9, 20, 16, 8, COL_PANEL_HI);
        ui_text(BOT_W - 88, 9, 0.45f, COL_DIM, 1, "x");
    }

    /* footer buttons */
    ui_rect(0, FOOTER_Y, BOT_W, SCR_H - FOOTER_Y, COL_BAR);
    ui_rect(0, FOOTER_Y, BOT_W, 1, COL_LINE);
    if (view_count > 0) {
        int gi = view[list_sel];
        bool have = is_installed(gi);
        u32 acc = sys_color(cat.games[gi].sys);
        if (queue_is_pending(cat.games[gi].id))
            ui_button(8, FOOTER_Y + 6, 204, 30, "Queued - " GLYPH_B " Cancel", 0.55f,
                      COL_PANEL_HI, COL_WARN);
        else
            ui_button(8, FOOTER_Y + 6, 204, 30, have ? "Re-download" : "Download", 0.55f,
                      net ? acc : COL_PANEL, net ? RGBA(0x0e, 0x10, 0x16, 0xff) : COL_FAINT);
        ui_button(218, FOOTER_Y + 6, 94, 30, "Delete", 0.5f,
                  have ? RGBA(0x5a, 0x23, 0x27, 0xff) : COL_PANEL, have ? COL_ERR : COL_FAINT);
    }
}

static void draw_progress_overlay(void) {
    ui_rect(0, 0, BOT_W, SCR_H, COL_SHADE);
    ui_rrect(16, 52, BOT_W - 32, 136, 12, COL_PANEL);
    ui_text(32, 62, 0.55f, COL_TEXT, 0, prog.label);
    ui_text_fit(32, 84, 0.45f, COL_DIM, 0, prog.title, BOT_W - 64);

    float bx = 32, bw = BOT_W - 64, by = 110;
    ui_rrect(bx, by, bw, 12, 6, COL_BG_BOT);
    float f = prog.total > 0 ? (float)(prog.now / prog.total) : 0;
    if (f > 1) f = 1;
    if (prog.total > 0) {
        if (f > 0.02f) ui_rrect(bx, by, bw * f, 12, 6, COL_BRAND);
    } else { /* unknown size: bouncing block */
        float t = (float)(osGetTime() % 1200) / 1200.0f;
        float p = t < 0.5f ? t * 2 : 2 - t * 2;
        ui_rrect(bx + (bw - 60) * p, by, 60, 12, 6, COL_BRAND);
    }
    char line[64];
    if (prog.total > 0)
        snprintf(line, sizeof line, "%d%%   %.0f / %.0f KB", (int)(f * 100), prog.now / 1024,
                 prog.total / 1024);
    else snprintf(line, sizeof line, "%.0f KB", prog.now / 1024);
    ui_text(32, 128, 0.45f, COL_DIM, 0, line);
    ui_button(BOT_W / 2 - 60, 152, 120, 28, GLYPH_B " Cancel", 0.5f, COL_PANEL_HI, COL_TEXT);
}

static void draw_all(void) {
    ui_frame_begin();
    ui_target_top();
    if (scr == SCR_MENU) draw_top_menu(); else draw_top_list();
    ui_target_bottom();
    if (scr == SCR_MENU) draw_bottom_menu(); else draw_bottom_list();
    if (prog.active) draw_progress_overlay();
    ui_frame_end();
}

/* modal yes/no dialog on the bottom screen */
static bool confirm(const char *question, const char *detail, const char *yes) {
    while (aptMainLoop()) {
        hidScanInput();
        u32 k = hidKeysDown();
        if (k & KEY_A) return true;
        if (k & KEY_B) return false;
        if (k & KEY_TOUCH) {
            touchPosition t;
            hidTouchRead(&t);
            if (ui_hit(28, 136, 124, 32, t.px, t.py)) return true;
            if (ui_hit(168, 136, 124, 32, t.px, t.py)) return false;
        }
        ui_frame_begin();
        ui_target_top();
        if (scr == SCR_MENU) draw_top_menu(); else draw_top_list();
        ui_target_bottom();
        if (scr == SCR_MENU) draw_bottom_menu(); else draw_bottom_list();
        ui_rect(0, 0, BOT_W, SCR_H, COL_SHADE);
        ui_rrect(16, 56, BOT_W - 32, 128, 12, COL_PANEL);
        ui_text(BOT_W / 2, 70, 0.6f, COL_TEXT, 1, question);
        ui_text_fit(BOT_W / 2, 100, 0.47f, COL_DIM, 1, detail, BOT_W - 60);
        ui_button(28, 136, 124, 32, yes, 0.5f, RGBA(0x5a, 0x23, 0x27, 0xff), COL_ERR);
        ui_button(168, 136, 124, 32, GLYPH_B " Cancel", 0.5f, COL_PANEL_HI, COL_TEXT);
        ui_frame_end();
    }
    return false;
}

/* ------------------------------------------------------------ actions */

static bool on_progress(double now, double total, void *user) {
    (void)user;
    if (!aptMainLoop()) return false;
    hidScanInput();
    u32 k = hidKeysDown();
    if (k & KEY_B) return false;
    if (k & KEY_TOUCH) {
        touchPosition t;
        hidTouchRead(&t);
        if (ui_hit(BOT_W / 2 - 60, 152, 120, 28, t.px, t.py)) return false;
    }
    prog.now = now;
    prog.total = total;
    u64 tm = osGetTime();
    if (tm - prog.last_draw >= 33) {
        prog.last_draw = tm;
        draw_all();
    }
    return true;
}

static NetResult run_download(const char *url, const char *path, const char *label,
                              const char *title, char *err, size_t errlen) {
    prog.active = true;
    prog.title = title;
    prog.label = label;
    prog.now = prog.total = 0;
    prog.last_draw = 0;
    draw_all();
    NetResult r = net_download(url, path, on_progress, NULL, err, errlen);
    prog.active = false;
    return r;
}

static void refresh_catalog(void) {
    char url[400], err[128];
    get_catalog_url(url, sizeof url);
    mkdirs(APP_DIR);
    NetResult r = run_download(url, CACHE_PATH, "Updating game list", "Checking for new games...",
                               err, sizeof err);
    if (r == NET_OK && load_best_catalog()) {
        char n[16];
        fmt_count(cat.count, n, sizeof n);
        set_status(COL_OK, "Game list updated: %s games", n);
    } else if (r == NET_CANCELLED) {
        set_status(COL_WARN, "Update cancelled");
    } else {
        load_best_catalog();
        set_status(COL_ERR, "Update failed: %.80s", err);
    }
    build_menu();
    build_view();
}

static void download_game(int gi) {
    const Game *g = &cat.games[gi];
    if (!net) { set_status(COL_ERR, "No network connection"); return; }
    if (queue_is_pending(g->id)) {
        queue_cancel(g->id);
        set_status(COL_WARN, "Download cancelled");
        return;
    }
    char path[256];
    rom_path(g, path, sizeof path);
    if (queue_add(g->id, g->title, g->url, path)) set_status(COL_OK, "Queued %s", g->title);
    else set_status(COL_ERR, "Can't queue this game right now");
}

/* Each frame: handle downloads that finished, refresh the progress line. */
static void queue_poll(void) {
    QItem fin[8];
    int n = queue_take_finished(fin, 8);
    for (int i = 0; i < n; i++) {
        const Game *g = NULL;
        for (int k = 0; k < cat.count; k++) {
            if (strcmp(cat.games[k].id, fin[i].id) != 0) continue;
            g = &cat.games[k];
            if (installed) installed[k] = -1; /* re-stat on next use */
            break;
        }
        if (fin[i].state == Q_CANCELLED) continue; /* file was removed; installed[] reset above */
        if (fin[i].state == Q_DONE) {
            if (g) set_status(COL_OK, "Saved to sd:/roms/%s/%s", g->sys, g->file);
            else set_status(COL_OK, "Saved %s", fin[i].title);
        } else {
            set_status(COL_ERR, "Download failed: %.80s", fin[i].err);
        }
    }

    queue_line[0] = 0;
    int act = queue_active_count();
    if (act > 0) {
        static QItem snap[QUEUE_MAX];
        int cnt = queue_snapshot(snap, QUEUE_MAX);
        int pct = -1;
        for (int i = 0; i < cnt; i++) {
            if (snap[i].state != Q_ACTIVE) continue;
            if (snap[i].total > 0) pct = (int)(snap[i].now * 100.0 / snap[i].total);
            break;
        }
        if (pct >= 0)
            snprintf(queue_line, sizeof queue_line, "Downloading (%d in queue) - %d%%", act, pct);
        else
            snprintf(queue_line, sizeof queue_line, "Downloading (%d in queue)...", act);
    }
}

static void delete_game(int gi) {
    const Game *g = &cat.games[gi];
    if (!is_installed(gi)) return;
    if (!confirm("Delete this game?", g->title, GLYPH_A " Delete")) return;
    char path[256];
    rom_path(g, path, sizeof path);
    if (remove(path) == 0) set_status(COL_WARN, "Deleted %s", g->file);
    else set_status(COL_ERR, "Couldn't delete the file");
    installed[gi] = -1;
}

static void do_search(void) {
    SwkbdState kb;
    char buf[64];
    snprintf(buf, sizeof buf, "%s", search);
    swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, sizeof buf - 1);
    swkbdSetHintText(&kb, "Search by game or developer");
    swkbdSetInitialText(&kb, buf);
    swkbdSetButton(&kb, SWKBD_BUTTON_LEFT, "Clear", false);
    SwkbdButton b = swkbdInputText(&kb, buf, sizeof buf);
    if (b == SWKBD_BUTTON_CONFIRM) snprintf(search, sizeof search, "%s", buf);
    else if (b == SWKBD_BUTTON_LEFT) search[0] = 0;
    else return;
    if (scr == SCR_MENU) cur_sys = NULL; /* search from the menu = search everything */
    scr = SCR_LIST;
    build_view();
}

static void open_menu_item(int i) {
    menu_sel = i;
    int si = menu_items[i];
    cur_sys = si < 0 ? NULL : SYSTEMS[si].id;
    search[0] = 0;
    status[0] = 0;
    scr = SCR_LIST;
    build_view();
}

static void back_to_menu(void) {
    scr = SCR_MENU;
    search[0] = 0;
    status[0] = 0;
}

/* ------------------------------------------------------------ input */

static void scroll_update(Scroll *s, float max) {
    if (!touching) {
        if (s->goal >= 0) {
            s->pos += (s->goal - s->pos) * 0.35f;
            if (fabsf(s->goal - s->pos) < 0.5f) { s->pos = s->goal; s->goal = -1; }
        } else if (s->vel != 0) {
            s->pos += s->vel;
            s->vel *= 0.92f;
            if (fabsf(s->vel) < 0.2f) s->vel = 0;
        }
    }
    if (s->pos < 0) { s->pos = 0; s->vel = 0; }
    if (s->pos > max) { s->pos = max; s->vel = 0; }
}

/* scroll so that [top, top+h) is visible inside a view of height view_h */
static void ensure_visible(Scroll *s, float top, float h, float view_h, float max) {
    float goal = s->goal >= 0 ? s->goal : s->pos;
    if (top < goal) goal = top;
    else if (top + h > goal + view_h) goal = top + h - view_h;
    if (goal < 0) goal = 0;
    if (goal > max) goal = max;
    s->goal = goal;
    s->vel = 0;
}

static void handle_tap(int x, int y) {
    if (scr == SCR_MENU) {
        if (ui_hit(BOT_W - 72, 0, 72, HEADER_H, x, y)) { do_search(); return; }
        if (net && ui_hit(BOT_W - 144, 0, 72, HEADER_H, x, y)) { refresh_catalog(); return; }
        if (y < HEADER_H) return;
        for (int i = 0; i < menu_count; i++) {
            float tx, ty;
            tile_rect(i, &tx, &ty);
            if (ui_hit(tx, ty, TILE_W, TILE_H, x, y)) { open_menu_item(i); return; }
        }
        return;
    }
    /* list screen */
    if (ui_hit(0, 0, 72, HEADER_H, x, y)) { back_to_menu(); return; }
    if (ui_hit(BOT_W - 72, 0, 72, HEADER_H, x, y)) { do_search(); return; }
    if (search[0] && ui_hit(BOT_W - 104, 0, 30, HEADER_H, x, y)) {
        search[0] = 0;
        build_view();
        return;
    }
    if (y >= LIST_Y && y < FOOTER_Y) {
        int r = (int)((y - LIST_Y + list_scroll.pos) / ROW_H);
        if (r >= 0 && r < view_count) { list_sel = r; status[0] = 0; }
        return;
    }
    if (view_count > 0 && y >= FOOTER_Y) {
        int gi = view[list_sel];
        if (ui_hit(8, FOOTER_Y, 204, 40, x, y)) download_game(gi);
        else if (ui_hit(218, FOOTER_Y, 94, 40, x, y)) delete_game(gi);
    }
}

static void handle_touch(u32 down, u32 held, u32 up) {
    (void)up;
    touchPosition t;
    hidTouchRead(&t);
    Scroll *s = scr == SCR_MENU ? &menu_scroll : &list_scroll;
    if (down & KEY_TOUCH) {
        /* a press and release inside one frame reports (0,0): ignore those */
        if (!(held & KEY_TOUCH) && t.px == 0 && t.py == 0) return;
        touching = true;
        touch_moved = false;
        touch_x0 = t.px;
        touch_y0 = t.py;
        touch_last_y = t.py;
        s->vel = 0;
        s->goal = -1;
    } else if (touching && (held & KEY_TOUCH)) {
        bool in_scroll_area = scr == SCR_MENU ? touch_y0 >= HEADER_H
                                              : (touch_y0 >= LIST_Y && touch_y0 < FOOTER_Y);
        if (abs(t.py - touch_y0) > 6 || abs(t.px - touch_x0) > 6) touch_moved = true;
        if (touch_moved && in_scroll_area) {
            float dy = (float)(t.py - touch_last_y);
            s->pos -= dy;
            s->vel = -dy;
        }
        touch_last_y = t.py;
    }
    /* released (also covers press+release in the same frame) */
    if (touching && !(held & KEY_TOUCH)) {
        touching = false;
        if (!touch_moved) handle_tap(touch_x0, touch_y0);
    }
}

static void handle_buttons(u32 down, u32 rep) {
    if (scr == SCR_MENU) {
        int old = menu_sel;
        if (rep & KEY_DOWN)  menu_sel += 2;
        if (rep & KEY_UP)    menu_sel -= 2;
        if (rep & KEY_RIGHT) menu_sel += 1;
        if (rep & KEY_LEFT)  menu_sel -= 1;
        if (menu_sel >= menu_count) menu_sel = menu_count - 1;
        if (menu_sel < 0) menu_sel = 0;
        if (menu_sel != old) {
            float top = (menu_sel / 2) * TILE_PITCH;
            ensure_visible(&menu_scroll, top, TILE_PITCH, GRID_H, menu_max_scroll());
        }
        if (down & KEY_A) open_menu_item(menu_sel);
        if (down & KEY_Y) do_search();
        if ((down & KEY_X) && net) refresh_catalog();
        return;
    }

    int old = list_sel;
    int page = LIST_H / ROW_H;
    if (rep & KEY_DOWN) list_sel++;
    if (rep & KEY_UP) list_sel--;
    if (rep & (KEY_R | KEY_RIGHT)) list_sel += page;
    if (rep & (KEY_L | KEY_LEFT)) list_sel -= page;
    if (list_sel >= view_count) list_sel = view_count - 1;
    if (list_sel < 0) list_sel = 0;
    if (list_sel != old) {
        status[0] = 0;
        ensure_visible(&list_scroll, list_sel * (float)ROW_H, ROW_H, LIST_H, list_max_scroll());
    }
    if (down & KEY_B) {
        if (view_count > 0 && queue_is_pending(cat.games[view[list_sel]].id)) {
            queue_cancel(cat.games[view[list_sel]].id);
            set_status(COL_WARN, "Download cancelled");
        } else {
            back_to_menu();
        }
        return;
    }
    if (down & KEY_Y) { do_search(); return; }
    if ((down & KEY_A) && view_count > 0) download_game(view[list_sel]);
    if ((down & KEY_X) && view_count > 0) delete_game(view[list_sel]);
}

/* ------------------------------------------------------------ main */

int main(void) {
    gfxInitDefault();
    romfsInit();
    ui_init();
    hidSetRepeatParameters(18, 5);

    net = net_init();
    art_init(net);
    thumbs_init(net);
    queue_init(net);
    mkdirs(APP_DIR);
    mkdirs(ROM_ROOT);
    load_best_catalog();
    build_menu();
    build_view();
    if (net) refresh_catalog(); /* B or Cancel skips; falls back to the saved list */
    else set_status(COL_ERR, "No network - using the saved game list");

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld(), up = hidKeysUp();
        u32 rep = hidKeysDownRepeat();
        if (down & KEY_START) break;

        Screen before = scr;
        handle_touch(down, held, up);
        if (scr == before) handle_buttons(down, rep);

        scroll_update(&menu_scroll, menu_max_scroll());
        scroll_update(&list_scroll, list_max_scroll());
        if (scr == SCR_LIST && view_count > 0) {
            const Game *g = &cat.games[view[list_sel]];
            art_want(g->id, g->art);
        } else {
            art_want(NULL, NULL);
        }
        art_update();
#ifdef THUMBS_DEMO
        if (scr == SCR_LIST) {
            int f = (int)(list_scroll.pos / ROW_H);
            for (int i = 0; i < 8 && f + i < view_count; i++) {
                const Game *tg = &cat.games[view[f + i]];
                thumbs_want(tg->id, tg->art);
            }
        }
#endif
        thumbs_update();
        queue_poll();
        draw_all();
    }

    free(view);
    free(installed);
    catalog_free(&cat);
    art_exit(); /* stops the art thread before networking shuts down */
    thumbs_exit();
    queue_exit(); /* cancels the active download before networking shuts down */
    if (net) net_exit();
    ui_exit();
    romfsExit();
    gfxExit();
    return 0;
}
