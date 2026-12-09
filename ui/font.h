#ifndef UI_FONT_H
#define UI_FONT_H
/* Anti-aliased text from TrueType fonts (stb_truetype). Each face and pixel
 * size is baked once into an atlas texture covering Latin-1, Latin
 * Extended-A (Turkish and most European letters) and common punctuation;
 * other characters draw as '?'. The icon faces hold the Lucide icons and
 * Phosphor's filled versions of them. */
#include <stddef.h>
#include <stdint.h>

typedef enum {
    FONT_REGULAR,
    FONT_BOLD,
    FONT_XBOLD,
    FONT_ICONS,
    FONT_ICONS_FILLED,  /* optional */
    FONT_FACES
} font_face;

/* The TTF bytes must stay valid while the font is in use. */
int font_load(font_face face, const uint8_t *ttf, size_t len);

/* Size is the em size in pixels, like a CSS font-size. y is the top of the
 * line box (ascent above the baseline). Returns the advance width. */
float font_draw(font_face face, int size, float x, float y, uint32_t color, const char *utf8);
float font_width(font_face face, int size, const char *utf8);
/* Like font_draw, cut with an ellipsis to fit max_w. */
float font_draw_fit(font_face face, int size, float x, float y, uint32_t color,
                    const char *utf8, float max_w);
/* Line height (ascent - descent) for vertical layout. */
float font_line_height(font_face face, int size);

/* One icon (an ICON_* codepoint), drawn in a size x size box at (x, y):
 * filled while font_icons_filled is on and it has a filled version. */
void font_icon(unsigned codepoint, int size, float x, float y, uint32_t color);
/* The filled version whatever the style, when there is one. */
void font_icon_solid(unsigned codepoint, int size, float x, float y, uint32_t color);
/* The icon style of the theme on screen: 1 filled, 0 outline. */
void font_icons_filled(int on);

#endif
