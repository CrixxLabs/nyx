#include "compositor.h"
#include "pmm.h"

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

static og_theme_t g_theme       = THEME_CRIMSON;
static uint32_t   g_accent      = OG_CRIMSON;
static uint32_t   g_accent_glow = OG_CRIMSON_GLOW;
static uint32_t   g_accent_soft = OG_CRIMSON_SOFT;

uint32_t og_accent(void)      { return g_accent; }
uint32_t og_accent_glow(void) { return g_accent_glow; }
uint32_t og_accent_soft(void) { return g_accent_soft; }
og_theme_t gfx_get_theme(void) { return g_theme; }

const char *gfx_theme_name(og_theme_t theme) {
    switch (theme) {
        case THEME_CYAN:    return "cyan";
        case THEME_EMERALD: return "emerald";
        default:            return "crimson";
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
    uint32_t rr  = (sr * alpha + dr * inv) / 255u;
    uint32_t rg  = (sg * alpha + dg * inv) / 255u;
    uint32_t rb  = (sb * alpha + db * inv) / 255u;

    return (rr << g_r_shift) | (rg << g_g_shift) | (rb << g_b_shift);
}

static void fast_copy_u32(uint32_t *dst, const uint32_t *src, uint64_t count) {
    uint64_t qwords = count / 2;
    uint64_t *d64 = (uint64_t *)dst;
    const uint64_t *s64 = (const uint64_t *)src;
    for (uint64_t i = 0; i < qwords; i++) {
        d64[i] = s64[i];
    }
    if (count & 1) {
        dst[count - 1] = src[count - 1];
    }
}

/* Smooth quadratic falloff helper (0..1024) using pure integer math */
static uint32_t glow_weight(int64_t dist2, int64_t radius2) {
    if (dist2 >= radius2) {
        return 0;
    }
    uint32_t t = (uint32_t)(((radius2 - dist2) * 1024LL) / radius2);
    return (t * t) >> 10; /* Smooth quadratic curve (0..1024) */
}

static void build_wallpaper(void) {
    /* Atmospheric Obsidian-to-Crimson ambient mesh gradient:
     *   Base:  #07070A
     *   Lobe1: soft crimson (#4A0C19) radiating from lower-left
     *   Lobe2: deep crimson (#380812) radiating from upper-right
     *   Lobe3: cool slate (#141A2A) mid-center depth glow
     *   Subtle fine dot matrix (40px spacing) */
    int c1x = g_width / 6;
    int c1y = g_height - g_height / 6;
    int64_t r1 = 640LL * 640LL;

    int c2x = g_width - g_width / 7;
    int c2y = g_height / 5;
    int64_t r2 = 620LL * 620LL;

    int c3x = g_width / 2 + 80;
    int c3y = g_height / 2 - 40;
    int64_t r3 = 720LL * 720LL;

    uint32_t base_r = 0x07;
    uint32_t base_g = 0x07;
    uint32_t base_b = 0x0A;

    uint32_t glow_r1 = 68u, glow_g1 = 8u,  glow_b1 = 22u;
    uint32_t glow_r2 = 52u, glow_g2 = 6u,  glow_b2 = 16u;
    if (g_theme == THEME_CYAN) {
        glow_r1 = 12u; glow_g1 = 44u; glow_b1 = 68u;
        glow_r2 = 10u; glow_g2 = 34u; glow_b2 = 54u;
    } else if (g_theme == THEME_EMERALD) {
        glow_r1 = 10u; glow_g1 = 52u; glow_b1 = 38u;
        glow_r2 = 8u;  glow_g2 = 38u; glow_b2 = 28u;
    }

    for (int y = 0; y < g_height; y++) {
        uint32_t *row = g_wallpaper_buf + (uint64_t)y * (uint64_t)g_width;
        int64_t dy1 = (int64_t)(y - c1y);
        int64_t dy2 = (int64_t)(y - c2y);
        int64_t dy3 = (int64_t)(y - c3y);

        /* Subtle vertical vignette gradient */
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

            /* Ultra-subtle deterministic micro-dither to prevent 8-bit gradient banding */
            uint32_t dither = (uint32_t)(((x * 37 + y * 17) & 3) == 0);
            r += dither;
            b += dither;

            /* Subtle Nothing-OS architectural dot grid every 40 px */
            if (((x % 40) == 20) && ((y % 40) == 20)) {
                r += 14;
                g += 14;
                b += 18;
            }

            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            row[x] = (r << g_r_shift) | (g << g_g_shift) | (b << g_b_shift);
        }
    }

    /* Subtle diagonal crimson light hairline accent across lower-right corner */
    for (int i = 0; i < 220; i++) {
        int px = g_width - 280 + i;
        int py = g_height - 1;
        (void)py;
        (void)px;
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

void gfx_present(void) {
    if (!g_fb || !g_backbuf) {
        return;
    }

    uint64_t vram_stride = g_fb->pitch / 4;
    uint32_t *vram = (uint32_t *)g_fb->address;

    if (vram_stride == (uint64_t)g_width) {
        fast_copy_u32(vram, g_backbuf, g_pixel_count);
    } else {
        for (int y = 0; y < g_height; y++) {
            fast_copy_u32(vram + (uint64_t)y * vram_stride,
                          g_backbuf + (uint64_t)y * (uint64_t)g_width,
                          (uint64_t)g_width);
        }
    }
}

void gfx_pixel(int x, int y, uint32_t rgb) {
    if (!g_backbuf || x < 0 || y < 0 || x >= g_width || y >= g_height) {
        return;
    }
    g_backbuf[(uint64_t)y * (uint64_t)g_width + (uint64_t)x] = pack_rgb(rgb);
}

void gfx_alpha_blend(int x, int y, uint32_t rgb, uint8_t alpha) {
    if (!g_backbuf || x < 0 || y < 0 || x >= g_width || y >= g_height) {
        return;
    }
    uint64_t idx = (uint64_t)y * (uint64_t)g_width + (uint64_t)x;
    g_backbuf[idx] = blend_native(g_backbuf[idx], rgb, alpha);
}

void gfx_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!g_backbuf || w <= 0 || h <= 0) {
        return;
    }
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > g_width) ? g_width : (x + w);
    int y1 = (y + h > g_height) ? g_height : (y + h);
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

    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > g_width) ? g_width : (x + w);
    int y1 = (y + h > g_height) ? g_height : (y + h);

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

    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > g_width) ? g_width : (x + w);
    int y1 = (y + h > g_height) ? g_height : (y + h);
    int bw = x1 - x0;
    int bh = y1 - y0;
    if (bw <= 0 || bh <= 0 || bw > 1600 || bh > 1600) {
        return;
    }

    uint32_t win = (uint32_t)(radius * 2 + 1);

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
            g_blur_line[px] = ((sr / win) << g_r_shift) |
                              ((sg / win) << g_g_shift) |
                              ((sb / win) << g_b_shift);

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

        for (int px = 0; px < bw; px++) {
            row[px] = g_blur_line[px];
        }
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
            g_blur_line[py] = ((sr / win) << g_r_shift) |
                              ((sg / win) << g_g_shift) |
                              ((sb / win) << g_b_shift);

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
    if (spread <= 0 || max_alpha == 0) {
        return;
    }
    /* Multi-pass soft concentric rounded shadow */
    for (int s = spread; s >= 1; s -= 2) {
        uint8_t a = (uint8_t)(((spread - s + 1) * max_alpha) / (spread * 3 + 1));
        if (a > 0) {
            gfx_rounded_rect(x - s, y - s + 3, w + s * 2, h + s * 2, radius + s, 0x020204, a);
        }
    }
}

void gfx_rounded_rect(int x, int y, int w, int h, int radius, uint32_t rgb, uint8_t alpha) {
    if (!g_backbuf || w <= 0 || h <= 0 || alpha == 0) {
        return;
    }
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;

    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > g_width) ? g_width : (x + w);
    int y1 = (y + h > g_height) ? g_height : (y + h);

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

    for (int row = 0; row < g->height; row++) {
        int py = gy + row;
        if (py < 0 || py >= g_height) {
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
            if (px < 0 || px >= g_width) {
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
