#include "compositor.h"
#include "pmm.h"
#include "hardening.h"

#define MAX_DAMAGE 16

static struct limine_framebuffer *g_fb            = NULL;
static uint32_t                  *g_backbuf       = NULL;
static uint32_t                  *g_wallpaper_buf = NULL;
static uint32_t                   g_blur_line[1600];
static int                        g_width         = 0;
static int                        g_height        = 0;
static uint64_t                   g_pixel_count   = 0;
static uint64_t                   g_alloc_pages   = 0;

static uint8_t g_r_shift = 16;
static uint8_t g_g_shift = 8;
static uint8_t g_b_shift = 0;

static og_theme_t     g_theme       = THEME_CRIMSON;
static og_wallpaper_t g_wallpaper   = WP_OBSIDIAN_GLOW;
static uint32_t       g_accent      = OG_CRIMSON;
static uint32_t       g_accent_glow = OG_CRIMSON_GLOW;
static uint32_t       g_accent_soft = OG_CRIMSON_SOFT;

/* Cursor backing store for ultra-smooth zero-flicker cursor-only moves */
static int      g_cur_saved = 0;
static int      g_cur_x     = 0;
static int      g_cur_y     = 0;
static uint32_t g_cur_bg[12 * 16];

/* Active clip rect (speeds up partial dirty-rect redraws dramatically) */
static int g_clip_on = 0;
static int g_clip_x0 = 0, g_clip_y0 = 0, g_clip_x1 = 0, g_clip_y1 = 0;

/* Coalescing damage rectangle list */
static gfx_rect_i_t g_damage[MAX_DAMAGE];
static int          g_damage_count = 0;

uint32_t og_accent(void)          { return g_accent; }
uint32_t og_accent_glow(void)     { return g_accent_glow; }
uint32_t og_accent_soft(void)     { return g_accent_soft; }
og_theme_t gfx_get_theme(void)    { return g_theme; }
og_wallpaper_t gfx_get_wallpaper(void) { return g_wallpaper; }

const char *gfx_theme_name(og_theme_t theme) {
    switch (theme) {
        case THEME_CYAN:    return "cyan";
        case THEME_EMERALD: return "emerald";
        default:            return "crimson";
    }
}

const char *gfx_wallpaper_name(og_wallpaper_t wp) {
    switch (wp) {
        case WP_MIDNIGHT_AURORA: return "aurora";
        case WP_CYBER_GRID:      return "grid";
        case WP_DEEP_CARBON:     return "carbon";
        default:                 return "glow";
    }
}

const char *gfx_wallpaper_label(og_wallpaper_t wp) {
    switch (wp) {
        case WP_MIDNIGHT_AURORA: return "Midnight Aurora";
        case WP_CYBER_GRID:      return "Cyber Grid";
        case WP_DEEP_CARBON:     return "Deep Carbon";
        default:                 return "Obsidian Glow";
    }
}

static inline uint32_t pack_rgb(uint32_t rgb) {
    uint32_t r = (rgb >> 16) & 0xFF;
    uint32_t g = (rgb >> 8) & 0xFF;
    uint32_t b = rgb & 0xFF;
    return (r << g_r_shift) | (g << g_g_shift) | (b << g_b_shift);
}

static inline uint32_t blend_native(uint32_t dst_native, uint32_t src_rgb, uint8_t alpha) {
    if (alpha == 255) {
        return pack_rgb(src_rgb);
    }
    if (alpha == 0) {
        return dst_native;
    }

    uint32_t dr = (dst_native >> g_r_shift) & 0xFF;
    uint32_t dg = (dst_native >> g_g_shift) & 0xFF;
    uint32_t db = (dst_native >> g_b_shift) & 0xFF;

    uint32_t sr = (src_rgb >> 16) & 0xFF;
    uint32_t sg = (src_rgb >> 8) & 0xFF;
    uint32_t sb = src_rgb & 0xFF;

    uint32_t inv = 255u - alpha;
    /* Fast shift-based blend (zero hardware division per pixel!) */
    uint32_t rr  = (sr * alpha + dr * inv + 128u) >> 8;
    uint32_t rg  = (sg * alpha + dg * inv + 128u) >> 8;
    uint32_t rb  = (sb * alpha + db * inv + 128u) >> 8;
    if (rr > 255u) rr = 255u;
    if (rg > 255u) rg = 255u;
    if (rb > 255u) rb = 255u;

    return (rr << g_r_shift) | (rg << g_g_shift) | (rb << g_b_shift);
}

static inline void fast_memcpy_bytes(void *dst, const void *src, uint64_t bytes) {
    uint64_t qwords = bytes >> 3;
    uint64_t tail   = bytes & 7ULL;
    __asm__ volatile (
        "rep movsq\n\t"
        "movq %3, %%rcx\n\t"
        "rep movsb"
        : "+D"(dst), "+S"(src), "+c"(qwords)
        : "r"(tail)
        : "memory"
    );
}

static inline void fast_copy_u32(uint32_t *dst, const uint32_t *src, uint64_t count) {
    uint64_t qwords = count >> 1;
    __asm__ volatile (
        "rep movsq"
        : "+D"(dst), "+S"(src), "+c"(qwords)
        :
        : "memory"
    );
    if (count & 1ULL) {
        *dst = *src;
    }
}

void gfx_set_clip(int x, int y, int w, int h) {
    g_clip_x0 = (x < 0) ? 0 : x;
    g_clip_y0 = (y < 0) ? 0 : y;
    g_clip_x1 = (x + w > g_width) ? g_width : (x + w);
    g_clip_y1 = (y + h > g_height) ? g_height : (y + h);
    g_clip_on = 1;
}

void gfx_reset_clip(void) {
    g_clip_on = 0;
    g_clip_x0 = 0; g_clip_y0 = 0;
    g_clip_x1 = g_width; g_clip_y1 = g_height;
}

static inline int clip_x0(void) { return g_clip_on ? g_clip_x0 : 0; }
static inline int clip_y0(void) { return g_clip_on ? g_clip_y0 : 0; }
static inline int clip_x1(void) { return g_clip_on ? g_clip_x1 : g_width; }
static inline int clip_y1(void) { return g_clip_on ? g_clip_y1 : g_height; }

/* Smooth quadratic falloff helper (0..1024) using pure integer math */
static uint32_t glow_weight(int64_t dist2, int64_t radius2) {
    if (dist2 >= radius2) {
        return 0;
    }
    uint32_t t = (uint32_t)(((radius2 - dist2) * 1024LL) / radius2);
    return (t * t) >> 10; /* Smooth quadratic curve (0..1024) */
}

static void build_wallpaper_glow(void) {
    int c1x = g_width / 6;
    int c1y = g_height - g_height / 6;
    int64_t r1 = 640LL * 640LL;

    int c2x = g_width - g_width / 7;
    int c2y = g_height / 5;
    int64_t r2 = 620LL * 620LL;

    int c3x = g_width / 2 + 80;
    int c3y = g_height / 2 - 40;
    int64_t r3 = 720LL * 720LL;

    uint32_t base_r = 0x07, base_g = 0x07, base_b = 0x0A;
    uint32_t glow_r1 = 74u, glow_g1 = 8u,  glow_b1 = 24u;
    uint32_t glow_r2 = 56u, glow_g2 = 6u,  glow_b2 = 18u;
    if (g_theme == THEME_CYAN) {
        glow_r1 = 12u; glow_g1 = 48u; glow_b1 = 74u;
        glow_r2 = 10u; glow_g2 = 36u; glow_b2 = 58u;
    } else if (g_theme == THEME_EMERALD) {
        glow_r1 = 10u; glow_g1 = 56u; glow_b1 = 40u;
        glow_r2 = 8u;  glow_g2 = 40u; glow_b2 = 30u;
    }

    for (int y = 0; y < g_height; y++) {
        uint32_t *row = g_wallpaper_buf + (uint64_t)y * (uint64_t)g_width;
        int64_t dy1 = (int64_t)(y - c1y);
        int64_t dy2 = (int64_t)(y - c2y);
        int64_t dy3 = (int64_t)(y - c3y);
        uint32_t vig = (uint32_t)((y * 4) / g_height);

        for (int x = 0; x < g_width; x++) {
            int64_t dx1 = (int64_t)(x - c1x);
            int64_t dx2 = (int64_t)(x - c2x);
            int64_t dx3 = (int64_t)(x - c3x);

            uint32_t w1 = glow_weight(dx1 * dx1 + dy1 * dy1, r1);
            uint32_t w2 = glow_weight(dx2 * dx2 + dy2 * dy2, r2);
            uint32_t w3 = glow_weight(dx3 * dx3 + dy3 * dy3, r3);

            uint32_t r = base_r + vig + ((w1 * glow_r1) >> 10) + ((w2 * glow_r2) >> 10) + ((w3 * 13u) >> 10);
            uint32_t g = base_g + vig + ((w1 * glow_g1) >> 10) + ((w2 * glow_g2) >> 10) + ((w3 * 19u) >> 10);
            uint32_t b = base_b + vig + ((w1 * glow_b1) >> 10) + ((w2 * glow_b2) >> 10) + ((w3 * 36u) >> 10);

            uint32_t dither = (uint32_t)(((x * 37 + y * 17) & 3) == 0);
            r += dither;
            b += dither;

            if (((x % 40) == 20) && ((y % 40) == 20)) {
                r += 14; g += 14; b += 18;
            }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            row[x] = (r << g_r_shift) | (g << g_g_shift) | (b << g_b_shift);
        }
    }
}

static void build_wallpaper_aurora(void) {
    int c1x = g_width / 4;
    int c1y = g_height / 3;
    int64_t r1 = 680LL * 680LL;

    int c2x = g_width * 3 / 4;
    int c2y = g_height * 2 / 3;
    int64_t r2 = 700LL * 700LL;

    int c3x = g_width / 2;
    int c3y = g_height / 5;
    int64_t r3 = 600LL * 600LL;

    uint32_t ar = (g_accent >> 16) & 0xFF;
    uint32_t ag = (g_accent >> 8) & 0xFF;
    uint32_t ab = g_accent & 0xFF;

    for (int y = 0; y < g_height; y++) {
        uint32_t *row = g_wallpaper_buf + (uint64_t)y * (uint64_t)g_width;
        int64_t dy1 = (int64_t)(y - c1y);
        int64_t dy2 = (int64_t)(y - c2y);
        int64_t dy3 = (int64_t)(y - c3y);

        for (int x = 0; x < g_width; x++) {
            int wave = ((x * 5) / 16 + (y / 4));
            int64_t dx1 = (int64_t)(x - c1x);
            int64_t dx2 = (int64_t)(x - c2x);
            int64_t dx3 = (int64_t)(x - c3x);

            uint32_t w1 = glow_weight(dx1 * dx1 + dy1 * dy1, r1);
            uint32_t w2 = glow_weight(dx2 * dx2 + dy2 * dy2, r2);
            uint32_t w3 = glow_weight(dx3 * dx3 + dy3 * dy3, r3);

            /* Subtle sweeping ribbon intensity using pure integer triangle wave */
            uint32_t band = (uint32_t)((wave & 255) < 128 ? (wave & 127) : (127 - (wave & 127)));
            uint32_t r = 5 + ((w1 * 18u) >> 10) + ((w2 * ar) >> 12) + ((w3 * 36u) >> 10) + (band >> 5);
            uint32_t g = 7 + ((w1 * 56u) >> 10) + ((w2 * ag) >> 12) + ((w3 * 16u) >> 10) + (band >> 5);
            uint32_t b = 12 + ((w1 * 78u) >> 10) + ((w2 * ab) >> 12) + ((w3 * 64u) >> 10) + (band >> 4);

            uint32_t dither = (uint32_t)(((x * 29 + y * 13) & 3) == 0);
            r += dither; g += dither; b += dither;
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            row[x] = (r << g_r_shift) | (g << g_g_shift) | (b << g_b_shift);
        }
    }
}

static void build_wallpaper_grid(void) {
    uint32_t ar = (g_accent >> 16) & 0xFF;
    uint32_t ag = (g_accent >> 8) & 0xFF;
    uint32_t ab = g_accent & 0xFF;
    int horizon = g_height * 46 / 100;
    int cx = g_width / 2;

    for (int y = 0; y < g_height; y++) {
        uint32_t *row = g_wallpaper_buf + (uint64_t)y * (uint64_t)g_width;
        int dist_h = (y >= horizon) ? (y - horizon) : (horizon - y);
        uint32_t hglow = (dist_h < 180) ? (uint32_t)(((180 - dist_h) * (180 - dist_h)) / 620) : 0;

        for (int x = 0; x < g_width; x++) {
            uint32_t r = 6 + ((hglow * ar) >> 9);
            uint32_t g = 7 + ((hglow * ag) >> 9);
            uint32_t b = 11 + ((hglow * ab) >> 9);

            if (y == horizon) {
                r += ar / 2;
                g += ag / 2;
                b += ab / 2;
            } else if (y > horizon) {
                int dy = y - horizon;
                /* Perspective horizontal rows */
                int hmod = (12000 / (dy + 12)) & 31;
                /* Perspective radial rays */
                int dx = x - cx;
                int proj = (dx * 160) / (dy + 22);
                int vmod = (proj < 0 ? -proj : proj) % 64;
                if (hmod < 2 || vmod < 2) {
                    uint32_t strength = (uint32_t)(dy * 120 / (g_height - horizon + 1) + 20);
                    r += (ar * strength) >> 9;
                    g += (ag * strength) >> 9;
                    b += (ab * strength) >> 9;
                }
            } else {
                /* Minimal crisp star dots in upper sky */
                if ((((x * 73 + y * 191) ^ (x * y)) & 2047) == 0) {
                    r += 90; g += 90; b += 105;
                }
            }

            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            row[x] = (r << g_r_shift) | (g << g_g_shift) | (b << g_b_shift);
        }
    }
}

static void build_wallpaper_carbon(void) {
    uint32_t ar = (g_accent >> 16) & 0xFF;
    uint32_t ag = (g_accent >> 8) & 0xFF;
    uint32_t ab = g_accent & 0xFF;
    int64_t maxd = (int64_t)(g_width / 2) * (g_width / 2) + (int64_t)(g_height / 2) * (g_height / 2);

    for (int y = 0; y < g_height; y++) {
        uint32_t *row = g_wallpaper_buf + (uint64_t)y * (uint64_t)g_width;
        int64_t dy = (int64_t)(y - g_height / 2);
        for (int x = 0; x < g_width; x++) {
            int64_t dx = (int64_t)(x - g_width / 2);
            uint32_t vig = glow_weight(dx * dx + dy * dy, maxd);
            /* Subtle brushed carbon weave pattern */
            int weave = ((x + y) & 3) == 0 ? 3 : (((x - y) & 3) == 0 ? 1 : 0);
            uint32_t r = 10 + (vig >> 7) + (uint32_t)weave;
            uint32_t g = 10 + (vig >> 7) + (uint32_t)weave;
            uint32_t b = 13 + (vig >> 6) + (uint32_t)weave;
            if (y > g_height - 90 && x > g_width - 280) {
                uint32_t t = (uint32_t)(((y - (g_height - 90)) * (x - (g_width - 280))) >> 10);
                r += (ar * t) >> 9;
                g += (ag * t) >> 9;
                b += (ab * t) >> 9;
            }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            row[x] = (r << g_r_shift) | (g << g_g_shift) | (b << g_b_shift);
        }
    }
}

static void build_wallpaper(void) {
    if (!g_wallpaper_buf) return;
    switch (g_wallpaper) {
        case WP_MIDNIGHT_AURORA: build_wallpaper_aurora(); break;
        case WP_CYBER_GRID:      build_wallpaper_grid();   break;
        case WP_DEEP_CARBON:     build_wallpaper_carbon(); break;
        default:                 build_wallpaper_glow();   break;
    }
}

void gfx_set_wallpaper(og_wallpaper_t wp) {
    if (wp < WP_OBSIDIAN_GLOW || wp > WP_DEEP_CARBON) wp = WP_OBSIDIAN_GLOW;
    g_wallpaper = wp;
    if (g_wallpaper_buf) {
        build_wallpaper();
    }
}

void gfx_set_theme(og_theme_t theme) {
    g_theme = theme;
    if (theme == THEME_CYAN) {
        g_accent      = 0x38BDF8;
        g_accent_glow = 0x67D0FF;
        g_accent_soft = 0x0C2230;
    } else if (theme == THEME_EMERALD) {
        g_accent      = 0x34D399;
        g_accent_glow = 0x5CE5B3;
        g_accent_soft = 0x0D241E;
    } else {
        g_theme       = THEME_CRIMSON;
        g_accent      = OG_CRIMSON;
        g_accent_glow = OG_CRIMSON_GLOW;
        g_accent_soft = OG_CRIMSON_SOFT;
    }
    if (g_wallpaper_buf) {
        build_wallpaper();
    }
}

int gfx_init(struct limine_framebuffer *fb) {
    if (g_backbuf && g_wallpaper_buf) {
        return 0;
    }
    if (!fb || !fb->address || fb->bpp != 32) {
        return -1;
    }

    g_fb          = fb;
    g_width       = (int)fb->width;
    g_height      = (int)fb->height;
    g_pixel_count = (uint64_t)g_width * (uint64_t)g_height;
    g_r_shift     = fb->red_mask_shift;
    g_g_shift     = fb->green_mask_shift;
    g_b_shift     = fb->blue_mask_shift;

    uint64_t bytes = g_pixel_count * sizeof(uint32_t);
    g_alloc_pages  = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;

    void *bb_phys = pmm_alloc_pages((size_t)g_alloc_pages);
    void *wp_phys = pmm_alloc_pages((size_t)g_alloc_pages);
    if (!bb_phys || !wp_phys) {
        if (bb_phys) {
            for (uint64_t p = 0; p < g_alloc_pages; p++) {
                pmm_free_page((void *)((uint64_t)bb_phys + p * PAGE_SIZE));
            }
        }
        if (wp_phys) {
            for (uint64_t p = 0; p < g_alloc_pages; p++) {
                pmm_free_page((void *)((uint64_t)wp_phys + p * PAGE_SIZE));
            }
        }
        return -1;
    }

    uint64_t hhdm   = pmm_get_hhdm_offset();
    g_backbuf       = (uint32_t *)((uint64_t)bb_phys + hhdm);
    g_wallpaper_buf = (uint32_t *)((uint64_t)wp_phys + hhdm);

    build_wallpaper();
    hardening_fb_wc_audit((uint64_t)fb->address, (uint64_t)fb->pitch * (uint64_t)fb->height);
    gfx_reset_clip();
    gfx_damage_reset();
    return 0;
}

int gfx_width(void)  { return g_width; }
int gfx_height(void) { return g_height; }

void gfx_begin_frame(void) {
    if (!g_backbuf || !g_wallpaper_buf) {
        return;
    }
    fast_copy_u32(g_backbuf, g_wallpaper_buf, g_pixel_count);
}

void gfx_begin_frame_rect(int x, int y, int w, int h) {
    if (!g_backbuf || !g_wallpaper_buf || w <= 0 || h <= 0) return;
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > g_width) ? g_width : (x + w);
    int y1 = (y + h > g_height) ? g_height : (y + h);
    int rw = x1 - x0;
    if (rw <= 0 || y1 <= y0) return;
    for (int py = y0; py < y1; py++) {
        uint64_t off = (uint64_t)py * (uint64_t)g_width + (uint64_t)x0;
        fast_copy_u32(g_backbuf + off, g_wallpaper_buf + off, (uint64_t)rw);
    }
}

void gfx_damage_reset(void) {
    g_damage_count = 0;
}

void gfx_damage_add(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > g_width) ? g_width : (x + w);
    int y1 = (y + h > g_height) ? g_height : (y + h);
    if (x1 <= x0 || y1 <= y0) return;

    if (g_damage_count >= MAX_DAMAGE) {
        /* Collapse to full screen if damage list overflows */
        g_damage[0].x = 0; g_damage[0].y = 0;
        g_damage[0].w = g_width; g_damage[0].h = g_height;
        g_damage_count = 1;
        return;
    }

    g_damage[g_damage_count].x = x0;
    g_damage[g_damage_count].y = y0;
    g_damage[g_damage_count].w = x1 - x0;
    g_damage[g_damage_count].h = y1 - y0;
    g_damage_count++;
}

void gfx_damage_merge(void) {
    /* Coalesce overlapping or near-adjacent rects (within 8 px gap) */
    int changed = 1;
    while (changed) {
        changed = 0;
        for (int i = 0; i < g_damage_count; i++) {
            for (int j = i + 1; j < g_damage_count; j++) {
                int ax0 = g_damage[i].x, ay0 = g_damage[i].y;
                int ax1 = ax0 + g_damage[i].w, ay1 = ay0 + g_damage[i].h;
                int bx0 = g_damage[j].x, by0 = g_damage[j].y;
                int bx1 = bx0 + g_damage[j].w, by1 = by0 + g_damage[j].h;

                if (ax0 <= bx1 + 8 && bx0 <= ax1 + 8 &&
                    ay0 <= by1 + 8 && by0 <= ay1 + 8) {
                    int ux0 = (ax0 < bx0) ? ax0 : bx0;
                    int uy0 = (ay0 < by0) ? ay0 : by0;
                    int ux1 = (ax1 > bx1) ? ax1 : bx1;
                    int uy1 = (ay1 > by1) ? ay1 : by1;
                    g_damage[i].x = ux0; g_damage[i].y = uy0;
                    g_damage[i].w = ux1 - ux0; g_damage[i].h = uy1 - uy0;
                    g_damage[j] = g_damage[g_damage_count - 1];
                    g_damage_count--;
                    changed = 1;
                    break;
                }
            }
            if (changed) break;
        }
    }
}

int gfx_damage_count(void) { return g_damage_count; }

int gfx_damage_get(int idx, gfx_rect_i_t *out) {
    if (idx < 0 || idx >= g_damage_count || !out) return 0;
    *out = g_damage[idx];
    return 1;
}

uint64_t gfx_present_damage(void) {
    uint64_t total_px = 0;
    for (int i = 0; i < g_damage_count; i++) {
        gfx_present_rect(g_damage[i].x, g_damage[i].y, g_damage[i].w, g_damage[i].h);
        total_px += (uint64_t)g_damage[i].w * (uint64_t)g_damage[i].h;
    }
    return total_px;
}

void gfx_present(void) {
    if (!g_fb || !g_backbuf) {
        return;
    }

    uint64_t vram_stride = g_fb->pitch / 4;
    uint32_t *vram = (uint32_t *)g_fb->address;

    if (vram_stride == (uint64_t)g_width) {
        fast_memcpy_bytes(vram, g_backbuf, g_pixel_count * 4ULL);
    } else {
        uint64_t row_bytes = (uint64_t)g_width * 4ULL;
        for (int y = 0; y < g_height; y++) {
            fast_memcpy_bytes(vram + (uint64_t)y * vram_stride,
                              g_backbuf + (uint64_t)y * (uint64_t)g_width,
                              row_bytes);
        }
    }
}

void gfx_present_rect(int x, int y, int w, int h) {
    if (!g_fb || !g_backbuf || w <= 0 || h <= 0) {
        return;
    }
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > g_width) ? g_width : (x + w);
    int y1 = (y + h > g_height) ? g_height : (y + h);
    int rw = x1 - x0;
    if (rw <= 0 || y1 <= y0) return;

    uint64_t vram_stride = g_fb->pitch / 4;
    uint32_t *vram = (uint32_t *)g_fb->address;
    uint64_t span_bytes = (uint64_t)rw * 4ULL;
    for (int py = y0; py < y1; py++) {
        uint32_t *src = g_backbuf + (uint64_t)py * (uint64_t)g_width + (uint64_t)x0;
        uint32_t *dst = vram + (uint64_t)py * vram_stride + (uint64_t)x0;
        fast_memcpy_bytes(dst, src, span_bytes);
    }
}

void gfx_cursor_invalidate(void) {
    g_cur_saved = 0;
}

void gfx_cursor_restore_cached(int present_vram) {
    if (!g_cur_saved || !g_backbuf) return;
    for (int row = 0; row < 16; row++) {
        int py = g_cur_y + row;
        if (py < 0 || py >= g_height) continue;
        uint32_t *dst = g_backbuf + (uint64_t)py * (uint64_t)g_width;
        for (int col = 0; col < 12; col++) {
            int px = g_cur_x + col;
            if (px < 0 || px >= g_width) continue;
            dst[px] = g_cur_bg[row * 12 + col];
        }
    }
    if (present_vram) {
        gfx_present_rect(g_cur_x, g_cur_y, 12, 16);
    }
    g_cur_saved = 0;
}

void gfx_cursor_draw_cached(int x, int y) {
    if (!g_backbuf) return;
    g_cur_x = x;
    g_cur_y = y;
    for (int row = 0; row < 16; row++) {
        int py = y + row;
        for (int col = 0; col < 12; col++) {
            int px = x + col;
            if (py >= 0 && py < g_height && px >= 0 && px < g_width) {
                g_cur_bg[row * 12 + col] = g_backbuf[(uint64_t)py * (uint64_t)g_width + (uint64_t)px];
            } else {
                g_cur_bg[row * 12 + col] = 0;
            }
        }
    }
    g_cur_saved = 1;
    gfx_draw_cursor(x, y);
}

void gfx_pixel(int x, int y, uint32_t rgb) {
    if (!g_backbuf || x < clip_x0() || y < clip_y0() || x >= clip_x1() || y >= clip_y1()) {
        return;
    }
    g_backbuf[(uint64_t)y * (uint64_t)g_width + (uint64_t)x] = pack_rgb(rgb);
}

void gfx_alpha_blend(int x, int y, uint32_t rgb, uint8_t alpha) {
    if (!g_backbuf || x < clip_x0() || y < clip_y0() || x >= clip_x1() || y >= clip_y1()) {
        return;
    }
    uint64_t idx = (uint64_t)y * (uint64_t)g_width + (uint64_t)x;
    g_backbuf[idx] = blend_native(g_backbuf[idx], rgb, alpha);
}

void gfx_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!g_backbuf || w <= 0 || h <= 0) {
        return;
    }
    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    int x0 = (x < cx0) ? cx0 : x;
    int y0 = (y < cy0) ? cy0 : y;
    int x1 = (x + w > cx1) ? cx1 : (x + w);
    int y1 = (y + h > cy1) ? cy1 : (y + h);
    uint32_t native = pack_rgb(rgb);

    for (int py = y0; py < y1; py++) {
        uint32_t *row = g_backbuf + (uint64_t)py * (uint64_t)g_width;
        for (int px = x0; px < x1; px++) {
            row[px] = native;
        }
    }
}

void gfx_rect_alpha(int x, int y, int w, int h, uint32_t rgb, uint8_t alpha) {
    if (!g_backbuf || w <= 0 || h <= 0 || alpha == 0) {
        return;
    }
    if (alpha == 255) {
        gfx_rect(x, y, w, h, rgb);
        return;
    }

    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    int x0 = (x < cx0) ? cx0 : x;
    int y0 = (y < cy0) ? cy0 : y;
    int x1 = (x + w > cx1) ? cx1 : (x + w);
    int y1 = (y + h > cy1) ? cy1 : (y + h);

    for (int py = y0; py < y1; py++) {
        uint32_t *row = g_backbuf + (uint64_t)py * (uint64_t)g_width;
        for (int px = x0; px < x1; px++) {
            row[px] = blend_native(row[px], rgb, alpha);
        }
    }
}

void gfx_rect_outline(int x, int y, int w, int h, uint32_t rgb) {
    if (w <= 0 || h <= 0) {
        return;
    }
    gfx_rect(x, y, w, 1, rgb);
    gfx_rect(x, y + h - 1, w, 1, rgb);
    gfx_rect(x, y, 1, h, rgb);
    gfx_rect(x + w - 1, y, 1, h, rgb);
}

/* Fast separable 2-pass box blur for genuine frosted-glass translucency */
void gfx_blur_rect(int x, int y, int w, int h, int radius) {
    if (!g_backbuf || w <= 0 || h <= 0 || radius <= 0) {
        return;
    }
    if (radius > 8) {
        radius = 8;
    }

    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    int x0 = (x < cx0) ? cx0 : x;
    int y0 = (y < cy0) ? cy0 : y;
    int x1 = (x + w > cx1) ? cx1 : (x + w);
    int y1 = (y + h > cy1) ? cy1 : (y + h);
    int bw = x1 - x0;
    int bh = y1 - y0;
    if (bw <= 0 || bh <= 0 || bw > 1600 || bh > 1600) {
        return;
    }

    uint32_t win = (uint32_t)(radius * 2 + 1);
    uint32_t recip = (65536u + (win >> 1)) / win; /* Zero-division inner loop! */

    /* Horizontal pass (sliding window running sum = O(1) per pixel!) */
    for (int py = y0; py < y1; py++) {
        uint32_t *row = g_backbuf + (uint64_t)py * (uint64_t)g_width + x0;
        uint32_t sr = 0, sg = 0, sb = 0;

        for (int k = -radius; k <= radius; k++) {
            int ix = (k < 0) ? 0 : ((k >= bw) ? (bw - 1) : k);
            uint32_t p = row[ix];
            sr += (p >> g_r_shift) & 0xFF;
            sg += (p >> g_g_shift) & 0xFF;
            sb += (p >> g_b_shift) & 0xFF;
        }

        for (int px = 0; px < bw; px++) {
            g_blur_line[px] = (((sr * recip) >> 16) << g_r_shift) |
                              (((sg * recip) >> 16) << g_g_shift) |
                              (((sb * recip) >> 16) << g_b_shift);

            int rem = px - radius;
            int add = px + radius + 1;
            if (rem < 0) rem = 0;
            if (add >= bw) add = bw - 1;
            uint32_t pr = row[rem];
            uint32_t pa = row[add];
            sr += ((pa >> g_r_shift) & 0xFF) - ((pr >> g_r_shift) & 0xFF);
            sg += ((pa >> g_g_shift) & 0xFF) - ((pr >> g_g_shift) & 0xFF);
            sb += ((pa >> g_b_shift) & 0xFF) - ((pr >> g_b_shift) & 0xFF);
        }

        fast_copy_u32(row, g_blur_line, (uint64_t)bw);
    }

    /* Vertical pass */
    for (int px = x0; px < x1; px++) {
        uint32_t sr = 0, sg = 0, sb = 0;

        for (int k = -radius; k <= radius; k++) {
            int iy = (k < 0) ? 0 : ((k >= bh) ? (bh - 1) : k);
            uint32_t p = g_backbuf[(uint64_t)(y0 + iy) * (uint64_t)g_width + px];
            sr += (p >> g_r_shift) & 0xFF;
            sg += (p >> g_g_shift) & 0xFF;
            sb += (p >> g_b_shift) & 0xFF;
        }

        for (int py = 0; py < bh; py++) {
            g_blur_line[py] = (((sr * recip) >> 16) << g_r_shift) |
                              (((sg * recip) >> 16) << g_g_shift) |
                              (((sb * recip) >> 16) << g_b_shift);

            int rem = py - radius;
            int add = py + radius + 1;
            if (rem < 0) rem = 0;
            if (add >= bh) add = bh - 1;
            uint32_t pr = g_backbuf[(uint64_t)(y0 + rem) * (uint64_t)g_width + px];
            uint32_t pa = g_backbuf[(uint64_t)(y0 + add) * (uint64_t)g_width + px];
            sr += ((pa >> g_r_shift) & 0xFF) - ((pr >> g_r_shift) & 0xFF);
            sg += ((pa >> g_g_shift) & 0xFF) - ((pr >> g_g_shift) & 0xFF);
            sb += ((pa >> g_b_shift) & 0xFF) - ((pr >> g_b_shift) & 0xFF);
        }

        for (int py = 0; py < bh; py++) {
            g_backbuf[(uint64_t)(y0 + py) * (uint64_t)g_width + px] = g_blur_line[py];
        }
    }
}

/* 4x4 supersampled corner coverage (0..255) for crisp anti-aliased rounded rects */
static uint8_t rounded_corner_alpha(int px, int py, int x, int y, int w, int h, int r) {
    int cx, cy;
    if (px < x + r && py < y + r) {
        cx = x + r;
        cy = y + r;
    } else if (px >= x + w - r && py < y + r) {
        cx = x + w - r - 1;
        cy = y + r;
    } else if (px < x + r && py >= y + h - r) {
        cx = x + r;
        cy = y + h - r - 1;
    } else if (px >= x + w - r && py >= y + h - r) {
        cx = x + w - r - 1;
        cy = y + h - r - 1;
    } else {
        return 255;
    }

    int hits = 0;
    int r2 = r * r * 16; /* 4x scale squared */
    int ox = (px - cx) * 4;
    int oy = (py - cy) * 4;
    for (int sy = 0; sy < 4; sy++) {
        int dy = oy + sy - 1;
        for (int sx = 0; sx < 4; sx++) {
            int dx = ox + sx - 1;
            if (dx * dx + dy * dy <= r2) {
                hits++;
            }
        }
    }
    return (uint8_t)((hits * 255) / 16);
}

void gfx_shadow_rounded(int x, int y, int w, int h, int radius, int spread, uint8_t max_alpha) {
    (void)radius;
    if (spread <= 0 || max_alpha == 0) {
        return;
    }
    /* Fast outer-band soft drop shadow (NEVER wastes cycles blending behind opaque window interior!) */
    int sy = y + 4;
    for (int s = 1; s <= spread; s++) {
        uint8_t a = (uint8_t)(((spread - s + 1) * max_alpha) / (spread * 2 + 2));
        if (a == 0) continue;
        /* Bottom strip */
        gfx_rect_alpha(x - s + 3, sy + h + s - 4, w + s * 2 - 6, 1, 0x020204, a);
        /* Top strip */
        gfx_rect_alpha(x - s + 3, y - s, w + s * 2 - 6, 1, 0x020204, (uint8_t)(a >> 1));
        /* Left strip */
        gfx_rect_alpha(x - s, y + 2, 1, h + s, 0x020204, a);
        /* Right strip */
        gfx_rect_alpha(x + w + s - 1, y + 2, 1, h + s, 0x020204, a);
    }
}

void gfx_rounded_rect(int x, int y, int w, int h, int radius, uint32_t rgb, uint8_t alpha) {
    if (!g_backbuf || w <= 0 || h <= 0 || alpha == 0) {
        return;
    }
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;

    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    int x0 = (x < cx0) ? cx0 : x;
    int y0 = (y < cy0) ? cy0 : y;
    int x1 = (x + w > cx1) ? cx1 : (x + w);
    int y1 = (y + h > cy1) ? cy1 : (y + h);

    for (int py = y0; py < y1; py++) {
        int in_mid_y = (py >= y + radius && py < y + h - radius);
        uint32_t *row = g_backbuf + (uint64_t)py * (uint64_t)g_width;

        if (in_mid_y || radius <= 0) {
            for (int px = x0; px < x1; px++) {
                row[px] = blend_native(row[px], rgb, alpha);
            }
        } else {
            for (int px = x0; px < x1; px++) {
                uint8_t cov = rounded_corner_alpha(px, py, x, y, w, h, radius);
                if (cov == 255) {
                    row[px] = blend_native(row[px], rgb, alpha);
                } else if (cov > 0) {
                    uint8_t a = (uint8_t)(((uint32_t)cov * alpha) / 255u);
                    row[px] = blend_native(row[px], rgb, a);
                }
            }
        }
    }
}

void gfx_rounded_outline(int x, int y, int w, int h, int radius, uint32_t rgb) {
    if (w <= 2 || h <= 2) {
        return;
    }
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;

    gfx_rect(x + radius, y, w - 2 * radius, 1, rgb);
    gfx_rect(x + radius, y + h - 1, w - 2 * radius, 1, rgb);
    gfx_rect(x, y + radius, 1, h - 2 * radius, rgb);
    gfx_rect(x + w - 1, y + radius, 1, h - 2 * radius, rgb);

    /* Anti-aliased quarter-circle corner arcs */
    int outer_r2 = radius * radius;
    int inner_r2 = (radius - 1) * (radius - 1);
    int mid_r2   = outer_r2 + inner_r2;
    int span     = (outer_r2 - inner_r2) / 2 + 1;

    for (int dy = 0; dy <= radius; dy++) {
        for (int dx = 0; dx <= radius; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 >= inner_r2 - span && d2 <= outer_r2 + span) {
                int diff = d2 - mid_r2 / 2;
                if (diff < 0) diff = -diff;
                if (diff > span) continue;
                uint8_t a = (uint8_t)(255 - (diff * 200) / (span + 1));
                gfx_alpha_blend(x + radius - dx,         y + radius - dy,         rgb, a);
                gfx_alpha_blend(x + w - 1 - radius + dx, y + radius - dy,         rgb, a);
                gfx_alpha_blend(x + radius - dx,         y + h - 1 - radius + dy, rgb, a);
                gfx_alpha_blend(x + w - 1 - radius + dx, y + h - 1 - radius + dy, rgb, a);
            }
        }
    }
}

void gfx_circle_aa(int cx, int cy, int r, uint32_t rgb, uint8_t alpha) {
    if (r <= 0 || alpha == 0) {
        return;
    }
    int r2 = r * r * 16;
    for (int dy = -r - 1; dy <= r + 1; dy++) {
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            int hits = 0;
            for (int sy = 0; sy < 4; sy++) {
                int suby = dy * 4 + sy - 1;
                for (int sx = 0; sx < 4; sx++) {
                    int subx = dx * 4 + sx - 1;
                    if (subx * subx + suby * suby <= r2) {
                        hits++;
                    }
                }
            }
            if (hits > 0) {
                uint8_t a = (uint8_t)(((uint32_t)hits * alpha) / 16u);
                gfx_alpha_blend(cx + dx, cy + dy, rgb, a);
            }
        }
    }
}

void gfx_line(int x0, int y0, int x1, int y1, uint32_t rgb) {
    int dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 >= y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        gfx_pixel(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void gfx_line_aa(int x0, int y0, int x1, int y1, uint32_t rgb) {
    /* Smooth 2px-halo anti-aliased line */
    int dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 >= y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        gfx_pixel(x0, y0, rgb);
        gfx_alpha_blend(x0 + 1, y0, rgb, 64);
        gfx_alpha_blend(x0, y0 + 1, rgb, 64);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

/* --------------------------------------------------------------------------
 * Anti-Aliased FreeType Bitmap Font Rendering
 * -------------------------------------------------------------------------- */

static void draw_aa_glyph(int x, int y, char c, uint32_t rgb, const aa_font_t *font) {
    if (c < 0x20 || c > 0x7E) {
        c = '?';
    }
    const aa_glyph_t *g = &font->glyphs[(uint8_t)c - 0x20];
    if (g->width == 0 || g->height == 0) {
        return;
    }

    const uint8_t *src = font->atlas + g->offset;
    int gx = x + g->x_off;
    int gy = y + g->y_off;

    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    for (int row = 0; row < g->height; row++) {
        int py = gy + row;
        if (py < cy0 || py >= cy1) {
            continue;
        }
        uint32_t *dst_row = g_backbuf + (uint64_t)py * (uint64_t)g_width;
        const uint8_t *alpha_row = src + row * g->width;

        for (int col = 0; col < g->width; col++) {
            uint8_t a = alpha_row[col];
            if (a == 0) {
                continue;
            }
            int px = gx + col;
            if (px < cx0 || px >= cx1) {
                continue;
            }
            dst_row[px] = blend_native(dst_row[px], rgb, a);
        }
    }
}

int gfx_text_measure(const char *str, const aa_font_t *font) {
    if (!str || !font) {
        return 0;
    }
    int w = 0;
    while (*str) {
        char c = *str++;
        if (c < 0x20 || c > 0x7E) {
            c = '?';
        }
        w += font->glyphs[(uint8_t)c - 0x20].advance;
    }
    return w;
}

void gfx_text(int x, int y, const char *str, uint32_t rgb, const aa_font_t *font) {
    if (!g_backbuf || !str || !font) {
        return;
    }
    int cx = x;
    int cy = y;
    while (*str) {
        char c = *str++;
        if (c == '\n') {
            cx = x;
            cy += font->line_height;
            continue;
        }
        if (c < 0x20 || c > 0x7E) {
            c = '?';
        }
        draw_aa_glyph(cx, cy, c, rgb, font);
        cx += font->glyphs[(uint8_t)c - 0x20].advance;
    }
}

void gfx_text_clipped(int x, int y, int max_px, const char *str, uint32_t rgb, const aa_font_t *font) {
    if (!g_backbuf || !str || !font || max_px <= 0) {
        return;
    }
    int cx = x;
    while (*str) {
        char c = *str++;
        if (c < 0x20 || c > 0x7E) {
            c = '?';
        }
        int adv = font->glyphs[(uint8_t)c - 0x20].advance;
        if (cx - x + adv > max_px) {
            break;
        }
        draw_aa_glyph(cx, y, c, rgb, font);
        cx += adv;
    }
}

void gfx_text_dec(int x, int y, uint64_t value, uint32_t rgb, const aa_font_t *font) {
    char buf[21];
    int i = 0;
    if (value == 0) {
        gfx_text(x, y, "0", rgb, font);
        return;
    }
    while (value > 0) {
        buf[i++] = (char)('0' + (value % 10));
        value /= 10;
    }
    char out[21];
    int k = 0;
    while (i > 0) {
        out[k++] = buf[--i];
    }
    out[k] = '\0';
    gfx_text(x, y, out, rgb, font);
}

void gfx_text_hex(int x, int y, uint64_t value, uint32_t rgb, const aa_font_t *font) {
    static const char hex[] = "0123456789ABCDEF";
    char buf[19];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 16; i++) {
        buf[2 + i] = hex[(value >> (60 - i * 4)) & 0xF];
    }
    buf[18] = '\0';
    gfx_text(x, y, buf, rgb, font);
}

/* Compatibility wrappers routed through anti-aliased fonts */
void gfx_draw_char(int x, int y, char c, uint32_t rgb, int scale) {
    const aa_font_t *f = (scale >= 2) ? &g_font_display : &g_font_mono;
    draw_aa_glyph(x, y, c, rgb, f);
}

void gfx_draw_string(int x, int y, const char *str, uint32_t rgb, int scale) {
    const aa_font_t *f = (scale >= 2) ? &g_font_display : &g_font_mono;
    gfx_text(x, y, str, rgb, f);
}

void gfx_draw_dec(int x, int y, uint64_t value, uint32_t rgb, int scale) {
    const aa_font_t *f = (scale >= 2) ? &g_font_display : &g_font_mono;
    gfx_text_dec(x, y, value, rgb, f);
}

void gfx_draw_hex(int x, int y, uint64_t value, uint32_t rgb, int scale) {
    const aa_font_t *f = (scale >= 2) ? &g_font_display : &g_font_mono;
    gfx_text_hex(x, y, value, rgb, f);
}

/* 12x16 arrow cursor with crisp dark edge + crimson tip */
void gfx_draw_cursor(int x, int y) {
    static const char *const cursor[16] = {
        "31          ",
        "331         ",
        "3221        ",
        "12221       ",
        "122221      ",
        "1222221     ",
        "12222221    ",
        "122222221   ",
        "1222222221  ",
        "12222111111 ",
        "122121      ",
        "121 121     ",
        "11  121     ",
        "1    121    ",
        "     111    ",
        "            ",
    };

    for (int row = 0; row < 16; row++) {
        for (int col = 0; col < 12; col++) {
            char ch = cursor[row][col];
            if (ch == '1') {
                gfx_pixel(x + col, y + row, 0x050507);
            } else if (ch == '2') {
                gfx_pixel(x + col, y + row, OG_TEXT);
            } else if (ch == '3') {
                gfx_pixel(x + col, y + row, g_accent_glow);
            }
        }
    }
}
