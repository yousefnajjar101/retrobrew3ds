/* Details: a list of games (one console, all, or a search) with the selected game's
   details on the top screen. Download / Delete in the footer. */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "app.h"
#include "art.h"
#include "queue.h"
#include "screens.h"

#define FOOTER_Y   200
#define LIST_Y     HEADER_H
#define LIST_H     (FOOTER_Y - HEADER_H)
#define ROW_H      38

static int *view = NULL; /* indices into app.cat.games after filtering */
static int view_count = 0;
static int list_sel = 0;
static const char *cur_sys = NULL; /* NULL = all */
static char search[64] = "";
static Scroll list_scroll = { 0, 0, -1 };
static ScreenId back_to = SCR_BROWSE;
/* list mode (Home "See all" / tile): a fixed set of games instead of a console filter */
static int *list_items = NULL;
static int list_n = 0;
static char list_title[40];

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

static void build_view(void) {
    free(view);
    view = (int *)malloc(sizeof(int) * (app.cat.count ? app.cat.count : 1));
    view_count = 0;
    int n = list_items ? list_n : app.cat.count;
    for (int k = 0; k < n; k++) {
        int i = list_items ? list_items[k] : k;
        if (i < 0 || i >= app.cat.count) continue;
        Game *g = &app.cat.games[i];
        if (!list_items && cur_sys && strcmp(g->sys, cur_sys) != 0) continue;
        if (search[0] && !ci_contains(g->title, search) && !ci_contains(g->dev, search))
            continue;
        view[view_count++] = i;
    }
    list_sel = 0;
    list_scroll = (Scroll){ 0, 0, -1 };
}

static void end_list_mode(void) {
    free(list_items);
    list_items = NULL;
    list_n = 0;
}

void details_on_reload(void) {
    end_list_mode(); /* indices are stale; fall back to the console (or all) */
    build_view();
}

void details_enter(void) {}

int details_art_game(void) {
    return view_count > 0 ? view[list_sel] : -1;
}

void details_open_sys(const char *sys) {
    end_list_mode();
    cur_sys = sys;
    search[0] = 0;
    app_status_clear();
    if (app.scr != SCR_DETAILS) back_to = app.scr;
    app_open(SCR_DETAILS);
    build_view();
}

void details_open_list(const int *items, int n, const char *title, const char *sys, int sel_gi) {
    end_list_mode();
    list_items = (int *)malloc(sizeof(int) * (n > 0 ? n : 1));
    if (list_items) {
        if (n > 0) memcpy(list_items, items, sizeof(int) * n);
        list_n = n;
    }
    snprintf(list_title, sizeof list_title, "%s", title ? title : "");
    cur_sys = sys;
    search[0] = 0;
    app_status_clear();
    if (app.scr != SCR_DETAILS) back_to = app.scr;
    app_open(SCR_DETAILS);
    build_view();
    for (int r = 0; r < view_count; r++)
        if (view[r] == sel_gi) {
            list_sel = r;
            float maxs = view_count * (float)ROW_H - LIST_H;
            ensure_visible(&list_scroll, r * (float)ROW_H, ROW_H, LIST_H, maxs > 0 ? maxs : 0);
            break;
        }
}

void details_search(bool all) {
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
    if (all) { cur_sys = NULL; end_list_mode(); } /* search from the menu = search everything */
    if (app.scr != SCR_DETAILS) { back_to = app.scr; app_open(SCR_DETAILS); }
    build_view();
}

static void back(void) {
    end_list_mode();
    app_open(back_to);
    search[0] = 0;
    app_status_clear();
}

/* ------------------------------------------------------------ drawing */

void details_draw_top(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    app_draw_app_bar();

    if (view_count == 0) {
        ui_text(TOP_W / 2, 90, 0.8f, COL_TEXT, 1, "No games found");
        ui_text(TOP_W / 2, 124, 0.5f, COL_DIM, 1,
                search[0] ? "Try a different search word." : "Nothing here yet.");
        app_draw_footer(GLYPH_Y " Search    " GLYPH_B " Back");
        return;
    }

    int gi = view[list_sel];
    Game *g = &app.cat.games[gi];
    u32 acc = app_sys_color(g->sys);

    /* console badge + position */
    char sh[12], pos[32];
    app_sys_short(g->sys, sh, sizeof sh);
    float bw = ui_text_width(sh, 0.45f) + 16;
    ui_rrect(14, 40, bw, 18, 6, acc);
    ui_text(14 + bw / 2, 41, 0.45f, RGBA(0x10, 0x10, 0x16, 0xff), 1, sh);
    if (strcasecmp(sh, app_sys_name(g->sys)) != 0)
        ui_text_fit(22 + bw, 41, 0.45f, COL_DIM, 0, app_sys_name(g->sys), 200);
    snprintf(pos, sizeof pos, "%d / %d", list_sel + 1, view_count);
    ui_text(TOP_W - 14, 41, 0.45f, COL_FAINT, 2, pos);

    if (g->art[0]) {
        /* art on the left, text column on the right */
        app_draw_art_frame(14, 64);
        float cx0 = 14 + ART_BOX_W + 6 + 12, cw = TOP_W - cx0 - 12;
        int tl = ui_text_wrap(cx0, 62, 0.64f, 20, COL_TEXT, g->title, cw, 3);
        float y = 62 + tl * 20 + 2;
        char by[80];
        snprintf(by, sizeof by, "by %s", g->dev);
        ui_text_fit(cx0, y, 0.45f, COL_DIM, 0, by, cw);
        y += 20;
        float cx = cx0;
        app_draw_state_chips(gi, &cx, &y, cx0, cx0 + cw);
        if (g->date[0]) app_draw_chip(&cx, &y, cx0, cx0 + cw, g->date, COL_PANEL, COL_DIM);
        if (g->license[0]) app_draw_chip(&cx, &y, cx0, cx0 + cw, g->license, COL_PANEL, COL_DIM);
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
        app_draw_state_chips(gi, &cx, &y, 14, TOP_W - 14);
        if (g->date[0]) app_draw_chip(&cx, &y, 14, TOP_W - 14, g->date, COL_PANEL, COL_DIM);
        if (g->license[0]) app_draw_chip(&cx, &y, 14, TOP_W - 14, g->license, COL_PANEL, COL_DIM);
        y += 26;
        int max_lines = (int)((206 - y) / 16);
        ui_text_wrap(14, y, 0.48f, 16, RGBA(0xc9, 0xcf, 0xdc, 0xff),
                     g->desc[0] ? g->desc : "No description yet.", TOP_W - 28, max_lines);
    }

    const SystemInfo *s = system_find(g->sys);
    char hint[96];
    snprintf(hint, sizeof hint, "Plays in %s    SELECT Favorite", s ? s->player : "?");
    if (app_status_visible()) app_draw_status();
    else {
        ui_rect(0, 212, TOP_W, 28, COL_BAR);
        ui_rect(0, 212, TOP_W, 1, COL_LINE);
        ui_text_fit(TOP_W / 2, 219, 0.45f, COL_DIM, 1, hint, TOP_W - 20);
    }
}

static float list_max_scroll(void) {
    float content = view_count * ROW_H;
    return content > LIST_H ? content - LIST_H : 0;
}

void details_draw_bottom(void) {
    /* rows */
    int first = (int)(list_scroll.pos / ROW_H);
    for (int r = first; r < view_count; r++) {
        float y = LIST_Y + r * ROW_H - list_scroll.pos;
        if (y > FOOTER_Y) break;
        int gi = view[r];
        Game *g = &app.cat.games[gi];
        bool sel = r == list_sel;
        u32 acc = app_sys_color(g->sys);
        if (sel) {
            ui_rrect(4, y + 2, BOT_W - 12, ROW_H - 4, 7, COL_PANEL_HI);
            ui_rrect(4, y + 6, 4, ROW_H - 12, 2, acc);
        } else {
            ui_rect(14, y + ROW_H - 1, BOT_W - 28, 1, COL_LINE);
        }
        float right = BOT_W - 16;
        if (app_is_installed(gi)) {
            ui_circle(right - 8, y + ROW_H / 2, 9, RGBA(0x1d, 0x4d, 0x37, 0xff));
            ui_check(right - 15, y + ROW_H / 2 - 7, 14, COL_OK);
            right -= 24;
        }
        if (!cur_sys) {
            char sh[12];
            app_sys_short(g->sys, sh, sizeof sh);
            ui_text(right, y + 11, 0.4f, app_dim_color(acc, 0.9f), 2, sh);
            right -= ui_text_width(sh, 0.4f) + 8;
        }
        ui_text_fit(16, y + 4, 0.5f, COL_TEXT, 0, g->title, right - 20);
        ui_text_fit(16, y + 20, 0.4f, COL_DIM, 0, g->dev, right - 20);
    }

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
    else if (list_items) snprintf(title, sizeof title, "%s", list_title);
    else snprintf(title, sizeof title, "%s", cur_sys ? app_sys_name(cur_sys) : "All games");
    app_draw_bottom_header(title, true, true, false);
    if (search[0]) { /* clear-search pill next to the title */
        ui_rrect(BOT_W - 98, 9, 20, 16, 8, COL_PANEL_HI);
        ui_text(BOT_W - 88, 9, 0.45f, COL_DIM, 1, "x");
    }

    /* footer buttons */
    ui_rect(0, FOOTER_Y, BOT_W, SCR_H - FOOTER_Y, COL_BAR);
    ui_rect(0, FOOTER_Y, BOT_W, 1, COL_LINE);
    if (view_count > 0) {
        int gi = view[list_sel];
        bool have = app_is_installed(gi);
        u32 acc = app_sys_color(app.cat.games[gi].sys);
        if (queue_is_pending(app.cat.games[gi].id))
            ui_button(8, FOOTER_Y + 6, 204, 30, "Queued - " GLYPH_B " Cancel", 0.55f,
                      COL_PANEL_HI, COL_WARN);
        else
            ui_button(8, FOOTER_Y + 6, 204, 30,
                      app_has_update(gi) ? "Update" : have ? "Re-download" : "Download", 0.55f,
                      app.net ? acc : COL_PANEL, app.net ? RGBA(0x0e, 0x10, 0x16, 0xff) : COL_FAINT);
        ui_button(218, FOOTER_Y + 6, 94, 30, "Delete", 0.5f,
                  have ? RGBA(0x5a, 0x23, 0x27, 0xff) : COL_PANEL, have ? COL_ERR : COL_FAINT);
    }
}

/* ------------------------------------------------------------ input */

static void handle_tap(int x, int y) {
    if (ui_hit(0, 0, 72, HEADER_H, x, y)) { back(); return; }
    if (ui_hit(BOT_W - 72, 0, 72, HEADER_H, x, y)) { details_search(false); return; }
    if (search[0] && ui_hit(BOT_W - 104, 0, 30, HEADER_H, x, y)) {
        search[0] = 0;
        build_view();
        return;
    }
    if (y >= LIST_Y && y < FOOTER_Y) {
        int r = (int)((y - LIST_Y + list_scroll.pos) / ROW_H);
        if (r >= 0 && r < view_count) { list_sel = r; app_status_clear(); }
        return;
    }
    if (view_count > 0 && y >= FOOTER_Y) {
        int gi = view[list_sel];
        if (ui_hit(8, FOOTER_Y, 204, 40, x, y)) app_download(gi);
        else if (ui_hit(218, FOOTER_Y, 94, 40, x, y)) app_delete(gi);
    }
}

static void handle_buttons(u32 down, u32 rep) {
    int old = list_sel;
    int page = LIST_H / ROW_H;
    if (rep & KEY_DOWN) list_sel++;
    if (rep & KEY_UP) list_sel--;
    if (rep & (KEY_R | KEY_RIGHT)) list_sel += page;
    if (rep & (KEY_L | KEY_LEFT)) list_sel -= page;
    if (list_sel >= view_count) list_sel = view_count - 1;
    if (list_sel < 0) list_sel = 0;
    if (list_sel != old) {
        app_status_clear();
        ensure_visible(&list_scroll, list_sel * (float)ROW_H, ROW_H, LIST_H, list_max_scroll());
    }
    if (down & KEY_B) {
        if (view_count > 0 && queue_is_pending(app.cat.games[view[list_sel]].id)) {
            queue_cancel(app.cat.games[view[list_sel]].id);
            app_status(COL_WARN, "Download cancelled");
        } else {
            back();
        }
        return;
    }
    if (down & KEY_Y) { details_search(false); return; }
    if ((down & KEY_SELECT) && view_count > 0) app_toggle_fav(view[list_sel]);
    if ((down & KEY_A) && view_count > 0) app_download(view[list_sel]);
    if ((down & KEY_X) && view_count > 0) app_delete(view[list_sel]);
}

void details_input(u32 down, u32 held, u32 up, u32 rep) {
    (void)up;
    int ev = app_touch(down, held);
    if (ev & TOUCH_DOWN) { list_scroll.vel = 0; list_scroll.goal = -1; }
    if ((ev & TOUCH_DRAG) && touch.y0 >= LIST_Y && touch.y0 < FOOTER_Y) {
        list_scroll.pos -= touch.dy;
        list_scroll.vel = -touch.dy;
    }
    if (ev & TOUCH_TAP) handle_tap(touch.x0, touch.y0);
    if (app.scr == SCR_DETAILS) handle_buttons(down, rep);
    scroll_update(&list_scroll, list_max_scroll());
    if (app.scr == SCR_DETAILS) app.details_game = details_art_game();
}
