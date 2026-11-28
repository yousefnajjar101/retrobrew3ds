/* Downloads: the background queue. Bottom: scrolling list of items (title, state, progress,
   Cancel/Retry) with "Update all" and "Clear finished" below. Top: summary + selected item.
   A = Cancel/Retry, X = Update all, Y = Clear finished, B = back. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "queue.h"
#include "screens.h"

#define ROW_H    42
#define LIST_Y   HEADER_H
#define LIST_B   198
#define LIST_H   (LIST_B - LIST_Y)
#define FOOT_Y   204
#define FOOT_H   30
#define BTN_W    62
#define BTN_H    26

static QItem snap[QUEUE_MAX]; /* one queue_snapshot per frame, taken in downloads_input */
static int n_snap;
static Scroll scr = { 0, 0, -1 };
static char sel_id[128];
static ScreenId back_to = SCR_HOME;
static int upd_n;             /* installed games with an update (recounted now and then) */
static unsigned tick;

static void recount_updates(void) {
    int n = 0;
    for (int gi = 0; gi < app.cat.count; gi++)
        if (app_has_update(gi)) n++;
    upd_n = n;
}

static void take_snapshot(void) { n_snap = queue_snapshot(snap, QUEUE_MAX); }

static int sel_index(void) {
    for (int i = 0; i < n_snap; i++)
        if (strcmp(snap[i].id, sel_id) == 0) return i;
    return n_snap > 0 ? 0 : -1;
}

static float scroll_max(void) {
    float c = n_snap * (float)ROW_H;
    return c > LIST_H ? c - LIST_H : 0;
}

static bool is_finished(const QItem *q) { return q->state >= Q_DONE; }
static bool can_cancel(const QItem *q) { return q->state == Q_WAITING || q->state == Q_ACTIVE; }

static int pct(const QItem *q) {
    if (q->total <= 0) return -1;
    int p = (int)(q->now * 100.0 / q->total);
    return p < 0 ? 0 : p > 100 ? 100 : p;
}

static void state_text(const QItem *q, char *out, size_t n, u32 *col) {
    *col = COL_DIM;
    switch (q->state) {
    case Q_WAITING: snprintf(out, n, "Waiting"); *col = COL_WARN; break;
    case Q_ACTIVE: {
        int p = pct(q);
        if (p >= 0) snprintf(out, n, "Downloading %d%%", p);
        else snprintf(out, n, "Downloading...");
        *col = COL_OK;
        break;
    }
    case Q_DONE:   snprintf(out, n, "Done"); *col = COL_OK; break;
    case Q_FAILED: snprintf(out, n, "Failed: %s", q->err[0] ? q->err : "error"); *col = COL_ERR; break;
    default:       snprintf(out, n, "Cancelled"); break;
    }
}

void downloads_enter(void) {
    back_to = app.prev == SCR_DOWNLOADS ? SCR_HOME : app.prev;
    scr.pos = 0; scr.vel = 0; scr.goal = -1;
    take_snapshot();
    sel_id[0] = 0;
    if (n_snap > 0) snprintf(sel_id, sizeof sel_id, "%.127s", snap[0].id);
    recount_updates();
}

/* ------------------------------------------------------------ drawing */

void downloads_draw_top(void) {
    ui_vgrad(0, 0, TOP_W, SCR_H, COL_BG_TOP1, COL_BG_TOP2);
    app_draw_app_bar();
    if (n_snap == 0) {
        ui_text(TOP_W / 2, 84, 0.8f, COL_TEXT, 1, "No downloads yet");
        ui_text(TOP_W / 2, 120, 0.47f, COL_DIM, 1, "Games you download will show up here.");
        app_draw_footer(GLYPH_X " Update all   " GLYPH_B " Back");
        return;
    }
    int waiting = 0, done = 0;
    const QItem *act = NULL;
    for (int i = 0; i < n_snap; i++) {
        if (snap[i].state == Q_WAITING) waiting++;
        else if (snap[i].state == Q_ACTIVE) { if (!act) act = &snap[i]; }
        else if (is_finished(&snap[i])) done++;
    }
    ui_text(16, 40, 0.5f, COL_BRAND, 0, "DOWNLOADS");
    char line[160];
    snprintf(line, sizeof line, "%d waiting   |   %d finished", waiting, done);
    ui_text(16, 60, 0.5f, COL_TEXT, 0, line);
    if (act) {
        int p = pct(act);
        if (p >= 0) snprintf(line, sizeof line, "Now: %s - %d%%", act->title, p);
        else snprintf(line, sizeof line, "Now: %s", act->title);
        ui_text_fit(16, 82, 0.47f, COL_OK, 0, line, TOP_W - 32);
    } else {
        ui_text(16, 82, 0.47f, COL_DIM, 0, "Nothing downloading right now");
    }
    ui_rect(16, 112, TOP_W - 32, 1, COL_LINE);
    int si = sel_index();
    if (si >= 0) {
        const QItem *q = &snap[si];
        char st[128];
        u32 col;
        state_text(q, st, sizeof st, &col);
        ui_text(16, 122, 0.4f, COL_DIM, 0, "SELECTED");
        ui_text_fit(16, 138, 0.6f, COL_TEXT, 0, q->title, TOP_W - 32);
        ui_text_fit(16, 162, 0.47f, col, 0, st, TOP_W - 32);
        char dest[300];
        snprintf(dest, sizeof dest, "Saves to: %s", q->path);
        ui_text_fit(16, 184, 0.38f, COL_DIM, 0, dest, TOP_W - 32);
    }
    app_draw_footer(GLYPH_A " Cancel/Retry   " GLYPH_X " Update all   " GLYPH_Y " Clear finished   "
                    GLYPH_B " Back");
}

static void draw_item(int i, float y, bool sel) {
    const QItem *q = &snap[i];
    ui_rrect(6, y + 1, BOT_W - 12, ROW_H - 4, 7, sel ? COL_PANEL_HI : COL_PANEL);
    if (sel) ui_rrect(6, y + 1, 3, ROW_H - 4, 1, COL_BRAND);
    float tw = BOT_W - 12 - 16 - BTN_W - 10;
    ui_text_fit(16, y + 3, 0.47f, COL_TEXT, 0, q->title, tw);
    char st[128];
    u32 col;
    state_text(q, st, sizeof st, &col);
    ui_text_fit(16, y + 19, 0.4f, col, 0, st, tw);
    if (q->state == Q_ACTIVE || q->state == Q_WAITING) {
        float f = q->state == Q_ACTIVE && pct(q) >= 0 ? pct(q) / 100.0f : 0;
        ui_rrect(16, y + ROW_H - 11, tw, 4, 2, COL_BAR);
        if (f > 0) ui_rrect(16, y + ROW_H - 11, tw * f + 2, 4, 2, COL_BRAND);
    }
    float bx = BOT_W - 12 - BTN_W + 2, by = y + (ROW_H - BTN_H) / 2.0f - 1;
    if (can_cancel(q))
        ui_button(bx, by, BTN_W - 4, BTN_H, "Cancel", 0.42f, RGBA(0x5a, 0x23, 0x27, 0xff), COL_ERR);
    else if (q->state == Q_FAILED || q->state == Q_CANCELLED)
        ui_button(bx, by, BTN_W - 4, BTN_H, "Retry", 0.42f, app.net ? COL_BRAND : COL_PANEL_HI,
                  app.net ? RGBA(0x0e, 0x10, 0x16, 0xff) : COL_FAINT);
}

void downloads_draw_bottom(void) {
    if (n_snap == 0) {
        ui_text(BOT_W / 2, 90, 0.55f, COL_TEXT, 1, "No downloads yet");
        ui_text(BOT_W / 2, 114, 0.42f, COL_DIM, 1, "Pick a game and press Download.");
    } else {
        int si = sel_index();
        int i0 = (int)(scr.pos / ROW_H);
        for (int i = i0; i < n_snap; i++) {
            float y = LIST_Y + i * (float)ROW_H - scr.pos;
            if (y >= LIST_B) break;
            draw_item(i, y, i == si);
        }
        float maxs = scroll_max();
        if (maxs > 0) {
            float bar_h = LIST_H * LIST_H / (n_snap * (float)ROW_H);
            if (bar_h < 16) bar_h = 16;
            ui_rrect(BOT_W - 3, LIST_Y + (LIST_H - bar_h) * (scr.pos / maxs), 2, bar_h, 1, COL_FAINT);
        }
    }
    /* header and footer are drawn last so rows that overflow either edge are covered */
    ui_rect(0, LIST_B, BOT_W, SCR_H - LIST_B, COL_BG_BOT);
    char t[32];
    snprintf(t, sizeof t, "Update all (%d)", upd_n);
    bool can_upd = upd_n > 0 && app.net;
    ui_button(6, FOOT_Y, 170, FOOT_H, t, 0.47f, can_upd ? COL_BRAND : COL_PANEL,
              can_upd ? RGBA(0x0e, 0x10, 0x16, 0xff) : COL_FAINT);
    bool any_fin = false;
    for (int i = 0; i < n_snap; i++)
        if (is_finished(&snap[i])) { any_fin = true; break; }
    ui_button(182, FOOT_Y, 132, FOOT_H, "Clear finished", 0.47f, COL_PANEL_HI,
              any_fin ? COL_TEXT : COL_FAINT);
    app_draw_bottom_header("Downloads", true, false, false);
}

/* ------------------------------------------------------------ input */

static void select_index(int i) {
    if (i < 0 || i >= n_snap) return;
    snprintf(sel_id, sizeof sel_id, "%.127s", snap[i].id);
    ensure_visible(&scr, i * (float)ROW_H, ROW_H, LIST_H, scroll_max());
}

static void act_on(int i) {
    if (i < 0 || i >= n_snap) return;
    QItem *q = &snap[i];
    if (can_cancel(q)) {
        queue_cancel(q->id);
        app_status(COL_WARN, "Cancelled %.60s", q->title);
    } else if (q->state == Q_FAILED || q->state == Q_CANCELLED) {
        if (!app.net) { app_status(COL_ERR, "No network connection"); return; }
        queue_retry(q->id);
        app_status(COL_OK, "Retrying %.60s", q->title);
    }
    take_snapshot();
}

static void do_update_all(void) {
    app_update_all();
    take_snapshot();
    recount_updates();
}

static void do_clear(void) {
    queue_clear_finished();
    take_snapshot();
}

static void go_back(void) {
    app_open(back_to);
    app_status_clear();
}

static void handle_tap(int x, int y) {
    if (ui_hit(0, 0, 72, HEADER_H, x, y)) { go_back(); return; }
    if (y >= FOOT_Y) {
        if (x < 180) do_update_all();
        else do_clear();
        return;
    }
    if (y < LIST_Y || y >= LIST_B) return;
    int i = (int)((y - LIST_Y + scr.pos) / ROW_H);
    if (i < 0 || i >= n_snap) return;
    select_index(i);
    if (x >= BOT_W - 12 - BTN_W) act_on(i);
}

void downloads_input(u32 down, u32 held, u32 up, u32 rep) {
    (void)up;
    take_snapshot();
    if ((++tick % 30) == 0) recount_updates();
    int si = sel_index();
    if (si >= 0) snprintf(sel_id, sizeof sel_id, "%.127s", snap[si].id); /* pin the fallback */
    else sel_id[0] = 0;

    int ev = app_touch(down, held);
    if (ev & TOUCH_DOWN) { scr.vel = 0; scr.goal = -1; }
    if ((ev & TOUCH_DRAG) && touch.y0 >= LIST_Y && touch.y0 < LIST_B) {
        scr.pos -= touch.dy;
        scr.vel = -touch.dy;
    }
    if (ev & TOUCH_TAP) handle_tap(touch.x0, touch.y0);
    if (app.scr != SCR_DOWNLOADS) return;

    si = sel_index();
    if (down & KEY_B) { go_back(); return; }
    if (rep & KEY_DOWN) select_index(si + 1 < n_snap ? si + 1 : si);
    if (rep & KEY_UP) select_index(si > 0 ? si - 1 : si);
    if (down & KEY_A) act_on(si);
    else if (down & KEY_X) do_update_all();
    else if (down & KEY_Y) do_clear();
    scroll_update(&scr, scroll_max());
}
