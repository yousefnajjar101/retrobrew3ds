#pragma once
/* One module per screen. Each has enter / input / draw_top / draw_bottom. */
#include <3ds.h>
#include <stdbool.h>

/* Home: featured card + rows of tiles (start screen) */
void home_enter(void);
void home_input(u32 down, u32 held, u32 up, u32 rep);
void home_draw_top(void);
void home_draw_bottom(void);
void home_on_reload(void);
int  home_art_game(void);                   /* game shown on the top screen, -1 if none */

#include "feed.h"

/* Browse: grid/list of games. row = a Home row's full list (see below), or BROWSE_NO_ROW. */
#define BROWSE_NO_ROW (-1)
/* sys != NULL (or row == ROW_SYSTEM): that console's games. ROW_FEATURED/NEW/ADDED keep their
   own order until the user changes the sort (Top rated: best first, Popular: most ratings first,
   genre: by name). genre = GENRE_IDS index for ROW_GENRE, else -1. SELECT filters by genre.
   search NULL or "" = none. Opens the screen. */
/* row is an int, not RowKind: ARM EABI uses 1-byte enums, so (RowKind)-1 would read back as 255 */
void browse_open(const char *sys, int row, int genre, const char *search);
void browse_search_open(void);  /* keyboard; on OK opens Browse (all games) filtered by it */
void browse_enter(void);
void browse_input(u32 down, u32 held, u32 up, u32 rep);
void browse_draw_top(void);
void browse_draw_bottom(void);
void browse_on_reload(void);
int  browse_art_game(void);                 /* focused game, -1 if none */

/* Details: one game. B returns to the screen that opened it. */
void details_open(int gi);
void details_enter(void);
void details_input(u32 down, u32 held, u32 up, u32 rep);
void details_draw_top(void);
void details_draw_bottom(void);
void details_on_reload(void);
int  details_art_game(void);                /* shown game, -1 if none */
/* shared top-screen layout: art, title, console, badges, source, description */
void details_draw_info(int gi, const char *pos_text); /* pos_text may be NULL */

/* Downloads: the background queue, with Cancel/Retry, Update all and Clear finished. B goes back. */
void downloads_enter(void);
void downloads_input(u32 down, u32 held, u32 up, u32 rep);
void downloads_draw_top(void);
void downloads_draw_bottom(void);

/* Sources: approved list switches + custom sources (add by address). B goes back. */
void sources_enter(void);
void sources_input(u32 down, u32 held, u32 up, u32 rep);
void sources_draw_top(void);
void sources_draw_bottom(void);

/* Settings: defaults, downloads folder, art, app updates, Sources, About. B goes back. */
void settings_enter(void);
void settings_input(u32 down, u32 held, u32 up, u32 rep);
void settings_draw_top(void);
void settings_draw_bottom(void);
