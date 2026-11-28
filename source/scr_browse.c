/* Browse: pick a console (or "All games"). */
#include <stdio.h>

#include "app.h"
#include "screens.h"

#define TILE_W     148
#define TILE_H     42
#define TILE_GAP   6
#define TILE_PITCH (TILE_H + TILE_GAP)
#define GRID_Y     (HEADER_H + 6)
#define GRID_H     (SCR_H - GRID_Y)

/* menu entries: -1 = "All games", otherwise index into SYSTEMS */
static int menu_items[32];
static int menu_count = 0;
static int menu_sel = 0;
static Scroll menu_scroll = { 0, 0, -1 };

void browse_on_reload(void) {
    menu_count = 0;
    menu_items[menu_count++] = -1;
    for (int i = 0; i < SYSTEM_COUNT && menu_count < 32; i++)
        if (catalog_count_sys(&app.cat, SYSTEMS[i].id) > 0) menu_items[menu_count++] = i;
    if (menu_sel >= menu_count) menu_sel = 0;
}

void browse_enter(void) {}

static float menu_max_scroll(void) {
    int rows = (menu_count + 1) / 2;
    float content = rows * TILE_PITCH;
    return content > GRID_H ? content - GRID_H : 0;
}

static void tile_rect(int i, float *x, float *y) {
    *x = (i % 2) ? 8 + TILE_W + 8 : 8;
    *y = GRID_Y + (i / 2) * TILE_PITCH - menu_scroll.pos;
}

void browse_draw_top(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    app_draw_app_bar();

    int si = menu_items[menu_sel];
    const char *id = si < 0 ? NULL : SYSTEMS[si].id;
    u32 acc = app_sys_color(id);
    int n = catalog_count_sys(&app.cat, id);
    char cnt[32], num[16];
    app_fmt_count(n, num, sizeof num);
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
    app_draw_footer(GLYPH_A " Open    " GLYPH_Y " Search    " GLYPH_X " Update list    " GLYPH_B " Home");
}

void browse_draw_bottom(void) {
    for (int i = 0; i < menu_count; i++) {
        float x, y;
        tile_rect(i, &x, &y);
        if (y + TILE_H < HEADER_H || y > SCR_H) continue;
        int si = menu_items[i];
        const char *id = si < 0 ? NULL : SYSTEMS[si].id;
        u32 acc = app_sys_color(id);
        bool sel = i == menu_sel;
        if (sel) ui_rrect(x - 2, y - 2, TILE_W + 4, TILE_H + 4, 10, acc);
        ui_rrect(x, y, TILE_W, TILE_H, 8, sel ? COL_PANEL_HI : COL_PANEL);
        ui_rrect(x + 6, y + 8, 5, TILE_H - 16, 2, acc);
        ui_text_fit(x + 18, y + 5, 0.5f, COL_TEXT, 0, si < 0 ? "All games" : SYSTEMS[si].name,
                    TILE_W - 24);
        char num[16], cnt[32];
        int nsys = catalog_count_sys(&app.cat, id);
        app_fmt_count(nsys, num, sizeof num);
        snprintf(cnt, sizeof cnt, "%s game%s", num, nsys == 1 ? "" : "s");
        ui_text(x + 18, y + 23, 0.42f, sel ? acc : COL_DIM, 0, cnt);
    }
    app_draw_bottom_header("Consoles", true, true, app.net);
}

static void open_menu_item(int i) {
    menu_sel = i;
    int si = menu_items[i];
    details_open_sys(si < 0 ? NULL : SYSTEMS[si].id);
}

static void handle_tap(int x, int y) {
    if (ui_hit(0, 0, 72, HEADER_H, x, y)) { app_open(SCR_HOME); return; }
    if (ui_hit(BOT_W - 72, 0, 72, HEADER_H, x, y)) { details_search(true); return; }
    if (app.net && ui_hit(BOT_W - 144, 0, 72, HEADER_H, x, y)) { app_refresh_catalogs(); return; }
    if (y < HEADER_H) return;
    for (int i = 0; i < menu_count; i++) {
        float tx, ty;
        tile_rect(i, &tx, &ty);
        if (ui_hit(tx, ty, TILE_W, TILE_H, x, y)) { open_menu_item(i); return; }
    }
}

void browse_input(u32 down, u32 held, u32 up, u32 rep) {
    (void)up;
    int ev = app_touch(down, held);
    if (ev & TOUCH_DOWN) { menu_scroll.vel = 0; menu_scroll.goal = -1; }
    if ((ev & TOUCH_DRAG) && touch.y0 >= HEADER_H) {
        menu_scroll.pos -= touch.dy;
        menu_scroll.vel = -touch.dy;
    }
    if (ev & TOUCH_TAP) handle_tap(touch.x0, touch.y0);

    if (app.scr == SCR_BROWSE) {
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
        else if (down & KEY_Y) details_search(true);
        else if ((down & KEY_X) && app.net) app_refresh_catalogs();
        else if (down & KEY_B) app_open(SCR_HOME);
    }
    scroll_update(&menu_scroll, menu_max_scroll());
}
