#ifndef NYX_FONT_AA_H
#define NYX_FONT_AA_H

#include <stdint.h>

typedef struct aa_glyph {
    uint16_t offset;
    uint8_t  width;
    uint8_t  height;
    int8_t   x_off;
    int8_t   y_off;
    uint8_t  advance;
} aa_glyph_t;

typedef struct aa_font {
    const uint8_t    *atlas;
    const aa_glyph_t *glyphs; /* ASCII 0x20..0x7E (95 entries) */
    uint8_t           ascent;
    uint8_t           line_height;
    uint8_t           is_mono;
} aa_font_t;

extern const aa_font_t g_font_ui;
extern const aa_font_t g_font_ui_bold;
extern const aa_font_t g_font_mono;
extern const aa_font_t g_font_display;

#endif /* NYX_FONT_AA_H */
