/* App core: shared state, catalog refresh, status line, modal dialogs, input helpers. */
#include "app.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "net.h"
#include "queue.h"
#include "screens.h"

#ifndef CATALOG_URL
#define CATALOG_URL "https://raw.githubusercontent.com/YOUR_GITHUB_NAME/retrobrew3ds/main/catalog/catalog.json"
#endif

#define CACHE_PATH   APP_DIR "/catalog.json"
#define URL_OVERRIDE APP_DIR "/catalog_url.txt"

App app = { .scr = SCR_BROWSE, .prev = SCR_BROWSE, .details_game = -1 };
TouchState touch;

static signed char *installed = NULL; /* per game: -1 unknown, 0 no, 1 yes */

static char status[128] = "";
static u32 status_col = 0;
static u64 status_time = 0;
static char queue_line[96] = ""; /* "Downloading (2 in queue) - 45%", refreshed each frame */

/* download progress overlay */
static struct {
    bool active;
    const char *title, *label;
    double now, total;
    u64 last_draw;
} prog;

/* ------------------------------------------------------------ helpers */

void app_status(u32 col, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(status, sizeof status, fmt, ap);
    va_end(ap);
    status_col = col;
    status_time = osGetTime();
}

void app_status_clear(void) { status[0] = 0; }

static bool status_msg_visible(void) {
    return status[0] && osGetTime() - status_time < 6000;
}

bool app_status_visible(void) { return status_msg_visible() || queue_line[0]; }

void app_mkdirs(const char *path) {
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 6; *p; p++) { /* skip "sdmc:/" */
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

bool app_file_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

void app_rom_path(int gi, char *out, size_t n) {
    const Game *g = &app.cat.games[gi];
    snprintf(out, n, ROM_ROOT "/%s/%s", g->sys, g->file);
}

bool app_is_installed(int gi) {
    if (!installed) return false;
    if (installed[gi] < 0) {
        char path[256];
        app_rom_path(gi, path, sizeof path);
        installed[gi] = app_file_exists(path) ? 1 : 0;
    }
    return installed[gi] == 1;
}

const char *app_sys_name(const char *id) {
    const SystemInfo *s = system_find(id);
    return s ? s->name : id;
}

u32 app_sys_color(const char *id) {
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

void app_sys_short(const char *id, char *out, size_t n) {
    snprintf(out, n, "%s", id);
    for (char *p = out; *p; p++) *p = (char)toupper((unsigned char)*p);
}

u32 app_dim_color(u32 c, float f) {
    u8 r = c & 0xff, g = (c >> 8) & 0xff, b = (c >> 16) & 0xff;
    return RGBA((u8)(r * f), (u8)(g * f), (u8)(b * f), 0xff);
}

void app_fmt_count(int n, char *out, size_t sz) {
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

static bool load_best_catalog(void) {
    catalog_free(&app.cat);
    bool ok = catalog_load(&app.cat, CACHE_PATH) || catalog_load(&app.cat, "romfs:/catalog.json");
    free(installed);
    installed = (signed char *)malloc(app.cat.count ? app.cat.count : 1);
    if (installed) memset(installed, -1, app.cat.count ? app.cat.count : 1);
    return ok;
}

static void screens_on_reload(void) {
    browse_on_reload();
    details_on_reload();
}

void app_reload(void) {
    load_best_catalog();
    screens_on_reload();
}

/* ------------------------------------------------------------ drawing */

void app_draw_app_bar(void) {
    ui_vgrad(0, 0, TOP_W, 30, COL_BAR, RGBA(0x15, 0x18, 0x24, 0xff));
    ui_text(12, 4, 0.62f, COL_BRAND, 0, "Retro");
    float w = ui_text_width("Retro", 0.62f);
    ui_text(12 + w, 4, 0.62f, COL_TEXT, 0, "Brew");
    float w2 = ui_text_width("Brew", 0.62f);
    ui_rrect(18 + w + w2, 8, 30, 15, 4, COL_PANEL_HI);
    ui_text(33 + w + w2, 8, 0.42f, COL_DIM, 1, "3DS");

    char info[64], n[16];
    app_fmt_count(app.cat.count, n, sizeof n);
    snprintf(info, sizeof info, "%s games  |  %s", n, app.cat.updated[0] ? app.cat.updated : "built-in");
    if (!app.net) {
        ui_rrect(TOP_W - 64, 7, 54, 16, 5, RGBA(0x5a, 0x23, 0x27, 0xff));
        ui_text(TOP_W - 37, 8, 0.42f, COL_ERR, 1, "Offline");
        ui_text(TOP_W - 72, 9, 0.42f, COL_DIM, 2, info);
    } else {
        ui_text(TOP_W - 12, 9, 0.42f, COL_DIM, 2, info);
    }
    ui_rect(0, 30, TOP_W, 1, COL_LINE);
}

void app_draw_footer(const char *hint) {
    ui_rect(0, 212, TOP_W, 28, COL_BAR);
    ui_rect(0, 212, TOP_W, 1, COL_LINE);
    if (status_msg_visible()) ui_text_fit(TOP_W / 2, 218, 0.5f, status_col, 1, status, TOP_W - 20);
    else if (queue_line[0]) ui_text_fit(TOP_W / 2, 218, 0.5f, COL_OK, 1, queue_line, TOP_W - 20);
    else ui_text(TOP_W / 2, 219, 0.45f, COL_DIM, 1, hint);
}

void app_draw_status(void) { app_draw_footer(""); }

void app_draw_bottom_header(const char *title, bool back, bool search_btn, bool update_btn) {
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

/* the current screen, without overlays */
static void draw_screens(void) {
    ui_target_top();
    switch (app.scr) {
    case SCR_DETAILS: details_draw_top(); break;
    default:          browse_draw_top(); break;
    }
    ui_target_bottom();
    switch (app.scr) {
    case SCR_DETAILS: details_draw_bottom(); break;
    default:          browse_draw_bottom(); break;
    }
}

void app_draw_frame(void) {
    ui_frame_begin();
    draw_screens();
    if (prog.active) draw_progress_overlay();
    ui_frame_end();
}

int app_art_game(void) {
    return app.scr == SCR_DETAILS ? details_art_game() : -1;
}

void app_open(ScreenId s) {
    app.prev = app.scr;
    app.scr = s;
}

/* modal yes/no dialog on the bottom screen */
bool app_confirm(const char *question, const char *detail, const char *yes) {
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
        draw_screens();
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
        app_draw_frame();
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
    app_draw_frame();
    NetResult r = net_download(url, path, on_progress, NULL, err, errlen);
    prog.active = false;
    return r;
}

void app_refresh_catalogs(void) {
    char url[400], err[128];
    get_catalog_url(url, sizeof url);
    app_mkdirs(APP_DIR);
    NetResult r = run_download(url, CACHE_PATH, "Updating game list", "Checking for new games...",
                               err, sizeof err);
    if (r == NET_OK && load_best_catalog()) {
        char n[16];
        app_fmt_count(app.cat.count, n, sizeof n);
        app_status(COL_OK, "Game list updated: %s games", n);
    } else if (r == NET_CANCELLED) {
        app_status(COL_WARN, "Update cancelled");
    } else {
        load_best_catalog();
        app_status(COL_ERR, "Update failed: %.80s", err);
    }
    screens_on_reload();
}

void app_download(int gi) {
    const Game *g = &app.cat.games[gi];
    if (!app.net) { app_status(COL_ERR, "No network connection"); return; }
    if (queue_is_pending(g->id)) {
        queue_cancel(g->id);
        app_status(COL_WARN, "Download cancelled");
        return;
    }
    char path[256];
    app_rom_path(gi, path, sizeof path);
    if (queue_add(g->id, g->title, g->url, path)) app_status(COL_OK, "Queued %s", g->title);
    else app_status(COL_ERR, "Can't queue this game right now");
}

void app_poll_queue(void) {
    QItem fin[8];
    int n = queue_take_finished(fin, 8);
    for (int i = 0; i < n; i++) {
        const Game *g = NULL;
        for (int k = 0; k < app.cat.count; k++) {
            if (strcmp(app.cat.games[k].id, fin[i].id) != 0) continue;
            g = &app.cat.games[k];
            if (installed) installed[k] = -1; /* re-stat on next use */
            break;
        }
        if (fin[i].state == Q_CANCELLED) continue; /* file was removed; installed[] reset above */
        if (fin[i].state == Q_DONE) {
            if (g) app_status(COL_OK, "Saved to sd:/roms/%s/%s", g->sys, g->file);
            else app_status(COL_OK, "Saved %s", fin[i].title);
        } else {
            app_status(COL_ERR, "Download failed: %.80s", fin[i].err);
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

void app_delete(int gi) {
    const Game *g = &app.cat.games[gi];
    if (!app_is_installed(gi)) return;
    if (!app_confirm("Delete this game?", g->title, GLYPH_A " Delete")) return;
    char path[256];
    app_rom_path(gi, path, sizeof path);
    if (remove(path) == 0) app_status(COL_WARN, "Deleted %s", g->file);
    else app_status(COL_ERR, "Couldn't delete the file");
    installed[gi] = -1;
}

/* ------------------------------------------------------------ input */

void scroll_update(Scroll *s, float max) {
    if (!touch.active) {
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

void ensure_visible(Scroll *s, float top, float h, float view_h, float max) {
    float goal = s->goal >= 0 ? s->goal : s->pos;
    if (top < goal) goal = top;
    else if (top + h > goal + view_h) goal = top + h - view_h;
    if (goal < 0) goal = 0;
    if (goal > max) goal = max;
    s->goal = goal;
    s->vel = 0;
}

static int touch_last_x, touch_last_y;

int app_touch(u32 down, u32 held) {
    int ev = 0;
    touchPosition t;
    hidTouchRead(&t);
    touch.dx = touch.dy = 0;
    if (down & KEY_TOUCH) {
        /* a press and release inside one frame reports (0,0): ignore those */
        if (!(held & KEY_TOUCH) && t.px == 0 && t.py == 0) return 0;
        touch.active = true;
        touch.moved = false;
        touch.x0 = t.px;
        touch.y0 = t.py;
        touch_last_x = t.px;
        touch_last_y = t.py;
        ev |= TOUCH_DOWN;
    } else if (touch.active && (held & KEY_TOUCH)) {
        if (abs(t.py - touch.y0) > 6 || abs(t.px - touch.x0) > 6) touch.moved = true;
        if (touch.moved) {
            touch.dx = t.px - touch_last_x;
            touch.dy = t.py - touch_last_y;
            ev |= TOUCH_DRAG;
        }
        touch_last_x = t.px;
        touch_last_y = t.py;
    }
    /* released (also covers press+release in the same frame) */
    if (touch.active && !(held & KEY_TOUCH)) {
        touch.active = false;
        ev |= TOUCH_UP;
        if (!touch.moved) ev |= TOUCH_TAP;
    }
    return ev;
}
