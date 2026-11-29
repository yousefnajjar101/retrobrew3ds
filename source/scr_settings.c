/* Settings: default view and sort, downloads folder, show art, app updates, art cache,
   Sources and About. Bottom: scrolling list of rows. Top: help for the selected row.
   A = change / open, Left/Right = change a choice or switch, B = back. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "app.h"
#include "screens.h"
#include "thumbs.h"

#define ROW_H   34
#define LIST_Y  HEADER_H
#define LIST_B  SCR_H
#define LIST_H  (LIST_B - LIST_Y)
#define PAD_TOP 6

/* rows (plain ints: ARM enums are 1 byte) */
#define R_VIEW    0
#define R_SORT    1
#define R_FOLDER  2
#define R_ART     3
#define R_AUTO    4
#define R_CHECK   5
#define R_CLEAR   6
#define R_SOURCES 7
#define R_ABOUT   8
#define N_ROWS    9

static const char *const ROW_NAME[N_ROWS] = {
    "Default view", "Default sort", "Downloads folder", "Show art", "Check for app updates",
    "Check now", "Clear art cache", "Sources", "About",
};
static const char *const ROW_HELP[N_ROWS] = {
    "How game lists are shown: a grid of covers or a list with titles.",
    "How game lists are sorted when you open them.",
    "Where new games are saved. Games you already downloaded stay where they are.",
    "Show cover art and screenshots. Turn it off to save data and memory; the console name is shown instead.",
    "After the game list updates, ask when a new version of RetroBrew is available.",
    "Update the game list now and look for a new version of RetroBrew.",
    "Delete saved cover art and screenshots. They download again when you browse.",
    "Where RetroBrew gets its game lists: approved sources and your own.",
    "Version, licence and credits.",
};
static const char *const SORT_LABEL[] = { "Name", "Developer", "Date", "Rating" };

static Scroll scr = { 0, 0, -1 };
static int sel;
static bool about;
static ScreenId back_to = SCR_HOME;

static float content_h(void) { return PAD_TOP + N_ROWS * (float)ROW_H + 6; }
static float scroll_max(void) {
    float c = content_h();
    return c > LIST_H ? c - LIST_H : 0;
}
static float row_top(int i) { return PAD_TOP + i * (float)ROW_H; }

void settings_enter(void) {
    if (app.prev == SCR_SOURCES || app.prev == SCR_SETTINGS) return; /* back from Sources: keep place */
    back_to = app.prev;
    scr.pos = 0; scr.vel = 0; scr.goal = -1;
    sel = 0;
    about = false;
}

static void save(void) {
    if (!store_save_settings(&app.store)) app_status(COL_ERR, "Couldn't save settings");
}

/* "sdmc:/roms" -> "sd:/roms" */
static void pretty(const char *p, char *out, size_t n) {
    if (strncmp(p, "sdmc:/", 6) == 0) snprintf(out, n, "sd:/%.127s", p + 6);
    else snprintf(out, n, "%.127s", p);
}

/* ------------------------------------------------------------ drawing */

static void draw_switch(float x, float y, bool on) {
    ui_rrect(x, y, 38, 20, 10, on ? COL_OK : COL_FAINT);
    ui_circle(on ? x + 28 : x + 10, y + 10, 8, COL_TEXT);
}

static void draw_row(int i, float y, bool selected) {
    const Settings *st = &app.store.set;
    ui_rrect(6, y + 1, BOT_W - 12, ROW_H - 4, 7, selected ? COL_PANEL_HI : COL_PANEL);
    if (selected) ui_rrect(6, y + 1, 3, ROW_H - 4, 1, COL_BRAND);
    float ty = y + (ROW_H - 4) / 2.0f - 7, rx = BOT_W - 18;
    const char *val = NULL;
    char buf[160];
    bool chevron = false;
    switch (i) {
    case R_VIEW: val = st->view == VIEW_LIST ? "List" : "Grid"; break;
    case R_SORT: val = SORT_LABEL[st->sort <= SORT_RATING ? (int)st->sort : 0]; break;
    case R_FOLDER: pretty(st->rom_root, buf, sizeof buf); val = buf; break;
    case R_ART: draw_switch(rx - 38, y + (ROW_H - 4) / 2.0f - 9, st->show_art); break;
    case R_AUTO: draw_switch(rx - 38, y + (ROW_H - 4) / 2.0f - 9, st->auto_update); break;
    case R_CHECK: val = app.net ? NULL : "Offline"; break;
    case R_SOURCES: case R_ABOUT: chevron = true; break;
    default: break;
    }
    float name_w = ui_text_width(ROW_NAME[i], 0.5f);
    ui_text_fit(16, ty, 0.5f, i == R_CLEAR ? COL_ERR : COL_TEXT, 0, ROW_NAME[i], BOT_W - 90);
    if (val) {
        float maxw = rx - (16 + name_w + 12);
        if (maxw > 20) ui_text_fit(rx, ty + 2, 0.45f, COL_BRAND, 2, val, maxw);
    }
    if (chevron) ui_text(rx, ty, 0.5f, COL_DIM, 2, ">");
}

static void draw_about_bottom(void) {
    ui_text(14, LIST_Y + 6, 0.42f, COL_BRAND, 0, "CREDITS");
    static const char *const lines[][2] = {
        { "cJSON", "MIT License" },
        { "stb_image", "Public domain" },
        { "quirc", "ISC License" },
        { "certifi CA bundle", "MPL-2.0" },
        { "curl", "curl License" },
        { "mbedTLS", "Apache-2.0" },
        { "libctru, citro2d/3d", "zlib License" },
        { "zlib", "zlib License" },
    };
    /* two columns: name above, licence below */
    const float cw = (BOT_W - 16) / 2.0f;
    float y = LIST_Y + 24;
    for (int i = 0; i < 8; i++) {
        float x = 6 + (i % 2) * (cw + 4);
        ui_rrect(x, y, cw, 30, 7, COL_PANEL);
        ui_text_fit(x + 8, y + 1, 0.45f, COL_TEXT, 0, lines[i][0], cw - 16);
        ui_text_fit(x + 8, y + 16, 0.38f, COL_DIM, 0, lines[i][1], cw - 16);
        if (i % 2) y += 33;
    }
    ui_text_wrap(14, y + 3, 0.4f, 13, COL_DIM, "Ratings and genres from itch.io", BOT_W - 28, 1);
    ui_text_wrap(14, y + 18, 0.4f, 13, COL_FAINT,
                 "Thanks to every homebrew developer who shares their games freely.", BOT_W - 28, 2);
    app_draw_bottom_header("About", true, false, false);
}

void settings_draw_bottom(void) {
    if (about) { draw_about_bottom(); return; }
    for (int i = 0; i < N_ROWS; i++) {
        float y = LIST_Y + row_top(i) - scr.pos;
        if (y + ROW_H < LIST_Y) continue;
        if (y >= LIST_B) break;
        draw_row(i, y, i == sel);
    }
    float maxs = scroll_max();
    if (maxs > 0) {
        float bar_h = LIST_H * LIST_H / content_h();
        if (bar_h < 16) bar_h = 16;
        ui_rrect(BOT_W - 3, LIST_Y + (LIST_H - bar_h) * (scr.pos / maxs), 2, bar_h, 1, COL_FAINT);
    }
    app_draw_bottom_header("Settings", true, false, false); /* last: covers rows scrolled under it */
}

static void draw_about_top(void) {
    ui_text(16, 40, 0.5f, COL_BRAND, 0, "ABOUT");
    ui_text(16, 62, 0.8f, COL_TEXT, 0, "RetroBrew 3DS");
    ui_text(16, 92, 0.5f, COL_DIM, 0, "Version " APP_VERSION);
    ui_text(16, 110, 0.5f, COL_DIM, 0, "MIT License");
    ui_rect(16, 134, TOP_W - 32, 1, COL_LINE);
    ui_text_wrap(16, 142, 0.45f, 15, COL_DIM,
                 "A store for free, legal homebrew games. Games are made and shared by their "
                 "developers; RetroBrew just helps you find and download them.",
                 TOP_W - 32, 4);
    app_draw_footer(GLYPH_B " Back");
}

void settings_draw_top(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    app_draw_app_bar();
    if (about) { draw_about_top(); return; }
    ui_text(16, 40, 0.5f, COL_BRAND, 0, "SETTINGS");
    ui_text_fit(16, 62, 0.65f, COL_TEXT, 0, ROW_NAME[sel], TOP_W - 32);
    ui_text_wrap(16, 92, 0.47f, 16, COL_DIM, ROW_HELP[sel], TOP_W - 32, 3);
    if (sel == R_FOLDER) {
        char b[160], line[180];
        pretty(app.store.set.rom_root, b, sizeof b);
        snprintf(line, sizeof line, "Now: %s/<console>/", b);
        ui_text_fit(16, 150, 0.45f, COL_BRAND, 0, line, TOP_W - 32);
    }
    const char *hint;
    switch (sel) {
    case R_VIEW: case R_SORT: case R_ART: case R_AUTO:
        hint = GLYPH_A " Change   " GLYPH_DPAD " Move   " GLYPH_B " Back"; break;
    case R_FOLDER: hint = GLYPH_A " Edit   " GLYPH_DPAD " Move   " GLYPH_B " Back"; break;
    case R_SOURCES: case R_ABOUT: hint = GLYPH_A " Open   " GLYPH_DPAD " Move   " GLYPH_B " Back"; break;
    default: hint = GLYPH_A " Select   " GLYPH_DPAD " Move   " GLYPH_B " Back"; break;
    }
    app_draw_footer(hint);
}

/* ------------------------------------------------------------ actions */

/* Checks and normalises a downloads folder typed by the user. false + msg if it isn't usable. */
static bool clean_folder(const char *in, char *out, size_t n, const char **msg) {
    while (*in == ' ') in++;
    size_t l = strlen(in);
    while (l > 0 && (in[l - 1] == ' ' || in[l - 1] == '/')) l--;
    if (strncmp(in, "sdmc:/", 6) != 0) { *msg = "The folder must start with sdmc:/"; return false; }
    if (l <= 6) { *msg = "Choose a folder inside sdmc:/"; return false; }
    if (l >= n || l > 127) { *msg = "That folder name is too long"; return false; }
    for (size_t i = 6; i < l; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c < 0x20 || c == 0x7f || strchr("\\:*?\"<>|", c) || (c == '/' && in[i - 1] == '/')) {
            *msg = "That folder name has characters the SD card can't use";
            return false;
        }
    }
    memcpy(out, in, l);
    out[l] = 0;
    if (strstr(out, "..")) { *msg = "The folder can't contain \"..\""; return false; }
    return true;
}

static void edit_folder(void) {
    Settings *st = &app.store.set;
    char buf[160];
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, 127);
    swkbdSetHintText(&kb, "sdmc:/roms");
    swkbdSetInitialText(&kb, st->rom_root);
    swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    buf[0] = 0;
    if (swkbdInputText(&kb, buf, sizeof buf) != SWKBD_BUTTON_CONFIRM) return;
    char path[128];
    const char *msg = NULL;
    if (!clean_folder(buf, path, sizeof path, &msg)) { app_status(COL_ERR, "%s", msg); return; }
    app_mkdirs(path);
    struct stat sb;
    if (stat(path, &sb) != 0 || !S_ISDIR(sb.st_mode)) { app_status(COL_ERR, "Couldn't create that folder"); return; }
    char old[128];
    snprintf(old, sizeof old, "%s", st->rom_root);
    snprintf(st->rom_root, sizeof st->rom_root, "%s", path);
    if (!store_save_settings(&app.store)) {
        snprintf(st->rom_root, sizeof st->rom_root, "%s", old);
        app_status(COL_ERR, "Couldn't save settings");
        return;
    }
    char p[160];
    pretty(path, p, sizeof p);
    app_status(COL_OK, "New games will be saved in %.100s", p);
}

static void change(int i, int dir) {
    Settings *st = &app.store.set;
    switch (i) {
    case R_VIEW:
        st->view = st->view == VIEW_GRID ? VIEW_LIST : VIEW_GRID;
        save();
        break;
    case R_SORT: {
        int s = ((int)st->sort + (dir < 0 ? 3 : 1)) % 4;
        st->sort = (SortKey)s;
        st->desc = st->sort == SORT_DATE || st->sort == SORT_RATING; /* newest / best first, like Browse */
        save();
        break;
    }
    case R_ART:
        st->show_art = !st->show_art;
        thumbs_set_enabled(st->show_art);
        save();
        break;
    case R_AUTO:
        st->auto_update = !st->auto_update;
        save();
        break;
    default: break;
    }
}

static void activate(int i) {
    switch (i) {
    case R_VIEW: case R_SORT: case R_ART: case R_AUTO: change(i, 1); break;
    case R_FOLDER: edit_folder(); break;
    case R_CHECK: app_check_now(); break;
    case R_CLEAR:
        if (app_confirm("Clear art cache?", "Cover art and screenshots download again later.", GLYPH_A " Clear")) {
            thumbs_clear_cache();
            app_status(COL_OK, "Art cache cleared");
        }
        break;
    case R_SOURCES: app_open(SCR_SOURCES); break;
    case R_ABOUT: about = true; break;
    default: break;
    }
}

static void select_row(int i) {
    if (i < 0 || i >= N_ROWS) return;
    sel = i;
    ensure_visible(&scr, row_top(i), ROW_H, LIST_H, scroll_max());
}

static void go_back(void) {
    if (about) { about = false; return; }
    app_open(back_to == SCR_SETTINGS || back_to == SCR_SOURCES ? SCR_HOME : back_to);
    app_status_clear();
}

static void handle_tap(int x, int y) {
    if (ui_hit(0, 0, 72, HEADER_H, x, y)) { go_back(); return; }
    if (about || y < LIST_Y) return;
    float yc = y - LIST_Y + scr.pos - PAD_TOP;
    if (yc < 0) return;
    int i = (int)(yc / ROW_H);
    if (i < 0 || i >= N_ROWS) return;
    select_row(i);
    activate(i);
}

void settings_input(u32 down, u32 held, u32 up, u32 rep) {
    (void)up;
    int ev = app_touch(down, held);
    if (ev & TOUCH_DOWN) { scr.vel = 0; scr.goal = -1; }
    if (!about && (ev & TOUCH_DRAG) && touch.y0 >= LIST_Y) {
        scr.pos -= touch.dy;
        scr.vel = -touch.dy;
    }
    if (ev & TOUCH_TAP) handle_tap(touch.x0, touch.y0);
    if (app.scr != SCR_SETTINGS || app.quit) return;
    if (down & KEY_B) { go_back(); return; }
    if (!about) {
        if (rep & KEY_DOWN) select_row(sel + 1 < N_ROWS ? sel + 1 : sel);
        if (rep & KEY_UP) select_row(sel > 0 ? sel - 1 : sel);
        if (down & KEY_A) activate(sel);
        else if (rep & (KEY_LEFT | KEY_RIGHT)) {
            if (sel == R_VIEW || sel == R_SORT || sel == R_ART || sel == R_AUTO)
                change(sel, (rep & KEY_LEFT) ? -1 : 1);
        }
    }
    scroll_update(&scr, scroll_max());
}
