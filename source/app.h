#pragma once
/* Shared app state, catalog refresh, status line, modal dialogs and input helpers. */
#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

#include "catalog.h"
#include "ui.h"

#define APP_VERSION "1.2.0"
#define APP_DIR "sdmc:/3ds/RetroBrew"
#define ROM_ROOT "sdmc:/roms"

/* bottom screen header height, shared by every screen */
#define HEADER_H 34

typedef enum { SCR_HOME, SCR_BROWSE, SCR_DETAILS, SCR_DOWNLOADS, SCR_SOURCES, SCR_SETTINGS } ScreenId;

typedef struct {
    Catalog cat;
    bool net;
    ScreenId scr, prev;
    int details_game; /* index into cat.games */
} App;
extern App app;

void app_refresh_catalogs(void); /* modal: download the catalog, then reload */
void app_reload(void);           /* load the best catalog on SD/romfs, tell the screens */
void app_status(u32 col, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void app_status_clear(void);
bool app_status_visible(void);   /* a status message or the queue line is showing */
void app_draw_status(void);      /* top footer bar with the status/queue line (empty otherwise) */
void app_draw_footer(const char *hint); /* top footer: status, else queue line, else hint */
void app_open(ScreenId s);       /* sets prev, scr */
void app_download(int gi);       /* queue the game (or cancel it if already queued) */
void app_delete(int gi);         /* confirm, then remove the file */
void app_poll_queue(void);       /* each frame: finished downloads -> status, queue line */
bool app_confirm(const char *q, const char *detail, const char *yes);
void app_draw_frame(void);       /* draws the current screen on both screens (+ overlays) */
int  app_art_game(void);         /* game whose big art the current screen wants, -1 = none */
bool app_is_installed(int gi);
void app_rom_path(int gi, char *out, size_t n);

/* shared drawing helpers */
const char *app_sys_name(const char *id);
u32  app_sys_color(const char *id);
void app_sys_short(const char *id, char *out, size_t n);
u32  app_dim_color(u32 c, float f);
void app_fmt_count(int n, char *out, size_t sz);
void app_draw_app_bar(void);
void app_draw_bottom_header(const char *title, bool back, bool search_btn, bool update_btn);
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
    int dx, dy;         /* movement this frame (only while moved) */
} TouchState;
extern TouchState touch;
int app_touch(u32 down, u32 held);
