/* Shared tile drawing: thumbnail + status badges, used by Home, Browse. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "thumbs.h"

void app_draw_star(float cx, float cy, float r, u32 col) {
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

void app_draw_thumb(int gi, float x, float y, float size) {
    const Game *g = &app.cat.games[gi];
    float k = size / (float)THUMB_W;
    ui_rrect(x, y, size, size, 6 * k + 1, COL_PANEL);
    C2D_Image im;
    int w, h;
    if (thumbs_get(g->id, &im, &w, &h) && w > 0 && h > 0) {
        float s = fminf(size / w, size / h);
        C2D_DrawImageAt(im, x + (size - w * s) / 2, y + (size - h * s) / 2, 0.5f, NULL, s, s);
    } else {
        char sh[12];
        app_sys_short(g->sys, sh, sizeof sh);
        ui_text(x + size / 2, y + size / 2 - 8 * k, 0.45f * (k < 1 ? 0.8f : 1), 
                app_dim_color(app_sys_color(g->sys), 0.9f), 1, sh);
    }
}

void app_draw_tile(int gi, float x, float y, bool sel) {
    const float T = THUMB_W;
    if (sel) ui_rrect(x - 3, y - 3, T + 6, T + 6, 8, COL_BRAND);
    app_draw_thumb(gi, x, y, T);
    /* badges: corner dots */
    if (app_has_update(gi)) {
        ui_circle(x + T - 6, y + 6, 6, COL_BAR);
        ui_circle(x + T - 6, y + 6, 4.5f, COL_BRAND);
    } else if (app_is_installed(gi)) {
        ui_circle(x + T - 6, y + 6, 6, COL_BAR);
        ui_circle(x + T - 6, y + 6, 4.5f, COL_OK);
    }
    if (store_is_fav(&app.store, app.cat.games[gi].id)) {
        ui_circle(x + 7, y + 7, 7, COL_BAR);
        app_draw_star(x + 7, y + 7, 5.5f, COL_WARN);
    }
    if (app_is_new(gi)) {
        ui_rrect(x + 2, y + T - 13, 26, 11, 3, COL_BRAND);
        ui_text(x + 15, y + T - 14, 0.32f, RGBA(0x10, 0x10, 0x16, 0xff), 1, "NEW");
    }
    bool custom = app_is_custom(gi);
    if (custom) {
        ui_circle(x + T - 7, y + T - 7, 6.5f, COL_FAINT);
        ui_text(x + T - 7, y + T - 14, 0.36f, COL_TEXT, 1, "?");
    }
    /* rating pill, bottom-right (left of the "?" badge); one snprintf, no catalog scan */
    const Game *g = &app.cat.games[gi];
    if (game_is_rated(g)) {
        char rt[12];
        snprintf(rt, sizeof rt, "%.1f", (double)g->rating);
        float pw = ui_text_width(rt, 0.32f) + 8 + 9; /* star + number */
        float right = x + T - 2 - (custom ? 15 : 0);
        ui_rrect(right - pw, y + T - 13, pw, 11, 3, COL_BAR);
        app_draw_star(right - pw + 7, y + T - 7.5f, 3.6f, COL_WARN);
        ui_text(right - pw + 12, y + T - 14, 0.32f, COL_WARN, 0, rt);
    }
}
