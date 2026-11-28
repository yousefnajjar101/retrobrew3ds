/*
 * RetroBrew 3DS - a homebrew store for free retro homebrew games.
 * Browse Homebrew Hub (Game Boy / Color / Advance) plus curated sources,
 * download straight to sdmc:/roms/<system>/ and play in mGBA / RetroArch.
 *
 * Top screen: information. Bottom screen: everything you can touch.
 * Every action also works with the buttons.
 *
 * main.c: init, main loop and screen dispatch. See app.c and scr_*.c.
 */
#include <3ds.h>

#include "app.h"
#include "art.h"
#include "net.h"
#include "queue.h"
#include "screens.h"
#include "thumbs.h"
#include "ui.h"

/* .3dsx only: main thread stack (default 32 KB is tight for curl + mbedtls) */
u32 __stacksize__ = 0x40000;

static void screen_input(u32 down, u32 held, u32 up, u32 rep) {
    switch (app.scr) {
    case SCR_HOME:    home_input(down, held, up, rep); break;
    case SCR_DETAILS: details_input(down, held, up, rep); break;
    case SCR_DOWNLOADS: downloads_input(down, held, up, rep); break;
    case SCR_SOURCES: sources_input(down, held, up, rep); break;
    case SCR_SETTINGS: settings_input(down, held, up, rep); break;
    default:          browse_input(down, held, up, rep); break;
    }
}

int main(int argc, char **argv) {
    app.argv0 = argc > 0 && argv && argv[0] ? argv[0] : ""; /* the running .3dsx (hbmenu) */
    gfxInitDefault();
    romfsInit();
    ui_init();
    hidSetRepeatParameters(18, 5);

    app.net = net_init();
    art_init(app.net);
    thumbs_init(app.net);
    queue_init(app.net);
    app_mkdirs(APP_DIR);
    app_mkdirs(SOURCES_DIR);
    store_init(&app.store, APP_DIR);
    app_mkdirs(app.store.set.rom_root);
    thumbs_set_enabled(app.store.set.show_art);
    app_reload(!app.net); /* with network, migration waits for the refresh below */
    home_enter();
    if (app.net) app_refresh_catalogs(); /* B or Cancel skips; falls back to the saved list */
    else app_status(COL_ERR, "No network - using the saved game list");

    while (!app.quit && aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld(), up = hidKeysUp();
        u32 rep = hidKeysDownRepeat();
        if (down & KEY_START) break;

        screen_input(down, held, up, rep);

        int gi = app_art_game();
        if (gi >= 0 && app.store.set.show_art) art_want(app.cat.games[gi].id, app.cat.games[gi].art);
        else art_want(NULL, NULL);
        art_update();
        thumbs_update();
        app_poll_queue();
        app_draw_frame();
    }

    art_exit(); /* stops the art thread before networking shuts down */
    thumbs_exit();
    queue_stop(); /* cancels the active download before networking shuts down */
    app_poll_queue(); /* records downloads that finished just before exit (saves installed.json) */
    feed_free_rows(app.rows, app.n_rows);
    catalog_free(&app.cat);
    store_free(&app.store);
    queue_exit();
    if (app.net) net_exit();
    ui_exit();
    romfsExit();
    gfxExit();
    return 0;
}
