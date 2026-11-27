#pragma once
/* Small drawing + touch helper layer on top of citro2d. */
#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>

#define TOP_W 400
#define BOT_W 320
#define SCR_H 240

/* 3DS system font button glyphs (private use area) */
#define GLYPH_A "\xEE\x80\x80"
#define GLYPH_B "\xEE\x80\x81"
#define GLYPH_X "\xEE\x80\x82"
#define GLYPH_Y "\xEE\x80\x83"
#define GLYPH_L "\xEE\x80\x84"
#define GLYPH_R "\xEE\x80\x85"
#define GLYPH_DPAD "\xEE\x80\x86"

#define RGBA(r, g, b, a) C2D_Color32((r), (g), (b), (a))

/* theme */
#define COL_BG_TOP1   RGBA(0x1b, 0x1f, 0x2d, 0xff)
#define COL_BG_TOP2   RGBA(0x10, 0x12, 0x1a, 0xff)
#define COL_BG_BOT    RGBA(0x14, 0x17, 0x21, 0xff)
#define COL_BAR       RGBA(0x0c, 0x0e, 0x15, 0xff)
#define COL_PANEL     RGBA(0x23, 0x28, 0x38, 0xff)
#define COL_PANEL_HI  RGBA(0x31, 0x38, 0x4f, 0xff)
#define COL_LINE      RGBA(0x2c, 0x32, 0x45, 0xff)
#define COL_TEXT      RGBA(0xf1, 0xf3, 0xf8, 0xff)
#define COL_DIM       RGBA(0x8d, 0x96, 0xab, 0xff)
#define COL_FAINT     RGBA(0x5a, 0x62, 0x78, 0xff)
#define COL_BRAND     RGBA(0xf5, 0xa6, 0x23, 0xff)
#define COL_OK        RGBA(0x3d, 0xd6, 0x8c, 0xff)
#define COL_WARN      RGBA(0xf5, 0xc5, 0x42, 0xff)
#define COL_ERR       RGBA(0xf0, 0x5d, 0x5e, 0xff)
#define COL_SHADE     RGBA(0x00, 0x00, 0x00, 0xb0)

void ui_init(void);
void ui_exit(void);

void ui_frame_begin(void);
void ui_frame_end(void);
void ui_target_top(void);
void ui_target_bottom(void);

void ui_rect(float x, float y, float w, float h, u32 col);
void ui_vgrad(float x, float y, float w, float h, u32 top, u32 bottom);
void ui_rrect(float x, float y, float w, float h, float r, u32 col);
void ui_circle(float x, float y, float r, u32 col);
void ui_check(float x, float y, float s, u32 col); /* check mark, top-left at x,y, size s */

/* align: 0 = left, 1 = center (x is the middle), 2 = right (x is the right edge) */
void ui_text(float x, float y, float size, u32 col, int align, const char *s);
float ui_text_width(const char *s, float size);
/* draw s, cut with "..." so it fits in maxw */
void ui_text_fit(float x, float y, float size, u32 col, int align, const char *s, float maxw);
/* word-wrapped text, at most max_lines (last line gets "..."); returns lines drawn */
int ui_text_wrap(float x, float y, float size, float line_h, u32 col, const char *s,
                 float maxw, int max_lines);

/* rounded button with centered label */
void ui_button(float x, float y, float w, float h, const char *label, float size,
               u32 bg, u32 fg);

static inline bool ui_hit(float x, float y, float w, float h, int px, int py) {
    return px >= x && px < x + w && py >= y && py < y + h;
}
