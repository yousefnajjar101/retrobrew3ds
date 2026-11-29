/* Browse: a grid (4 x 64x64 thumbnails with titles) or list (32x32 thumbnails) of games:
   one Home row in full, one console, or everything; search + sort on top of that.
   Top screen shows the focused game's details. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "art.h"
#include "screens.h"
#include "thumbs.h"

/* grid */
#define COLS        4
#define GX0         8
#define GPITCH_X    80
#define TILE        THUMB_W
#define CELL_H      86
#define GTOP        8      /* gap above the first grid row */
/* list */
#define ROW_H       38
#define LTHUMB      32

#define VIEW_H      (SCR_H - HEADER_H)
#define WANT_MAX    16

/* header buttons */
#define H_BACK_X    4
#define H_BACK_W    52
#define H_SORT_X    158
#define H_SORT_W    72
#define H_SORT_FLIP 26     /* right part of the sort button: flip direction */
#define H_VIEW_X    234
#define H_VIEW_W    30
#define H_FIND_X    268
#define H_FIND_W    48

static bool opened = false;
static char cur_sys[16] = "";
static bool has_sys = false;
static int cur_row = -1;           /* RowKind or -1 */
static int cur_genre = -1;         /* GENRE_IDS index when cur_row == ROW_GENRE (fixed for the view) */
/* SELECT genre filter, on top of console/search. -1 = All. Not used in a genre row: there the
   row's genre is the view and SELECT does nothing, so the header never shows two genres. */
static int filt_genre = -1;
static char search[64] = "";
static char title[40] = "All games";
static bool user_sorted = false;   /* the user changed the sort in this view */

static int *view = NULL;
static int count = 0, sel = 0;
static Scroll scroll = { 0, 0, -1 };
static ScreenId back_to = SCR_HOME;
static char sel_id[128] = "";     /* id of the selected game, survives a catalog reload */

static void show_sel(void);
static void remember_sel(void) {
    snprintf(sel_id, sizeof sel_id, "%s", count > 0 ? app.cat.games[view[sel]].id : "");
}

/* ------------------------------------------------------------ list building */

static int lc(int ch) { return (ch >= 'A' && ch <= 'Z') ? ch + 32 : ch; }

static bool ci_contains(const char *hay, const char *needle) {
    size_t nl = strlen(needle);
    if (!nl) return true;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] && lc((unsigned char)hay[i]) == lc((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

static int by_added_desc(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    int r = strcmp(app.cat.games[y].added, app.cat.games[x].added);
    return r ? r : (x < y ? -1 : 1); /* newest first, ties in catalog order */
}

static bool intrinsic_order(void) {
    return !user_sorted && (cur_row == ROW_FEATURED || cur_row == ROW_NEW || cur_row == ROW_ADDED ||
                            cur_row == ROW_TOP || cur_row == ROW_POPULAR || cur_row == ROW_GENRE);
}

/* label of the sort button while the view keeps its own order */
static const char *intrinsic_label(void) {
    switch (cur_row) {
    case ROW_TOP:     return "Best";
    case ROW_POPULAR: return "Popular";
    case ROW_GENRE:   return "Name";
    default:          return "Newest";
    }
}

/* rebuild view from the current filters; keep_gi >= 0 keeps that game selected if present */
static void rebuild(int keep_gi, bool reset_scroll) {
    free(view);
    view = NULL;
    count = 0;
    int cnt = app.cat.count;
    int *buf = (int *)malloc(sizeof(int) * (cnt ? cnt : 1));
    if (!buf) return;
    int n = 0;
    if (has_sys || cur_row < 0 || cur_row == ROW_SYSTEM) {
        n = feed_filter(&app.cat, buf, has_sys ? cur_sys : NULL, NULL, -1);
    } else {
        n = feed_filter_row(&app.cat, &app.store, buf, cur_row, cur_genre);
    }
    if (filt_genre >= 0) {
        int m = 0;
        for (int k = 0; k < n; k++)
            if (app.cat.games[buf[k]].genres & (1u << filt_genre)) buf[m++] = buf[k];
        n = m;
    }
    if (search[0]) {
        int m = 0;
        for (int k = 0; k < n; k++) {
            const Game *g = &app.cat.games[buf[k]];
            if (ci_contains(g->title, search) || ci_contains(g->dev, search)) buf[m++] = buf[k];
        }
        n = m;
    }
    if (intrinsic_order()) {
        if (cur_row == ROW_ADDED) qsort(buf, (size_t)n, sizeof(int), by_added_desc);
        else if (cur_row == ROW_TOP) feed_sort(&app.cat, buf, n, SORT_RATING, true);
        else if (cur_row == ROW_POPULAR) feed_sort_popular(&app.cat, buf, n);
        else if (cur_row == ROW_GENRE) feed_sort(&app.cat, buf, n, SORT_NAME, false);
        else feed_sort(&app.cat, buf, n, SORT_DATE, true);
    } else {
        feed_sort(&app.cat, buf, n, app.store.set.sort, app.store.set.desc);
    }
    view = buf;
    count = n;

    int ns = 0;
    if (keep_gi >= 0)
        for (int i = 0; i < n; i++)
            if (buf[i] == keep_gi) { ns = i; break; }
    sel = ns;
    if (reset_scroll) scroll = (Scroll){ 0, 0, -1 };
    remember_sel();
}

static const char *row_title(int row, int genre) {
    switch (row) {
    case ROW_TOP:       return "Top rated";
    case ROW_POPULAR:   return "Popular";
    case ROW_GENRE:     return genre >= 0 && genre < GENRE_COUNT ? GENRE_NAMES[genre] : NULL;
    case ROW_FEATURED:  return "Featured";
    case ROW_NEW:       return "New";
    case ROW_ADDED:     return "Recently added";
    case ROW_FAVORITES: return "Your favorites";
    case ROW_INSTALLED: return "Installed";
    default:            return NULL;
    }
}

void browse_open(const char *sys, int row, int genre, const char *srch) {
    has_sys = sys && sys[0];
    snprintf(cur_sys, sizeof cur_sys, "%s", has_sys ? sys : "");
    cur_row = row;
    cur_genre = row == ROW_GENRE ? genre : -1;
    filt_genre = -1;
    snprintf(search, sizeof search, "%s", srch ? srch : "");
    user_sorted = false;
    const char *rt = (has_sys || row == ROW_SYSTEM) ? NULL : row_title(row, cur_genre);
    snprintf(title, sizeof title, "%s", rt ? rt : has_sys ? app_sys_name(cur_sys) : "All games");
    opened = true;
    if (app.scr != SCR_BROWSE) back_to = app.scr;
    app_status_clear();
    rebuild(-1, true);
    app_open(SCR_BROWSE);
}

void browse_on_reload(void) {
    if (!opened) return;
    char id[128];
    snprintf(id, sizeof id, "%s", sel_id); /* indices are stale; the id is not */
    rebuild(-1, true);
    for (int i = 0; id[0] && i < count; i++)
        if (strcmp(app.cat.games[view[i]].id, id) == 0) { sel = i; break; }
    show_sel();
    remember_sel();
}

void browse_enter(void) {
    /* coming back from Details: favorites/installed may have changed */
    if (opened && (cur_row == ROW_FAVORITES || cur_row == ROW_INSTALLED))
        rebuild(count > 0 ? view[sel] : -1, false);
}

int browse_art_game(void) {
    return count > 0 ? view[sel] : -1;
}

/* ------------------------------------------------------------ search */

/* 1 = text entered, 2 = Clear, 0 = cancelled */
static int prompt(char *buf, size_t n, const char *initial) {
    SwkbdState kb;
    snprintf(buf, n, "%s", initial);
    swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, (int)n - 1);
    swkbdSetHintText(&kb, "Search by game or developer");
    swkbdSetInitialText(&kb, buf);
    swkbdSetButton(&kb, SWKBD_BUTTON_LEFT, "Clear", false);
    SwkbdButton b = swkbdInputText(&kb, buf, n);
    if (b == SWKBD_BUTTON_CONFIRM) return 1;
    if (b == SWKBD_BUTTON_LEFT) return 2;
    return 0;
}

void browse_search_open(void) {
    char buf[64];
    if (prompt(buf, sizeof buf, "") == 1) browse_open(NULL, BROWSE_NO_ROW, -1, buf);
}

static void search_here(void) {
    char buf[64];
    int r = prompt(buf, sizeof buf, search);
    if (r == 1) snprintf(search, sizeof search, "%s", buf);
    else if (r == 2) search[0] = 0;
    else return;
    rebuild(-1, true);
}

/* ------------------------------------------------------------ layout */

static bool grid(void) { return app.store.set.view == VIEW_GRID; }

static float content_h(void) {
    if (grid()) return GTOP + ((count + COLS - 1) / COLS) * (float)CELL_H;
    return count * (float)ROW_H;
}

static float max_scroll(void) {
    float c = content_h();
    return c > VIEW_H ? c - VIEW_H : 0;
}

static void item_rect(int i, float *x, float *y) {
    if (grid()) {
        *x = GX0 + (i % COLS) * GPITCH_X;
        *y = HEADER_H + GTOP + (i / COLS) * CELL_H - scroll.pos;
    } else {
        *x = 0;
        *y = HEADER_H + i * ROW_H - scroll.pos;
    }
}

static void show_sel(void) {
    if (count <= 0) return;
    if (grid()) ensure_visible(&scroll, GTOP + (sel / COLS) * (float)CELL_H - 4, CELL_H + 4, VIEW_H, max_scroll());
    else ensure_visible(&scroll, sel * (float)ROW_H, ROW_H, VIEW_H, max_scroll());
}

/* range of visible item indices */
static void visible_range(int *a, int *b) {
    if (grid()) {
        int r0 = (int)((scroll.pos - GTOP) / CELL_H);
        if (r0 < 0) r0 = 0;
        int r1 = (int)((scroll.pos + VIEW_H) / CELL_H);
        *a = r0 * COLS;
        *b = (r1 + 1) * COLS;
    } else {
        *a = (int)(scroll.pos / ROW_H);
        *b = (int)((scroll.pos + VIEW_H) / ROW_H) + 1;
    }
    if (*a < 0) *a = 0;
    if (*b > count) *b = count;
}

/* ------------------------------------------------------------ drawing */

void browse_draw_top(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    app_draw_app_bar();
    if (count == 0) {
        ui_text(TOP_W / 2, 90, 0.8f, COL_TEXT, 1, "No games found");
        ui_text(TOP_W / 2, 124, 0.5f, COL_DIM, 1,
                search[0] ? "Try a different search word." : "Nothing here yet.");
        app_draw_footer(GLYPH_X " Search   " GLYPH_B " Back");
        return;
    }
    char pos[32];
    snprintf(pos, sizeof pos, "%d / %d", sel + 1, count);
    details_draw_info(view[sel], pos);
    /* widest hint that fits the footer (380 px): the last one drops "L Order" and always fits */
    static const char *hints[] = {
        GLYPH_A " Open  " GLYPH_Y " View  " GLYPH_X " Search  R Sort  L Order  SELECT Genre  " GLYPH_B " Back",
        GLYPH_A " Open  " GLYPH_Y " View  " GLYPH_X " Search  R Sort  L Order  SEL Genre  " GLYPH_B " Back",
        GLYPH_A " Open " GLYPH_Y " View " GLYPH_X " Search R Sort L Order SEL Genre " GLYPH_B " Back",
        GLYPH_A " Open " GLYPH_Y " View " GLYPH_X " Search R Sort SEL Genre " GLYPH_B " Back",
    };
    const char *hint = hints[3];
    for (int i = 0; i < 4; i++)
        if (ui_text_width(hints[i], 0.45f) <= TOP_W - 40) { hint = hints[i]; break; }
    app_draw_footer(hint);
}

static void draw_tri(float cx, float cy, bool up, u32 col) {
    if (up) C2D_DrawTriangle(cx - 4, cy + 3, col, cx + 4, cy + 3, col, cx, cy - 4, col, 0.6f);
    else C2D_DrawTriangle(cx - 4, cy - 3, col, cx + 4, cy - 3, col, cx, cy + 4, col, 0.6f);
}

static void draw_header(void) {
    ui_rect(0, 0, BOT_W, HEADER_H, COL_BAR);
    ui_rect(0, HEADER_H - 1, BOT_W, 1, COL_LINE);
    ui_button(H_BACK_X, 5, H_BACK_W, 24, "< Back", 0.45f, COL_PANEL_HI, COL_TEXT);

    /* title (or the search word with a clear pill) */
    float tx = H_BACK_X + H_BACK_W + 6, tw = H_SORT_X - tx - 4;
    /* With the SELECT genre filter on, the title shrinks to the top line and the genre name gets
       its own second line (a one-line "title - Genre" was truncated exactly at the genre). */
    bool gf = filt_genre >= 0;
    float ty = gf ? 3 : 9, ts = gf ? 0.42f : 0.5f;
    if (search[0]) {
        char t[112];
        snprintf(t, sizeof t, "\"%s\"", search);
        ui_text_fit(tx, ty, ts, COL_TEXT, 0, t, tw - 22);
        ui_rrect(tx + tw - 18, 9, 18, 16, 8, COL_PANEL_HI);
        ui_text(tx + tw - 9, 9, 0.45f, COL_DIM, 1, "x");
    } else {
        ui_text_fit(tx, ty, ts, COL_TEXT, 0, title, tw);
    }
    if (gf) ui_text_fit(tx, 18, 0.42f, COL_BRAND, 0, GENRE_NAMES[filt_genre], tw);

    /* sort button: key label + direction triangle; right part flips the direction */
    static const char *keys[] = { "Name", "Developer", "Date", "Rating" };
    bool intr = intrinsic_order();
    ui_button(H_SORT_X, 5, H_SORT_W, 24, intr ? intrinsic_label() : keys[app.store.set.sort <= SORT_RATING ? app.store.set.sort : SORT_NAME], 0.42f,
              COL_PANEL_HI, COL_TEXT);
    if (!intr) {
        ui_rect(H_SORT_X + H_SORT_W - H_SORT_FLIP, 9, 1, 16, COL_LINE);
        draw_tri(H_SORT_X + H_SORT_W - H_SORT_FLIP / 2 + 1, 17, !app.store.set.desc, COL_BRAND);
    }

    /* view toggle: shows the mode you would switch to */
    ui_rrect(H_VIEW_X, 5, H_VIEW_W, 24, 6, COL_PANEL_HI);
    float cx = H_VIEW_X + H_VIEW_W / 2.0f;
    if (grid()) {
        for (int i = 0; i < 3; i++) ui_rect(cx - 7, 10 + i * 6, 14, 3, COL_TEXT);
    } else {
        for (int r = 0; r < 2; r++)
            for (int c = 0; c < 2; c++) ui_rect(cx - 7 + c * 8, 10 + r * 8, 6, 6, COL_TEXT);
    }
    ui_button(H_FIND_X, 5, H_FIND_W, 24, "Search", 0.4f, COL_PANEL_HI, COL_TEXT);
}

static void draw_list_row(int i, float y) {
    int gi = view[i];
    const Game *g = &app.cat.games[gi];
    bool s = i == sel;
    u32 acc = app_sys_color(g->sys);
    if (s) {
        ui_rrect(4, y + 2, BOT_W - 12, ROW_H - 4, 7, COL_PANEL_HI);
        ui_rrect(4, y + 6, 4, ROW_H - 12, 2, acc);
    } else {
        ui_rect(14, y + ROW_H - 1, BOT_W - 28, 1, COL_LINE);
    }
    /* 64x64 thumbnail drawn at half size */
    app_draw_thumb(gi, 12, y + (ROW_H - LTHUMB) / 2.0f, LTHUMB);

    float right = BOT_W - 16;
    if (app_has_update(gi)) {
        ui_circle(right - 7, y + ROW_H / 2, 6, COL_BRAND);
        right -= 22;
    } else if (app_is_installed(gi)) {
        ui_circle(right - 8, y + ROW_H / 2, 9, RGBA(0x1d, 0x4d, 0x37, 0xff));
        ui_check(right - 15, y + ROW_H / 2 - 7, 14, COL_OK);
        right -= 24;
    }
    if (store_is_fav(&app.store, g->id)) {
        app_draw_star(right - 7, y + ROW_H / 2, 6.5f, COL_WARN);
        right -= 18;
    }
    if (app_is_new(gi)) {
        ui_rrect(right - 26, y + ROW_H / 2 - 6, 26, 12, 3, COL_BRAND);
        ui_text(right - 13, y + ROW_H / 2 - 7, 0.32f, RGBA(0x10, 0x10, 0x16, 0xff), 1, "NEW");
        right -= 32;
    }
    if (!has_sys) {
        char sh[12];
        app_sys_short(g->sys, sh, sizeof sh);
        ui_text(right, y + 11, 0.4f, app_dim_color(acc, 0.9f), 2, sh);
        right -= ui_text_width(sh, 0.4f) + 8;
    }
    float tx = 12 + LTHUMB + 8;
    ui_text_fit(tx, y + 4, 0.5f, COL_TEXT, 0, g->title, right - tx - 4);
    ui_text_fit(tx, y + 20, 0.4f, COL_DIM, 0, g->dev, right - tx - 4);
}

void browse_draw_bottom(void) {
    int a, b;
    visible_range(&a, &b);
    for (int i = a; i < b; i++) {
        float x, y;
        item_rect(i, &x, &y);
        if (grid()) {
            app_draw_tile(view[i], x, y, i == sel);
            ui_text_fit(x, y + TILE + 1, 0.38f, i == sel ? COL_TEXT : COL_DIM, 0,
                        app.cat.games[view[i]].title, GPITCH_X - 6);
        } else {
            draw_list_row(i, y);
        }
    }
    if (count == 0) ui_text(BOT_W / 2, HEADER_H + 60, 0.5f, COL_DIM, 1, "No games found");

    float maxs = max_scroll();
    if (maxs > 0) {
        float bar_h = VIEW_H * VIEW_H / content_h();
        if (bar_h < 16) bar_h = 16;
        ui_rrect(BOT_W - 4, HEADER_H + (VIEW_H - bar_h) * (scroll.pos / maxs), 3, bar_h, 1.5f, COL_FAINT);
    }
    draw_header(); /* last: covers rows scrolling under it */
}

/* ------------------------------------------------------------ input */

static void save_settings(void) {
    if (!store_save_settings(&app.store)) app_status(COL_ERR, "Couldn't save settings");
}

static void toggle_view(void) {
    app.store.set.view = grid() ? VIEW_LIST : VIEW_GRID;
    save_settings();
    scroll = (Scroll){ 0, 0, -1 };
    show_sel();
}

static void sort_changed(void) {
    user_sorted = true;
    save_settings();
    rebuild(-1, true);
}

static void cycle_sort(void) {
    if (intrinsic_order()) { /* first change: start from the saved sort */
        sort_changed();
        return;
    }
    app.store.set.sort = (SortKey)((app.store.set.sort + 1) % 4);
    app.store.set.desc = app.store.set.sort == SORT_DATE || app.store.set.sort == SORT_RATING; /* newest / best first */
    sort_changed();
}

static void flip_sort(void) {
    if (!intrinsic_order()) app.store.set.desc = !app.store.set.desc;
    sort_changed();
}

/* SELECT: All -> each genre (GENRE_NAMES order) -> All. Not in a genre row (see filt_genre). */
static void cycle_genre(void) {
    if (cur_row == ROW_GENRE) {
        app_status(COL_DIM, "This list is already one genre");
        return;
    }
    filt_genre = filt_genre + 1 >= GENRE_COUNT ? -1 : filt_genre + 1;
    rebuild(-1, true);
    if (filt_genre >= 0) app_status(COL_BRAND, "Genre: %s", GENRE_NAMES[filt_genre]);
    else app_status(COL_DIM, "All genres");
}

static void back(void) {
    app_open(back_to);
    app_status_clear();
}

static void open_item(int i) {
    if (i < 0 || i >= count) return;
    sel = i;
    details_open(view[i]);
}

static void handle_tap(int x, int y) {
    if (y < HEADER_H) {
        if (ui_hit(H_BACK_X, 0, H_BACK_W + 4, HEADER_H, x, y)) back();
        else if (ui_hit(H_FIND_X, 0, H_FIND_W + 4, HEADER_H, x, y)) search_here();
        else if (ui_hit(H_VIEW_X - 2, 0, H_VIEW_W + 4, HEADER_H, x, y)) toggle_view();
        else if (ui_hit(H_SORT_X, 0, H_SORT_W, HEADER_H, x, y)) {
            if (x >= H_SORT_X + H_SORT_W - H_SORT_FLIP) flip_sort();
            else cycle_sort();
        } else if (search[0] && ui_hit(H_BACK_X + H_BACK_W + 6 + (H_SORT_X - (H_BACK_X + H_BACK_W + 6) - 4) - 22,
                                       0, 26, HEADER_H, x, y)) { /* the drawn "x" pill */
            search[0] = 0;
            rebuild(-1, true);
        }
        return;
    }
    if (grid()) {
        float fy = y - HEADER_H - GTOP + scroll.pos;
        float fx = x - GX0;
        if (fy < 0 || fx < 0) return;
        int r = (int)(fy / CELL_H), c = (int)(fx / GPITCH_X);
        if (c >= COLS || fy - r * CELL_H > TILE + 14 || fx - c * GPITCH_X > TILE + 8) return;
        open_item(r * COLS + c);
    } else {
        open_item((int)((y - HEADER_H + scroll.pos) / ROW_H));
    }
}

/* thumbnails for the visible items, focused first */
static void want_thumbs(void) {
    if (count == 0) return;
    int a, b, n = 0;
    visible_range(&a, &b);
    const Game *g;
    if (sel >= a && sel < b) { /* focused first, but only when it is on screen */
        g = &app.cat.games[view[sel]];
        thumbs_want(g->id, g->art);
        n++;
    }
    for (int i = a; i < b && n < WANT_MAX; i++) {
        if (i == sel) continue;
        g = &app.cat.games[view[i]];
        thumbs_want(g->id, g->art);
        n++;
    }
}

void browse_input(u32 down, u32 held, u32 up, u32 rep) {
    (void)up;
    int ev = app_touch(down, held);
    if (ev & TOUCH_DOWN) { scroll.vel = 0; scroll.goal = -1; }
    if ((ev & TOUCH_DRAG) && touch.y0 >= HEADER_H) {
        scroll.pos -= touch.dy;
        scroll.vel = -touch.dy;
    }
    if (ev & TOUCH_TAP) handle_tap(touch.x0, touch.y0);

    if (app.scr == SCR_BROWSE && count > 0) {
        int old = sel;
        if (grid()) {
            if (rep & KEY_RIGHT) sel++;
            if (rep & KEY_LEFT) sel--;
            if (rep & KEY_DOWN) {
                if (sel + COLS < count) sel += COLS;
                else if (sel / COLS < (count - 1) / COLS) sel = count - 1;
            }
            if (rep & KEY_UP) sel -= COLS;
        } else {
            if (rep & KEY_DOWN) sel++;
            if (rep & KEY_UP) sel--;
            if (rep & KEY_RIGHT) sel += VIEW_H / ROW_H;
            if (rep & KEY_LEFT) sel -= VIEW_H / ROW_H;
        }
        if (sel >= count) sel = count - 1;
        if (sel < 0) sel = 0;
        if (sel != old) { show_sel(); app_status_clear(); }
    }
    if (app.scr == SCR_BROWSE) {
        if ((down & KEY_A) && count > 0) open_item(sel);
        else if (down & KEY_B) back();
        else if (down & KEY_Y) toggle_view();
        else if (down & KEY_X) search_here();
        else if (down & KEY_R) cycle_sort();
        else if (down & KEY_L) flip_sort();
        else if (down & KEY_SELECT) cycle_genre();
    }
    scroll_update(&scroll, max_scroll());
    remember_sel();
    if (app.scr == SCR_BROWSE) want_thumbs();
}
