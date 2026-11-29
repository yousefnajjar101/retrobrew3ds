/* Details: one game. Top screen: art, title, console, badges, source, description.
   Bottom screen: primary button (Download / Update / Queued n% / Installed), Delete,
   Favorite and "Plays in". */
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "app.h"
#include "art.h"
#include "queue.h"
#include "screens.h"

static int cur = -1;                 /* index into app.cat.games */
static char cur_id[128] = "";        /* its id: indices change on reload */
static ScreenId back_to = SCR_HOME;
/* cached "Saves to" path (app_rom_path stats the SD card); path_gi -1 = recompute */
static char path[256];
static int path_gi = -1, path_ninst = -1;
static char path_root[sizeof app.store.set.rom_root];

#define BTN_X   12
#define BTN_W   (BOT_W - 24)
#define PRI_Y   46
#define PRI_H   46
#define ROW2_Y  102
#define ROW2_H  34
#define DEL_W   140
#define FAV_X   (BTN_X + DEL_W + 8)
#define FAV_W   (BOT_W - 12 - FAV_X)

void details_open(int gi) {
    if (gi < 0 || gi >= app.cat.count) return;
    cur = gi;
    path_gi = -1;
    snprintf(cur_id, sizeof cur_id, "%s", app.cat.games[gi].id);
    if (app.scr != SCR_DETAILS) back_to = app.scr;
    app_status_clear();
    app_open(SCR_DETAILS);
    app.details_game = gi;
}

void details_enter(void) {}

void details_on_reload(void) {
    cur = -1; /* indices changed: find the game again by id */
    path_gi = -1;
    for (int i = 0; cur_id[0] && i < app.cat.count; i++)
        if (strcmp(app.cat.games[i].id, cur_id) == 0) { cur = i; break; }
    app.details_game = cur;
    if (cur < 0 && app.scr == SCR_DETAILS) app_open(back_to); /* game is gone */
}

int details_art_game(void) {
    return cur >= 0 && cur < app.cat.count ? cur : -1;
}

static void back(void) {
    app_open(back_to);
    app_status_clear();
}

/* ------------------------------------------------------------ drawing */

void details_draw_info(int gi, const char *pos_text) {
    Game *g = &app.cat.games[gi];
    u32 acc = app_sys_color(g->sys);

    /* console badge + position */
    char sh[12];
    app_sys_short(g->sys, sh, sizeof sh);
    float bw = ui_text_width(sh, 0.45f) + 16;
    ui_rrect(14, 40, bw, 18, 6, acc);
    ui_text(14 + bw / 2, 41, 0.45f, RGBA(0x10, 0x10, 0x16, 0xff), 1, sh);
    if (strcasecmp(sh, app_sys_name(g->sys)) != 0)
        ui_text_fit(22 + bw, 41, 0.45f, COL_DIM, 0, app_sys_name(g->sys), 200);
    if (pos_text) ui_text(TOP_W - 14, 41, 0.45f, COL_FAINT, 2, pos_text);

    bool art = g->art[0] != 0;
    float x0 = 14, cw = TOP_W - 28;
    if (art) {
        app_draw_art_frame(14, 64);
        x0 = 14 + ART_BOX_W + 6 + 12;
        cw = TOP_W - x0 - 12;
    }
    float ts = art ? 0.64f : 0.78f, tlh = art ? 20 : 24;
    int tl = ui_text_wrap(x0, 62, ts, tlh, COL_TEXT, g->title, cw, art ? 3 : 2);
    float y = 62 + tl * tlh + 2;
    char by[80];
    snprintf(by, sizeof by, "by %s", g->dev);
    ui_text_fit(x0, y, art ? 0.45f : 0.5f, COL_DIM, 0, by, cw);
    y += art ? 20 : 22;
    /* rating: five stars (full >= i+0.75, half >= i+0.25, else empty) + "4.7 (middle dot) 23 ratings on itch.io" on the line below.
       A half star is drawn as a dimmer filled star: there is no clipping primitive. */
    if (game_is_rated(g)) {
        const float sr = art ? 6.0f : 6.5f, sp = sr * 2 + 3;
        for (int i = 0; i < 5; i++) {
            u32 col = g->rating >= i + 0.75f ? COL_WARN
                    : g->rating >= i + 0.25f ? app_dim_color(COL_WARN, 0.55f) : COL_FAINT;
            app_draw_star(x0 + sr + i * sp, y + 7, sr, col);
        }
        /* the count goes on its own line so "ratings on itch.io" always fits, with or without art */
        char rt[64];
        snprintf(rt, sizeof rt, "%.1f \xC2\xB7" " %d ratings on itch.io", (double)g->rating, g->rating_count);
        ui_text_fit(x0, y + 15, 0.45f, COL_TEXT, 0, rt, cw);
        y += 15;
    } else {
        ui_text(x0, y, 0.45f, COL_DIM, 0, "Unrated");
    }
    y += art ? 18 : 20;
    float cx = x0;
    app_draw_state_chips(gi, &cx, &y, x0, x0 + cw);
    if (g->date[0]) app_draw_chip(&cx, &y, x0, x0 + cw, g->date, COL_PANEL, COL_DIM);
    if (g->license[0]) app_draw_chip(&cx, &y, x0, x0 + cw, g->license, COL_PANEL, COL_DIM);
    for (int i = 0; i < GENRE_COUNT; i++)
        if (g->genres & (1u << i)) app_draw_chip(&cx, &y, x0, x0 + cw, GENRE_NAMES[i], COL_PANEL, COL_DIM);
    y += art ? 24 : 26;
    float lh = art ? 14 : 16;
    int max_lines = (int)((188 - y) / lh);
    if (max_lines > 0)
        ui_text_wrap(x0, y, art ? 0.43f : 0.48f, lh, RGBA(0xc9, 0xcf, 0xdc, 0xff),
                     g->desc[0] ? g->desc : "No description yet.", cw, max_lines);

    /* source */
    if (g->src >= 0 && g->src < app.n_sources) {
        const Source *s = &app.sources[g->src];
        char src[110];
        if (s->custom) {
            snprintf(src, sizeof src, "Unverified source: %s", s->name);
            ui_text_fit(x0, 194, 0.42f, COL_WARN, 0, src, cw);
        } else {
            snprintf(src, sizeof src, "Source: %s", s->name);
            ui_text_fit(x0, 194, 0.42f, COL_DIM, 0, src, cw);
        }
    }
}

void details_draw_top(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    app_draw_app_bar();
    if (cur < 0) {
        ui_text(TOP_W / 2, 100, 0.8f, COL_TEXT, 1, "Game not found");
        app_draw_footer(GLYPH_B " Back");
        return;
    }
    details_draw_info(cur, NULL);
    app_draw_footer(GLYPH_A " Download   " GLYPH_Y " Favorite   " GLYPH_X " Delete   " GLYPH_B " Back");
}

/* queue progress for a game: -1 not queued, else 0-100 (0 while waiting) */
static int queue_percent(const char *id) {
    if (!queue_is_pending(id)) return -1;
    static QItem snap[QUEUE_MAX];
    int n = queue_snapshot(snap, QUEUE_MAX);
    for (int i = 0; i < n; i++)
        if (strcmp(snap[i].id, id) == 0 && snap[i].state == Q_ACTIVE && snap[i].total > 0) {
            int p = (int)(snap[i].now * 100 / snap[i].total);
            return p < 0 ? 0 : p > 100 ? 100 : p;
        }
    return 0;
}

void details_draw_bottom(void) {
    app_draw_bottom_header(cur >= 0 ? app.cat.games[cur].title : "", true, false, false);
    if (cur < 0) return;
    const Game *g = &app.cat.games[cur];
    u32 acc = app_sys_color(g->sys);
    bool have = app_is_installed(cur), upd = app_has_update(cur);
    int q = queue_percent(g->id);
    u32 dark = RGBA(0x0e, 0x10, 0x16, 0xff);

    /* primary button */
    char label[48];
    u32 bg, fg = dark;
    if (q >= 0) {
        if (q > 0) snprintf(label, sizeof label, "Queued %d%%", q);
        else snprintf(label, sizeof label, "Queued");
        bg = COL_PANEL_HI; fg = COL_WARN;
    } else if (have && !upd) {
        snprintf(label, sizeof label, "Installed");
        bg = RGBA(0x1d, 0x4d, 0x37, 0xff); fg = COL_OK;
    } else {
        snprintf(label, sizeof label, "%s", upd ? GLYPH_A " Update" : GLYPH_A " Download");
        bg = app.net ? (upd ? COL_BRAND : acc) : COL_PANEL;
        if (!app.net) fg = COL_FAINT;
    }
    ui_button(BTN_X, PRI_Y, BTN_W, PRI_H, label, 0.7f, bg, fg);
    if (q > 0) { /* progress bar along the bottom of the button */
        ui_rrect(BTN_X + 10, PRI_Y + PRI_H - 8, BTN_W - 20, 4, 2, COL_BAR);
        ui_rrect(BTN_X + 10, PRI_Y + PRI_H - 8, (BTN_W - 20) * q / 100.0f + 2, 4, 2, COL_BRAND);
    }
    if (q >= 0)
        ui_text(BOT_W / 2, PRI_Y + PRI_H + 3, 0.4f, COL_DIM, 1, "Tap or " GLYPH_A " to cancel");
    else if (have && !upd)
        ui_text(BOT_W / 2, PRI_Y + PRI_H + 3, 0.4f, COL_DIM, 1, "Tap or " GLYPH_A " to download again");

    /* delete + favorite */
    ui_button(BTN_X, ROW2_Y, DEL_W, ROW2_H, GLYPH_X " Delete", 0.55f,
              have ? RGBA(0x5a, 0x23, 0x27, 0xff) : COL_PANEL, have ? COL_ERR : COL_FAINT);
    bool fav = store_is_fav(&app.store, g->id);
    ui_rrect(FAV_X, ROW2_Y, FAV_W, ROW2_H, 8, COL_PANEL_HI);
    app_draw_star(FAV_X + 20, ROW2_Y + ROW2_H / 2.0f, 9, fav ? COL_WARN : COL_FAINT);
    ui_text(FAV_X + 36, ROW2_Y + 7, 0.5f, fav ? COL_WARN : COL_TEXT, 0,
            fav ? "Favorite" : GLYPH_Y " Favorite");

    /* player + destination */
    const SystemInfo *s = system_find(g->sys);
    char line[128];
    snprintf(line, sizeof line, "Plays in: %s", s ? s->player : "?");
    ui_text_fit(BTN_X, 156, 0.5f, COL_TEXT, 0, line, BTN_W);
    /* app_rom_path checks the SD card: only recompute when something it depends on changed */
    if (path_gi != cur || path_ninst != app.store.n_inst || strcmp(path_root, app.store.set.rom_root) != 0) {
        app_rom_path(cur, path, sizeof path);
        path_gi = cur;
        path_ninst = app.store.n_inst;
        snprintf(path_root, sizeof path_root, "%s", app.store.set.rom_root);
    }
    char dest[290];
    snprintf(dest, sizeof dest, "Saves to: %s", path);
    ui_text_fit(BTN_X, 178, 0.4f, COL_DIM, 0, dest, BTN_W);
    if (!app.net) ui_text(BTN_X, 198, 0.4f, COL_ERR, 0, "Offline - downloads are unavailable");
}

/* ------------------------------------------------------------ input */

static void primary(void) {
    if (cur < 0) return;
    if (queue_is_pending(app.cat.games[cur].id) || !app_is_installed(cur) || app_has_update(cur))
        app_download(cur);
    else if (app_confirm("Download again?", app.cat.games[cur].title, "Re-download"))
        app_download(cur);
}

static void handle_tap(int x, int y) {
    if (ui_hit(0, 0, 72, HEADER_H, x, y)) { back(); return; }
    if (cur < 0) return;
    if (ui_hit(BTN_X, PRI_Y, BTN_W, PRI_H, x, y)) primary();
    else if (ui_hit(BTN_X, ROW2_Y, DEL_W, ROW2_H, x, y)) app_delete(cur);
    else if (ui_hit(FAV_X, ROW2_Y, FAV_W, ROW2_H, x, y)) app_toggle_fav(cur);
}

void details_input(u32 down, u32 held, u32 up, u32 rep) {
    (void)up; (void)rep;
    int ev = app_touch(down, held);
    if (ev & TOUCH_TAP) handle_tap(touch.x0, touch.y0);
    if (app.scr != SCR_DETAILS) return;
    if (down & KEY_B) { back(); return; }
    if (cur < 0) return;
    if (down & KEY_A) primary();
    else if (down & KEY_Y) app_toggle_fav(cur);
    else if (down & KEY_X) app_delete(cur);
    app.details_game = cur;
}
