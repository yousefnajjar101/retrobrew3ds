/* Sources: the approved list (with on/off switches) and the user's custom sources.
   Bottom: scrolling list, "Add by address" and "Scan QR" below. Top: details of the selected source.
   A = switch / Remove, Y = Add by address, X = Scan QR, B = back (applies enable/disable changes). */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "qr.h"
#include "screens.h"

#define ROW_H    42
#define HDR_ROW  24
#define EMPTY_H  30
#define LIST_Y   HEADER_H
#define LIST_B   198
#define LIST_H   (LIST_B - LIST_Y)
#define FOOT_Y   204
#define FOOT_H   30
#define ACT_W    62 /* switch / Remove zone at the right edge of a row */

static Scroll scr = { 0, 0, -1 };
static int sel;                 /* ordinal: approved rows first, then custom rows */
static bool changed;            /* a switch was flipped: app_reload when leaving */
static ScreenId back_to = SCR_HOME;
static int cnt[MAX_SOURCES];    /* games per index in app.sources */

static int n_sel(void) { return app.n_approved + app.store.n_cus; }
static float custom_hdr_top(void) { return HDR_ROW + app.n_approved * (float)ROW_H; }
static float content_h(void) {
    return custom_hdr_top() + HDR_ROW + (app.store.n_cus ? app.store.n_cus * (float)ROW_H : EMPTY_H) + 6;
}
static float scroll_max(void) {
    float c = content_h();
    return c > LIST_H ? c - LIST_H : 0;
}
static float row_top(int ord) {
    if (ord < app.n_approved) return HDR_ROW + ord * (float)ROW_H;
    return custom_hdr_top() + HDR_ROW + (ord - app.n_approved) * (float)ROW_H;
}

static int src_index(const char *id) {
    for (int i = 0; i < app.n_sources; i++)
        if (strcmp(app.sources[i].id, id) == 0) return i;
    return -1;
}

static void recount(void) {
    memset(cnt, 0, sizeof cnt);
    for (int i = 0; i < app.cat.count; i++) {
        int s = app.cat.games[i].src;
        if (s >= 0 && s < MAX_SOURCES) cnt[s]++;
    }
    if (sel >= n_sel()) sel = n_sel() - 1;
    if (sel < 0) sel = 0;
}

void sources_enter(void) {
    back_to = app.prev == SCR_SOURCES ? SCR_HOME : app.prev;
    scr.pos = 0; scr.vel = 0; scr.goal = -1;
    sel = 0;
    changed = false;
    recount();
}

/* ------------------------------------------------------------ drawing */

static void draw_switch(float x, float y, bool on) {
    ui_rrect(x, y, 38, 20, 10, on ? COL_OK : COL_FAINT);
    ui_circle(on ? x + 28 : x + 10, y + 10, 8, COL_TEXT);
}

static void draw_row(int ord, float y, bool selected) {
    bool is_app = ord < app.n_approved;
    const char *name, *by = NULL;
    int c = 0;
    bool on = true, official = false, pending = false; /* pending: switched on, loads when you leave */
    if (is_app) {
        const Source *s = &app.approved[ord];
        name = s->name; by = s->by; official = s->official;
        on = store_src_enabled(&app.store, s->id);
        int si = on ? src_index(s->id) : -1;
        c = si >= 0 ? cnt[si] : 0;
        pending = on && si < 0;
    } else {
        const CustomSrc *cs = &app.store.cus[ord - app.n_approved];
        name = cs->name;
        int si = src_index(cs->id);
        c = si >= 0 ? cnt[si] : 0;
    }
    ui_rrect(6, y + 1, BOT_W - 12, ROW_H - 4, 7, selected ? COL_PANEL_HI : COL_PANEL);
    if (selected) ui_rrect(6, y + 1, 3, ROW_H - 4, 1, COL_BRAND);
    float tw = BOT_W - 12 - 16 - ACT_W - 14;
    ui_text_fit(16, y + 5, 0.5f, on ? COL_TEXT : COL_DIM, 0, name, tw);
    char line[128], cs[16];
    app_fmt_count(c, cs, sizeof cs);
    if (!on) snprintf(line, sizeof line, "Off");
    else if (pending) snprintf(line, sizeof line, "On after you leave");
    else if (by && by[0]) snprintf(line, sizeof line, "%s game%s - by %.40s", cs, c == 1 ? "" : "s", by);
    else snprintf(line, sizeof line, "%s game%s", cs, c == 1 ? "" : "s");
    ui_text_fit(16, y + 23, 0.4f, COL_DIM, 0, line, tw);
    float bx = BOT_W - 12 - ACT_W + 2;
    if (!is_app)
        ui_button(bx, y + (ROW_H - 26) / 2.0f - 1, ACT_W - 4, 26, "Remove", 0.42f,
                  RGBA(0x5a, 0x23, 0x27, 0xff), COL_ERR);
    else if (official)
        ui_text(BOT_W - 18, y + 13, 0.4f, COL_OK, 2, "Always on");
    else
        draw_switch(BOT_W - 18 - 38, y + 10, on);
}

static void draw_hdr(float y, const char *t) {
    ui_text(14, y + 6, 0.42f, COL_BRAND, 0, t);
}

void sources_draw_bottom(void) {
    for (int i = 0; i < n_sel(); i++) {
        float y = LIST_Y + row_top(i) - scr.pos;
        if (y + ROW_H < LIST_Y) continue;
        if (y >= LIST_B) break;
        draw_row(i, y, i == sel);
    }
    draw_hdr(LIST_Y - scr.pos, "APPROVED SOURCES");
    float ch = LIST_Y + custom_hdr_top() - scr.pos;
    draw_hdr(ch, "CUSTOM SOURCES");
    if (app.store.n_cus == 0)
        ui_text(BOT_W / 2, ch + HDR_ROW + 8, 0.4f, COL_FAINT, 1, "None added. Only add sources you trust.");
    float maxs = scroll_max();
    if (maxs > 0) {
        float bar_h = LIST_H * LIST_H / content_h();
        if (bar_h < 16) bar_h = 16;
        ui_rrect(BOT_W - 3, LIST_Y + (LIST_H - bar_h) * (scr.pos / maxs), 2, bar_h, 1, COL_FAINT);
    }
    /* header and footer are drawn last so rows that overflow either edge are covered */
    ui_rect(0, LIST_B, BOT_W, SCR_H - LIST_B, COL_BG_BOT);
    ui_button(6, FOOT_Y, 190, FOOT_H, "Add by address", 0.47f, app.net ? COL_BRAND : COL_PANEL,
              app.net ? RGBA(0x0e, 0x10, 0x16, 0xff) : COL_FAINT);
    ui_button(202, FOOT_Y, 112, FOOT_H, "Scan QR", 0.47f, COL_PANEL_HI, COL_TEXT);
    app_draw_bottom_header("Sources", true, false, false);
}

void sources_draw_top(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    app_draw_app_bar();
    ui_text(16, 40, 0.5f, COL_BRAND, 0, "SOURCES");
    ui_text_wrap(16, 60, 0.45f, 15, COL_DIM,
                 "Where RetroBrew gets its game lists. The approved sources are checked by hand.",
                 TOP_W - 32, 2);
    ui_rect(16, 100, TOP_W - 32, 1, COL_LINE);
    if (n_sel() > 0) {
        bool is_app = sel < app.n_approved;
        const char *name, *about = "", *url, *by = "";
        if (is_app) {
            const Source *s = &app.approved[sel];
            name = s->name; about = s->about; url = s->url; by = s->by;
        } else {
            const CustomSrc *c = &app.store.cus[sel - app.n_approved];
            name = c->name; url = c->url;
        }
        ui_text_fit(16, 110, 0.6f, COL_TEXT, 0, name, TOP_W - 32);
        if (!is_app) {
            ui_text(16, 134, 0.45f, COL_WARN, 0, "Unverified source - RetroBrew doesn't check it.");
        } else {
            char b[100];
            if (by[0]) snprintf(b, sizeof b, "by %.60s", by);
            else snprintf(b, sizeof b, "Approved source");
            ui_text_fit(16, 134, 0.45f, COL_OK, 0, b, TOP_W - 32);
        }
        if (about[0]) ui_text_wrap(16, 154, 0.42f, 14, COL_DIM, about, TOP_W - 32, 2);
        ui_text_fit(16, 188, 0.36f, COL_FAINT, 0, url, TOP_W - 32);
    }
    app_draw_footer(GLYPH_A " Switch/Remove   " GLYPH_Y " Add by address   " GLYPH_X " Scan QR   "
                    GLYPH_B " Back");
}

/* ------------------------------------------------------------ actions */

static void select_ord(int i) {
    if (i < 0 || i >= n_sel()) return;
    sel = i;
    ensure_visible(&scr, row_top(i), ROW_H, LIST_H, scroll_max());
}

static void act_on(int ord) {
    if (ord < 0 || ord >= n_sel()) return;
    if (ord < app.n_approved) {
        const Source *s = &app.approved[ord];
        if (s->official) { app_status(COL_DIM, "The official source is always on"); return; }
        bool on = !store_src_enabled(&app.store, s->id);
        store_set_src_enabled(&app.store, s->id, on);
        if (!store_save_settings(&app.store)) app_status(COL_ERR, "Couldn't save settings");
        else app_status(on ? COL_OK : COL_WARN, "%.60s %s", s->name, on ? "will be on" : "will be off");
        changed = true;
        recount();
        return;
    }
    CustomSrc cs = app.store.cus[ord - app.n_approved];
    if (!app_confirm("Remove this source?", cs.name, GLYPH_A " Remove")) return;
    store_remove_custom(&app.store, cs.id);
    if (!store_save_custom(&app.store)) { /* keep the cached list; put the entry back in memory */
        store_add_custom(&app.store, cs.id, cs.name, cs.url);
        app_status(COL_ERR, "Couldn't save the source list");
        return;
    }
    char path[160];
    snprintf(path, sizeof path, "%s/%.31s.json", SOURCES_DIR, cs.id);
    remove(path);
    app_reload(false);
    recount();
    app_status(COL_WARN, "Removed %.50s. Games you downloaded stay on your SD card.", cs.name);
}

static void add_by_address(void) {
    if (!app.net) { app_status(COL_ERR, "No network connection"); return; }
    if (app.store.n_cus >= STORE_MAX_CUSTOM) { app_status(COL_ERR, "You can add up to 16 sources"); return; }
    char buf[400];
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, (int)sizeof buf - 1);
    swkbdSetHintText(&kb, "https://\xE2\x80\xA6");
    swkbdSetInitialText(&kb, "https://");
    swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    buf[0] = 0;
    if (swkbdInputText(&kb, buf, sizeof buf) != SWKBD_BUTTON_CONFIRM) return;
    if (app_add_custom_source(buf)) { recount(); select_ord(n_sel() - 1); }
}

static void scan_qr(void) {
    if (!app.net) { app_status(COL_ERR, "No network connection"); return; }
    if (app.store.n_cus >= STORE_MAX_CUSTOM) { app_status(COL_ERR, "You can add up to 16 sources"); return; }
    char buf[400];
    if (!qr_scan(buf, sizeof buf)) return;
    if (app_add_custom_source(buf)) { recount(); select_ord(n_sel() - 1); }
}

static void go_back(void) {
    if (changed) { app_reload(false); changed = false; }
    app_open(back_to);
    app_status_clear();
}

static void handle_tap(int x, int y) {
    if (ui_hit(0, 0, 72, HEADER_H, x, y)) { go_back(); return; }
    if (y >= FOOT_Y) {
        if (x < 198) add_by_address();
        else scan_qr();
        return;
    }
    if (y < LIST_Y || y >= LIST_B) return;
    float yc = y - LIST_Y + scr.pos;
    int ord = -1;
    if (yc >= HDR_ROW && yc < custom_hdr_top()) ord = (int)((yc - HDR_ROW) / ROW_H);
    else if (yc >= custom_hdr_top() + HDR_ROW) {
        int j = (int)((yc - custom_hdr_top() - HDR_ROW) / ROW_H);
        if (j < app.store.n_cus) ord = app.n_approved + j;
    }
    if (ord < 0 || ord >= n_sel()) return;
    select_ord(ord);
    if (x >= BOT_W - 12 - ACT_W) act_on(ord);
}

void sources_input(u32 down, u32 held, u32 up, u32 rep) {
    (void)up;
    int ev = app_touch(down, held);
    if (ev & TOUCH_DOWN) { scr.vel = 0; scr.goal = -1; }
    if ((ev & TOUCH_DRAG) && touch.y0 >= LIST_Y && touch.y0 < LIST_B) {
        scr.pos -= touch.dy;
        scr.vel = -touch.dy;
    }
    if (ev & TOUCH_TAP) handle_tap(touch.x0, touch.y0);
    if (app.scr != SCR_SOURCES) return;
    if (down & KEY_B) { go_back(); return; }
    if (rep & KEY_DOWN) select_ord(sel + 1 < n_sel() ? sel + 1 : sel);
    if (rep & KEY_UP) select_ord(sel > 0 ? sel - 1 : sel);
    if (down & KEY_A) act_on(sel);
    else if (down & KEY_Y) add_by_address();
    else if (down & KEY_X) scan_qr();
    scroll_update(&scr, scroll_max());
}
