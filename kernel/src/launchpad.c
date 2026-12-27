#include "launchpad.h"
#include "compositor.h"
#include "icons.h"
#include "spring.h"
#include "keyboard.h"
#include "appstore.h"
#include "wm.h"
#include "privacy.h"

#define LP_MAX_ENTRIES 32
#define LP_COLS        5
#define LP_ROWS        3
#define LP_PER_PAGE    (LP_COLS * LP_ROWS)

typedef struct lp_entry {
    const char *label;
    int         icon_idx;     /* -1..15 existing dock glyph */
    int         win_id;       /* >= 0 opens window */
    const char *store_id;     /* non-NULL launches App Store item */
    uint32_t    dot_color;    /* Emerald=LOCAL, Cyan=FS, Rose=NET */
} lp_entry_t;

static launchpad_icon_fn_t g_icon_fn = 0;
static int      g_open     = 0;
static int      g_closing  = 0;
static spring_t g_open_spr = { 0, 0 };
static int      g_page     = 0;
static int      g_sel      = 0;
static int      g_hovered  = -1;
static char     g_query[32];
static size_t   g_qlen     = 0;

static lp_entry_t g_entries[LP_MAX_ENTRIES];
static int        g_entry_count = 0;

void launchpad_set_icon_fn(launchpad_icon_fn_t fn) { g_icon_fn = fn; }
int  launchpad_is_open(void)      { return g_open; }
int  launchpad_is_animating(void) {
    int32_t tgt = g_closing ? 0 : spring_from_int(100);
    return g_open && (g_open_spr.pos != tgt || g_open_spr.vel != 0);
}

static int lp_ci_match(const char *hay, const char *needle) {
    if (!needle || needle[0] == '\0') return 1;
    for (int i = 0; hay[i] != '\0'; i++) {
        int j = 0;
        while (needle[j] != '\0' && hay[i + j] != '\0') {
            char a = hay[i + j], b = needle[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            j++;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

static void rebuild_entries(void) {
    appstore_init();
    g_entry_count = 0;

    static const struct { const char *name; int idx; uint32_t tier; } builtins[] = {
        { "Terminal",   0,  0x0284C7 },
        { "Files",      1,  0x0284C7 },
        { "Privacy",    2,  0x0284C7 },
        { "Nyx Web",    3,  0xE11D48 },
        { "Nyx Pad",    4,  0x0284C7 },
        { "Nyx Calc",   5,  0x059669 },
        { "Settings",   6,  0x0284C7 },
        { "About Nyx",  7,  0x059669 },
        { "Monitor",    8,  0x059669 },
        { "Clock",      9,  0x059669 },
        { "Nyx Draw",   10, 0x059669 },
        { "Nyx Pkg",    11, 0x0284C7 },
        { "Vault",      12, 0x0284C7 },
        { "Viewer",     13, 0x0284C7 },
        { "Backup",     14, 0x0284C7 },
        { "App Store",  15, 0x0284C7 },
    };

    for (size_t i = 0; i < sizeof(builtins) / sizeof(builtins[0]); i++) {
        if (g_entry_count >= LP_MAX_ENTRIES) break;
        if (!lp_ci_match(builtins[i].name, g_query)) continue;
        uint32_t dc = builtins[i].tier;
        if (builtins[i].idx == 3 && ghost_mode_enabled()) dc = 0xD97706;
        g_entries[g_entry_count].label     = builtins[i].name;
        g_entries[g_entry_count].icon_idx  = builtins[i].idx;
        g_entries[g_entry_count].win_id    = builtins[i].idx;
        g_entries[g_entry_count].store_id  = 0;
        g_entries[g_entry_count].dot_color = dc;
        g_entry_count++;
    }

    /* Include optional App Store utilities dynamically when installed */
    int sc = appstore_count();
    for (int i = 0; i < sc && g_entry_count < LP_MAX_ENTRIES; i++) {
        const store_item_t *it = appstore_get(i);
        if (!it || it->builtin || !it->installed) continue;
        if (!lp_ci_match(it->name, g_query)) continue;
        uint32_t dc = 0x059669;
        if (it->cap_tier[0] == 'F') dc = 0x0284C7;
        else if (it->cap_tier[0] == 'N') dc = ghost_mode_enabled() ? 0xD97706 : 0xE11D48;
        g_entries[g_entry_count].label     = it->name;
        g_entries[g_entry_count].icon_idx  = (it->win_id >= 0) ? it->win_id : 0;
        g_entries[g_entry_count].win_id    = it->win_id;
        g_entries[g_entry_count].store_id  = it->id;
        g_entries[g_entry_count].dot_color = dc;
        g_entry_count++;
    }

    int pages = (g_entry_count + LP_PER_PAGE - 1) / LP_PER_PAGE;
    if (pages < 1) pages = 1;
    if (g_page >= pages) g_page = pages - 1;
    if (g_sel >= g_entry_count) g_sel = (g_entry_count > 0) ? (g_entry_count - 1) : 0;
}

void launchpad_open(void) {
    g_open = 1;
    g_closing = 0;
    g_page = 0;
    g_sel = 0;
    g_hovered = -1;
    g_qlen = 0;
    g_query[0] = '\0';
    spring_init(&g_open_spr, 0);
    rebuild_entries();
}

void launchpad_close(void) {
    if (!g_open) return;
    g_closing = 1;
    g_hovered = -1;
}

void launchpad_toggle(void) {
    if (g_open && !g_closing) launchpad_close();
    else launchpad_open();
}

int launchpad_step_anim(void) {
    if (!g_open) return 0;
    int32_t target = g_closing ? 0 : spring_from_int(100);
    spring_step(&g_open_spr, target);
    int active = spring_is_active(&g_open_spr, target);
    if (!active && g_closing) {
        g_open = 0;
        g_closing = 0;
    }
    return active || g_closing;
}

static void tile_geom(int slot, int *ox, int *oy, int *ow, int *oh) {
    int sw = gfx_width(), sh = gfx_height();
    int cell_w = 152, cell_h = 112;
    int gap_x = 22, gap_y = 18;
    int grid_w = LP_COLS * cell_w + (LP_COLS - 1) * gap_x;
    int grid_h = LP_ROWS * cell_h + (LP_ROWS - 1) * gap_y;
    int gx = (sw - grid_w) / 2;
    int gy = (sh - grid_h) / 2 + 12;

    int col = slot % LP_COLS, row = slot / LP_COLS;
    *ox = gx + col * (cell_w + gap_x);
    *oy = gy + row * (cell_h + gap_y);
    *ow = cell_w; *oh = cell_h;
}

static void draw_tile(int idx, int slot, int hovered, int y_off) {
    if (idx < 0 || idx >= g_entry_count) return;
    int tx, ty, tw, th;
    tile_geom(slot, &tx, &ty, &tw, &th);
    ty += y_off;
    int lt = gfx_is_light();
    const lp_entry_t *e = &g_entries[idx];

    if (hovered) {
        gfx_rounded_rect(tx + 8, ty + 4, tw - 16, th - 8, gfx_radius(14),
                         lt ? 0xFFFFFF : 0x262C3C, lt ? 140 : 165);
        gfx_rounded_outline_alpha(tx + 8, ty + 4, tw - 16, th - 8, gfx_radius(14),
                                  lt ? 0xFFFFFF : og_accent(), 200);
    }

    int ix = tx + (tw - 36) / 2;
    int iy = ty + (hovered ? 18 : 22);
    if (g_icon_fn) g_icon_fn(e->icon_idx, ix, iy, hovered);

    int lw = gfx_text_measure(e->label, hovered ? &g_font_ui_bold : &g_font_ui);
    int lx = tx + (tw - lw) / 2;
    int ly = ty + 68;
    gfx_circle_aa(lx - 8, ly + 8, 3, e->dot_color, 255);
    gfx_text(lx, ly, e->label, lt ? 0x141824 : 0xF5F7FA,
             hovered ? &g_font_ui_bold : &g_font_ui);
}

static void draw_backdrop_tint(uint8_t pct) {
    int lt = gfx_is_light();
    uint32_t tint = lt ? 0xEEF3FD : 0x0A0E17;
    uint8_t alpha = (uint8_t)(((uint32_t)(lt ? 145 : 170) * pct) / 100u);
    gfx_frosted_backdrop_fullscreen(tint, alpha);
}

void launchpad_draw(int mx, int my) {
    if (!g_open) return;
    int pct = spring_to_int(&g_open_spr);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int y_off = (100 - pct) / 4;
    int lt = gfx_is_light();

    draw_backdrop_tint((uint8_t)pct);

    /* Top centered translucent search pill */
    int sw = gfx_width(), sh = gfx_height();
    int sb_w = 310, sb_h = 34;
    int sb_x = (sw - sb_w) / 2, sb_y = 66 + y_off;
    gfx_rounded_rect(sb_x, sb_y, sb_w, sb_h, 17, lt ? 0xFFFFFF : 0x1F2534, lt ? 205 : 210);
    gfx_rounded_outline_alpha(sb_x, sb_y, sb_w, sb_h, 17, lt ? 0xFFFFFF : og_border_strong(), 220);
    icon_search(sb_x + 20, sb_y + 17, og_ink_muted());
    gfx_text(sb_x + 38, sb_y + 9, (g_qlen > 0) ? g_query : "Search apps...",
             (g_qlen > 0) ? og_ink() : og_ink_dim(), &g_font_ui);

    /* Grid */
    int start = g_page * LP_PER_PAGE;
    int end   = start + LP_PER_PAGE;
    if (end > g_entry_count) end = g_entry_count;

    int hov_slot = -1;
    for (int i = start; i < end; i++) {
        int slot = i - start;
        int tx, ty, tw, th;
        tile_geom(slot, &tx, &ty, &tw, &th);
        int hov = (mx >= tx && mx < tx + tw && my >= ty && my < ty + th) || (i == g_sel && g_hovered < 0);
        if (mx >= tx && mx < tx + tw && my >= ty && my < ty + th) hov_slot = slot;
        draw_tile(i, slot, hov, y_off);
    }
    g_hovered = hov_slot;

    /* Bottom pagination dots */
    int pages = (g_entry_count + LP_PER_PAGE - 1) / LP_PER_PAGE;
    if (pages > 1) {
        int dw = pages * 18;
        int dx = (sw - dw) / 2;
        int dy = sh - 104 + y_off;
        for (int p = 0; p < pages; p++) {
            gfx_circle_aa(dx + p * 18 + 9, dy, (p == g_page) ? 4 : 3,
                          (p == g_page) ? og_accent() : og_ink_dim(), 255);
        }
    }
}

int launchpad_handle_hover(int mx, int my, int *out_x0, int *out_y0, int *out_w0, int *out_h0,
                           int *out_x1, int *out_y1, int *out_w1, int *out_h1) {
    if (!g_open || g_closing || launchpad_is_animating()) return 0;

    int start = g_page * LP_PER_PAGE;
    int end   = start + LP_PER_PAGE;
    if (end > g_entry_count) end = g_entry_count;

    int nh = -1;
    for (int i = start; i < end; i++) {
        int slot = i - start;
        int tx, ty, tw, th;
        tile_geom(slot, &tx, &ty, &tw, &th);
        if (mx >= tx && mx < tx + tw && my >= ty && my < ty + th) { nh = slot; break; }
    }
    if (nh == g_hovered) return 0;

    int prev = g_hovered;
    g_hovered = nh;
    if (nh >= 0) g_sel = start + nh;

    if (prev >= 0) {
        int tx, ty, tw, th; tile_geom(prev, &tx, &ty, &tw, &th);
        gfx_set_clip(tx, ty, tw, th);
        draw_backdrop_tint(100);
        draw_tile(start + prev, prev, 0, 0);
        gfx_reset_clip();
        if (out_x0) *out_x0 = tx;
        if (out_y0) *out_y0 = ty;
        if (out_w0) *out_w0 = tw;
        if (out_h0) *out_h0 = th;
    } else if (out_w0) *out_w0 = 0;

    if (nh >= 0) {
        int tx, ty, tw, th; tile_geom(nh, &tx, &ty, &tw, &th);
        gfx_set_clip(tx, ty, tw, th);
        draw_backdrop_tint(100);
        draw_tile(start + nh, nh, 1, 0);
        gfx_reset_clip();
        if (out_x1) *out_x1 = tx;
        if (out_y1) *out_y1 = ty;
        if (out_w1) *out_w1 = tw;
        if (out_h1) *out_h1 = th;
    } else if (out_w1) *out_w1 = 0;

    return 1;
}

static void launch_idx(int idx) {
    if (idx < 0 || idx >= g_entry_count) return;
    lp_entry_t e = g_entries[idx];
    g_open = 0; g_closing = 0; g_hovered = -1;
    if (e.store_id) {
        int sc = appstore_count();
        for (int i = 0; i < sc; i++) {
            const store_item_t *it = appstore_get(i);
            if (it && it->id == e.store_id) { appstore_launch_item(it); return; }
        }
    }
    if (e.win_id >= 0) wm_open_or_focus(e.win_id);
}

void launchpad_handle_click(int mx, int my) {
    if (!g_open) return;
    int sw = gfx_width(), sh = gfx_height();

    /* Pagination dots */
    int pages = (g_entry_count + LP_PER_PAGE - 1) / LP_PER_PAGE;
    if (pages > 1) {
        int dw = pages * 18;
        int dx = (sw - dw) / 2;
        int dy = sh - 104;
        if (my >= dy - 12 && my < dy + 12 && mx >= dx && mx < dx + dw) {
            g_page = (mx - dx) / 18;
            g_hovered = -1;
            return;
        }
    }

    int start = g_page * LP_PER_PAGE;
    int end   = start + LP_PER_PAGE;
    if (end > g_entry_count) end = g_entry_count;

    for (int i = start; i < end; i++) {
        int slot = i - start;
        int tx, ty, tw, th;
        tile_geom(slot, &tx, &ty, &tw, &th);
        if (mx >= tx && mx < tx + tw && my >= ty && my < ty + th) {
            launch_idx(i);
            return;
        }
    }

    /* Click empty space closes Launchpad smoothly */
    launchpad_close();
}

void launchpad_handle_key(char key) {
    if (!g_open) return;
    int pages = (g_entry_count + LP_PER_PAGE - 1) / LP_PER_PAGE;
    if (pages < 1) pages = 1;

    if (key == KEY_ESC) { launchpad_close(); return; }
    if (key == '\n') { launch_idx(g_sel); return; }
    if (key == '\b') {
        if (g_qlen > 0) { g_query[--g_qlen] = '\0'; g_page = 0; g_sel = 0; rebuild_entries(); }
        return;
    }
    if (key == KEY_LEFT)  {
        if (g_sel > 0) g_sel--;
        else if (g_page > 0) { g_page--; g_sel = g_page * LP_PER_PAGE; }
        g_page = g_sel / LP_PER_PAGE; g_hovered = -1; return;
    }
    if (key == KEY_RIGHT) {
        if (g_sel + 1 < g_entry_count) g_sel++;
        g_page = g_sel / LP_PER_PAGE; g_hovered = -1; return;
    }
    if (key == KEY_UP) {
        if (g_sel >= LP_COLS) g_sel -= LP_COLS;
        g_page = g_sel / LP_PER_PAGE; g_hovered = -1; return;
    }
    if (key == KEY_DOWN) {
        if (g_sel + LP_COLS < g_entry_count) g_sel += LP_COLS;
        g_page = g_sel / LP_PER_PAGE; g_hovered = -1; return;
    }
    if (key >= 0x20 && key <= 0x7E && g_qlen + 1 < sizeof(g_query)) {
        g_query[g_qlen++] = key;
        g_query[g_qlen] = '\0';
        g_page = 0; g_sel = 0; g_hovered = -1;
        rebuild_entries();
    }
}
