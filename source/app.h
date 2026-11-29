#pragma once
/* Shared app state, catalog refresh, status line, modal dialogs and input helpers. */
#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

#include "catalog.h"
#include "feed.h"
#include "sources.h"
#include "store.h"
#include "ui.h"

#define APP_VERSION "2.1.0"
#define APP_DIR "sdmc:/3ds/RetroBrew"
#define SOURCES_DIR APP_DIR "/sources"

/* bottom screen header height, shared by every screen */
#define HEADER_H 34
#define MAX_ROWS 32

typedef enum { SCR_HOME, SCR_BROWSE, SCR_DETAILS, SCR_DOWNLOADS, SCR_SOURCES, SCR_SETTINGS } ScreenId;

typedef struct {
    Catalog cat; Store store;
    Source sources[MAX_SOURCES]; int n_sources;   /* active, in catalog src order */
    Source approved[MAX_SOURCES]; int n_approved;
    bool net; ScreenId scr, prev;
    int details_game;                  /* index into cat.games */
    FeedRow rows[MAX_ROWS]; int n_rows; bool rows_dirty;
    const char *argv0;                 /* main's argv[0] ("" if none): the running .3dsx */
    bool quit;                         /* leave the main loop (set after a self-update) */
} App;
extern App app;

/* modal: fetch sources.json + every active source into APP_DIR/sources/, then reload. Then, if
   "Check for app updates" is on and the official catalog names a newer RetroBrew, offers it. */
void app_refresh_catalogs(void);
/* Settings "Check now": refresh, then offer the update or say "You're up to date" */
void app_check_now(void);
/* Add a custom source: warning, download, validate, save, reload. Reports through app_status;
   returns true if it was added. */
bool app_add_custom_source(const char *url);
/* approved list from cache + load every cached source (romfs if official is missing)
   + store_migrate + rows_dirty */
void app_reload(bool migrate);    /* migrate: run store_migrate (only the first time per session) */

/* build with CFLAGS_EXTRA=-DRB_TIMING to log phase times to APP_DIR/timing.txt */
#ifdef RB_TIMING
void app_timing_log(const char *what, u64 t0);
#define TIMING_LOG(what, t0) app_timing_log((what), (t0))
#else
#define TIMING_LOG(what, t0) ((void)(t0))
#endif
void app_status(u32 col, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void app_status_clear(void);
bool app_status_visible(void);   /* a status message or the queue line is showing */
void app_draw_status(void);      /* top footer bar with the status/queue line (empty otherwise) */
void app_draw_footer(const char *hint); /* top footer: status, else queue line, else hint */
void app_open(ScreenId s);       /* sets prev, scr */
void app_download(int gi);       /* store_rom_path + queue_add (cancels if already queued) */
void app_delete(int gi);         /* confirm, remove file at InstRec path, store_remove_installed, save */
void app_poll_queue(void);       /* queue_take_finished -> store_set_installed + save, status msg */
bool app_confirm(const char *q, const char *detail, const char *yes);
void app_draw_frame(void);       /* draws the current screen on both screens (+ overlays) */
int  app_art_game(void);         /* game whose big art the current screen wants, -1 = none */
bool app_update_rows(void);      /* rebuilds app.rows if rows_dirty; true if rebuilt */
int  app_update_all(void);       /* queues every installed game with an update; returns count */
void app_toggle_fav(int gi);     /* toggle + save + rows_dirty + status */

/* per-game state */
bool app_is_installed(int gi);
bool app_has_update(int gi);
bool app_is_new(int gi);         /* added within 14 days of the catalog's updated date */
bool app_is_custom(int gi);      /* from a custom (unverified) source */
void app_rom_path(int gi, char *out, size_t n); /* stats the SD card: don't call every frame */

/* shared drawing helpers */
const char *app_sys_name(const char *id);
u32  app_sys_color(const char *id);
void app_sys_short(const char *id, char *out, size_t n);
u32  app_dim_color(u32 c, float f);
void app_fmt_count(int n, char *out, size_t sz);
void app_draw_app_bar(void);
/* chip that wraps to the next line when it would pass max_x */
void app_draw_chip(float *x, float *y, float x0, float max_x, const char *txt, u32 bg, u32 fg);
/* Installed / Update available / Not downloaded, Favorite, NEW, Unverified source */
void app_draw_state_chips(int gi, float *x, float *y, float x0, float max_x);
void app_draw_art_frame(float x, float y); /* big art (art.h) in a 166x150 frame */
void app_draw_bottom_header(const char *title, bool back, bool search_btn, bool update_btn);
/* tiles.c: 64x64 thumbnail with badge dots (Installed/Update, favorite star, NEW, "?" custom) */
void app_draw_star(float cx, float cy, float r, u32 col);
void app_draw_thumb(int gi, float x, float y, float size); /* thumbnail (or console tag) in a size x size panel */
void app_draw_tile(int gi, float x, float y, bool sel);    /* 64x64 + ring when sel + badges; no title */
void app_mkdirs(const char *path);
bool app_file_exists(const char *p);

/* scrolling (pixels) with drag + momentum */
typedef struct { float pos, vel, goal; } Scroll;
void scroll_update(Scroll *s, float max);
/* scroll so that [top, top+h) is visible inside a view of height view_h */
void ensure_visible(Scroll *s, float top, float h, float view_h, float max);

/* touch tracking: app_touch() returns a mask of these for this frame */
enum { TOUCH_DOWN = 1, TOUCH_DRAG = 2, TOUCH_TAP = 4, TOUCH_UP = 8 };
typedef struct {
    bool active, moved; /* finger down; moved more than 6 px since the press */
    int x0, y0;         /* where the press started */
    int x, y;           /* last position while held */
    int dx, dy;         /* movement this frame (only while moved) */
} TouchState;
extern TouchState touch;
int app_touch(u32 down, u32 held);
