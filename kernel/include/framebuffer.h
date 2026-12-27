#ifndef NYX_FRAMEBUFFER_H
#define NYX_FRAMEBUFFER_H

#include <stdint.h>
#include <stddef.h>
#include "limine.h"

/* Obsidian Glass color palette (0xRRGGBB) */
#define NYX_COLOR_OBSIDIAN  0x0A0A0C
#define NYX_COLOR_SURFACE   0x121217
#define NYX_COLOR_CRIMSON   0xDC143C
#define NYX_COLOR_TEXT      0xEAEAEF
#define NYX_COLOR_MUTED     0x7E7E8A

int fb_init(struct limine_framebuffer *fb);
void fb_clear(uint32_t color);
void fb_put_pixel(uint64_t x, uint64_t y, uint32_t color);
void fb_draw_rect(uint64_t x, uint64_t y, uint64_t w, uint64_t h, uint32_t color);

void fb_set_colors(uint32_t fg, uint32_t bg);
void fb_set_cursor(uint64_t col, uint64_t row);
void fb_put_char(char c);
void fb_print(const char *str);
void fb_print_dec(uint64_t value);
void fb_print_hex(uint64_t value);

typedef void (*fb_capture_fn_t)(char c);

void fb_set_capture_hook(fb_capture_fn_t fn);
fb_capture_fn_t fb_get_capture_hook(void);
const uint8_t *fb_get_glyph(char c);

uint64_t fb_get_width(void);
uint64_t fb_get_height(void);
struct limine_framebuffer *fb_get_raw(void);

#endif /* NYX_FRAMEBUFFER_H */
