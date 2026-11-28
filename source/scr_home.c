/* Home: the start screen. Top: the Featured card (auto-rotates every 6 s) or the focused
   tile's game. Bottom: header buttons, then rows of 64x64 tiles (Featured, New, Recently
   added, Your favorites, Installed, one per console). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "art.h"
#include "queue.h"
#include "screens.h"
#include "thumbs.h"

#define ROWS_Y      (HEADER_H + 4)
#define ROWS_H      (SCR_H - ROWS_Y)
#define ROW_TITLE_H 20
#define TILE        64
#define TILE_PITCH  72
#define TILE_X0     8
#define ROW_PITCH   (ROW_TITLE_H + TILE + 14 + 6)
#define SEEALL_W    76
#define ROTATE_MS   6000

#define HB_W 75 /* header buttons */
#define HB_X(i) (4 + (i) * 79)

static Scroll page = { 0, 0, -1 };
static Scroll hs[MAX_ROWS];
static int frow = 0, fcol[MAX_ROWS];
static bool focused = false;
static u64 rot_t0 = 0;
static int drag_row = -1, drag_axis = 0; /* 0 undecided, 1 sideways, 2 page */

/* ------------------------------------------------------------ rows */

static float page_max(void) {
    float content = app.n_rows * ROW_PITCH;
    return content > ROWS_H ? content - ROWS_H : 0;
}

static float row_max(int r) {
    float content = TILE_X0 * 2 + app.rows[r].n * TILE_PITCH - (TILE_PITCH - TILE);
    return content > BOT_W ? content - BOT_W : 0;
}

static float row_y(int r) { return ROWS_Y + r * ROW_PITCH - page.pos; }
static float tile_x(int r, int c) { return TILE_X0 + c * TILE_PITCH - hs[r].pos; }

static int featured_row(void) {
    for (int r = 0; r < app.n_rows; r++)
        if (app.rows[r].kind == ROW_FEATURED) return r;
    return app.n_rows > 0 ? 0 : -1;
}

static bool same_row(const FeedRow *a, RowKind kind, const char *sys) {
    if (a->kind != kind) return false;
    if (!a->sys || !sys) return a->sys == sys;
    return strcmp(a->sys, sys) == 0;
}

/* rebuild rows if needed, keeping the focus on the same row kind */
static void sync_rows(void) {
    RowKind kind = ROW_FEATURED;
    const char *sys = NULL;
    bool had = frow >= 0 && frow < app.n_rows;
    if (had) { kind = app.rows[frow].kind; sys = app.rows[frow].sys; }
    int old_col = had ? fcol[frow] : 0;
    if (!app_update_rows()) return;
    int nr = -1;
    if (had)
        for (int r = 0; r < app.n_rows; r++)
            if (same_row(&app.rows[r], kind, sys)) { nr = r; break; }
    if (nr < 0) {
        nr = frow < app.n_rows ? frow : app.n_rows - 1;
        if (nr < 0) nr = 0;
        memset(fcol, 0, sizeof fcol);
        memset(hs, 0, sizeof hs);
        for (int r = 0; r < MAX_ROWS; r++) hs[r].goal = -1;
    } else if (nr != frow) {
        memset(fcol, 0, sizeof fcol);
        memset(hs, 0, sizeof hs);
        for (int r = 0; r < MAX_ROWS; r++) hs[r].goal = -1;
        fcol[nr] = old_col;
    }
    frow = nr;
    for (int r = 0; r < app.n_rows; r++)
        if (fcol[r] >= app.rows[r].n) fcol[r] = app.rows[r].n > 0 ? app.rows[r].n - 1 : 0;
}

static int focused_game(void) {
    if (frow < 0 || frow >= app.n_rows || app.rows[frow].n == 0) return -1;
    return app.rows[frow].items[fcol[frow]];
}

/* the game on the top screen: focused tile, else the rotating Featured one */
static int shown_game(int *dot, int *ndots) {
    *dot = *ndots = 0;
    if (focused) return focused_game();
    int r = featured_row();
    if (r < 0 || app.rows[r].n == 0) return -1;
    *ndots = app.rows[r].n;
    *dot = (int)(((osGetTime() - rot_t0) / ROTATE_MS) % (u64)app.rows[r].n);
    return app.rows[r].items[*dot];
}

void home_on_reload(void) {
    app.rows_dirty = true;
    rot_t0 = osGetTime();
}

void home_enter(void) {
    sync_rows();
    if (!focused) rot_t0 = osGetTime();
}

int home_art_game(void) {
    int dot, nd;
    if (app.scr != SCR_HOME) return -1;
    sync_rows();
    return shown_game(&dot, &nd);
}

/* ------------------------------------------------------------ actions */

static void open_game(int r, int gi) {
    const FeedRow *row = &app.rows[r];
    details_open_list(row->items, row->n, row->title, row->kind == ROW_SYSTEM ? row->sys : NULL, gi);
}

static void see_all(int r) {
    if (r < 0 || r >= app.n_rows) return;
    open_game(r, -1);
}

static void focus_tile(int r, int c) {
    focused = true;
    frow = r;
    fcol[r] = c;
    ensure_visible(&page, r * (float)ROW_PITCH, ROW_PITCH, ROWS_H, page_max());
    ensure_visible(&hs[r], c * (float)TILE_PITCH, TILE + TILE_X0 * 2, BOT_W, row_max(r));
}

static void open_downloads(void) {
    int act = queue_active_count();
    if (act > 0) app_status(COL_OK, "Downloads: %d in queue", act);
    else app_status(COL_DIM, "No downloads in progress");
}

static void open_settings(void) {
    app_status(COL_DIM, "Settings aren't in this build yet");
}

static void unfocus(void) {
    focused = false;
    rot_t0 = osGetTime();
}

/* ------------------------------------------------------------ drawing */

void home_draw_top(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    app_draw_app_bar();
    int dot, ndots;
    int gi = shown_game(&dot, &ndots);
    if (gi < 0) {
        ui_text(TOP_W / 2, 90, 0.8f, COL_TEXT, 1, "No games yet");
        ui_text(TOP_W / 2, 124, 0.5f, COL_DIM, 1, "Press " GLYPH_X " to update the game list.");
        app_draw_footer(GLYPH_X " Update list    START Exit");
        return;
    }
    const Game *g = &app.cat.games[gi];

    app_draw_art_frame(14, 38);
    float cx0 = 14 + ART_BOX_W + 6 + 12, cw = TOP_W - cx0 - 12;
    const char *label = focused && frow < app.n_rows ? app.rows[frow].title : "FEATURED";
    ui_text_fit(cx0, 38, 0.42f, COL_BRAND, 0, label, cw);
    int tl = ui_text_wrap(cx0, 54, 0.62f, 19, COL_TEXT, g->title, cw, 2);
    float y = 54 + tl * 19 + 2;
    ui_text_fit(cx0, y, 0.45f, app_sys_color(g->sys), 0, app_sys_name(g->sys), cw);
    y += 17;
    char by[96];
    if (g->license[0] && g->dev[0]) snprintf(by, sizeof by, "%s  \xC2\xB7  %s", g->license, g->dev);
    else snprintf(by, sizeof by, "%s", g->dev[0] ? g->dev : g->license);
    ui_text_fit(cx0, y, 0.42f, COL_DIM, 0, by, cw);
    y += 19;
    float cx = cx0;
    app_draw_state_chips(gi, &cx, &y, cx0, cx0 + cw);
    y += 23;
    int max_lines = (int)((206 - y) / 14);
    if (max_lines > 0)
        ui_text_wrap(cx0, y, 0.42f, 14, RGBA(0xc9, 0xcf, 0xdc, 0xff),
                     g->desc[0] ? g->desc : "No description yet.", cw, max_lines);

    if (!focused && ndots > 1) { /* rotation dots under the art */
        int nd = ndots > 12 ? 12 : ndots;
        int cur = ndots > 12 ? dot * 12 / ndots : dot;
        float x0 = 14 + (ART_BOX_W + 6) / 2.0f - (nd - 1) * 5.0f;
        for (int i = 0; i < nd; i++)
            ui_circle(x0 + i * 10, 199, i == cur ? 3.0f : 2.0f, i == cur ? COL_BRAND : COL_FAINT);
    }
    app_draw_footer(focused ? GLYPH_A " Open   " GLYPH_B " Featured   R See all   SELECT Favorite   " GLYPH_Y " Search"
                            : GLYPH_DPAD " Pick a game   " GLYPH_A " Open   " GLYPH_Y " Search   " GLYPH_X " Update list");
}

/* 5-point star centred at cx,cy */
static void draw_star(float cx, float cy, float r, u32 col) {
    float px[10], py[10];
    for (int i = 0; i < 10; i++) {
        float a = -1.5707963f + i * 0.6283185f, rr = (i & 1) ? r * 0.45f : r;
        px[i] = cx + cosf(a) * rr;
        py[i] = cy + sinf(a) * rr;
    }
    for (int i = 0; i < 10; i++) {
        int j = (i + 1) % 10;
        C2D_DrawTriangle(cx, cy, col, px[i], py[i], col, px[j], py[j], col, 0.6f);
    }
}

static void draw_tile(int gi, float x, float y, bool sel) {
    const Game *g = &app.cat.games[gi];
    if (sel) ui_rrect(x - 3, y - 3, TILE + 6, TILE + 6, 8, COL_BRAND);
    ui_rrect(x, y, TILE, TILE, 6, COL_PANEL);
    C2D_Image im;
    int w, h;
    if (thumbs_get(g->id, &im, &w, &h) && w > 0 && h > 0) {
        float s = fminf((float)TILE / w, (float)TILE / h);
        C2D_DrawImageAt(im, x + (TILE - w * s) / 2, y + (TILE - h * s) / 2, 0.5f, NULL, s, s);
    } else {
        char sh[12];
        app_sys_short(g->sys, sh, sizeof sh);
        ui_text(x + TILE / 2, y + TILE / 2 - 8, 0.45f, app_dim_color(app_sys_color(g->sys), 0.9f), 1, sh);
    }
    /* badges: corner dots */
    if (app_has_update(gi)) {
        ui_circle(x + TILE - 6, y + 6, 6, COL_BAR);
        ui_circle(x + TILE - 6, y + 6, 4.5f, COL_BRAND);
    } else if (app_is_installed(gi)) {
        ui_circle(x + TILE - 6, y + 6, 6, COL_BAR);
        ui_circle(x + TILE - 6, y + 6, 4.5f, COL_OK);
    }
    if (store_is_fav(&app.store, g->id)) {
        ui_circle(x + 7, y + 7, 7, COL_BAR);
        draw_star(x + 7, y + 7, 5.5f, COL_WARN);
    }
    if (app_is_new(gi)) {
        ui_rrect(x + 2, y + TILE - 13, 26, 11, 3, COL_BRAND);
        ui_text(x + 15, y + TILE - 14, 0.32f, RGBA(0x10, 0x10, 0x16, 0xff), 1, "NEW");
    }
    if (app_is_custom(gi)) {
        ui_circle(x + TILE - 7, y + TILE - 7, 6.5f, COL_FAINT);
        ui_text(x + TILE - 7, y + TILE - 14, 0.36f, COL_TEXT, 1, "?");
    }
    ui_text_fit(x, y + TILE + 1, 0.38f, sel ? COL_TEXT : COL_DIM, 0, g->title, TILE + 4);
}

static void update_chip_rect(int r, float *x, float *w) {
    char t[32];
    snprintf(t, sizeof t, "Update all (%d)", app.rows[r].updates);
    *w = ui_text_width(t, 0.38f) + 12;
    *x = BOT_W - SEEALL_W - 4 - *w;
}

void home_draw_bottom(void) {
    for (int r = 0; r < app.n_rows; r++) {
        float y = row_y(r);
        if (y + ROW_PITCH < HEADER_H || y > SCR_H) continue;
        const FeedRow *row = &app.rows[r];
        bool rsel = focused && r == frow;
        ui_text_fit(TILE_X0, y + 1, 0.5f, rsel ? COL_BRAND : COL_TEXT, 0, row->title, 160);
        ui_text(BOT_W - 8, y + 3, 0.42f, COL_DIM, 2, "See all >");
        if (row->kind == ROW_INSTALLED && row->updates > 0) {
            float cx, cw;
            char t[32];
            update_chip_rect(r, &cx, &cw);
            snprintf(t, sizeof t, "Update all (%d)", row->updates);
            ui_rrect(cx, y + 2, cw, 15, 5, RGBA(0x5a, 0x3a, 0x12, 0xff));
            ui_text(cx + cw / 2, y + 2, 0.38f, COL_BRAND, 1, t);
        }
        int c0 = (int)((hs[r].pos - TILE_X0) / TILE_PITCH);
        if (c0 < 0) c0 = 0;
        for (int c = c0; c < row->n; c++) {
            float x = tile_x(r, c);
            if (x > BOT_W) break;
            draw_tile(row->items[c], x, y + ROW_TITLE_H, rsel && c == fcol[r]);
        }
    }
    if (app.n_rows == 0)
        ui_text(BOT_W / 2, ROWS_Y + 70, 0.5f, COL_DIM, 1, "No games to show");

    /* scrollbar */
    float maxs = page_max();
    if (maxs > 0) {
        float bar_h = ROWS_H * ROWS_H / (app.n_rows * (float)ROW_PITCH);
        if (bar_h < 16) bar_h = 16;
        ui_rrect(BOT_W - 3, ROWS_Y + (ROWS_H - bar_h) * (page.pos / maxs), 2, bar_h, 1, COL_FAINT);
    }

    /* header */
    ui_rect(0, 0, BOT_W, HEADER_H, COL_BAR);
    ui_rect(0, HEADER_H - 1, BOT_W, 1, COL_LINE);
    ui_button(HB_X(0), 5, HB_W, 24, "Search", 0.47f, COL_PANEL_HI, COL_TEXT);
    ui_button(HB_X(1), 5, HB_W, 24, "Browse", 0.47f, COL_PANEL_HI, COL_TEXT);
    ui_button(HB_X(2), 5, HB_W, 24, "Queue", 0.47f, COL_PANEL_HI, COL_TEXT);
    ui_button(HB_X(3), 5, HB_W, 24, "Settings", 0.47f, COL_PANEL_HI, COL_TEXT);
    int act = queue_active_count();
    if (act > 0) { /* count badge */
        char n[8];
        snprintf(n, sizeof n, "%d", act > 99 ? 99 : act);
        ui_circle(HB_X(2) + HB_W - 4, 8, 7, COL_OK);
        ui_text(HB_X(2) + HB_W - 4, 1, 0.36f, RGBA(0x0e, 0x10, 0x16, 0xff), 1, n);
    }
}

/* ------------------------------------------------------------ input */

static int row_at(int y) {
    if (y < ROWS_Y) return -1;
    int r = (int)((y - ROWS_Y + page.pos) / ROW_PITCH);
    return r >= 0 && r < app.n_rows ? r : -1;
}

static void handle_tap(int x, int y) {
    if (y < HEADER_H) {
        if (ui_hit(HB_X(0), 0, HB_W, HEADER_H, x, y)) details_search(true);
        else if (ui_hit(HB_X(1), 0, HB_W, HEADER_H, x, y)) app_open(SCR_BROWSE);
        else if (ui_hit(HB_X(2), 0, HB_W, HEADER_H, x, y)) open_downloads();
        else if (ui_hit(HB_X(3), 0, HB_W, HEADER_H, x, y)) open_settings();
        return;
    }
    int r = row_at(y);
    if (r < 0) return;
    float ry = row_y(r);
    if (y < ry + ROW_TITLE_H) {
        if (x >= BOT_W - SEEALL_W) { see_all(r); return; }
        if (app.rows[r].kind == ROW_INSTALLED && app.rows[r].updates > 0) {
            float cx, cw;
            update_chip_rect(r, &cx, &cw);
            if (x >= cx - 4 && x < cx + cw + 4) app_update_all();
        }
        return;
    }
    if (y >= ry + ROW_TITLE_H + TILE + 14) return;
    int c = (int)((x - TILE_X0 + hs[r].pos) / TILE_PITCH);
    if (x - TILE_X0 + hs[r].pos < 0 || c >= app.rows[r].n) return;
    if (x > tile_x(r, c) + TILE) return; /* gap between tiles */
    focus_tile(r, c);
    open_game(r, app.rows[r].items[c]);
}

static void handle_touch(u32 down, u32 held) {
    int ev = app_touch(down, held);
    if (ev & TOUCH_DOWN) {
        drag_axis = 0;
        drag_row = touch.y0 >= HEADER_H ? row_at(touch.y0) : -1;
        page.vel = 0; page.goal = -1;
        if (drag_row >= 0) { hs[drag_row].vel = 0; hs[drag_row].goal = -1; }
    }
    if ((ev & TOUCH_DRAG) && touch.y0 >= HEADER_H) {
        if (drag_axis == 0)
            drag_axis = abs(touch.x - touch.x0) > abs(touch.y - touch.y0) ? 1 : 2;
        if (drag_axis == 1 && drag_row >= 0) {
            hs[drag_row].pos -= touch.dx;
            hs[drag_row].vel = -touch.dx;
        } else if (drag_axis == 2) {
            page.pos -= touch.dy;
            page.vel = -touch.dy;
        }
    }
    if (ev & TOUCH_TAP) handle_tap(touch.x0, touch.y0);
}

static void handle_buttons(u32 down, u32 rep) {
    if (app.n_rows == 0) {
        if ((down & KEY_X) && app.net) app_refresh_catalogs();
        return;
    }
    if (rep & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)) {
        int r = frow, c = fcol[frow];
        if (focused) { /* the first press only shows the focus */
            if (rep & KEY_DOWN) r++;
            if (rep & KEY_UP) r--;
            if (r < 0) r = 0;
            if (r >= app.n_rows) r = app.n_rows - 1;
            c = fcol[r];
            if (r == frow) {
                if (rep & KEY_RIGHT) c++;
                if (rep & KEY_LEFT) c--;
            }
            if (c >= app.rows[r].n) c = app.rows[r].n - 1;
            if (c < 0) c = 0;
        }
        focus_tile(r, c);
        app_status_clear();
    }
    int gi = focused ? focused_game() : -1;
    if (down & KEY_A) {
        if (focused) { if (gi >= 0) open_game(frow, gi); }
        else {
            int dot, nd, fr = featured_row();
            int sg = shown_game(&dot, &nd);
            if (sg >= 0 && fr >= 0) { focus_tile(fr, dot); open_game(fr, sg); }
        }
    } else if (down & KEY_B) {
        if (focused) unfocus();
    } else if (down & KEY_Y) {
        details_search(true);
    } else if ((down & KEY_X) && app.net) {
        app_refresh_catalogs();
    } else if ((down & KEY_R) && focused) {
        see_all(frow);
    } else if (down & KEY_L) {
        app_update_all();
    } else if ((down & KEY_SELECT) && gi >= 0) {
        app_toggle_fav(gi);
    }
}

/* thumbnails for the visible tiles, focused first */
static void want_thumbs(void) {
    int fg = focused ? focused_game() : -1;
    if (fg >= 0) thumbs_want(app.cat.games[fg].id, app.cat.games[fg].art);
    for (int r = 0; r < app.n_rows; r++) {
        float y = row_y(r);
        if (y + ROW_PITCH < HEADER_H || y > SCR_H) continue;
        int c0 = (int)((hs[r].pos - TILE_X0) / TILE_PITCH);
        if (c0 < 0) c0 = 0;
        for (int c = c0; c < app.rows[r].n && tile_x(r, c) <= BOT_W; c++) {
            const Game *g = &app.cat.games[app.rows[r].items[c]];
            thumbs_want(g->id, g->art);
        }
    }
}

void home_input(u32 down, u32 held, u32 up, u32 rep) {
    (void)up;
    sync_rows();
    handle_touch(down, held);
    if (app.scr == SCR_HOME) handle_buttons(down, rep);
    sync_rows(); /* a favorite or refresh may have changed the rows */
    scroll_update(&page, page_max());
    for (int r = 0; r < app.n_rows; r++) scroll_update(&hs[r], row_max(r));
    if (app.scr == SCR_HOME) want_thumbs();
}
