#include "compositor.h"
#include "pmm.h"
#include "hardening.h"

#define MAX_DAMAGE        16
#define PANEL_CACHE_MAX_W 680
#define PANEL_CACHE_MAX_H 460

static struct limine_framebuffer *g_fb            = NULL;
static uint32_t                  *g_backbuf       = NULL;
static uint32_t                  *g_wallpaper_buf = NULL;
static uint32_t                  *g_wp_blur_q     = NULL; /* Quarter-res pre-blurred wallpaper */
static int                        g_qw            = 0;
static int                        g_qh            = 0;
static uint32_t                   g_blur_line[1600];
static int                        g_width         = 0;
static int                        g_height        = 0;
static uint64_t                   g_pixel_count   = 0;
static uint64_t                   g_alloc_pages   = 0;

static uint8_t g_r_shift = 16;
static uint8_t g_g_shift = 8;
static uint8_t g_b_shift = 0;

static og_theme_t     g_theme          = THEME_BLUE;
static og_style_t     g_style          = STYLE_LIGHT_GLASS;
static og_wallpaper_t g_wallpaper      = WP_LIQUID_SKY;
static og_glass_t     g_glass          = GLASS_BALANCED;
static og_corner_t    g_corner         = CORNER_STANDARD;

static uint32_t       g_accent         = 0x2563EB;
static uint32_t       g_accent_glow    = 0x3B82F6;
static uint32_t       g_accent_soft    = 0x0C2230;
static uint32_t       g_accent_soft_ui = 0xDCEAFE;

static uint32_t *g_panel_cache = NULL;
static int       g_pc_w = 0, g_pc_h = 0;

static int      g_cur_saved = 0;
static int      g_cur_x     = 0;
static int      g_cur_y     = 0;
static uint32_t g_cur_bg[12 * 16];

static int g_clip_on = 0;
static int g_clip_x0 = 0, g_clip_y0 = 0, g_clip_x1 = 0, g_clip_y1 = 0;

static gfx_rect_i_t g_damage[MAX_DAMAGE];
static int          g_damage_count = 0;

/* --------------------------------------------------------------------------
 * Theme / Style / Wallpaper / Glass Tokens
 * -------------------------------------------------------------------------- */

og_theme_t     gfx_get_theme(void)           { return g_theme; }
og_style_t     gfx_get_style(void)           { return g_style; }
int            gfx_is_light(void)            { return (g_style == STYLE_LIGHT_GLASS); }
og_wallpaper_t gfx_get_wallpaper(void)       { return g_wallpaper; }
og_glass_t     gfx_get_glass_intensity(void) { return g_glass; }
og_corner_t    gfx_get_corner_style(void)    { return g_corner; }

uint32_t og_accent(void)         { return g_accent; }
uint32_t og_accent_glow(void)    { return g_accent_glow; }
uint32_t og_accent_soft(void)    { return g_accent_soft; }
uint32_t og_accent_soft_ui(void) { return g_accent_soft_ui; }

uint32_t og_chrome_bg(void)     { return gfx_is_light() ? 0xF7F9FE : 0x141720; }
uint32_t og_glass_bg(void)      { return gfx_is_light() ? 0xF4F7FD : 0x161A24; }
uint32_t og_window_bg(void)     { return gfx_is_light() ? 0xFFFFFF : 0x12151E; }
uint32_t og_pane_bg(void)       { return gfx_is_light() ? 0xF3F5FA : 0x0C0F16; }
uint32_t og_tile_bg(void)       { return gfx_is_light() ? 0xFFFFFF : 0x1A1E2A; }
uint32_t og_tile_hover(void)    { return gfx_is_light() ? 0xEDF3FE : 0x252B3B; }
uint32_t og_border_col(void)    { return gfx_is_light() ? 0xD3DCEB : 0x293040; }
uint32_t og_border_strong(void) { return gfx_is_light() ? 0xBAC7DD : 0x3A4358; }
uint32_t og_ink(void)           { return gfx_is_light() ? 0x141824 : 0xF2F5FA; }
uint32_t og_ink_muted(void)     { return gfx_is_light() ? 0x525D73 : 0x94A0B8; }
uint32_t og_ink_dim(void)       { return gfx_is_light() ? 0x7A869E : 0x616D84; }

const char *gfx_style_name(og_style_t style) {
    return (style == STYLE_DARK_OBSIDIAN) ? "dark" : "light";
}

uint32_t gfx_theme_swatch(og_theme_t theme) {
    switch (theme) {
        case THEME_INDIGO:  return 0x4F46E5;
        case THEME_PURPLE:  return 0x7C3AED;
        case THEME_PINK:    return 0xE11D48;
        case THEME_TEAL:    return 0x0D9488;
        case THEME_EMERALD: return 0x059669;
        default:            return 0x2563EB;
    }
}

const char *gfx_theme_name(og_theme_t theme) {
    switch (theme) {
        case THEME_INDIGO:  return "indigo";
        case THEME_PURPLE:  return "purple";
        case THEME_PINK:    return "pink";
        case THEME_TEAL:    return "teal";
        case THEME_EMERALD: return "emerald";
        default:            return "blue";
    }
}

const char *gfx_theme_label(og_theme_t theme) {
    switch (theme) {
        case THEME_INDIGO:  return "Indigo";
        case THEME_PURPLE:  return "Purple";
        case THEME_PINK:    return "Pink";
        case THEME_TEAL:    return "Teal";
        case THEME_EMERALD: return "Emerald";
        default:            return "Blue";
    }
}

const char *gfx_wallpaper_name(og_wallpaper_t wp) {
    switch (wp) {
        case WP_SEQUOIA_DUSK:     return "dusk";
        case WP_OBSIDIAN_AURORA:  return "aurora";
        case WP_SAGE_GLASS:       return "sage";
        case WP_GRAPHITE_MINIMAL: return "graphite";
        default:                  return "sky";
    }
}

const char *gfx_wallpaper_label(og_wallpaper_t wp) {
    switch (wp) {
        case WP_SEQUOIA_DUSK:     return "Sequoia Dusk";
        case WP_OBSIDIAN_AURORA:  return "Obsidian Aurora";
        case WP_SAGE_GLASS:       return "Sage Glass";
        case WP_GRAPHITE_MINIMAL: return "Graphite Minimal";
        default:                  return "Liquid Sky";
    }
}

void gfx_set_glass_intensity(og_glass_t g) {
    if (g < GLASS_SUBTLE || g > GLASS_FROSTED) g = GLASS_BALANCED;
    g_glass = g;
}

uint8_t gfx_glass_alpha(uint8_t balanced_alpha) {
    int a = (int)balanced_alpha;
    if (g_glass == GLASS_SUBTLE)  a -= 48;
    if (g_glass == GLASS_FROSTED) a += 34;
    if (a < 80)  a = 80;
    if (a > 242) a = 242;
    return (uint8_t)a;
}

void gfx_set_corner_style(og_corner_t c) {
    if (c < CORNER_COMPACT || c > CORNER_ROUND) c = CORNER_STANDARD;
    g_corner = c;
}

int gfx_radius(int base_r) {
    int r = base_r;
    if (g_corner == CORNER_COMPACT) r = (base_r * 2) / 3;
    else if (g_corner == CORNER_ROUND) r = (base_r * 4) / 3;
    if (r < 2) r = 2;
    return r;
}

/* --------------------------------------------------------------------------
 * Low-Level Pixel & Fast Memory Helpers (ZERO VRAM reads)
 * -------------------------------------------------------------------------- */

static inline uint32_t pack_rgb(uint32_t rgb) {
    uint32_t r = (rgb >> 16) & 0xFF;
    uint32_t g = (rgb >> 8) & 0xFF;
    uint32_t b = rgb & 0xFF;
    return (r << g_r_shift) | (g << g_g_shift) | (b << g_b_shift);
}

static inline uint32_t blend_native(uint32_t dst_native, uint32_t src_rgb, uint8_t alpha) {
    if (alpha == 255) return pack_rgb(src_rgb);
    if (alpha == 0)   return dst_native;
    uint32_t dr = (dst_native >> g_r_shift) & 0xFF;
    uint32_t dg = (dst_native >> g_g_shift) & 0xFF;
    uint32_t db = (dst_native >> g_b_shift) & 0xFF;
    uint32_t sr = (src_rgb >> 16) & 0xFF;
    uint32_t sg = (src_rgb >> 8) & 0xFF;
    uint32_t sb = src_rgb & 0xFF;
    uint32_t inv = 255u - alpha;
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
    if (count & 1ULL) *dst = *src;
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

/* --------------------------------------------------------------------------
 * 5 Rich Procedural Wallpapers + Cached Quarter-Res Blurred Backdrop
 * -------------------------------------------------------------------------- */

static uint32_t glow_weight(int64_t dist2, int64_t radius2) {
    if (dist2 >= radius2) return 0;
    uint32_t t = (uint32_t)(((radius2 - dist2) * 1024LL) / radius2);
    return (t * t) >> 10;
}

static inline uint32_t mix_c(uint32_t a, uint32_t b, uint32_t w) {
    /* w in 0..1024 */
    uint32_t inv = 1024u - w;
    return (a * inv + b * w) >> 10;
}

static uint32_t sample_wallpaper_pixel(og_wallpaper_t wp, int x, int y, int W, int H) {
    if (W <= 0 || H <= 0) return 0;
    int64_t nx = ((int64_t)x * 1000LL) / W; /* 0..1000 normalized */
    int64_t ny = ((int64_t)y * 1000LL) / H;

    uint32_t r = 0, g = 0, b = 0;

    if (wp == WP_LIQUID_SKY) {
        /* Luminous multi-point mesh: deep cerulean, cobalt, pearl, lavender wave */
        uint32_t w1 = glow_weight((nx - 140) * (nx - 140) + (ny - 180) * (ny - 180), 460LL * 460LL);
        uint32_t w2 = glow_weight((nx - 820) * (nx - 820) + (ny - 220) * (ny - 220), 480LL * 480LL);
        uint32_t w3 = glow_weight((nx - 540) * (nx - 540) + (ny - 760) * (ny - 760), 520LL * 520LL);
        uint32_t w4 = glow_weight((nx - 180) * (nx - 180) + (ny - 860) * (ny - 860), 440LL * 440LL);

        /* Smooth sky base */
        r = (uint32_t)(198 - (ny * 78) / 1000);
        g = (uint32_t)(218 - (ny * 54) / 1000);
        b = (uint32_t)(250 - (ny * 22) / 1000);

        /* Deep cerulean + cobalt pools (gives real color shift under glass!) */
        r = mix_c(r, 38u,  (w1 * 3u) >> 2);
        g = mix_c(g, 118u, (w1 * 3u) >> 2);
        b = mix_c(b, 232u, (w1 * 3u) >> 2);

        /* Lavender / indigo crest */
        r = mix_c(r, 156u, (w2 * 3u) >> 2);
        g = mix_c(g, 126u, (w2 * 3u) >> 2);
        b = mix_c(b, 244u, (w2 * 3u) >> 2);

        /* Warm luminous pearl wave */
        r = mix_c(r, 244u, (w3 * 3u) >> 2);
        g = mix_c(g, 240u, (w3 * 3u) >> 2);
        b = mix_c(b, 255u, (w3 * 3u) >> 2);

        /* Soft aqua lower ribbon */
        r = mix_c(r, 72u,  (w4 * 2u) >> 2);
        g = mix_c(g, 184u, (w4 * 2u) >> 2);
        b = mix_c(b, 236u, (w4 * 2u) >> 2);

        /* Sculpted glass wave ridge */
        int64_t wave = 500 + (nx * 35) / 100 - ((nx - 500) * (nx - 500)) / 900;
        int64_t dw = ny - wave;
        if (dw < 0) dw = -dw;
        if (dw < 90) {
            uint32_t shine = (uint32_t)((90 - dw) * 2 / 3);
            r += shine; g += shine; b += shine;
        }
    } else if (wp == WP_SEQUOIA_DUSK) {
        /* Twilight indigo, warm coral horizon, violet mist */
        uint32_t w1 = glow_weight((nx - 500) * (nx - 500) + (ny - 620) * (ny - 620), 540LL * 540LL);
        uint32_t w2 = glow_weight((nx - 200) * (nx - 200) + (ny - 200) * (ny - 200), 480LL * 480LL);
        uint32_t w3 = glow_weight((nx - 850) * (nx - 850) + (ny - 340) * (ny - 340), 460LL * 460LL);

        r = (uint32_t)(34 + (ny * 95) / 1000);
        g = (uint32_t)(24 + (ny * 40) / 1000);
        b = (uint32_t)(72 + (ny * 30) / 1000);

        r = mix_c(r, 246u, (w1 * 3u) >> 2);
        g = mix_c(g, 118u, (w1 * 3u) >> 2);
        b = mix_c(b, 92u,  (w1 * 3u) >> 2);

        r = mix_c(r, 112u, w2 >> 1);
        g = mix_c(g, 62u,  w2 >> 1);
        b = mix_c(b, 198u, w2 >> 1);

        r = mix_c(r, 212u, w3 >> 1);
        g = mix_c(g, 92u,  w3 >> 1);
        b = mix_c(b, 168u, w3 >> 1);
    } else if (wp == WP_OBSIDIAN_AURORA) {
        /* Deep midnight slate with vivid teal, sapphire & emerald aurora ribbons */
        uint32_t w1 = glow_weight((nx - 240) * (nx - 240) + (ny - 320) * (ny - 320), 480LL * 480LL);
        uint32_t w2 = glow_weight((nx - 740) * (nx - 740) + (ny - 420) * (ny - 420), 500LL * 500LL);
        uint32_t w3 = glow_weight((nx - 480) * (nx - 480) + (ny - 780) * (ny - 780), 460LL * 460LL);

        r = 7; g = 12; b = 24;
        r = mix_c(r, 20u,  w1);
        g = mix_c(g, 184u, (w1 * 3u) >> 2);
        b = mix_c(b, 166u, (w1 * 3u) >> 2);

        r = mix_c(r, 37u,  w2 >> 1);
        g = mix_c(g, 99u,  (w2 * 3u) >> 2);
        b = mix_c(b, 235u, (w2 * 3u) >> 2);

        r = mix_c(r, 16u,  w3 >> 1);
        g = mix_c(g, 185u, w3 >> 1);
        b = mix_c(b, 129u, w3 >> 1);
    } else if (wp == WP_SAGE_GLASS) {
        /* Botanical emerald, warm cream & slate-green depth */
        uint32_t w1 = glow_weight((nx - 220) * (nx - 220) + (ny - 720) * (ny - 720), 520LL * 520LL);
        uint32_t w2 = glow_weight((nx - 800) * (nx - 800) + (ny - 200) * (ny - 200), 500LL * 500LL);
        uint32_t w3 = glow_weight((nx - 480) * (nx - 480) + (ny - 420) * (ny - 420), 440LL * 440LL);

        r = (uint32_t)(210 - (ny * 80) / 1000);
        g = (uint32_t)(228 - (ny * 54) / 1000);
        b = (uint32_t)(214 - (ny * 68) / 1000);

        r = mix_c(r, 16u,  (w1 * 3u) >> 2);
        g = mix_c(g, 122u, (w1 * 3u) >> 2);
        b = mix_c(b, 92u,  (w1 * 3u) >> 2);

        r = mix_c(r, 250u, w2 >> 1);
        g = mix_c(g, 240u, w2 >> 1);
        b = mix_c(b, 206u, w2 >> 1);

        r = mix_c(r, 42u,  w3 >> 2);
        g = mix_c(g, 168u, w3 >> 2);
        b = mix_c(b, 132u, w3 >> 2);
    } else {
        /* Graphite Minimal: refined silver-charcoal studio gradient + specular arc */
        uint32_t w1 = glow_weight((nx - 500) * (nx - 500) + (ny - 220) * (ny - 220), 580LL * 580LL);
        uint32_t base = (uint32_t)(52 - (ny * 28) / 1000);
        r = base; g = base + 2; b = base + 8;
        r = mix_c(r, 148u, (w1 * 3u) >> 2);
        g = mix_c(g, 156u, (w1 * 3u) >> 2);
        b = mix_c(b, 174u, (w1 * 3u) >> 2);

        int64_t arc = (nx - 500) * (nx - 500) / 1600 + 360;
        int64_t da = ny - arc; if (da < 0) da = -da;
        if (da < 40) {
            uint32_t sp = (uint32_t)(40 - da) >> 1;
            r += sp; g += sp; b += sp;
        }
    }

    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (r << 16) | (g << 8) | b;
}

static void build_quarter_blur_cache(void) {
    if (!g_wallpaper_buf || !g_wp_blur_q || g_qw <= 0 || g_qh <= 0) return;

    /* 1. Box-downsample 4x4 from full wallpaper -> quarter-res buffer */
    for (int qy = 0; qy < g_qh; qy++) {
        for (int qx = 0; qx < g_qw; qx++) {
            uint32_t sr = 0, sg = 0, sb = 0;
            for (int dy = 0; dy < 4; dy++) {
                int sy = qy * 4 + dy;
                if (sy >= g_height) sy = g_height - 1;
                const uint32_t *row = g_wallpaper_buf + (uint64_t)sy * (uint64_t)g_width;
                for (int dx = 0; dx < 4; dx++) {
                    int sx = qx * 4 + dx;
                    if (sx >= g_width) sx = g_width - 1;
                    uint32_t p = row[sx];
                    sr += (p >> g_r_shift) & 0xFF;
                    sg += (p >> g_g_shift) & 0xFF;
                    sb += (p >> g_b_shift) & 0xFF;
                }
            }
            g_wp_blur_q[qy * g_qw + qx] = ((sr >> 4) << g_r_shift) |
                                          ((sg >> 4) << g_g_shift) |
                                          ((sb >> 4) << g_b_shift);
        }
    }

    /* 2. Soft 2-pass blur on tiny quarter-res buffer (executes in < 0.5 ms total!) */
    int rad = 4;
    uint32_t win = (uint32_t)(rad * 2 + 1);
    uint32_t rec = (65536u + (win >> 1)) / win;
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < g_qh; y++) {
            uint32_t *row = g_wp_blur_q + y * g_qw;
            uint32_t sr = 0, sg = 0, sb = 0;
            for (int k = -rad; k <= rad; k++) {
                int ix = (k < 0) ? 0 : (k >= g_qw ? g_qw - 1 : k);
                uint32_t p = row[ix];
                sr += (p >> g_r_shift) & 0xFF;
                sg += (p >> g_g_shift) & 0xFF;
                sb += (p >> g_b_shift) & 0xFF;
            }
            for (int x = 0; x < g_qw; x++) {
                g_blur_line[x] = (((sr * rec) >> 16) << g_r_shift) |
                                 (((sg * rec) >> 16) << g_g_shift) |
                                 (((sb * rec) >> 16) << g_b_shift);
                int rem = x - rad; if (rem < 0) rem = 0;
                int add = x + rad + 1; if (add >= g_qw) add = g_qw - 1;
                uint32_t pr = row[rem], pa = row[add];
                sr += ((pa >> g_r_shift) & 0xFF) - ((pr >> g_r_shift) & 0xFF);
                sg += ((pa >> g_g_shift) & 0xFF) - ((pr >> g_g_shift) & 0xFF);
                sb += ((pa >> g_b_shift) & 0xFF) - ((pr >> g_b_shift) & 0xFF);
            }
            fast_copy_u32(row, g_blur_line, (uint64_t)g_qw);
        }
        for (int x = 0; x < g_qw; x++) {
            uint32_t sr = 0, sg = 0, sb = 0;
            for (int k = -rad; k <= rad; k++) {
                int iy = (k < 0) ? 0 : (k >= g_qh ? g_qh - 1 : k);
                uint32_t p = g_wp_blur_q[iy * g_qw + x];
                sr += (p >> g_r_shift) & 0xFF;
                sg += (p >> g_g_shift) & 0xFF;
                sb += (p >> g_b_shift) & 0xFF;
            }
            for (int y = 0; y < g_qh; y++) {
                g_blur_line[y] = (((sr * rec) >> 16) << g_r_shift) |
                                 (((sg * rec) >> 16) << g_g_shift) |
                                 (((sb * rec) >> 16) << g_b_shift);
                int rem = y - rad; if (rem < 0) rem = 0;
                int add = y + rad + 1; if (add >= g_qh) add = g_qh - 1;
                uint32_t pr = g_wp_blur_q[rem * g_qw + x], pa = g_wp_blur_q[add * g_qw + x];
                sr += ((pa >> g_r_shift) & 0xFF) - ((pr >> g_r_shift) & 0xFF);
                sg += ((pa >> g_g_shift) & 0xFF) - ((pr >> g_g_shift) & 0xFF);
                sb += ((pa >> g_b_shift) & 0xFF) - ((pr >> g_b_shift) & 0xFF);
            }
            for (int y = 0; y < g_qh; y++) {
                g_wp_blur_q[y * g_qw + x] = g_blur_line[y];
            }
        }
    }
}

static void build_wallpaper(void) {
    if (!g_wallpaper_buf) return;
    for (int y = 0; y < g_height; y++) {
        uint32_t *row = g_wallpaper_buf + (uint64_t)y * (uint64_t)g_width;
        for (int x = 0; x < g_width; x++) {
            row[x] = pack_rgb(sample_wallpaper_pixel(g_wallpaper, x, y, g_width, g_height));
        }
    }
    build_quarter_blur_cache();
}

void gfx_draw_wallpaper_thumb(int x, int y, int w, int h, og_wallpaper_t wp) {
    if (!g_backbuf || w <= 0 || h <= 0) return;
    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    for (int py = 0; py < h; py++) {
        int dy = y + py;
        if (dy < cy0 || dy >= cy1) continue;
        uint32_t *row = g_backbuf + (uint64_t)dy * (uint64_t)g_width;
        for (int px = 0; px < w; px++) {
            int dx = x + px;
            if (dx < cx0 || dx >= cx1) continue;
            row[dx] = pack_rgb(sample_wallpaper_pixel(wp, px, py, w, h));
        }
    }
}

void gfx_set_wallpaper(og_wallpaper_t wp) {
    if (wp < WP_LIQUID_SKY || wp > WP_GRAPHITE_MINIMAL) wp = WP_LIQUID_SKY;
    g_wallpaper = wp;
    if (g_wallpaper_buf) build_wallpaper();
}

void gfx_set_style(og_style_t style) {
    g_style = (style == STYLE_DARK_OBSIDIAN) ? STYLE_DARK_OBSIDIAN : STYLE_LIGHT_GLASS;
    gfx_set_theme(g_theme);
}

void gfx_set_theme(og_theme_t theme) {
    if (theme < THEME_BLUE || theme > THEME_EMERALD) theme = THEME_BLUE;
    g_theme = theme;
    switch (theme) {
        case THEME_INDIGO:
            g_accent         = gfx_is_light() ? 0x4F46E5 : 0x818CF8;
            g_accent_glow    = gfx_is_light() ? 0x6366F1 : 0xA5B4FC;
            g_accent_soft    = 0x1E1B4B;
            g_accent_soft_ui = gfx_is_light() ? 0xE0E7FF : 0x1E1B4B;
            break;
        case THEME_PURPLE:
            g_accent         = gfx_is_light() ? 0x7C3AED : 0xA78BFA;
            g_accent_glow    = gfx_is_light() ? 0x8B5CF6 : 0xC4B5FD;
            g_accent_soft    = 0x2E1065;
            g_accent_soft_ui = gfx_is_light() ? 0xEDE9FE : 0x2E1065;
            break;
        case THEME_PINK:
            g_accent         = gfx_is_light() ? 0xE11D48 : 0xFB7185;
            g_accent_glow    = gfx_is_light() ? 0xF43F5E : 0xFDA4AF;
            g_accent_soft    = 0x3B0E1D;
            g_accent_soft_ui = gfx_is_light() ? 0xFFE4E6 : 0x3B0E1D;
            break;
        case THEME_TEAL:
            g_accent         = gfx_is_light() ? 0x0D9488 : 0x2DD4BF;
            g_accent_glow    = gfx_is_light() ? 0x14B8A6 : 0x5EEAD4;
            g_accent_soft    = 0x0B2E2B;
            g_accent_soft_ui = gfx_is_light() ? 0xCCFBF1 : 0x0B2E2B;
            break;
        case THEME_EMERALD:
            g_accent         = gfx_is_light() ? 0x059669 : 0x34D399;
            g_accent_glow    = gfx_is_light() ? 0x10B981 : 0x6EE7B7;
            g_accent_soft    = 0x0D241E;
            g_accent_soft_ui = gfx_is_light() ? 0xD1FAE5 : 0x0D241E;
            break;
        default:
            g_accent         = gfx_is_light() ? 0x2563EB : 0x38BDF8;
            g_accent_glow    = gfx_is_light() ? 0x3B82F6 : 0x7DD3FC;
            g_accent_soft    = 0x0C2230;
            g_accent_soft_ui = gfx_is_light() ? 0xDBEAFE : 0x0C2230;
            break;
    }
}

/* --------------------------------------------------------------------------
 * Initialization, Damage Queue, Panel Cache & VRAM Presentation
 * -------------------------------------------------------------------------- */

int gfx_init(struct limine_framebuffer *fb) {
    if (g_backbuf && g_wallpaper_buf) return 0;
    if (!fb || !fb->address || fb->bpp != 32) return -1;

    g_fb          = fb;
    g_width       = (int)fb->width;
    g_height      = (int)fb->height;
    g_qw          = (g_width + 3) / 4;
    g_qh          = (g_height + 3) / 4;
    g_pixel_count = (uint64_t)g_width * (uint64_t)g_height;
    g_r_shift     = fb->red_mask_shift;
    g_g_shift     = fb->green_mask_shift;
    g_b_shift     = fb->blue_mask_shift;

    uint64_t bytes = g_pixel_count * sizeof(uint32_t);
    g_alloc_pages  = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;

    void *bb_phys = pmm_alloc_pages((size_t)g_alloc_pages);
    void *wp_phys = pmm_alloc_pages((size_t)g_alloc_pages);
    if (!bb_phys || !wp_phys) return -1;

    uint64_t hhdm   = pmm_get_hhdm_offset();
    g_backbuf       = (uint32_t *)((uint64_t)bb_phys + hhdm);
    g_wallpaper_buf = (uint32_t *)((uint64_t)wp_phys + hhdm);

    size_t qb_pages = ((size_t)g_qw * (size_t)g_qh * 4U + PAGE_SIZE - 1) / PAGE_SIZE;
    void *qb_phys = pmm_alloc_pages(qb_pages);
    if (qb_phys) g_wp_blur_q = (uint32_t *)((uint64_t)qb_phys + hhdm);

    size_t pc_pages = ((size_t)PANEL_CACHE_MAX_W * (size_t)PANEL_CACHE_MAX_H * 4U + PAGE_SIZE - 1) / PAGE_SIZE;
    void *pc_phys = pmm_alloc_pages(pc_pages);
    if (pc_phys) g_panel_cache = (uint32_t *)((uint64_t)pc_phys + hhdm);

    build_wallpaper();
    hardening_fb_wc_audit((uint64_t)fb->address, (uint64_t)fb->pitch * (uint64_t)fb->height);
    gfx_reset_clip();
    gfx_damage_reset();
    return 0;
}

int gfx_width(void)  { return g_width; }
int gfx_height(void) { return g_height; }

void gfx_begin_frame(void) {
    if (!g_backbuf || !g_wallpaper_buf) return;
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

void gfx_damage_reset(void) { g_damage_count = 0; }

void gfx_damage_add(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > g_width) ? g_width : (x + w);
    int y1 = (y + h > g_height) ? g_height : (y + h);
    if (x1 <= x0 || y1 <= y0) return;
    if (g_damage_count >= MAX_DAMAGE) {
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
    if (!g_fb || !g_backbuf) return;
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
    if (!g_fb || !g_backbuf || w <= 0 || h <= 0) return;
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
        fast_memcpy_bytes(vram + (uint64_t)py * vram_stride + (uint64_t)x0,
                          g_backbuf + (uint64_t)py * (uint64_t)g_width + (uint64_t)x0,
                          span_bytes);
    }
}

void gfx_cursor_invalidate(void) { g_cur_saved = 0; }

int gfx_save_panel_cache(int x, int y, int w, int h) {
    if (!g_backbuf || !g_panel_cache || w <= 0 || h <= 0) return -1;
    if (w > PANEL_CACHE_MAX_W || h > PANEL_CACHE_MAX_H) return -1;
    if (x < 0 || y < 0 || x + w > g_width || y + h > g_height) return -1;
    g_pc_w = w; g_pc_h = h;
    for (int row = 0; row < h; row++) {
        fast_copy_u32(g_panel_cache + (uint64_t)row * (uint64_t)w,
                      g_backbuf + (uint64_t)(y + row) * (uint64_t)g_width + (uint64_t)x,
                      (uint64_t)w);
    }
    return 0;
}

void gfx_restore_panel_cache(int x, int y, int w, int h) {
    if (!g_backbuf || !g_panel_cache || w != g_pc_w || h != g_pc_h) return;
    if (x < 0 || y < 0 || x + w > g_width || y + h > g_height) return;
    for (int row = 0; row < h; row++) {
        fast_copy_u32(g_backbuf + (uint64_t)(y + row) * (uint64_t)g_width + (uint64_t)x,
                      g_panel_cache + (uint64_t)row * (uint64_t)w,
                      (uint64_t)w);
    }
}

void gfx_restore_panel_cache_rect(int px, int py, int pw, int ph,
                                  int rx, int ry, int rw, int rh) {
    if (!g_backbuf || !g_panel_cache || pw != g_pc_w || ph != g_pc_h) return;
    int x0 = (rx < px) ? px : rx;
    int y0 = (ry < py) ? py : ry;
    int x1 = (rx + rw > px + pw) ? (px + pw) : (rx + rw);
    int y1 = (ry + rh > py + ph) ? (py + ph) : (ry + rh);
    int cw = x1 - x0;
    if (cw <= 0 || y1 <= y0) return;
    for (int y = y0; y < y1; y++) {
        fast_copy_u32(g_backbuf + (uint64_t)y * (uint64_t)g_width + (uint64_t)x0,
                      g_panel_cache + (uint64_t)(y - py) * (uint64_t)pw + (uint64_t)(x0 - px),
                      (uint64_t)cw);
    }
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
    if (present_vram) gfx_present_rect(g_cur_x, g_cur_y, 12, 16);
    g_cur_saved = 0;
}

void gfx_cursor_draw_cached(int x, int y) {
    if (!g_backbuf) return;
    g_cur_x = x; g_cur_y = y;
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

/* --------------------------------------------------------------------------
 * Core Primitives + Pre-Blurred Frosted Glass (ZERO per-frame blur cost!)
 * -------------------------------------------------------------------------- */

static uint8_t rounded_corner_alpha(int px, int py, int x, int y, int w, int h, int r) {
    int cx, cy;
    if (px < x + r && py < y + r)               { cx = x + r;         cy = y + r; }
    else if (px >= x + w - r && py < y + r)     { cx = x + w - r - 1; cy = y + r; }
    else if (px < x + r && py >= y + h - r)     { cx = x + r;         cy = y + h - r - 1; }
    else if (px >= x + w - r && py >= y + h - r){ cx = x + w - r - 1; cy = y + h - r - 1; }
    else return 255;

    int hits = 0, r2 = r * r * 16;
    int ox = (px - cx) * 4, oy = (py - cy) * 4;
    for (int sy = 0; sy < 4; sy++) {
        int dy = oy + sy - 1;
        for (int sx = 0; sx < 4; sx++) {
            int dx = ox + sx - 1;
            if (dx * dx + dy * dy <= r2) hits++;
        }
    }
    return (uint8_t)((hits * 255) / 16);
}

void gfx_frosted_rect(int x, int y, int w, int h, int radius, uint32_t tint_rgb, uint8_t tint_alpha) {
    if (!g_backbuf || w <= 0 || h <= 0) return;
    if (!g_wp_blur_q) {
        gfx_rounded_rect(x, y, w, h, radius, tint_rgb, tint_alpha);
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
        const uint32_t *qrow = g_wp_blur_q + (py >> 2) * g_qw;

        if (in_mid_y || radius <= 0) {
            for (int px = x0; px < x1; px++) {
                row[px] = blend_native(qrow[px >> 2], tint_rgb, tint_alpha);
            }
        } else {
            for (int px = x0; px < x1; px++) {
                uint8_t cov = rounded_corner_alpha(px, py, x, y, w, h, radius);
                if (cov == 255) {
                    row[px] = blend_native(qrow[px >> 2], tint_rgb, tint_alpha);
                } else if (cov > 0) {
                    uint32_t frosted = blend_native(qrow[px >> 2], tint_rgb, tint_alpha);
                    uint32_t fr = (frosted >> g_r_shift) & 0xFF;
                    uint32_t fg = (frosted >> g_g_shift) & 0xFF;
                    uint32_t fb = (frosted >> g_b_shift) & 0xFF;
                    uint32_t dr = (row[px] >> g_r_shift) & 0xFF;
                    uint32_t dg = (row[px] >> g_g_shift) & 0xFF;
                    uint32_t db = (row[px] >> g_b_shift) & 0xFF;
                    uint32_t inv = 255u - cov;
                    row[px] = (((fr * cov + dr * inv + 128u) >> 8) << g_r_shift) |
                              (((fg * cov + dg * inv + 128u) >> 8) << g_g_shift) |
                              (((fb * cov + db * inv + 128u) >> 8) << g_b_shift);
                }
            }
        }
    }
}

void gfx_frosted_backdrop_fullscreen(uint32_t tint_rgb, uint8_t tint_alpha) {
    if (!g_backbuf || !g_wp_blur_q) {
        gfx_rect_alpha(0, 0, g_width, g_height, tint_rgb, tint_alpha);
        return;
    }
    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    for (int py = cy0; py < cy1; py++) {
        uint32_t *row = g_backbuf + (uint64_t)py * (uint64_t)g_width;
        const uint32_t *qrow = g_wp_blur_q + (py >> 2) * g_qw;
        for (int px = cx0; px < cx1; px++) {
            row[px] = blend_native(qrow[px >> 2], tint_rgb, tint_alpha);
        }
    }
}

void gfx_pixel(int x, int y, uint32_t rgb) {
    if (!g_backbuf || x < clip_x0() || y < clip_y0() || x >= clip_x1() || y >= clip_y1()) return;
    g_backbuf[(uint64_t)y * (uint64_t)g_width + (uint64_t)x] = pack_rgb(rgb);
}

void gfx_alpha_blend(int x, int y, uint32_t rgb, uint8_t alpha) {
    if (!g_backbuf || x < clip_x0() || y < clip_y0() || x >= clip_x1() || y >= clip_y1()) return;
    uint64_t idx = (uint64_t)y * (uint64_t)g_width + (uint64_t)x;
    g_backbuf[idx] = blend_native(g_backbuf[idx], rgb, alpha);
}

void gfx_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!g_backbuf || w <= 0 || h <= 0) return;
    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    int x0 = (x < cx0) ? cx0 : x, y0 = (y < cy0) ? cy0 : y;
    int x1 = (x + w > cx1) ? cx1 : (x + w), y1 = (y + h > cy1) ? cy1 : (y + h);
    uint32_t native = pack_rgb(rgb);
    for (int py = y0; py < y1; py++) {
        uint32_t *row = g_backbuf + (uint64_t)py * (uint64_t)g_width;
        for (int px = x0; px < x1; px++) row[px] = native;
    }
}

void gfx_rect_alpha(int x, int y, int w, int h, uint32_t rgb, uint8_t alpha) {
    if (!g_backbuf || w <= 0 || h <= 0 || alpha == 0) return;
    if (alpha == 255) { gfx_rect(x, y, w, h, rgb); return; }
    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    int x0 = (x < cx0) ? cx0 : x, y0 = (y < cy0) ? cy0 : y;
    int x1 = (x + w > cx1) ? cx1 : (x + w), y1 = (y + h > cy1) ? cy1 : (y + h);
    for (int py = y0; py < y1; py++) {
        uint32_t *row = g_backbuf + (uint64_t)py * (uint64_t)g_width;
        for (int px = x0; px < x1; px++) row[px] = blend_native(row[px], rgb, alpha);
    }
}

void gfx_rect_outline(int x, int y, int w, int h, uint32_t rgb) {
    if (w <= 0 || h <= 0) return;
    gfx_rect(x, y, w, 1, rgb);
    gfx_rect(x, y + h - 1, w, 1, rgb);
    gfx_rect(x, y, 1, h, rgb);
    gfx_rect(x + w - 1, y, 1, h, rgb);
}

void gfx_blur_rect(int x, int y, int w, int h, int radius) {
    if (!g_backbuf || w <= 0 || h <= 0 || radius <= 0) return;
    if (radius > 6) radius = 6;
    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    int x0 = (x < cx0) ? cx0 : x, y0 = (y < cy0) ? cy0 : y;
    int x1 = (x + w > cx1) ? cx1 : (x + w), y1 = (y + h > cy1) ? cy1 : (y + h);
    int bw = x1 - x0, bh = y1 - y0;
    if (bw <= 0 || bh <= 0 || bw > 1600 || bh > 1600) return;

    uint32_t win = (uint32_t)(radius * 2 + 1);
    uint32_t rec = (65536u + (win >> 1)) / win;
    for (int py = y0; py < y1; py++) {
        uint32_t *row = g_backbuf + (uint64_t)py * (uint64_t)g_width + x0;
        uint32_t sr = 0, sg = 0, sb = 0;
        for (int k = -radius; k <= radius; k++) {
            int ix = (k < 0) ? 0 : (k >= bw ? bw - 1 : k);
            uint32_t p = row[ix];
            sr += (p >> g_r_shift) & 0xFF; sg += (p >> g_g_shift) & 0xFF; sb += (p >> g_b_shift) & 0xFF;
        }
        for (int px = 0; px < bw; px++) {
            g_blur_line[px] = (((sr * rec) >> 16) << g_r_shift) |
                              (((sg * rec) >> 16) << g_g_shift) |
                              (((sb * rec) >> 16) << g_b_shift);
            int rem = px - radius; if (rem < 0) rem = 0;
            int add = px + radius + 1; if (add >= bw) add = bw - 1;
            uint32_t pr = row[rem], pa = row[add];
            sr += ((pa >> g_r_shift) & 0xFF) - ((pr >> g_r_shift) & 0xFF);
            sg += ((pa >> g_g_shift) & 0xFF) - ((pr >> g_g_shift) & 0xFF);
            sb += ((pa >> g_b_shift) & 0xFF) - ((pr >> g_b_shift) & 0xFF);
        }
        fast_copy_u32(row, g_blur_line, (uint64_t)bw);
    }
    for (int px = x0; px < x1; px++) {
        uint32_t sr = 0, sg = 0, sb = 0;
        for (int k = -radius; k <= radius; k++) {
            int iy = (k < 0) ? 0 : (k >= bh ? bh - 1 : k);
            uint32_t p = g_backbuf[(uint64_t)(y0 + iy) * (uint64_t)g_width + px];
            sr += (p >> g_r_shift) & 0xFF; sg += (p >> g_g_shift) & 0xFF; sb += (p >> g_b_shift) & 0xFF;
        }
        for (int py = 0; py < bh; py++) {
            g_blur_line[py] = (((sr * rec) >> 16) << g_r_shift) |
                              (((sg * rec) >> 16) << g_g_shift) |
                              (((sb * rec) >> 16) << g_b_shift);
            int rem = py - radius; if (rem < 0) rem = 0;
            int add = py + radius + 1; if (add >= bh) add = bh - 1;
            uint32_t pr = g_backbuf[(uint64_t)(y0 + rem) * (uint64_t)g_width + px];
            uint32_t pa = g_backbuf[(uint64_t)(y0 + add) * (uint64_t)g_width + px];
            sr += ((pa >> g_r_shift) & 0xFF) - ((pr >> g_r_shift) & 0xFF);
            sg += ((pa >> g_g_shift) & 0xFF) - ((pr >> g_g_shift) & 0xFF);
            sb += ((pa >> g_b_shift) & 0xFF) - ((pr >> g_b_shift) & 0xFF);
        }
        for (int py = 0; py < bh; py++) g_backbuf[(uint64_t)(y0 + py) * (uint64_t)g_width + px] = g_blur_line[py];
    }
}

void gfx_shadow_rounded(int x, int y, int w, int h, int radius, int spread, uint8_t max_alpha) {
    if (spread <= 0 || max_alpha == 0) return;
    int r = (radius < 4) ? 4 : radius;
    if (r > w / 3) r = w / 3;
    if (r > h / 3) r = h / 3;
    for (int s = 1; s <= spread; s++) {
        uint8_t a = (uint8_t)(((spread - s + 1) * max_alpha) / (spread * 2 + 4));
        if (a == 0) continue;
        int inset = r + (s >> 1);
        int hspan = w - inset * 2;
        if (hspan > 0) {
            gfx_rect_alpha(x + inset, y + h + s - 1, hspan, 1, 0x050711, a);
            gfx_rect_alpha(x + inset, y - s, hspan, 1, 0x050711, (uint8_t)(a >> 2));
        }
        int vspan = h - r * 2;
        if (vspan > 0) {
            uint8_t sa = (uint8_t)((a * 2) / 3);
            gfx_rect_alpha(x - s, y + r + (s >> 1), 1, vspan, 0x050711, sa);
            gfx_rect_alpha(x + w + s - 1, y + r + (s >> 1), 1, vspan, 0x050711, sa);
        }
    }
}

void gfx_rounded_rect(int x, int y, int w, int h, int radius, uint32_t rgb, uint8_t alpha) {
    if (!g_backbuf || w <= 0 || h <= 0 || alpha == 0) return;
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;
    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    int x0 = (x < cx0) ? cx0 : x, y0 = (y < cy0) ? cy0 : y;
    int x1 = (x + w > cx1) ? cx1 : (x + w), y1 = (y + h > cy1) ? cy1 : (y + h);
    for (int py = y0; py < y1; py++) {
        int in_mid_y = (py >= y + radius && py < y + h - radius);
        uint32_t *row = g_backbuf + (uint64_t)py * (uint64_t)g_width;
        if (in_mid_y || radius <= 0) {
            for (int px = x0; px < x1; px++) row[px] = blend_native(row[px], rgb, alpha);
        } else {
            for (int px = x0; px < x1; px++) {
                uint8_t cov = rounded_corner_alpha(px, py, x, y, w, h, radius);
                if (cov == 255) row[px] = blend_native(row[px], rgb, alpha);
                else if (cov > 0) row[px] = blend_native(row[px], rgb, (uint8_t)(((uint32_t)cov * alpha) >> 8));
            }
        }
    }
}

void gfx_rounded_outline_alpha(int x, int y, int w, int h, int radius, uint32_t rgb, uint8_t alpha) {
    if (w <= 2 || h <= 2 || alpha == 0) return;
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;
    gfx_rect_alpha(x + radius, y, w - 2 * radius, 1, rgb, alpha);
    gfx_rect_alpha(x + radius, y + h - 1, w - 2 * radius, 1, rgb, alpha);
    gfx_rect_alpha(x, y + radius, 1, h - 2 * radius, rgb, alpha);
    gfx_rect_alpha(x + w - 1, y + radius, 1, h - 2 * radius, rgb, alpha);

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
                uint8_t cov = (uint8_t)(255 - (diff * 200) / (span + 1));
                uint8_t a   = (uint8_t)(((uint32_t)cov * alpha) >> 8);
                gfx_alpha_blend(x + radius - dx,         y + radius - dy,         rgb, a);
                gfx_alpha_blend(x + w - 1 - radius + dx, y + radius - dy,         rgb, a);
                gfx_alpha_blend(x + radius - dx,         y + h - 1 - radius + dy, rgb, a);
                gfx_alpha_blend(x + w - 1 - radius + dx, y + h - 1 - radius + dy, rgb, a);
            }
        }
    }
}

void gfx_rounded_outline(int x, int y, int w, int h, int radius, uint32_t rgb) {
    gfx_rounded_outline_alpha(x, y, w, h, radius, rgb, 255);
}

void gfx_circle_aa(int cx, int cy, int r, uint32_t rgb, uint8_t alpha) {
    if (r <= 0 || alpha == 0) return;
    int r2 = r * r * 16;
    for (int dy = -r - 1; dy <= r + 1; dy++) {
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            int hits = 0;
            for (int sy = 0; sy < 4; sy++) {
                int suby = dy * 4 + sy - 1;
                for (int sx = 0; sx < 4; sx++) {
                    int subx = dx * 4 + sx - 1;
                    if (subx * subx + suby * suby <= r2) hits++;
                }
            }
            if (hits > 0) gfx_alpha_blend(cx + dx, cy + dy, rgb, (uint8_t)(((uint32_t)hits * alpha) / 16u));
        }
    }
}

void gfx_line(int x0, int y0, int x1, int y1, uint32_t rgb) {
    int dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1), sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 >= y0) ? (y1 - y0) : (y0 - y1)), sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        gfx_pixel(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void gfx_line_aa(int x0, int y0, int x1, int y1, uint32_t rgb) {
    int dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1), sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 >= y0) ? (y1 - y0) : (y0 - y1)), sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        gfx_pixel(x0, y0, rgb);
        gfx_alpha_blend(x0 + 1, y0, rgb, 64);
        gfx_alpha_blend(x0, y0 + 1, rgb, 64);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* --------------------------------------------------------------------------
 * Anti-Aliased Typography & Cursor
 * -------------------------------------------------------------------------- */

static void draw_aa_glyph(int x, int y, char c, uint32_t rgb, const aa_font_t *font) {
    if (c < 0x20 || c > 0x7E) c = '?';
    const aa_glyph_t *g = &font->glyphs[(uint8_t)c - 0x20];
    if (g->width == 0 || g->height == 0) return;
    const uint8_t *src = font->atlas + g->offset;
    int gx = x + g->x_off, gy = y + g->y_off;
    int cx0 = clip_x0(), cy0 = clip_y0(), cx1 = clip_x1(), cy1 = clip_y1();
    for (int row = 0; row < g->height; row++) {
        int py = gy + row;
        if (py < cy0 || py >= cy1) continue;
        uint32_t *dst_row = g_backbuf + (uint64_t)py * (uint64_t)g_width;
        const uint8_t *alpha_row = src + row * g->width;
        for (int col = 0; col < g->width; col++) {
            uint8_t a = alpha_row[col];
            if (a == 0) continue;
            int px = gx + col;
            if (px < cx0 || px >= cx1) continue;
            dst_row[px] = blend_native(dst_row[px], rgb, a);
        }
    }
}

int gfx_text_measure(const char *str, const aa_font_t *font) {
    if (!str || !font) return 0;
    int w = 0;
    while (*str) {
        char c = *str++;
        if (c < 0x20 || c > 0x7E) c = '?';
        w += font->glyphs[(uint8_t)c - 0x20].advance;
    }
    return w;
}

void gfx_text(int x, int y, const char *str, uint32_t rgb, const aa_font_t *font) {
    if (!g_backbuf || !str || !font) return;
    int cx = x, cy = y;
    while (*str) {
        char c = *str++;
        if (c == '\n') { cx = x; cy += font->line_height; continue; }
        if (c < 0x20 || c > 0x7E) c = '?';
        draw_aa_glyph(cx, cy, c, rgb, font);
        cx += font->glyphs[(uint8_t)c - 0x20].advance;
    }
}

void gfx_text_clipped(int x, int y, int max_px, const char *str, uint32_t rgb, const aa_font_t *font) {
    if (!g_backbuf || !str || !font || max_px <= 0) return;
    int cx = x;
    while (*str) {
        char c = *str++;
        if (c < 0x20 || c > 0x7E) c = '?';
        int adv = font->glyphs[(uint8_t)c - 0x20].advance;
        if (cx - x + adv > max_px) break;
        draw_aa_glyph(cx, y, c, rgb, font);
        cx += adv;
    }
}

void gfx_text_dec(int x, int y, uint64_t value, uint32_t rgb, const aa_font_t *font) {
    char buf[21], out[21];
    int i = 0, k = 0;
    if (value == 0) { gfx_text(x, y, "0", rgb, font); return; }
    while (value > 0) { buf[i++] = (char)('0' + (value % 10)); value /= 10; }
    while (i > 0) out[k++] = buf[--i];
    out[k] = '\0';
    gfx_text(x, y, out, rgb, font);
}

void gfx_text_hex(int x, int y, uint64_t value, uint32_t rgb, const aa_font_t *font) {
    static const char hex[] = "0123456789ABCDEF";
    char buf[19];
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 16; i++) buf[2 + i] = hex[(value >> (60 - i * 4)) & 0xF];
    buf[18] = '\0';
    gfx_text(x, y, buf, rgb, font);
}

void gfx_draw_char(int x, int y, char c, uint32_t rgb, int scale) {
    draw_aa_glyph(x, y, c, rgb, (scale >= 2) ? &g_font_display : &g_font_mono);
}
void gfx_draw_string(int x, int y, const char *str, uint32_t rgb, int scale) {
    gfx_text(x, y, str, rgb, (scale >= 2) ? &g_font_display : &g_font_mono);
}
void gfx_draw_dec(int x, int y, uint64_t value, uint32_t rgb, int scale) {
    gfx_text_dec(x, y, value, rgb, (scale >= 2) ? &g_font_display : &g_font_mono);
}
void gfx_draw_hex(int x, int y, uint64_t value, uint32_t rgb, int scale) {
    gfx_text_hex(x, y, value, rgb, (scale >= 2) ? &g_font_display : &g_font_mono);
}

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
            if (ch == '1')      gfx_pixel(x + col, y + row, 0x0A0D14);
            else if (ch == '2') gfx_pixel(x + col, y + row, 0xFFFFFF);
            else if (ch == '3') gfx_pixel(x + col, y + row, g_accent);
        }
    }
}
