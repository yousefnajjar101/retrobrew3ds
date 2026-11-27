#pragma once
/* Game artwork (screenshots): fetched on a background thread, cached on SD. */
#include <citro2d.h>
#include <stdbool.h>

#define ART_BOX_W 160
#define ART_BOX_H 144

typedef enum { ART_NONE, ART_LOADING, ART_READY, ART_FAILED } ArtState;

void art_init(bool have_net);
void art_exit(void);

/* Say which game's art should be shown (cheap; call every frame).
   Pass NULL/empty url when nothing should be shown. */
void art_want(const char *id, const char *url);

/* Main thread, once per frame before drawing: picks up finished images. */
void art_update(void);

ArtState art_state(void);
/* Valid while art_state() == ART_READY. */
const C2D_Image *art_image(int *w, int *h);
