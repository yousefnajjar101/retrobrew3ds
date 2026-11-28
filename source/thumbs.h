#pragma once
/* Small cover thumbnails for list/grid tiles: one 512x512 atlas texture, 64 slots of
   64x64, filled by a background thread and cached on SD as thumbs/<safe id>.png. */
#include <citro2d.h>
#include <stdbool.h>

#define THUMB_W 64
#define THUMB_H 64

void thumbs_init(bool have_net);
void thumbs_exit(void);
/* Call each frame for every visible tile, in visual priority order (focused first).
   Only the first 16 not-yet-loaded ids per frame are queued. */
void thumbs_want(const char *id, const char *url);
void thumbs_update(void); /* main thread: uploads finished thumbs into free/LRU slots */
/* Returns true and fills *img (image size inside the slot via w,h) if ready this frame. */
bool thumbs_get(const char *id, C2D_Image *img, int *w, int *h);
void thumbs_set_enabled(bool on); /* Settings "Show art" */
void thumbs_clear_cache(void);    /* deletes sdmc:/3ds/RetroBrew/thumbs and art files */
