#pragma once
/* Image helpers shared by art.c and thumbs.c (no threading, no GPU). */
#include <3ds/types.h>
#include <stdbool.h>
#include <stddef.h>

/* Turns an id into a file-name-safe string: [A-Za-z0-9_-] kept, everything else '_'. */
void img_safe_name(const char *id, char *out, size_t n);

/* Reads a whole file into a malloc'd buffer. Fails if empty or larger than max_bytes. */
bool img_read_file(const char *path, size_t max_bytes, unsigned char **out, size_t *len);

/* Decodes any supported image to RGBA8 (malloc'd; free with free()) and shrinks it
   (area average) to fit maxw x maxh. Never enlarges. Returns NULL on failure. */
u8 *img_decode_fit(const unsigned char *data, size_t len, int maxw, int maxh, int *ow, int *oh);

/* Writes a PNG to path via path.tmp + rename. */
void img_save_png(const char *path, const u8 *px, int w, int h);
