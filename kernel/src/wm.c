#include "wm.h"
#include "compositor.h"
#include "font_aa.h"
#include "mouse.h"
#include "keyboard.h"
#include "framebuffer.h"
#include "idt.h"
#include "pmm.h"
#include "heap.h"
#include "net.h"
#include "audio.h"
#include "config.h"
#include "caps.h"
#include "sched.h"
#include "privacy.h"
#include "perf.h"
#include "spring.h"
#include "spotlight.h"
#include "setup.h"
#include "shell.h"
#include "apps.h"

static struct limine_framebuffer *g_fb          = NULL;
static win_t  g_windows[WM_MAX_WINDOWS];
static int    g_win_count                       = 0;
static int    g_apps_created                    = 0;
static int    g_top_z                           = 1;
static int    g_running                         = 0;
static int    g_dirty                           = 1;
static int    g_pwr_open                        = 0;
static int    g_cc_open                         = 0;
static int    g_launcher_open                   = 0;
static int    g_menu_open                       = 0; /* 0=none, 1=File, 2=Edit, 3=View */
static int    g_locked                          = 0;
static char   g_lock_input[NYX_PIN_MAX];
static int    g_lock_err                        = 0;
static int    g_open_setup_on_run               = 0;
static int    g_lock_on_run                     = 0;
static int    g_perfdrag_on_run                 = 0;
static int    g_full_damage                     = 1;
static int    g_hovered_dock                    = -1;
static spring_t g_dock_lift[8];
static uint64_t g_next_sim_us                   = 0;
static uint64_t g_next_present_us               = 0;
static int    g_prev_win_x = 0, g_prev_win_y = 0, g_prev_win_w = 0, g_prev_win_h = 0;

static inline void damage_win_padded(int x, int y, int w, int h) {
    gfx_damage_add(x - 14, y - 14, w + 28, h + 32);
}

static inline int rect_intersects(int ax, int ay, int aw, int ah, const gfx_rect_i_t *b) {
    return (ax < b->x + b->w && ax + aw > b->x && ay < b->y + b->h && ay + ah > b->y);
}

static int    g_drag_win_id                     = -1;
static int    g_drag_off_x                      = 0;
static int    g_drag_off_y                      = 0;
static int    g_snap_preview                    = 0;
static int    g_content_drag_id                 = -1;

static int    g_resize_win_id                   = -1;
static int    g_resize_start_mx                 = 0;
static int    g_resize_start_my                 = 0;
static int    g_resize_start_w                  = 0;
static int    g_resize_start_h                  = 0;

static int    g_last_mx = -1;
static int    g_last_my = -1;

/* Dynamic hit geometry */
static int    g_dock_x = 0, g_dock_y = 0, g_dock_w = 0, g_dock_h = WM_DOCK_H;
static int    g_apps_btn_w = 56;
static int    g_cli_x = 0, g_cli_w = 38;
static int    g_pwr_x = 0, g_pwr_w = 42;
static int    g_srch_x = 0, g_srch_w = 54;
static int    g_gh_x = 0, g_gh_w = 54;
static int    g_priv_x = 0, g_priv_w = 0, g_priv_pid = -1;
static uint64_t g_priv_cap = 0;
static int    g_cc_trig_x = 0, g_cc_trig_w = 0;
static int    g_menu_x[3], g_menu_w[3];
static int    g_pm_x = 0, g_pm_y = 38, g_pm_w = 144, g_pm_h = 74;
static int    g_cc_x = 0, g_cc_y = 38, g_cc_w = 304, g_cc_h = 312;
static int    g_ln_x = 0, g_ln_y = 0,  g_ln_w = 620, g_ln_h = 408;

static void copy_str(char *dst, const char *src, int max_len) {
    int i = 0;
    while (src && src[i] != '\0' && i + 1 < max_len) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static size_t w_strlen(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') n++;
    return n;
}

static void format_clock(char out[6], uint64_t secs) {
    uint64_t mins = (secs / 60) % 100, rem = secs % 60;
    out[0] = (char)('0' + (mins / 10)); out[1] = (char)('0' + (mins % 10)); out[2] = ':';
    out[3] = (char)('0' + (rem / 10));  out[4] = (char)('0' + (rem % 10));  out[5] = '\0';
}

static void format_ram_mib(char out[16], uint64_t mib) {
    char rev[12]; int r = 0;
    if (mib == 0) rev[r++] = '0';
    else while (mib > 0 && r < 11) { rev[r++] = (char)('0' + (mib % 10)); mib /= 10; }
    int k = 0;
    while (r > 0) out[k++] = rev[--r];
    out[k++] = 'M'; out[k] = '\0';
}

static void draw_mini_bar(int x, int y, int w, int h, uint64_t used, uint64_t total) {
    gfx_rounded_rect(x, y, w, h, h / 2, 0x1E1E28, 255);
    if (total == 0) return;
    int fill = (int)((used * (uint64_t)w) / total);
    if (fill < h && used > 0) fill = h;
    if (fill > w) fill = w;
    if (fill > 0) gfx_rounded_rect(x, y, fill, h, h / 2, og_accent_glow(), 255);
}

void wm_init(struct limine_framebuffer *fb) {
    g_fb = fb; g_win_count = 0; g_apps_created = 0; g_top_z = 1;
    g_drag_win_id = -1; g_resize_win_id = -1; g_content_drag_id = -1;
    g_snap_preview = 0; g_pwr_open = 0; g_cc_open = 0; g_launcher_open = 0;
    g_menu_open = 0; g_locked = 0; g_lock_input[0] = '\0'; g_lock_err = 0;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        g_windows[i].id = i; g_windows[i].visible = 0; g_windows[i].minimized = 0;
        g_windows[i].maximized = 0; g_windows[i].focused = 0; g_windows[i].z_order = 0;
        g_windows[i].title[0] = '\0'; g_windows[i].shortcut[0] = '\0'; g_windows[i].cap_badge[0] = '\0';
        g_windows[i].draw_fn = 0; g_windows[i].click_fn = 0; g_windows[i].drag_fn = 0;
        g_windows[i].key_fn = 0; g_windows[i].app_state = 0;
    }
}

void wm_request_exit(void)   { g_running = 0; }
void wm_request_redraw(void) { g_dirty = 1; }

void wm_lock_screen(void) {
    if (!config_has_pin()) return;
    g_lock_input[0] = '\0'; g_lock_err = 0;
    g_pwr_open = 0; g_cc_open = 0; g_launcher_open = 0; g_menu_open = 0;
    g_locked = 1; g_lock_on_run = 1; g_dirty = 1;
}

void wm_open_setup(void) {
    g_launcher_open = 0; g_pwr_open = 0; g_cc_open = 0; g_menu_open = 0;
    g_open_setup_on_run = 1; setup_start(); g_dirty = 1;
}

void wm_start_perfdrag(void) {
    g_perfdrag_on_run = 1;
}

static void set_focus(int win_id) {
    for (int i = 0; i < g_win_count; i++) g_windows[i].focused = (i == win_id) ? 1 : 0;
    if (win_id >= 0 && win_id < g_win_count) g_windows[win_id].z_order = ++g_top_z;
    g_full_damage = 1; g_dirty = 1;
}

void wm_open_or_focus(int win_id) {
    if (win_id < 0 || win_id >= g_win_count) return;
    g_windows[win_id].visible = 1; g_windows[win_id].minimized = 0;
    g_launcher_open = 0; g_cc_open = 0; g_menu_open = 0;
    set_focus(win_id);
}

static void promote_next_visible(void) {
    int best = -1, best_z = -1;
    for (int j = 0; j < g_win_count; j++) {
        if (g_windows[j].visible && !g_windows[j].minimized && g_windows[j].z_order > best_z) {
            best_z = g_windows[j].z_order; best = j;
        }
    }
    if (best >= 0) set_focus(best);
}

static void cycle_focus_alt_tab(void) {
    int cur = -1;
    for (int i = 0; i < g_win_count; i++) {
        if (g_windows[i].visible && !g_windows[i].minimized && g_windows[i].focused) { cur = i; break; }
    }
    for (int step = 1; step <= g_win_count; step++) {
        int cand = (cur + step + g_win_count) % g_win_count;
        if (g_windows[cand].visible && !g_windows[cand].minimized) { set_focus(cand); return; }
    }
}

static void close_focused_window(void) {
    for (int i = 0; i < g_win_count; i++) {
        if (g_windows[i].visible && !g_windows[i].minimized && g_windows[i].focused) {
            g_windows[i].visible = 0; g_windows[i].minimized = 0; g_windows[i].focused = 0;
            promote_next_visible(); g_dirty = 1; return;
        }
    }
}

static void snap_window(win_t *w, int mode) {
    if (!w) return;
    int sw = gfx_width();
    int usable_h = gfx_height() - WM_TOPBAR_H - WM_DOCK_H - WM_DOCK_MARGIN - 16;
    if (mode == 3) {
        if (!w->maximized) { w->saved_x = w->x; w->saved_y = w->y; w->saved_w = w->w; w->saved_h = w->h; }
        w->x = 8; w->y = WM_TOPBAR_H + 6; w->w = sw - 16; w->h = usable_h; w->maximized = 1;
    } else if (mode == 1) {
        w->x = 6; w->y = WM_TOPBAR_H + 6; w->w = sw / 2 - 9; w->h = usable_h; w->maximized = 0;
    } else if (mode == 2) {
        w->x = sw / 2 + 3; w->y = WM_TOPBAR_H + 6; w->w = sw / 2 - 9; w->h = usable_h; w->maximized = 0;
    }
    g_dirty = 1;
}

static void toggle_maximize(win_t *w) {
    if (!w || !w->resizable) return;
    if (!w->maximized) snap_window(w, 3);
    else { w->x = w->saved_x; w->y = w->saved_y; w->w = w->saved_w; w->h = w->saved_h; w->maximized = 0; g_dirty = 1; }
}

win_t *wm_create_window(const char *title, int x, int y, int w, int h,
                        int resizable, int min_w, int min_h,
                        win_draw_fn_t draw_fn, win_click_fn_t click_fn,
                        win_key_fn_t key_fn, void *app_state) {
    if (g_win_count >= WM_MAX_WINDOWS) return 0;
    int id = g_win_count++;
    win_t *win = &g_windows[id];
    win->id = id; copy_str(win->title, title, (int)sizeof(win->title));
    win->x = x; win->y = y; win->w = w; win->h = h;
    win->saved_x = x; win->saved_y = y; win->saved_w = w; win->saved_h = h;
    win->min_w = min_w; win->min_h = min_h;
    win->resizable = resizable; win->maximized = 0; win->visible = 1; win->minimized = 0;
    win->z_order = ++g_top_z; win->focused = 0;
    win->draw_fn = draw_fn; win->click_fn = click_fn; win->drag_fn = 0;
    win->key_fn = key_fn; win->app_state = app_state;
    set_focus(id);
    return win;
}

void wm_set_window_meta(int win_id, const char *shortcut, const char *cap_badge,
                        win_drag_fn_t drag_fn) {
    if (win_id < 0 || win_id >= g_win_count) return;
    if (shortcut)  copy_str(g_windows[win_id].shortcut, shortcut, (int)sizeof(g_windows[win_id].shortcut));
    if (cap_badge) copy_str(g_windows[win_id].cap_badge, cap_badge, (int)sizeof(g_windows[win_id].cap_badge));
    g_windows[win_id].drag_fn = drag_fn;
}

static win_t *get_focused_window(void) {
    for (int i = 0; i < g_win_count; i++) {
        if (g_windows[i].visible && !g_windows[i].minimized && g_windows[i].focused) return &g_windows[i];
    }
    return 0;
}

static int hit_test_window(int mx, int my) {
    int best_id = -1, best_z = -1;
    for (int i = 0; i < g_win_count; i++) {
        win_t *w = &g_windows[i];
        if (!w->visible || w->minimized) continue;
        if (mx >= w->x && mx < w->x + w->w && my >= w->y && my < w->y + w->h && w->z_order > best_z) {
            best_z = w->z_order; best_id = i;
        }
    }
    return best_id;
}

/* Qubes-style dynamic capability trust tier for a window */
static void get_trust_tier(const win_t *w, uint32_t *out_color, const char **out_tag) {
    const char *b = w->cap_badge;
    /* Network-capable window dynamically reacts to Ghost Mode! */
    if (b[0] == 'C' && b[4] == 'N' && b[5] == 'E' && b[6] == 'T') {
        if (ghost_mode_enabled()) {
            *out_color = 0xFBBF24; /* Amber: Ghost Mode suppressed */
            *out_tag   = "GHOST";
        } else {
            *out_color = 0xFF2855; /* Crimson: Network-capable */
            *out_tag   = "NET";
        }
        return;
    }
    if ((b[0] == 'C' && b[4] == 'F' && b[5] == 'S') ||
        (b[0] == 'C' && b[4] == 'A' && b[5] == 'D')) {
        *out_color = 0x38BDF8; /* Ice Cyan: Local Storage / Admin */
        *out_tag   = "FS";
        return;
    }
    *out_color = 0x34D399; /* Emerald: Pure Local */
    *out_tag   = "LOCAL";
}

/* --------------------------------------------------------------------------
 * Adaptive Top Menu Bar (macOS-style, wired to real handlers, zero overlap)
 * -------------------------------------------------------------------------- */

static void draw_topbar(int mx, int my) {
    int sw = gfx_width();
    uint32_t acc = og_accent(), acc_glow = og_accent_glow(), acc_soft = og_accent_soft();

    gfx_blur_rect(0, 0, sw, WM_TOPBAR_H, 3);
    gfx_rect_alpha(0, 0, sw, WM_TOPBAR_H, OG_SURFACE_DARK, 206);
    gfx_rect_alpha(0, WM_TOPBAR_H - 1, sw, 1, OG_BORDER_LIGHT, 120);

    /* Left: Nyx emblem + Active App Name + Contextual File/Edit/View */
    gfx_circle_aa(18, 16, 4, acc, 255);
    gfx_text(28, 8, "NYX", acc_glow, &g_font_ui_bold);

    win_t *fw = get_focused_window();
    const char *aname = fw ? fw->title : "Nyx Desktop";
    int aw = gfx_text_measure(aname, &g_font_ui_bold);
    if (aw > 140) aw = 140;
    gfx_text_clipped(66, 8, 140, aname, OG_TEXT, &g_font_ui_bold);

    static const char *const ml[3] = { "File", "Edit", "View" };
    int mx_pos = 66 + aw + 18;
    for (int i = 0; i < 3; i++) {
        int mw = gfx_text_measure(ml[i], &g_font_ui) + 16;
        g_menu_x[i] = mx_pos;
        g_menu_w[i] = mw;
        int hov = (g_menu_open == i + 1) || (mx >= mx_pos && mx < mx_pos + mw && my >= 0 && my < WM_TOPBAR_H);
        if (hov) gfx_rounded_rect(mx_pos, 5, mw, 22, 6, acc_soft, 200);
        gfx_text(mx_pos + 8, 8, ml[i], hov ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui);
        mx_pos += mw + 4;
    }

    /* Right: non-overlapping monochrome pills */
    g_pwr_w = 42; g_pwr_x = sw - g_pwr_w - 10;
    int h_pwr = (mx >= g_pwr_x && mx < g_pwr_x + g_pwr_w && my >= 5 && my < 27);
    gfx_rounded_rect(g_pwr_x, 5, g_pwr_w, 22, 6, (g_pwr_open || h_pwr) ? acc : acc_soft, 235);
    gfx_rounded_outline(g_pwr_x, 5, g_pwr_w, 22, 6, acc);
    gfx_text(g_pwr_x + 7, 8, "PWR", OG_TEXT, &g_font_ui_bold);

    g_cli_w = 36; g_cli_x = g_pwr_x - g_cli_w - 6;
    gfx_rounded_rect(g_cli_x, 5, g_cli_w, 22, 6, OG_SURFACE_ELEVATED, 230);
    gfx_rounded_outline(g_cli_x, 5, g_cli_w, 22, 6, OG_BORDER_LIGHT);
    gfx_text(g_cli_x + 8, 8, "CLI", OG_TEXT, &g_font_ui);

    char clk[6]; format_clock(clk, pit_get_ticks() / PIT_TARGET_HZ);
    int clk_w = gfx_text_measure(clk, &g_font_ui_bold);
    int clk_x = g_cli_x - clk_w - 12;

    char ram[16]; format_ram_mib(ram, pmm_get_free_bytes() / (1024 * 1024));
    int ram_w = gfx_text_measure(ram, &g_font_ui);
    int ram_x = clk_x - ram_w - 12;

    int caps_w = 50, caps_x = ram_x - caps_w - 8;
    int net_w  = ghost_mode_enabled() ? 58 : 44;
    int net_x  = caps_x - net_w - 6;

    g_cc_trig_x = net_x - 4;
    g_cc_trig_w = (g_cli_x - 6) - g_cc_trig_x;
    if (g_cc_open) gfx_rounded_rect(g_cc_trig_x, 3, g_cc_trig_w, 26, 7, acc_soft, 160);

    gfx_text(clk_x, 8, clk, OG_TEXT, &g_font_ui_bold);
    gfx_text(ram_x, 8, ram, OG_TEXT_MUTED, &g_font_ui);

    gfx_rounded_rect(caps_x, 5, caps_w, 22, 6, OG_GREEN_SOFT, 215);
    gfx_rounded_outline(caps_x, 5, caps_w, 22, 6, OG_OK_GREEN);
    gfx_text(caps_x + 9, 8, "CAPS", OG_OK_GREEN, &g_font_ui_bold);

    if (ghost_mode_enabled()) {
        gfx_rounded_rect(net_x, 5, net_w, 22, 6, OG_SURFACE_ELEVATED, 215);
        gfx_rounded_outline(net_x, 5, net_w, 22, 6, 0xFBBF24);
        gfx_text(net_x + 12, 8, "OFF", 0xFBBF24, &g_font_ui_bold);
    } else if (net_is_up()) {
        gfx_rounded_rect(net_x, 5, net_w, 22, 6, OG_GREEN_SOFT, 215);
        gfx_rounded_outline(net_x, 5, net_w, 22, 6, OG_OK_GREEN);
        gfx_text(net_x + 10, 8, "NET", OG_OK_GREEN, &g_font_ui_bold);
    } else {
        gfx_rounded_rect(net_x, 5, net_w, 22, 6, OG_SURFACE_ELEVATED, 215);
        gfx_rounded_outline(net_x, 5, net_w, 22, 6, OG_BORDER_SUBTLE);
        gfx_text(net_x + 10, 8, "OFF", OG_TEXT_MUTED, &g_font_ui);
    }

    /* Ghost toggle pill */
    g_gh_w = 50; g_gh_x = net_x - g_gh_w - 6;
    int gh_on = ghost_mode_enabled();
    gfx_rounded_rect(g_gh_x, 5, g_gh_w, 22, 6, gh_on ? 0x33270A : OG_SURFACE_ELEVATED, 225);
    gfx_rounded_outline(g_gh_x, 5, g_gh_w, 22, 6, gh_on ? 0xFBBF24 : OG_BORDER_SUBTLE);
    gfx_text(g_gh_x + 7, 8, "Ghost", gh_on ? 0xFBBF24 : OG_TEXT_MUTED, &g_font_ui_bold);

    /* Spotlight Search pill */
    g_srch_w = 56; g_srch_x = g_gh_x - g_srch_w - 6;
    gfx_rounded_rect(g_srch_x, 5, g_srch_w, 22, 6, spotlight_is_open() ? acc_soft : OG_SURFACE_ELEVATED, 225);
    gfx_rounded_outline(g_srch_x, 5, g_srch_w, 22, 6, spotlight_is_open() ? acc : OG_BORDER_SUBTLE);
    gfx_text(g_srch_x + 8, 8, "Search", OG_TEXT, &g_font_ui);

    /* Quiet Active Privacy Pill (kernel-driven; click to revoke immediately) */
    char pill[40];
    g_priv_w = 0; g_priv_pid = -1; g_priv_cap = 0;
    if (perm_get_active_pill(pill, sizeof(pill), &g_priv_pid, &g_priv_cap)) {
        int pw = gfx_text_measure(pill, &g_font_ui_bold) + 26;
        if (pw > 180) pw = 180;
        int px = g_srch_x - pw - 6;
        if (px > mx_pos + 8) {
            g_priv_x = px; g_priv_w = pw;
            uint32_t pc = (g_priv_cap & CAP_NET) ? 0xFF2855 : 0x38BDF8;
            gfx_rounded_rect(px, 5, pw, 22, 11, (g_priv_cap & CAP_NET) ? 0x3A0A14 : 0x0E2433, 235);
            gfx_rounded_outline(px, 5, pw, 22, 11, pc);
            gfx_circle_aa(px + 10, 16, 3, pc, 255);
            gfx_text_clipped(px + 18, 8, pw - 24, pill, OG_TEXT, &g_font_ui_bold);
        }
    }
}

static void draw_menu_dropdown(int mx, int my) {
    if (g_menu_open < 1 || g_menu_open > 3) return;
    int x = g_menu_x[g_menu_open - 1];
    int y = WM_TOPBAR_H + 4;
    int w = 152;
    int count = (g_menu_open == 1) ? 3 : ((g_menu_open == 2) ? 1 : 5);
    int h = 12 + count * 28;

    gfx_shadow_rounded(x, y, w, h, 9, 8, 130);
    gfx_blur_rect(x, y, w, h, 4);
    gfx_rounded_rect(x, y, w, h, 9, OG_SURFACE_GLASS, 238);
    gfx_rounded_outline(x, y, w, h, 9, og_accent());

    static const char *const m1[3] = { "New", "Save", "Close Window" };
    static const char *const m2[1] = { "Clear" };
    static const char *const m3[5] = { "Maximize", "Snap Left", "Snap Right", "Minimize", "Cycle Theme" };
    const char *const *items = (g_menu_open == 1) ? m1 : ((g_menu_open == 2) ? m2 : m3);

    for (int i = 0; i < count; i++) {
        int iy = y + 6 + i * 28;
        int hov = (mx >= x + 6 && mx < x + w - 6 && my >= iy && my < iy + 24);
        if (hov) gfx_rounded_rect(x + 6, iy, w - 12, 24, 5, og_accent_soft(), 225);
        gfx_text(x + 14, iy + 5, items[i], OG_TEXT, &g_font_ui_bold);
    }
}

static void draw_control_center(int mx, int my) {
    if (!g_cc_open) return;
    uint32_t acc = og_accent(), acc_glow = og_accent_glow();
    g_cc_w = 304; g_cc_h = 314;
    g_cc_x = gfx_width() - g_cc_w - 52; g_cc_y = WM_TOPBAR_H + 6;

    gfx_shadow_rounded(g_cc_x, g_cc_y, g_cc_w, g_cc_h, 12, 10, 140);
    gfx_blur_rect(g_cc_x, g_cc_y, g_cc_w, g_cc_h, 5);
    gfx_rounded_rect(g_cc_x, g_cc_y, g_cc_w, g_cc_h, 12, OG_SURFACE_GLASS, 238);
    gfx_rounded_outline(g_cc_x, g_cc_y, g_cc_w, g_cc_h, 12, acc);

    gfx_text(g_cc_x + 16, g_cc_y + 12, "CONTROL CENTER", acc_glow, &g_font_ui_bold);
    gfx_rect_alpha(g_cc_x + 14, g_cc_y + 32, g_cc_w - 28, 1, OG_BORDER_SUBTLE, 200);

    /* Ghost Mode kill-switch banner */
    int gy = g_cc_y + 42;
    int gh = ghost_mode_enabled();
    gfx_rounded_rect(g_cc_x + 14, gy, g_cc_w - 28, 34, 8, gh ? 0x33270A : OG_SURFACE_DARK, 240);
    gfx_rounded_outline(g_cc_x + 14, gy, g_cc_w - 28, 34, 8, gh ? 0xFBBF24 : OG_BORDER_SUBTLE);
    gfx_text(g_cc_x + 26, gy + 9, gh ? "Ghost Mode: ON (NET Killed)" : "Ghost Mode: OFF",
             gh ? 0xFBBF24 : OG_TEXT, &g_font_ui_bold);
    gfx_text_dec(g_cc_x + g_cc_w - 60, gy + 9, ghost_dropped_packets(), gh ? 0xFBBF24 : OG_TEXT_DIM, &g_font_mono);

    /* Quick toggles: Sound & Lock */
    int sw_y = gy + 44;
    int h_snd = (mx >= g_cc_x + 14 && mx < g_cc_x + 146 && my >= sw_y && my < sw_y + 30);
    gfx_rounded_rect(g_cc_x + 14, sw_y, 132, 30, 7,
                     audio_is_enabled() ? OG_GREEN_SOFT : (h_snd ? OG_SURFACE_HOVER : OG_SURFACE_DARK), 240);
    gfx_rounded_outline(g_cc_x + 14, sw_y, 132, 30, 7, audio_is_enabled() ? OG_OK_GREEN : OG_BORDER_SUBTLE);
    gfx_text(g_cc_x + 36, sw_y + 7, audio_is_enabled() ? "Sound: ON" : "Sound: OFF",
             audio_is_enabled() ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui_bold);

    gfx_rounded_rect(g_cc_x + 158, sw_y, 132, 30, 7, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(g_cc_x + 158, sw_y, 132, 30, 7, config_has_pin() ? acc : OG_BORDER_SUBTLE);
    gfx_text(g_cc_x + 184, sw_y + 7, config_has_pin() ? "Lock Screen" : "No PIN Set",
             config_has_pin() ? OG_TEXT : OG_TEXT_DIM, &g_font_ui_bold);

    int ty = sw_y + 42;
    gfx_text(g_cc_x + 16, ty, "THEME", OG_TEXT_MUTED, &g_font_ui_bold);
    static const char *const tn[3] = { "Crimson", "Cyan", "Emerald" };
    static const uint32_t tc[3] = { 0xDC143C, 0x38BDF8, 0x34D399 };
    for (int i = 0; i < 3; i++) {
        int bx = g_cc_x + 14 + i * 94;
        int sel = ((int)gfx_get_theme() == i);
        gfx_rounded_rect(bx, ty + 18, 88, 24, 6, sel ? OG_SURFACE_HOVER : OG_SURFACE_DARK, 240);
        gfx_rounded_outline(bx, ty + 18, 88, 24, 6, sel ? tc[i] : OG_BORDER_SUBTLE);
        gfx_circle_aa(bx + 12, ty + 30, 4, tc[i], 255);
        gfx_text(bx + 22, ty + 23, tn[i], OG_TEXT, &g_font_ui);
    }

    int wy = ty + 52;
    gfx_text(g_cc_x + 16, wy, "WALLPAPER", OG_TEXT_MUTED, &g_font_ui_bold);
    static const char *const wn[4] = { "Glow", "Aurora", "Grid", "Carbon" };
    for (int i = 0; i < 4; i++) {
        int bx = g_cc_x + 14 + (i % 2) * 140;
        int by = wy + 18 + (i / 2) * 28;
        int sel = ((int)gfx_get_wallpaper() == i);
        gfx_rounded_rect(bx, by, 134, 22, 6, sel ? og_accent_soft() : OG_SURFACE_DARK, 240);
        gfx_rounded_outline(bx, by, 134, 22, 6, sel ? acc : OG_BORDER_SUBTLE);
        gfx_text(bx + 12, by + 4, wn[i], sel ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui_bold);
    }

    int my2 = wy + 80;
    uint64_t pu = pmm_get_used_bytes(), pt = pmm_get_total_bytes();
    size_t hu = heap_get_used_bytes(), ht = heap_get_total_bytes();
    gfx_text(g_cc_x + 16, my2, "RAM", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_dec(g_cc_x + 244, my2, pu / (1024 * 1024), acc_glow, &g_font_ui_bold);
    gfx_text(g_cc_x + 266, my2, "MB", OG_TEXT_DIM, &g_font_ui);
    draw_mini_bar(g_cc_x + 16, my2 + 16, g_cc_w - 32, 6, pu, pt);

    gfx_text(g_cc_x + 16, my2 + 26, "Heap", OG_TEXT_MUTED, &g_font_ui);
    gfx_text_dec(g_cc_x + 244, my2 + 26, hu / 1024, acc_glow, &g_font_ui_bold);
    gfx_text(g_cc_x + 266, my2 + 26, "KB", OG_TEXT_DIM, &g_font_ui);
    draw_mini_bar(g_cc_x + 16, my2 + 42, g_cc_w - 32, 6, hu, ht);
}

static void draw_power_menu(int mx, int my) {
    if (!g_pwr_open) return;
    uint32_t acc = og_accent(), acc_soft = og_accent_soft();
    int has_pin = config_has_pin();
    g_pm_w = 144; g_pm_h = has_pin ? 106 : 74;
    g_pm_x = gfx_width() - g_pm_w - 12; g_pm_y = WM_TOPBAR_H + 6;

    gfx_shadow_rounded(g_pm_x, g_pm_y, g_pm_w, g_pm_h, 10, 8, 125);
    gfx_blur_rect(g_pm_x, g_pm_y, g_pm_w, g_pm_h, 4);
    gfx_rounded_rect(g_pm_x, g_pm_y, g_pm_w, g_pm_h, 10, OG_SURFACE_GLASS, 236);
    gfx_rounded_outline(g_pm_x, g_pm_y, g_pm_w, g_pm_h, 10, acc);

    int iy = g_pm_y + 8;
    if (has_pin) {
        int h = (mx >= g_pm_x + 8 && mx < g_pm_x + g_pm_w - 8 && my >= iy && my < iy + 26);
        gfx_rounded_rect(g_pm_x + 8, iy, g_pm_w - 16, 26, 6, h ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 225);
        gfx_text(g_pm_x + 22, iy + 5, "Lock Screen", OG_TEXT, &g_font_ui_bold);
        iy += 32;
    }
    int hr = (mx >= g_pm_x + 8 && mx < g_pm_x + g_pm_w - 8 && my >= iy && my < iy + 26);
    gfx_rounded_rect(g_pm_x + 8, iy, g_pm_w - 16, 26, 6, hr ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 225);
    gfx_text(g_pm_x + 22, iy + 5, "Reboot", OG_TEXT, &g_font_ui_bold);
    iy += 32;
    int hh = (mx >= g_pm_x + 8 && mx < g_pm_x + g_pm_w - 8 && my >= iy && my < iy + 26);
    gfx_rounded_rect(g_pm_x + 8, iy, g_pm_w - 16, 26, 6, hh ? acc : acc_soft, 230);
    gfx_text(g_pm_x + 22, iy + 5, "Halt OS", OG_TEXT, &g_font_ui_bold);
}

static void draw_perm_modal(int mx, int my) {
    const perm_req_t *r = perm_peek();
    if (!r) return;

    uint64_t guard_ms = 0;
    int guarded = perm_is_guard_active(&guard_ms);

    /* Unspoofable top layer: dim entire desktop behind the system sheet */
    gfx_rect_alpha(0, 0, gfx_width(), gfx_height(), 0x040407, 175);

    int mw = 468, mh = 196;
    int mx0 = (gfx_width() - mw) / 2;
    int my0 = (gfx_height() - mh) / 3;

    gfx_shadow_rounded(mx0, my0, mw, mh, 14, 16, 170);
    gfx_blur_rect(mx0, my0, mw, mh, 5);
    gfx_rounded_rect(mx0, my0, mw, mh, 14, OG_SURFACE_GLASS, 246);
    gfx_rounded_outline(mx0, my0, mw, mh, 14, r->ghost_blocked ? 0xFBBF24 : og_accent());

    gfx_circle_aa(mx0 + 26, my0 + 28, 6, r->ghost_blocked ? 0xFBBF24 : og_accent_glow(), 255);
    gfx_text(mx0 + 40, my0 + 20, r->ghost_blocked ? "Blocked by Ghost Mode" : "Permission Request",
             OG_TEXT, &g_font_ui_bold);
    if (guarded) {
        gfx_text(mx0 + mw - 122, my0 + 22, "Guard: wait", 0xFBBF24, &g_font_mono);
    } else {
        gfx_text(mx0 + mw - 132, my0 + 22, "SYSTEM SHEET", OG_TEXT_DIM, &g_font_mono);
    }

    gfx_text(mx0 + 24, my0 + 56, r->task_name, og_accent_glow(), &g_font_ui_bold);
    gfx_text(mx0 + 24 + gfx_text_measure(r->task_name, &g_font_ui_bold) + 6, my0 + 56,
             "requested", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(mx0 + 24, my0 + 80, caps_bit_name(r->requested_cap), 0x38BDF8, &g_font_mono);
    gfx_text(mx0 + 164, my0 + 80, r->reason, OG_TEXT_MUTED, &g_font_mono);
    gfx_text(mx0 + 24, my0 + 106,
             r->ghost_blocked ? "Ghost Mode is active. Network access cannot be granted."
                              : "Call was denied (-EPERM). Grant for next attempt?",
             OG_TEXT_MUTED, &g_font_ui);

    int by = my0 + mh - 48;
    if (r->ghost_blocked) {
        int hov = (!guarded && mx >= mx0 + mw - 124 && mx < mx0 + mw - 24 && my >= by && my < by + 32);
        gfx_rounded_rect(mx0 + mw - 124, by, 100, 32, 7, hov ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, guarded ? 130 : 240);
        gfx_rounded_outline(mx0 + mw - 124, by, 100, 32, 7, guarded ? OG_BORDER_SUBTLE : 0xFBBF24);
        gfx_text(mx0 + mw - 84, by + 8, "OK", guarded ? OG_TEXT_DIM : OG_TEXT, &g_font_ui_bold);
    } else {
        int h1 = (!guarded && mx >= mx0 + 24 && mx < mx0 + 148 && my >= by && my < by + 32);
        int h2 = (!guarded && mx >= mx0 + 160 && mx < mx0 + 300 && my >= by && my < by + 32);
        int h3 = (!guarded && mx >= mx0 + 312 && mx < mx0 + 444 && my >= by && my < by + 32);
        gfx_rounded_rect(mx0 + 24, by, 124, 32, 7, h1 ? og_accent_glow() : og_accent_soft(), guarded ? 120 : 240);
        gfx_rounded_outline(mx0 + 24, by, 124, 32, 7, guarded ? OG_BORDER_SUBTLE : og_accent());
        gfx_text(mx0 + 48, by + 8, "Allow Once", guarded ? OG_TEXT_DIM : OG_TEXT, &g_font_ui_bold);

        gfx_rounded_rect(mx0 + 160, by, 140, 32, 7, h2 ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, guarded ? 120 : 240);
        gfx_rounded_outline(mx0 + 160, by, 140, 32, 7, guarded ? OG_BORDER_SUBTLE : 0x38BDF8);
        gfx_text(mx0 + 188, by + 8, "While Open", guarded ? OG_TEXT_DIM : OG_TEXT, &g_font_ui_bold);

        gfx_rounded_rect(mx0 + 312, by, 132, 32, 7, h3 ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, guarded ? 120 : 240);
        gfx_rounded_outline(mx0 + 312, by, 132, 32, 7, guarded ? OG_BORDER_SUBTLE : OG_BORDER_LIGHT);
        gfx_text(mx0 + 360, by + 8, "Deny", guarded ? OG_TEXT_DIM : OG_TEXT, &g_font_ui_bold);
    }
}

static void draw_launcher(int mx, int my) {
    if (!g_launcher_open) return;
    uint32_t acc = og_accent(), acc_glow = og_accent_glow(), acc_soft = og_accent_soft();
    g_ln_w = 620; g_ln_h = 408;
    g_ln_x = (gfx_width() - g_ln_w) / 2; g_ln_y = g_dock_y - g_ln_h - 10;

    gfx_shadow_rounded(g_ln_x, g_ln_y, g_ln_w, g_ln_h, 14, 12, 145);
    gfx_blur_rect(g_ln_x, g_ln_y, g_ln_w, g_ln_h, 5);
    gfx_rounded_rect(g_ln_x, g_ln_y, g_ln_w, g_ln_h, 14, OG_SURFACE_GLASS, 238);
    gfx_rounded_outline(g_ln_x, g_ln_y, g_ln_w, g_ln_h, 14, acc);

    gfx_text(g_ln_x + 20, g_ln_y + 14, "APP LAUNCHER  (15 APPS)", acc_glow, &g_font_ui_bold);
    gfx_text(g_ln_x + g_ln_w - 200, g_ln_y + 14, "User:", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(g_ln_x + g_ln_w - 160, g_ln_y + 14, config_get()->username, OG_TEXT, &g_font_ui_bold);
    gfx_rect_alpha(g_ln_x + 16, g_ln_y + 38, g_ln_w - 32, 1, OG_BORDER_SUBTLE, 200);

    int cols = 3, cw = (g_ln_w - 32 - 20) / cols, ch = 60;
    for (int i = 0; i < g_win_count && i < 15; i++) {
        int col = i % cols, row = i / cols;
        int bx = g_ln_x + 16 + col * (cw + 10), by = g_ln_y + 50 + row * (ch + 8);
        int hov = (mx >= bx && mx < bx + cw && my >= by && my < by + ch);
        uint32_t tcol = 0; const char *ttag = "";
        get_trust_tier(&g_windows[i], &tcol, &ttag);

        gfx_rounded_rect(bx, by, cw, ch, 9, hov ? acc_soft : OG_SURFACE_DARK, 240);
        gfx_rounded_outline(bx, by, cw, ch, 9, hov ? acc : (g_windows[i].visible ? OG_BORDER_LIGHT : OG_BORDER_SUBTLE));
        gfx_circle_aa(bx + 14, by + 17, 4, tcol, 255);
        gfx_text_clipped(bx + 24, by + 10, cw - 34, g_windows[i].title, OG_TEXT, &g_font_ui_bold);
        gfx_text(bx + 14, by + 34, ttag, tcol, &g_font_mono);
        if (g_windows[i].cap_badge[0]) gfx_text_clipped(bx + 62, by + 34, 110, g_windows[i].cap_badge, OG_TEXT_MUTED, &g_font_mono);
    }
}

static void draw_dock_icon(int idx, int ix, int iy, int hovered) {
    uint32_t acc = og_accent(), acc_glow = og_accent_glow();
    gfx_rounded_rect(ix, iy, 36, 32, 9, hovered ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 240);
    gfx_rounded_outline(ix, iy, 36, 32, 9, hovered ? OG_BORDER_LIGHT : OG_BORDER_SUBTLE);
    if (idx == -1) {
        gfx_rounded_rect(ix + 10, iy + 8, 6, 6, 2, acc_glow, 255);
        gfx_rounded_rect(ix + 20, iy + 8, 6, 6, 2, OG_TEXT, 240);
        gfx_rounded_rect(ix + 10, iy + 18, 6, 6, 2, OG_TEXT, 240);
        gfx_rounded_rect(ix + 20, iy + 18, 6, 6, 2, acc_glow, 255);
    } else if (idx == 0) {
        gfx_line_aa(ix + 10, iy + 10, ix + 16, iy + 16, acc_glow);
        gfx_line_aa(ix + 16, iy + 16, ix + 10, iy + 22, acc_glow);
        gfx_rounded_rect(ix + 19, iy + 20, 8, 2, 1, OG_TEXT, 255);
    } else if (idx == 1) {
        gfx_rounded_rect(ix + 8, iy + 8, 9, 5, 2, acc_glow, 255);
        gfx_rounded_rect(ix + 8, iy + 11, 20, 14, 3, OG_TEXT, 235);
        gfx_rect(ix + 10, iy + 15, 16, 8, OG_SURFACE_ELEVATED);
        gfx_rect(ix + 10, iy + 14, 16, 1, acc);
    } else if (idx == 2) {
        gfx_rounded_rect(ix + 9, iy + 17, 5, 7, 2, OG_TEXT_MUTED, 255);
        gfx_rounded_rect(ix + 16, iy + 13, 5, 11, 2, OG_TEXT, 255);
        gfx_rounded_rect(ix + 23, iy + 8, 5, 16, 2, acc_glow, 255);
    } else if (idx == 3) {
        gfx_circle_aa(ix + 18, iy + 16, 9, acc_glow, 210);
        gfx_circle_aa(ix + 18, iy + 16, 7, OG_SURFACE_ELEVATED, 255);
        gfx_rect(ix + 10, iy + 15, 16, 2, OG_TEXT);
        gfx_rect(ix + 17, iy + 8, 2, 16, OG_TEXT);
    } else if (idx == 4) {
        gfx_rounded_rect(ix + 9, iy + 6, 18, 20, 3, OG_TEXT, 230);
        gfx_rounded_rect(ix + 12, iy + 10, 12, 2, 1, acc, 255);
        gfx_rect(ix + 12, iy + 15, 11, 2, OG_SURFACE_DARK);
        gfx_rect(ix + 12, iy + 19, 8, 2, OG_SURFACE_DARK);
    } else if (idx == 5) {
        gfx_rounded_rect(ix + 10, iy + 7, 7, 7, 2, OG_TEXT_MUTED, 255);
        gfx_rounded_rect(ix + 19, iy + 7, 7, 7, 2, OG_TEXT_MUTED, 255);
        gfx_rounded_rect(ix + 10, iy + 16, 7, 7, 2, OG_TEXT_MUTED, 255);
        gfx_rounded_rect(ix + 19, iy + 16, 7, 7, 2, acc_glow, 255);
    } else if (idx == 6) {
        gfx_rect(ix + 9, iy + 10, 18, 2, OG_TEXT_MUTED);
        gfx_circle_aa(ix + 14, iy + 11, 3, acc_glow, 255);
        gfx_rect(ix + 9, iy + 16, 18, 2, OG_TEXT_MUTED);
        gfx_circle_aa(ix + 22, iy + 17, 3, OG_TEXT, 255);
        gfx_rect(ix + 9, iy + 22, 18, 2, OG_TEXT_MUTED);
        gfx_circle_aa(ix + 15, iy + 23, 3, acc_glow, 255);
    } else {
        gfx_line_aa(ix + 18, iy + 6, ix + 27, iy + 16, acc_glow);
        gfx_line_aa(ix + 27, iy + 16, ix + 18, iy + 26, acc_glow);
        gfx_line_aa(ix + 18, iy + 26, ix + 9, iy + 16, acc_glow);
        gfx_line_aa(ix + 9, iy + 16, ix + 18, iy + 6, acc_glow);
        gfx_circle_aa(ix + 18, iy + 16, 3, OG_TEXT, 255);
    }
}

static void draw_dock(int mx, int my) {
    static const char *const labels[8] = { "Term", "Files", "Caps", "Web", "Pad", "Calc", "Set", "About" };
    int count = (g_win_count < 8) ? g_win_count : 8;
    if (count == 0) return;

    int slot_w = 62, pad_x = 12;
    g_apps_btn_w = 58;
    g_dock_w = pad_x + g_apps_btn_w + 8 + count * slot_w + pad_x;
    g_dock_h = WM_DOCK_H;
    g_dock_x = (gfx_width() - g_dock_w) / 2;
    g_dock_y = gfx_height() - g_dock_h - WM_DOCK_MARGIN;

    gfx_shadow_rounded(g_dock_x, g_dock_y, g_dock_w, g_dock_h, 16, 10, 115);
    gfx_blur_rect(g_dock_x, g_dock_y, g_dock_w, g_dock_h, 4);
    gfx_rounded_rect(g_dock_x, g_dock_y, g_dock_w, g_dock_h, 16, OG_SURFACE_DARK, 206);
    gfx_rounded_outline(g_dock_x, g_dock_y, g_dock_w, g_dock_h, 16, OG_BORDER_LIGHT);

    int ax = g_dock_x + pad_x;
    int h_apps = (mx >= ax && mx < ax + g_apps_btn_w && my >= g_dock_y && my < g_dock_y + g_dock_h);
    if (h_apps || g_launcher_open) gfx_rounded_rect(ax + 2, g_dock_y + 4, g_apps_btn_w - 4, g_dock_h - 8, 11, og_accent_soft(), 190);
    draw_dock_icon(-1, ax + (g_apps_btn_w - 36) / 2, g_dock_y + 7, h_apps || g_launcher_open);
    int alw = gfx_text_measure("Apps", &g_font_ui_bold);
    gfx_text(ax + (g_apps_btn_w - alw) / 2, g_dock_y + 40, "Apps", OG_TEXT, &g_font_ui_bold);
    gfx_rect_alpha(ax + g_apps_btn_w + 3, g_dock_y + 12, 1, g_dock_h - 24, OG_BORDER_LIGHT, 150);

    int base_x = ax + g_apps_btn_w + 8, tip_x = -1;
    const char *tip_str = 0;
    for (int i = 0; i < count; i++) {
        int sx = base_x + i * slot_w, ix = sx + (slot_w - 36) / 2;
        int lift = spring_to_int(&g_dock_lift[i]);
        int iy = g_dock_y + 7 - lift;
        int hov = (mx >= sx && mx < sx + slot_w && my >= g_dock_y && my < g_dock_y + g_dock_h);
        if (hov) {
            gfx_rounded_rect(sx + 4, g_dock_y + 4, slot_w - 8, g_dock_h - 8, 11, og_accent_soft(), 160);
            tip_x = sx + slot_w / 2; tip_str = g_windows[i].title;
        }
        draw_dock_icon(i, ix, iy, hov);
        int lw = gfx_text_measure(labels[i], &g_font_ui);
        gfx_text(sx + (slot_w - lw) / 2, g_dock_y + 40, labels[i], g_windows[i].visible ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui);
        if (g_windows[i].visible) {
            int active = (!g_windows[i].minimized && g_windows[i].focused);
            int dot_w = active ? 18 : 6;
            gfx_rounded_rect(sx + (slot_w - dot_w) / 2, g_dock_y + g_dock_h - 4, dot_w, 2, 1,
                             active ? og_accent_glow() : OG_TEXT_DIM, 255);
        }
    }

    if (tip_str && !g_launcher_open && !setup_is_active() && !spotlight_is_open()) {
        int tw = gfx_text_measure(tip_str, &g_font_ui_bold) + 18;
        int tx = tip_x - tw / 2, ty = g_dock_y - 28;
        gfx_rounded_rect(tx, ty, tw, 22, 6, OG_SURFACE_GLASS, 238);
        gfx_rounded_outline(tx, ty, tw, 22, 6, og_accent());
        gfx_text(tx + 9, ty + 4, tip_str, OG_TEXT, &g_font_ui_bold);
    }
}

static void draw_snap_preview(void) {
    if (g_snap_preview == 0) return;
    int sw = gfx_width(), usable_h = gfx_height() - WM_TOPBAR_H - WM_DOCK_H - WM_DOCK_MARGIN - 16;
    int x = 6, y = WM_TOPBAR_H + 6, w = sw / 2 - 9, h = usable_h;
    if (g_snap_preview == 2) x = sw / 2 + 3;
    else if (g_snap_preview == 3) { x = 8; w = sw - 16; }
    gfx_rounded_rect(x, y, w, h, 12, og_accent(), 42);
    gfx_rounded_outline(x, y, w, h, 12, og_accent_glow());
}

static void draw_window(win_t *w, int mx, int my) {
    uint32_t acc = og_accent(), acc_glow = og_accent_glow();
    uint32_t trust_col = 0; const char *trust_tag = "";
    get_trust_tier(w, &trust_col, &trust_tag);

    gfx_shadow_rounded(w->x, w->y, w->w, w->h, 12, 10, w->focused ? 130 : 85);
    gfx_blur_rect(w->x, w->y, w->w, WM_TITLEBAR_H, 4);
    gfx_rounded_rect(w->x, w->y, w->w, WM_TITLEBAR_H + 10, 12, w->focused ? 0x191922 : 0x13131A, 238);
    /* Solid high-contrast body keeps text razor-sharp and skips wasted interior alpha-blend */
    gfx_rect(w->x, w->y + WM_TITLEBAR_H, w->w, w->h - WM_TITLEBAR_H - 12, OG_SURFACE_GLASS);
    gfx_rounded_rect(w->x, w->y + w->h - 24, w->w, 24, 12, OG_SURFACE_GLASS, 255);
    gfx_rect_alpha(w->x + 1, w->y + WM_TITLEBAR_H - 1, w->w - 2, 1, OG_BORDER_SUBTLE, 200);

    /* Qubes-style color-coded Trust Dot + tiny subtle tag */
    gfx_circle_aa(w->x + 18, w->y + WM_TITLEBAR_H / 2, 4, trust_col, 255);
    gfx_text(w->x + 30, w->y + 9, w->title, w->focused ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui_bold);
    int tw = gfx_text_measure(w->title, &g_font_ui_bold);
    gfx_text(w->x + 38 + tw, w->y + 10, trust_tag, trust_col, &g_font_mono);

    int mbx = w->x + w->w - (w->resizable ? 82 : 56), mby = w->y + 7;
    int hmin = (mx >= mbx && mx < mbx + 20 && my >= mby && my < mby + 20);
    gfx_rounded_rect(mbx, mby, 20, 20, 10, hmin ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 240);
    gfx_rect(mbx + 6, mby + 10, 8, 2, hmin ? OG_TEXT : OG_TEXT_MUTED);

    if (w->resizable) {
        int xbx = w->x + w->w - 56, xby = w->y + 7;
        int hmax = (mx >= xbx && mx < xbx + 20 && my >= xby && my < xby + 20);
        gfx_rounded_rect(xbx, xby, 20, 20, 10, hmax ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 240);
        gfx_rect_outline(xbx + 6, xby + 6, 8, 8, hmax ? OG_TEXT : OG_TEXT_MUTED);
    }

    int bx = w->x + w->w - 30, by = w->y + 7;
    int hx = (mx >= bx && mx < bx + 20 && my >= by && my < by + 20);
    gfx_rounded_rect(bx, by, 20, 20, 10, hx ? acc : OG_SURFACE_ELEVATED, 240);
    gfx_line_aa(bx + 6, by + 6, bx + 13, by + 13, hx ? OG_TEXT : OG_TEXT_MUTED);
    gfx_line_aa(bx + 13, by + 6, bx + 6, by + 13, hx ? OG_TEXT : OG_TEXT_MUTED);

    gfx_rounded_outline(w->x, w->y, w->w, w->h, 12, w->focused ? trust_col : OG_BORDER_LIGHT);

    if (w->draw_fn) w->draw_fn(w, w->x + 1, w->y + WM_TITLEBAR_H, w->w - 2, w->h - WM_TITLEBAR_H - 1);

    if (w->resizable && !w->maximized) {
        int gx = w->x + w->w - 14, gy = w->y + w->h - 14;
        gfx_line(gx + 3, gy + 11, gx + 11, gy + 3, w->focused ? acc_glow : OG_TEXT_DIM);
        gfx_line(gx + 7, gy + 11, gx + 11, gy + 7, w->focused ? acc_glow : OG_TEXT_DIM);
    }
}

static void draw_lock_screen(int mx, int my) {
    uint32_t acc = og_accent(), acc_glow = og_accent_glow();
    int sw = gfx_width(), sh = gfx_height();
    gfx_rect_alpha(0, 0, sw, sh, 0x050508, 195);
    int cw = 360, ch = 220, cx = (sw - cw) / 2, cy = (sh - ch) / 2;
    gfx_shadow_rounded(cx, cy, cw, ch, 16, 14, 160);
    gfx_blur_rect(cx, cy, cw, ch, 6);
    gfx_rounded_rect(cx, cy, cw, ch, 16, OG_SURFACE_GLASS, 240);
    gfx_rounded_outline(cx, cy, cw, ch, 16, acc);

    int tw = gfx_text_measure("NYX LOCKED", &g_font_display);
    gfx_text(cx + (cw - tw) / 2, cy + 24, "NYX LOCKED", acc_glow, &g_font_display);
    int uw = gfx_text_measure(config_get()->username, &g_font_ui_bold);
    gfx_text(cx + (cw - uw) / 2, cy + 62, config_get()->username, OG_TEXT_MUTED, &g_font_ui_bold);

    gfx_rounded_rect(cx + 36, cy + 94, cw - 72, 36, 8, OG_SURFACE_DARK, 245);
    gfx_rounded_outline(cx + 36, cy + 94, cw - 72, 36, 8, g_lock_err ? OG_CRIMSON_GLOW : acc);
    char stars[NYX_PIN_MAX];
    size_t pl = w_strlen(g_lock_input);
    for (size_t i = 0; i < pl; i++) stars[i] = '*';
    stars[pl] = '\0';
    gfx_text(cx + 50, cy + 104, (pl > 0) ? stars : "Enter PIN...", (pl > 0) ? OG_TEXT : OG_TEXT_DIM, &g_font_mono);
    if (g_lock_err) {
        int ew = gfx_text_measure("Incorrect PIN", &g_font_ui_bold);
        gfx_text(cx + (cw - ew) / 2, cy + 138, "Incorrect PIN", OG_CRIMSON_GLOW, &g_font_ui_bold);
    }
    int bx = cx + 110, by = cy + 166, bw = 140, bh = 32;
    int hov = (mx >= bx && mx < bx + bw && my >= by && my < by + bh);
    gfx_rounded_rect(bx, by, bw, bh, 8, hov ? acc_glow : acc, 240);
    int lw = gfx_text_measure("Unlock", &g_font_ui_bold);
    gfx_text(bx + (bw - lw) / 2, by + 8, "Unlock", OG_TEXT, &g_font_ui_bold);
}

static void render_frame(int mx, int my) {
    uint64_t t0 = perf_now_us();
    gfx_cursor_invalidate();

    int overlays = (g_launcher_open || g_menu_open || g_cc_open || g_pwr_open ||
                    spotlight_is_open() || setup_is_active() || g_locked ||
                    perm_peek() != 0 || g_snap_preview != 0);

    if (g_full_damage || overlays || gfx_damage_count() == 0) {
        gfx_damage_reset();
        gfx_damage_add(0, 0, gfx_width(), gfx_height());
    }
    gfx_damage_merge();

    int order[WM_MAX_WINDOWS], n = 0;
    for (int i = 0; i < g_win_count; i++) if (g_windows[i].visible && !g_windows[i].minimized) order[n++] = i;
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) {
        if (g_windows[order[j]].z_order < g_windows[order[i]].z_order) {
            int tmp = order[i]; order[i] = order[j]; order[j] = tmp;
        }
    }

    int dcount = gfx_damage_count();
    for (int di = 0; di < dcount; di++) {
        gfx_rect_i_t dr;
        if (!gfx_damage_get(di, &dr)) continue;

        gfx_set_clip(dr.x, dr.y, dr.w, dr.h);
        gfx_begin_frame_rect(dr.x, dr.y, dr.w, dr.h);

        if (g_snap_preview != 0) draw_snap_preview();
        for (int i = 0; i < n; i++) {
            win_t *w = &g_windows[order[i]];
            if (rect_intersects(w->x - 14, w->y - 14, w->w + 28, w->h + 32, &dr)) {
                draw_window(w, mx, my);
            }
        }

        if (rect_intersects(0, 0, gfx_width(), WM_TOPBAR_H + 2, &dr)) {
            draw_topbar(mx, my);
        }
        if (rect_intersects(g_dock_x - 14, g_dock_y - 32, g_dock_w + 28, g_dock_h + 48, &dr)) {
            draw_dock(mx, my);
        }
        if (g_launcher_open)      draw_launcher(mx, my);
        if (g_menu_open)          draw_menu_dropdown(mx, my);
        if (g_cc_open)            draw_control_center(mx, my);
        if (g_pwr_open)           draw_power_menu(mx, my);
        if (spotlight_is_open())  spotlight_draw(mx, my);
        if (setup_is_active())    setup_draw(mx, my);
        if (perm_peek() != 0)     draw_perm_modal(mx, my);
        if (g_locked)             draw_lock_screen(mx, my);
    }

    gfx_reset_clip();
    if (g_last_mx >= 0 && g_last_my >= 0) {
        gfx_damage_add(g_last_mx, g_last_my, 12, 16);
    }
    gfx_cursor_draw_cached(mx, my);
    gfx_damage_add(mx, my, 12, 16);
    gfx_damage_merge();

    uint64_t t1 = perf_now_us();
    uint64_t dirty_px = gfx_present_damage();
    uint64_t t2 = perf_now_us();

    uint64_t comp_us = (t1 >= t0) ? (t1 - t0) : 0;
    uint64_t pres_us = (t2 >= t1) ? (t2 - t1) : 0;
    uint32_t missed = (comp_us + pres_us > 16667ULL) ? 1U : 0U;
    perf_record_frame(comp_us, pres_us, dirty_px, missed);

    gfx_damage_reset();
    g_full_damage = 0;
    g_last_mx = mx; g_last_my = my; g_dirty = 0;
}

static void try_unlock(void) {
    if (config_verify_pin(g_lock_input)) { g_locked = 0; g_lock_input[0] = '\0'; g_lock_err = 0; }
    else { g_lock_input[0] = '\0'; g_lock_err = 1; }
    g_dirty = 1;
}

static void handle_mouse_press(int mx, int my) {
    if (g_locked) {
        int cx = (gfx_width() - 360) / 2, cy = (gfx_height() - 220) / 2;
        if (mx >= cx + 110 && mx < cx + 250 && my >= cy + 166 && my < cy + 198) try_unlock();
        return;
    }
    if (setup_is_active()) { setup_handle_click(mx, my); return; }
    if (spotlight_is_open()) { spotlight_handle_click(mx, my); return; }

    /* Non-blocking unspoofable Permission Request modal (with 500 ms clickjack guard) */
    const perm_req_t *pr = perm_peek();
    if (pr) {
        if (perm_is_guard_active(0)) {
            g_dirty = 1;
            return; /* Swallow all clicks during first 500 ms */
        }
        int mw = 468, mh = 196;
        int mx0 = (gfx_width() - mw) / 2, my0 = (gfx_height() - mh) / 3;
        int by = my0 + mh - 48;
        if (mx >= mx0 && mx < mx0 + mw && my >= my0 && my < my0 + mh) {
            if (pr->ghost_blocked) {
                if (mx >= mx0 + mw - 124 && mx < mx0 + mw - 24 && my >= by && my < by + 32) perm_resolve_deny();
            } else {
                if (my >= by && my < by + 32) {
                    if (mx >= mx0 + 24 && mx < mx0 + 148) perm_resolve_allow_once();
                    else if (mx >= mx0 + 160 && mx < mx0 + 300) perm_resolve_allow_session();
                    else if (mx >= mx0 + 312 && mx < mx0 + 444) perm_resolve_deny();
                }
            }
            g_dirty = 1;
        }
        return; /* Modal swallows clicks outside itself while active */
    }

    /* Menu bar dropdowns */
    if (g_menu_open >= 1 && g_menu_open <= 3) {
        int x = g_menu_x[g_menu_open - 1], y = WM_TOPBAR_H + 4, w = 152;
        int count = (g_menu_open == 1) ? 3 : ((g_menu_open == 2) ? 1 : 5);
        int h = 12 + count * 28;
        if (mx >= x && mx < x + w && my >= y && my < y + h) {
            int idx = (my - (y + 6)) / 28;
            win_t *fw = get_focused_window();
            int open_m = g_menu_open; g_menu_open = 0;
            if (open_m == 1) {
                if (idx == 0 && fw) apps_menu_action(fw->id, 0);
                else if (idx == 1 && fw) apps_menu_action(fw->id, 1);
                else if (idx == 2) close_focused_window();
            } else if (open_m == 2 && idx == 0 && fw) {
                apps_menu_action(fw->id, 2);
            } else if (open_m == 3) {
                if (idx == 0 && fw) toggle_maximize(fw);
                else if (idx == 1 && fw) snap_window(fw, 1);
                else if (idx == 2 && fw) snap_window(fw, 2);
                else if (idx == 3 && fw) { fw->minimized = 1; fw->focused = 0; promote_next_visible(); }
                else if (idx == 4) { og_theme_t nt = (og_theme_t)(((int)gfx_get_theme() + 1) % 3); gfx_set_theme(nt); config_get()->theme = nt; }
            }
            g_dirty = 1;
            return;
        }
        g_menu_open = 0;
    }

    if (g_cc_open) {
        if (mx >= g_cc_x && mx < g_cc_x + g_cc_w && my >= g_cc_y && my < g_cc_y + g_cc_h) {
            int gy = g_cc_y + 42;
            if (my >= gy && my < gy + 34 && mx >= g_cc_x + 14 && mx < g_cc_x + g_cc_w - 14) {
                ghost_mode_set(!ghost_mode_enabled()); g_dirty = 1; return;
            }
            int sw_y = gy + 44;
            if (my >= sw_y && my < sw_y + 30) {
                if (mx >= g_cc_x + 14 && mx < g_cc_x + 146) { audio_set_enabled(!audio_is_enabled()); config_get()->sound_enabled = audio_is_enabled(); }
                else if (mx >= g_cc_x + 158 && mx < g_cc_x + 290 && config_has_pin()) wm_lock_screen();
                g_dirty = 1; return;
            }
            int ty = sw_y + 42;
            if (my >= ty + 18 && my < ty + 42) {
                for (int i = 0; i < 3; i++) {
                    int bx = g_cc_x + 14 + i * 94;
                    if (mx >= bx && mx < bx + 88) { gfx_set_theme((og_theme_t)i); config_get()->theme = (og_theme_t)i; g_dirty = 1; return; }
                }
            }
            int wy = ty + 52;
            for (int i = 0; i < 4; i++) {
                int bx = g_cc_x + 14 + (i % 2) * 140, by = wy + 18 + (i / 2) * 28;
                if (mx >= bx && mx < bx + 134 && my >= by && my < by + 22) {
                    gfx_set_wallpaper((og_wallpaper_t)i); config_get()->wallpaper = (og_wallpaper_t)i; g_dirty = 1; return;
                }
            }
            return;
        }
        g_cc_open = 0;
    }

    if (g_pwr_open) {
        if (mx >= g_pm_x && mx < g_pm_x + g_pm_w && my >= g_pm_y && my < g_pm_y + g_pm_h) {
            int iy = g_pm_y + 8;
            if (config_has_pin()) { if (my >= iy && my < iy + 26) { wm_lock_screen(); return; } iy += 32; }
            if (my >= iy && my < iy + 26) { g_pwr_open = 0; shell_execute("reboot"); return; }
            iy += 32;
            if (my >= iy && my < iy + 26) { g_pwr_open = 0; shell_execute("halt"); return; }
            return;
        }
        g_pwr_open = 0;
    }

    if (g_launcher_open) {
        if (mx >= g_ln_x && mx < g_ln_x + g_ln_w && my >= g_ln_y && my < g_ln_y + g_ln_h) {
            int cols = 3, cw = (g_ln_w - 32 - 20) / cols, ch = 60;
            for (int i = 0; i < g_win_count && i < 15; i++) {
                int bx = g_ln_x + 16 + (i % cols) * (cw + 10), by = g_ln_y + 50 + (i / cols) * (ch + 8);
                if (mx >= bx && mx < bx + cw && my >= by && my < by + ch) { wm_open_or_focus(i); return; }
            }
            return;
        }
        g_launcher_open = 0;
    }

    /* Topbar hits */
    if (my >= 0 && my < WM_TOPBAR_H) {
        for (int i = 0; i < 3; i++) {
            if (mx >= g_menu_x[i] && mx < g_menu_x[i] + g_menu_w[i]) {
                g_menu_open = (g_menu_open == i + 1) ? 0 : (i + 1);
                g_cc_open = 0; g_pwr_open = 0; g_dirty = 1; return;
            }
        }
        if (g_priv_w > 0 && mx >= g_priv_x && mx < g_priv_x + g_priv_w) {
            if (g_priv_pid > 0 && g_priv_cap != 0) {
                (void)task_revoke_cap(g_priv_pid, g_priv_cap);
            }
            g_dirty = 1;
            return;
        }
        if (mx >= g_srch_x && mx < g_srch_x + g_srch_w) { spotlight_toggle(); return; }
        if (mx >= g_gh_x && mx < g_gh_x + g_gh_w) { ghost_mode_set(!ghost_mode_enabled()); g_dirty = 1; return; }
        if (mx >= g_cc_trig_x && mx < g_cc_trig_x + g_cc_trig_w) { g_cc_open = !g_cc_open; g_pwr_open = 0; g_dirty = 1; return; }
        if (mx >= g_pwr_x && mx < g_pwr_x + g_pwr_w) { g_pwr_open = !g_pwr_open; g_cc_open = 0; g_dirty = 1; return; }
        if (mx >= g_cli_x && mx < g_cli_x + g_cli_w) { g_running = 0; return; }
        return;
    }

    if (my >= g_dock_y && my < g_dock_y + g_dock_h && mx >= g_dock_x && mx < g_dock_x + g_dock_w) {
        int ax = g_dock_x + 12;
        if (mx >= ax && mx < ax + g_apps_btn_w) { g_launcher_open = !g_launcher_open; g_dirty = 1; return; }
        int rel_x = mx - (ax + g_apps_btn_w + 8);
        int count = (g_win_count < 8) ? g_win_count : 8;
        if (rel_x >= 0) { int idx = rel_x / 62; if (idx >= 0 && idx < count) wm_open_or_focus(idx); }
        return;
    }

    int hit = hit_test_window(mx, my);
    if (hit < 0) return;
    win_t *w = &g_windows[hit];
    set_focus(hit);

    int mbx = w->x + w->w - (w->resizable ? 82 : 56), mby = w->y + 7;
    if (mx >= mbx && mx < mbx + 20 && my >= mby && my < mby + 20) { w->minimized = 1; w->focused = 0; promote_next_visible(); g_dirty = 1; return; }
    if (w->resizable && mx >= w->x + w->w - 56 && mx < w->x + w->w - 36 && my >= w->y + 7 && my < w->y + 27) { toggle_maximize(w); return; }
    if (mx >= w->x + w->w - 30 && mx < w->x + w->w - 10 && my >= w->y + 7 && my < w->y + 27) { w->visible = 0; w->minimized = 0; w->focused = 0; promote_next_visible(); g_dirty = 1; return; }
    if (w->resizable && !w->maximized && mx >= w->x + w->w - 18 && my >= w->y + w->h - 18) {
        g_resize_win_id = hit; g_resize_start_mx = mx; g_resize_start_my = my; g_resize_start_w = w->w; g_resize_start_h = w->h; return;
    }
    if (my >= w->y && my < w->y + WM_TITLEBAR_H) {
        if (!w->maximized) { g_drag_win_id = hit; g_drag_off_x = mx - w->x; g_drag_off_y = my - w->y; }
        return;
    }

    int rx = mx - (w->x + 1), ry = my - (w->y + WM_TITLEBAR_H);
    if (w->click_fn) { w->click_fn(w, rx, ry, 0); g_dirty = 1; }
    if (w->drag_fn)  { g_content_drag_id = hit; }
}

void wm_run(void) {
    if (!g_fb) return;
    if (gfx_init(g_fb) != 0) {
        fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
        fb_print("  [ERR] Failed to allocate Obsidian Glass backbuffers.\n");
        fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
        return;
    }
    if (!g_apps_created) { apps_create_all(); g_apps_created = 1; }
    if (!config_is_setup_done() || g_open_setup_on_run) { g_open_setup_on_run = 0; setup_start(); }
    if (g_lock_on_run) { g_lock_on_run = 0; g_locked = config_has_pin() ? 1 : 0; }
    if (g_perfdrag_on_run) {
        g_perfdrag_on_run = 0;
        win_t *fw = get_focused_window();
        perf_drag_start(fw ? fw->x : 260, fw ? fw->y : 140);
    }

    privacy_set_desktop_mode(1);
    keyboard_set_gui_mode(1);
    for (int i = 0; i < 8; i++) spring_init(&g_dock_lift[i], 0);
    g_drag_win_id = -1; g_resize_win_id = -1; g_content_drag_id = -1; g_snap_preview = 0;
    g_pwr_open = 0; g_cc_open = 0; g_launcher_open = 0; g_menu_open = 0;
    g_running = 1; g_dirty = 1; g_full_damage = 1; g_last_mx = -1; g_last_my = -1;
    g_next_sim_us = perf_now_us();
    g_next_present_us = g_next_sim_us;
    gfx_damage_reset();

    uint64_t last_refresh_tick = pit_get_ticks();
    mouse_state_t ms;

    while (g_running) {
        mouse_get_state(&ms);
        if (ms.left_pressed) { handle_mouse_press(ms.x, ms.y); g_full_damage = 1; g_dirty = 1; }
        if (ms.left_released) {
            if (g_drag_win_id >= 0 && g_snap_preview != 0) {
                snap_window(&g_windows[g_drag_win_id], g_snap_preview);
                g_full_damage = 1;
            }
            g_drag_win_id = -1; g_resize_win_id = -1; g_content_drag_id = -1; g_snap_preview = 0;
        }
        if (g_resize_win_id >= 0 && ms.left && ms.moved) {
            win_t *rw = &g_windows[g_resize_win_id];
            damage_win_padded(rw->x, rw->y, rw->w, rw->h);
            int nw = g_resize_start_w + (ms.x - g_resize_start_mx);
            int nh = g_resize_start_h + (ms.y - g_resize_start_my);
            int max_w = gfx_width() - rw->x - 4, max_h = gfx_height() - rw->y - WM_DOCK_H - WM_DOCK_MARGIN - 4;
            if (nw < rw->min_w) nw = rw->min_w;
            if (nh < rw->min_h) nh = rw->min_h;
            if (nw > max_w) nw = max_w;
            if (nh > max_h) nh = max_h;
            rw->w = nw; rw->h = nh;
            damage_win_padded(rw->x, rw->y, rw->w, rw->h);
            g_dirty = 1;
        } else if (g_drag_win_id >= 0 && ms.left && ms.moved) {
            win_t *dw = &g_windows[g_drag_win_id];
            damage_win_padded(dw->x, dw->y, dw->w, dw->h);
            int nx = ms.x - g_drag_off_x, ny = ms.y - g_drag_off_y;
            if (nx < 0) nx = 0;
            if (ny < WM_TOPBAR_H) ny = WM_TOPBAR_H;
            if (nx > gfx_width() - 80) nx = gfx_width() - 80;
            if (ny > gfx_height() - WM_DOCK_H - 42) ny = gfx_height() - WM_DOCK_H - 42;
            dw->x = nx; dw->y = ny;
            damage_win_padded(dw->x, dw->y, dw->w, dw->h);
            if (ms.x <= 8) g_snap_preview = 1;
            else if (ms.x >= gfx_width() - 9) g_snap_preview = 2;
            else if (ms.y <= WM_TOPBAR_H + 4) g_snap_preview = 3;
            else g_snap_preview = 0;
            g_dirty = 1;
        } else if (g_content_drag_id >= 0 && ms.left && ms.moved) {
            win_t *cw = &g_windows[g_content_drag_id];
            if (cw->drag_fn) {
                cw->drag_fn(cw, ms.x - (cw->x + 1), ms.y - (cw->y + WM_TITLEBAR_H));
                damage_win_padded(cw->x, cw->y, cw->w, cw->h);
                g_dirty = 1;
            }
        } else if (ms.moved) {
            int new_hov = -1;
            if (ms.y >= g_dock_y && ms.y < g_dock_y + g_dock_h &&
                ms.x >= g_dock_x + 12 + g_apps_btn_w + 8 && ms.x < g_dock_x + g_dock_w) {
                int idx = (ms.x - (g_dock_x + 12 + g_apps_btn_w + 8)) / 62;
                int count = (g_win_count < 8) ? g_win_count : 8;
                if (idx >= 0 && idx < count) new_hov = idx;
            }
            if (new_hov != g_hovered_dock) {
                g_hovered_dock = new_hov;
                gfx_damage_add(g_dock_x - 14, g_dock_y - 32, g_dock_w + 28, g_dock_h + 48);
                g_dirty = 1;
            }
        }

        char key;
        while (keyboard_poll_key(&key)) {
            if (g_locked) {
                size_t len = w_strlen(g_lock_input);
                if (key == '\n') try_unlock();
                else if (key == '\b' && len > 0) { g_lock_input[len - 1] = '\0'; g_dirty = 1; }
                else if (key >= 0x20 && key <= 0x7E && len + 1 < NYX_PIN_MAX) {
                    g_lock_input[len] = key; g_lock_input[len + 1] = '\0'; g_lock_err = 0; g_dirty = 1;
                }
                g_full_damage = 1;
                continue;
            }
            if (setup_is_active()) {
                if (key == KEY_ESC) setup_handle_key('\n');
                else setup_handle_key(key);
                g_full_damage = 1; g_dirty = 1;
                continue;
            }
            if (key == KEY_CTRL_SPACE) {
                spotlight_toggle();
                g_full_damage = 1; g_dirty = 1;
                continue;
            }
            if (spotlight_is_open()) {
                spotlight_handle_key(key);
                g_full_damage = 1; g_dirty = 1;
                continue;
            }
            if (key == KEY_ESC) {
                if (g_menu_open) { g_menu_open = 0; g_full_damage = 1; g_dirty = 1; }
                else if (g_cc_open) { g_cc_open = 0; g_full_damage = 1; g_dirty = 1; }
                else if (g_pwr_open) { g_pwr_open = 0; g_full_damage = 1; g_dirty = 1; }
                else if (g_launcher_open) { g_launcher_open = 0; g_full_damage = 1; g_dirty = 1; }
                else { g_running = 0; break; }
            } else if (key == KEY_ALT_TAB) cycle_focus_alt_tab();
            else if (key == KEY_ALT_LEFT)  { snap_window(get_focused_window(), 1); g_full_damage = 1; }
            else if (key == KEY_ALT_RIGHT) { snap_window(get_focused_window(), 2); g_full_damage = 1; }
            else if (key == KEY_CTRL_T)    wm_open_or_focus(0);
            else if (key == KEY_CTRL_F)    wm_open_or_focus(1);
            else if (key == KEY_CTRL_W)    wm_open_or_focus(3);
            else if (key == KEY_CTRL_E)    wm_open_or_focus(4);
            else if (key == KEY_CTRL_Q)    close_focused_window();
            else {
                win_t *fw = get_focused_window();
                if (fw && fw->key_fn) {
                    fw->key_fn(fw, key);
                    damage_win_padded(fw->x, fw->y, fw->w, fw->h);
                    g_dirty = 1;
                }
            }
        }

        uint64_t now_tick = pit_get_ticks();
        if (now_tick - last_refresh_tick >= 100) {
            last_refresh_tick = now_tick;
            /* Refresh only topbar (1 Hz clock/RAM/privacy pill) when idle */
            gfx_damage_add(0, 0, gfx_width(), WM_TOPBAR_H + 2);
            g_dirty = 1;
        }
        if (perm_is_guard_active(0)) {
            g_full_damage = 1;
            g_dirty = 1;
        }

        uint64_t now_us = perf_now_us();

        /* 120 Hz fixed-timestep spring simulation (max 4 catch-up steps) */
        int anim_active = 0;
        int steps = 0;
        while (now_us >= g_next_sim_us && steps < 4) {
            g_next_sim_us += 8333ULL;
            for (int i = 0; i < 8; i++) {
                int32_t target = spring_from_int((i == g_hovered_dock) ? 4 : 0);
                spring_step(&g_dock_lift[i], target);
                if (spring_is_active(&g_dock_lift[i], target)) {
                    anim_active = 1;
                }
            }
            steps++;
        }
        if (now_us >= g_next_sim_us) {
            g_next_sim_us = now_us + 8333ULL;
        }
        if (anim_active) {
            gfx_damage_add(g_dock_x - 14, g_dock_y - 32, g_dock_w + 28, g_dock_h + 48);
            g_dirty = 1;
        }

        int px = ms.x, py = ms.y;
        if (perf_drag_active()) {
            int dx = 0, dy = 0;
            if (perf_drag_step(&dx, &dy)) {
                win_t *fw = get_focused_window();
                if (fw && !fw->maximized) {
                    if (g_prev_win_w > 0) {
                        damage_win_padded(g_prev_win_x, g_prev_win_y, g_prev_win_w, g_prev_win_h);
                    } else {
                        damage_win_padded(fw->x, fw->y, fw->w, fw->h);
                    }
                    fw->x = dx;
                    fw->y = (dy < WM_TOPBAR_H) ? WM_TOPBAR_H : dy;
                    g_prev_win_x = fw->x; g_prev_win_y = fw->y;
                    g_prev_win_w = fw->w; g_prev_win_h = fw->h;
                    damage_win_padded(fw->x, fw->y, fw->w, fw->h);
                    px = dx + 120; py = fw->y + 16;
                }
                g_dirty = 1;
            } else {
                g_prev_win_w = 0;
                g_full_damage = 1;
                g_dirty = 1;
            }
        }

        /* 60 Hz frame pacing: present only when dirty and frame slot is ready */
        if (g_dirty && g_running && now_us >= g_next_present_us) {
            g_next_present_us = now_us + 16667ULL;
            render_frame(px, py);
        } else if (g_running && ms.moved && (ms.x != g_last_mx || ms.y != g_last_my)) {
            gfx_cursor_restore_cached(1);
            gfx_cursor_draw_cached(ms.x, ms.y);
            gfx_present_rect(ms.x, ms.y, 12, 16);
            g_last_mx = ms.x; g_last_my = ms.y;
        } else if (g_running) {
            uint64_t id0 = perf_now_us();
            __asm__ volatile ("hlt");
            uint64_t id1 = perf_now_us();
            if (id1 > id0) perf_add_idle_us(id1 - id0);
        }
        perf_tick();
    }

    privacy_set_desktop_mode(0);
    fb_set_capture_hook(0);
    keyboard_set_gui_mode(0);
    shell_execute("clear");
}
