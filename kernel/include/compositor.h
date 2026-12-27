#ifndef NYX_COMPOSITOR_H
#define NYX_COMPOSITOR_H

#include <stdint.h>
#include "limine.h"
#include "font_aa.h"

/* Obsidian Glass 2.0 palette (0xRRGGBB) */
#define OG_BG_OBSIDIAN      0x07070A
#define OG_SURFACE_GLASS    0x111116
#define OG_SURFACE_DARK     0x0B0B10
#define OG_SURFACE_ELEVATED 0x1A1A22
#define OG_SURFACE_HOVER    0x23232E
#define OG_BORDER_SUBTLE    0x2C2C36
#define OG_BORDER_LIGHT     0x383846
#define OG_CRIMSON          0xDC143C
#define OG_CRIMSON_GLOW     0xFF2855
#define OG_CRIMSON_SOFT     0x2C0E17
#define OG_TEXT             0xF0F0F5
#define OG_TEXT_MUTED       0x8A8A98
#define OG_TEXT_DIM         0x5A5A68
#define OG_DOT_GRID         0x1C1C26
#define OG_OK_GREEN         0x34D399
#define OG_GREEN_SOFT       0x0D241E

/* Live selectable Obsidian Glass 2.5 accent themes */
typedef enum {
    THEME_CRIMSON = 0,
    THEME_CYAN    = 1,
    THEME_EMERALD = 2
} og_theme_t;

/* Built-in procedural wallpapers (cached offscreen, zero per-frame cost) */
typedef enum {
    WP_OBSIDIAN_GLOW   = 0,
    WP_MIDNIGHT_AURORA = 1,
    WP_CYBER_GRID      = 2,
    WP_DEEP_CARBON     = 3
} og_wallpaper_t;

typedef struct gfx_rect_i {
    int x, y, w, h;
} gfx_rect_i_t;

void gfx_set_theme(og_theme_t theme);
og_theme_t gfx_get_theme(void);
void gfx_set_wallpaper(og_wallpaper_t wp);
og_wallpaper_t gfx_get_wallpaper(void);
const char *gfx_wallpaper_name(og_wallpaper_t wp);
const char *gfx_wallpaper_label(og_wallpaper_t wp);
uint32_t og_accent(void);
uint32_t og_accent_glow(void);
uint32_t og_accent_soft(void);
const char *gfx_theme_name(og_theme_t theme);

int gfx_init(struct limine_framebuffer *fb);
int gfx_width(void);
int gfx_height(void);

/* Restores cached atmospheric wallpaper into backbuffer (full or clipped rect). */
void gfx_begin_frame(void);
void gfx_begin_frame_rect(int x, int y, int w, int h);

/* Damage-rectangle tracking + merging + rep movsb VRAM blit (zero VRAM reads). */
void     gfx_damage_reset(void);
void     gfx_damage_add(int x, int y, int w, int h);
void     gfx_damage_merge(void);
int      gfx_damage_count(void);
int      gfx_damage_get(int idx, gfx_rect_i_t *out);
uint64_t gfx_present_damage(void);

/* Active clipping rect (accelerates partial dirty redraws). */
void gfx_set_clip(int x, int y, int w, int h);
void gfx_reset_clip(void);

/* Copies full backbuffer to VRAM in a single tear-free pass. */
void gfx_present(void);
/* Copies only a dirty rectangle from backbuffer to VRAM (ultra-smooth updates). */
void gfx_present_rect(int x, int y, int w, int h);
/* Fast cursor-only overlay blit using a tiny backing store (no full redraw!). */
void gfx_cursor_invalidate(void);
void gfx_cursor_draw_cached(int x, int y);
void gfx_cursor_restore_cached(int present_vram);

/* Core drawing primitives */
void gfx_pixel(int x, int y, uint32_t rgb);
void gfx_alpha_blend(int x, int y, uint32_t rgb, uint8_t alpha);
void gfx_rect(int x, int y, int w, int h, uint32_t rgb);
void gfx_rect_alpha(int x, int y, int w, int h, uint32_t rgb, uint8_t alpha);
void gfx_rect_outline(int x, int y, int w, int h, uint32_t rgb);
void gfx_line(int x0, int y0, int x1, int y1, uint32_t rgb);
void gfx_line_aa(int x0, int y0, int x1, int y1, uint32_t rgb);

/* Frosted glass blur + soft drop shadows + anti-aliased rounded rects */
void gfx_blur_rect(int x, int y, int w, int h, int radius);
void gfx_shadow_rounded(int x, int y, int w, int h, int radius, int spread, uint8_t max_alpha);
void gfx_rounded_rect(int x, int y, int w, int h, int radius, uint32_t rgb, uint8_t alpha);
void gfx_rounded_outline(int x, int y, int w, int h, int radius, uint32_t rgb);
void gfx_circle_aa(int cx, int cy, int r, uint32_t rgb, uint8_t alpha);

/* Crisp anti-aliased typography */
int gfx_text_measure(const char *str, const aa_font_t *font);
void gfx_text(int x, int y, const char *str, uint32_t rgb, const aa_font_t *font);
void gfx_text_clipped(int x, int y, int max_px, const char *str, uint32_t rgb, const aa_font_t *font);
void gfx_text_dec(int x, int y, uint64_t value, uint32_t rgb, const aa_font_t *font);
void gfx_text_hex(int x, int y, uint64_t value, uint32_t rgb, const aa_font_t *font);

/* Compatibility wrappers routed through crisp AA monospace font */
void gfx_draw_char(int x, int y, char c, uint32_t rgb, int scale);
void gfx_draw_string(int x, int y, const char *str, uint32_t rgb, int scale);
void gfx_draw_dec(int x, int y, uint64_t value, uint32_t rgb, int scale);
void gfx_draw_hex(int x, int y, uint64_t value, uint32_t rgb, int scale);

/* Sleek crimson-tipped cursor */
void gfx_draw_cursor(int x, int y);

#endif /* NYX_COMPOSITOR_H */
