#pragma once
/* One module per screen. Each has enter / input / draw_top / draw_bottom. */
#include <3ds.h>
#include <stdbool.h>

/* Browse: the console menu */
void browse_enter(void);
void browse_input(u32 down, u32 held, u32 up, u32 rep);
void browse_draw_top(void);
void browse_draw_bottom(void);
void browse_on_reload(void);

/* Details: the game list with the selected game's details on top */
void details_enter(void);
void details_input(u32 down, u32 held, u32 up, u32 rep);
void details_draw_top(void);
void details_draw_bottom(void);
void details_on_reload(void);
int  details_art_game(void);                /* selected game, -1 if none */
void details_open_sys(const char *sys);     /* list of one console (NULL = all) */
void details_search(bool all);              /* keyboard; all = search every console */
