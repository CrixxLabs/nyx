#include "wm.h"
#include "compositor.h"
#include "font_aa.h"
#include "mouse.h"
#include "keyboard.h"
#include "framebuffer.h"
#include "idt.h"
#include "pmm.h"
#include "net.h"
#include "config.h"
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
static int    g_launcher_open                   = 0;
static int    g_locked                          = 0;
static char   g_lock_input[NYX_PIN_MAX];
static int    g_lock_err                        = 0;
static int    g_open_setup_on_run               = 0;
static int    g_lock_on_run                     = 0;

static int    g_drag_win_id                     = -1;
static int    g_drag_off_x                      = 0;
static int    g_drag_off_y                      = 0;
static int    g_content_drag_id                 = -1;

static int    g_resize_win_id                   = -1;
static int    g_resize_start_mx                 = 0;
static int    g_resize_start_my                 = 0;
static int    g_resize_start_w                  = 0;
static int    g_resize_start_h                  = 0;

/* Track last cursor position for fast zero-flicker cursor-only blits */
static int    g_last_mx = -1;
static int    g_last_my = -1;

/* Dock, Launcher & Topbar hit geometry */
static int    g_dock_x = 0, g_dock_y = 0, g_dock_w = 0, g_dock_h = WM_DOCK_H;
static int    g_apps_btn_w = 56;
static int    g_cli_x  = 0, g_cli_y  = 5, g_cli_w  = 46, g_cli_h = 22;
static int    g_pwr_x  = 0, g_pwr_y  = 5, g_pwr_w  = 48, g_pwr_h = 22;
static int    g_pm_x   = 0, g_pm_y   = 38, g_pm_w  = 144, g_pm_h = 74;
static int    g_ln_x   = 0, g_ln_y   = 0, g_ln_w   = 560, g_ln_h = 340;

static void copy_str(char *dst, const char *src, int max_len) {
    int i = 0;
    while (src && src[i] != '\0' && i + 1 < max_len) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static size_t w_strlen(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') n++;
    return n;
}

static void format_clock(char out[6], uint64_t secs) {
    uint64_t mins = (secs / 60) % 100;
    uint64_t rem  = secs % 60;
    out[0] = (char)('0' + (mins / 10));
    out[1] = (char)('0' + (mins % 10));
    out[2] = ':';
    out[3] = (char)('0' + (rem / 10));
    out[4] = (char)('0' + (rem % 10));
    out[5] = '\0';
}

static void format_ram_mib(char out[16], uint64_t mib) {
    char rev[12];
    int r = 0;
    if (mib == 0) rev[r++] = '0';
    else {
        while (mib > 0 && r < 11) {
            rev[r++] = (char)('0' + (mib % 10));
            mib /= 10;
        }
    }
    int k = 0;
    while (r > 0) out[k++] = rev[--r];
    out[k++] = ' ';
    out[k++] = 'M';
    out[k++] = 'B';
    out[k]   = '\0';
}

void wm_init(struct limine_framebuffer *fb) {
    g_fb             = fb;
    g_win_count      = 0;
    g_apps_created   = 0;
    g_top_z          = 1;
    g_drag_win_id    = -1;
    g_resize_win_id  = -1;
    g_content_drag_id = -1;
    g_pwr_open       = 0;
    g_launcher_open  = 0;
    g_locked         = 0;
    g_lock_input[0]  = '\0';
    g_lock_err       = 0;

    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        g_windows[i].id           = i;
        g_windows[i].visible      = 0;
        g_windows[i].minimized    = 0;
        g_windows[i].maximized    = 0;
        g_windows[i].focused      = 0;
        g_windows[i].z_order      = 0;
        g_windows[i].title[0]     = '\0';
        g_windows[i].shortcut[0]  = '\0';
        g_windows[i].cap_badge[0] = '\0';
        g_windows[i].draw_fn      = 0;
        g_windows[i].click_fn     = 0;
        g_windows[i].drag_fn      = 0;
        g_windows[i].key_fn       = 0;
        g_windows[i].app_state    = 0;
    }
}

void wm_request_exit(void)   { g_running = 0; }
void wm_request_redraw(void) { g_dirty = 1; }

void wm_lock_screen(void) {
    if (!config_has_pin()) return;
    g_lock_input[0] = '\0';
    g_lock_err      = 0;
    g_pwr_open      = 0;
    g_launcher_open = 0;
    g_locked        = 1;
    g_lock_on_run   = 1;
    g_dirty         = 1;
}

void wm_open_setup(void) {
    g_launcher_open     = 0;
    g_pwr_open          = 0;
    g_open_setup_on_run = 1;
    setup_start();
    g_dirty = 1;
}

static void set_focus(int win_id) {
    for (int i = 0; i < g_win_count; i++) {
        g_windows[i].focused = (i == win_id) ? 1 : 0;
    }
    if (win_id >= 0 && win_id < g_win_count) {
        g_windows[win_id].z_order = ++g_top_z;
    }
    g_dirty = 1;
}

void wm_open_or_focus(int win_id) {
    if (win_id < 0 || win_id >= g_win_count) return;
    g_windows[win_id].visible   = 1;
    g_windows[win_id].minimized = 0;
    g_launcher_open = 0;
    set_focus(win_id);
}

static void promote_next_visible(void) {
    int best = -1, best_z = -1;
    for (int j = 0; j < g_win_count; j++) {
        if (g_windows[j].visible && !g_windows[j].minimized &&
            g_windows[j].z_order > best_z) {
            best_z = g_windows[j].z_order;
            best   = j;
        }
    }
    if (best >= 0) set_focus(best);
}

static void cycle_focus_alt_tab(void) {
    int cur = -1;
    for (int i = 0; i < g_win_count; i++) {
        if (g_windows[i].visible && !g_windows[i].minimized && g_windows[i].focused) {
            cur = i;
            break;
        }
    }
    for (int step = 1; step <= g_win_count; step++) {
        int cand = (cur + step + g_win_count) % g_win_count;
        if (g_windows[cand].visible && !g_windows[cand].minimized) {
            set_focus(cand);
            return;
        }
    }
}

static void close_focused_window(void) {
    for (int i = 0; i < g_win_count; i++) {
        if (g_windows[i].visible && !g_windows[i].minimized && g_windows[i].focused) {
            g_windows[i].visible   = 0;
            g_windows[i].minimized = 0;
            g_windows[i].focused   = 0;
            promote_next_visible();
            g_dirty = 1;
            return;
        }
    }
}

static void toggle_maximize(win_t *w) {
    if (!w->resizable) return;
    if (!w->maximized) {
        w->saved_x = w->x;
        w->saved_y = w->y;
        w->saved_w = w->w;
        w->saved_h = w->h;
        w->x = 8;
        w->y = WM_TOPBAR_H + 6;
        w->w = gfx_width() - 16;
        w->h = gfx_height() - WM_TOPBAR_H - WM_DOCK_H - WM_DOCK_MARGIN - 16;
        w->maximized = 1;
    } else {
        w->x = w->saved_x;
        w->y = w->saved_y;
        w->w = w->saved_w;
        w->h = w->saved_h;
        w->maximized = 0;
    }
    g_dirty = 1;
}

win_t *wm_create_window(const char *title, int x, int y, int w, int h,
                        int resizable, int min_w, int min_h,
                        win_draw_fn_t draw_fn, win_click_fn_t click_fn,
                        win_key_fn_t key_fn, void *app_state) {
    if (g_win_count >= WM_MAX_WINDOWS) return 0;

    int id = g_win_count++;
    win_t *win = &g_windows[id];
    win->id        = id;
    copy_str(win->title, title, (int)sizeof(win->title));
    win->x         = x;
    win->y         = y;
    win->w         = w;
    win->h         = h;
    win->saved_x   = x;
    win->saved_y   = y;
    win->saved_w   = w;
    win->saved_h   = h;
    win->min_w     = min_w;
    win->min_h     = min_h;
    win->resizable = resizable;
    win->maximized = 0;
    win->visible   = 1;
    win->minimized = 0;
    win->z_order   = ++g_top_z;
    win->focused   = 0;
    win->draw_fn   = draw_fn;
    win->click_fn  = click_fn;
    win->drag_fn   = 0;
    win->key_fn    = key_fn;
    win->app_state = app_state;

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
        if (g_windows[i].visible && !g_windows[i].minimized && g_windows[i].focused) {
            return &g_windows[i];
        }
    }
    return 0;
}

static int hit_test_window(int mx, int my) {
    int best_id = -1;
    int best_z  = -1;
    for (int i = 0; i < g_win_count; i++) {
        win_t *w = &g_windows[i];
        if (!w->visible || w->minimized) continue;
        if (mx >= w->x && mx < w->x + w->w &&
            my >= w->y && my < w->y + w->h &&
            w->z_order > best_z) {
            best_z  = w->z_order;
            best_id = i;
        }
    }
    return best_id;
}

/* --------------------------------------------------------------------------
 * Top Bar, Power Menu, App Launcher & Floating Dock
 * -------------------------------------------------------------------------- */

static void draw_topbar(int mx, int my) {
    int sw = gfx_width();
    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();

    gfx_blur_rect(0, 0, sw, WM_TOPBAR_H, 3);
    gfx_rect_alpha(0, 0, sw, WM_TOPBAR_H, OG_SURFACE_DARK, 198);
    gfx_rect_alpha(0, WM_TOPBAR_H - 1, sw, 1, OG_BORDER_LIGHT, 120);

    gfx_circle_aa(18, 16, 4, acc, 255);
    gfx_text(30, 8, "NYX", acc_glow, &g_font_ui_bold);
    gfx_text(68, 8, "v3.1  Obsidian Glass 2.5", OG_TEXT_MUTED, &g_font_ui);

    win_t *fw = get_focused_window();
    if (fw) {
        int tw = gfx_text_measure(fw->title, &g_font_ui_bold);
        gfx_text((sw - tw) / 2, 8, fw->title, OG_TEXT, &g_font_ui_bold);
    }

    g_pwr_x = sw - 58;
    g_pwr_y = 5;
    g_pwr_w = 46;
    g_pwr_h = 22;
    int hover_pwr = (mx >= g_pwr_x && mx < g_pwr_x + g_pwr_w &&
                     my >= g_pwr_y && my < g_pwr_y + g_pwr_h);
    gfx_rounded_rect(g_pwr_x, g_pwr_y, g_pwr_w, g_pwr_h, 6,
                     (g_pwr_open || hover_pwr) ? acc : acc_soft, 235);
    gfx_rounded_outline(g_pwr_x, g_pwr_y, g_pwr_w, g_pwr_h, 6, acc);
    int pw_tw = gfx_text_measure("PWR", &g_font_ui_bold);
    gfx_text(g_pwr_x + (g_pwr_w - pw_tw) / 2, 8, "PWR", OG_TEXT, &g_font_ui_bold);

    g_cli_x = g_pwr_x - 52;
    g_cli_y = 5;
    g_cli_w = 44;
    g_cli_h = 22;
    int hover_cli = (mx >= g_cli_x && mx < g_cli_x + g_cli_w &&
                     my >= g_cli_y && my < g_cli_y + g_cli_h);
    gfx_rounded_rect(g_cli_x, g_cli_y, g_cli_w, g_cli_h, 6,
                     hover_cli ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 230);
    gfx_rounded_outline(g_cli_x, g_cli_y, g_cli_w, g_cli_h, 6, OG_BORDER_LIGHT);
    int cl_tw = gfx_text_measure("CLI", &g_font_ui);
    gfx_text(g_cli_x + (g_cli_w - cl_tw) / 2, 8, "CLI", OG_TEXT, &g_font_ui);

    char clk[6];
    format_clock(clk, pit_get_ticks() / PIT_TARGET_HZ);
    int clk_w = gfx_text_measure(clk, &g_font_ui_bold);
    int clk_x = g_cli_x - clk_w - 16;
    gfx_text(clk_x, 8, clk, OG_TEXT, &g_font_ui_bold);

    char ram[16];
    format_ram_mib(ram, pmm_get_free_bytes() / (1024 * 1024));
    int ram_w = gfx_text_measure(ram, &g_font_ui);
    int ram_x = clk_x - ram_w - 16;
    gfx_text(ram_x, 8, ram, OG_TEXT_MUTED, &g_font_ui);

    int caps_w = 64;
    int caps_x = ram_x - caps_w - 14;
    gfx_rounded_rect(caps_x, 5, caps_w, 22, 6, OG_GREEN_SOFT, 215);
    gfx_rounded_outline(caps_x, 5, caps_w, 22, 6, OG_OK_GREEN);
    gfx_circle_aa(caps_x + 12, 16, 3, OG_OK_GREEN, 255);
    gfx_text(caps_x + 21, 8, "CAPS", OG_OK_GREEN, &g_font_ui_bold);

    int net_w = 56;
    int net_x = caps_x - net_w - 8;
    if (net_is_up()) {
        gfx_rounded_rect(net_x, 5, net_w, 22, 6, OG_GREEN_SOFT, 215);
        gfx_rounded_outline(net_x, 5, net_w, 22, 6, OG_OK_GREEN);
        gfx_circle_aa(net_x + 12, 16, 3, OG_OK_GREEN, 255);
        gfx_text(net_x + 21, 8, "NET", OG_OK_GREEN, &g_font_ui_bold);
    } else {
        gfx_rounded_rect(net_x, 5, net_w, 22, 6, OG_SURFACE_ELEVATED, 215);
        gfx_rounded_outline(net_x, 5, net_w, 22, 6, OG_BORDER_SUBTLE);
        gfx_circle_aa(net_x + 12, 16, 3, OG_TEXT_DIM, 255);
        gfx_text(net_x + 21, 8, "NET", OG_TEXT_MUTED, &g_font_ui);
    }
}

static void draw_power_menu(int mx, int my) {
    if (!g_pwr_open) return;

    uint32_t acc      = og_accent();
    uint32_t acc_soft = og_accent_soft();
    int has_pin = config_has_pin();

    g_pm_w = 144;
    g_pm_h = has_pin ? 106 : 74;
    g_pm_x = gfx_width() - g_pm_w - 12;
    g_pm_y = WM_TOPBAR_H + 6;

    gfx_shadow_rounded(g_pm_x, g_pm_y, g_pm_w, g_pm_h, 10, 8, 125);
    gfx_blur_rect(g_pm_x, g_pm_y, g_pm_w, g_pm_h, 4);
    gfx_rounded_rect(g_pm_x, g_pm_y, g_pm_w, g_pm_h, 10, OG_SURFACE_GLASS, 236);
    gfx_rounded_outline(g_pm_x, g_pm_y, g_pm_w, g_pm_h, 10, acc);

    int iy = g_pm_y + 8;
    if (has_pin) {
        int h_lck = (mx >= g_pm_x + 8 && mx < g_pm_x + g_pm_w - 8 &&
                     my >= iy && my < iy + 26);
        gfx_rounded_rect(g_pm_x + 8, iy, g_pm_w - 16, 26, 6,
                         h_lck ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 225);
        gfx_text(g_pm_x + 22, iy + 5, "Lock Screen", OG_TEXT, &g_font_ui_bold);
        iy += 32;
    }

    int h_reb = (mx >= g_pm_x + 8 && mx < g_pm_x + g_pm_w - 8 &&
                 my >= iy && my < iy + 26);
    gfx_rounded_rect(g_pm_x + 8, iy, g_pm_w - 16, 26, 6,
                     h_reb ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 225);
    gfx_text(g_pm_x + 22, iy + 5, "Reboot", OG_TEXT, &g_font_ui_bold);
    iy += 32;

    int h_hlt = (mx >= g_pm_x + 8 && mx < g_pm_x + g_pm_w - 8 &&
                 my >= iy && my < iy + 26);
    gfx_rounded_rect(g_pm_x + 8, iy, g_pm_w - 16, 26, 6,
                     h_hlt ? acc : acc_soft, 230);
    gfx_text(g_pm_x + 22, iy + 5, "Halt OS", OG_TEXT, &g_font_ui_bold);
}

static void draw_launcher(int mx, int my) {
    if (!g_launcher_open) return;

    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();
    uint32_t acc_soft = og_accent_soft();

    g_ln_w = 590;
    g_ln_h = 338;
    g_ln_x = (gfx_width() - g_ln_w) / 2;
    g_ln_y = g_dock_y - g_ln_h - 10;

    gfx_shadow_rounded(g_ln_x, g_ln_y, g_ln_w, g_ln_h, 14, 12, 145);
    gfx_blur_rect(g_ln_x, g_ln_y, g_ln_w, g_ln_h, 5);
    gfx_rounded_rect(g_ln_x, g_ln_y, g_ln_w, g_ln_h, 14, OG_SURFACE_GLASS, 236);
    gfx_rounded_outline(g_ln_x, g_ln_y, g_ln_w, g_ln_h, 14, acc);

    gfx_text(g_ln_x + 20, g_ln_y + 14, "APP LAUNCHER", acc_glow, &g_font_ui_bold);
    gfx_text(g_ln_x + g_ln_w - 220, g_ln_y + 14, "User: ", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(g_ln_x + g_ln_w - 180, g_ln_y + 14, config_get()->username, OG_TEXT, &g_font_ui_bold);
    gfx_rect_alpha(g_ln_x + 16, g_ln_y + 38, g_ln_w - 32, 1, OG_BORDER_SUBTLE, 200);

    int cols = 3;
    int cw = (g_ln_w - 32 - 20) / cols;
    int ch = 62;

    for (int i = 0; i < g_win_count && i < 12; i++) {
        int col = i % cols;
        int row = i / cols;
        int bx = g_ln_x + 16 + col * (cw + 10);
        int by = g_ln_y + 50 + row * (ch + 8);
        int hov = (mx >= bx && mx < bx + cw && my >= by && my < by + ch);

        gfx_rounded_rect(bx, by, cw, ch, 9,
                         hov ? acc_soft : OG_SURFACE_DARK, 240);
        gfx_rounded_outline(bx, by, cw, ch, 9,
                            hov ? acc : (g_windows[i].visible ? OG_BORDER_LIGHT : OG_BORDER_SUBTLE));

        gfx_text_clipped(bx + 12, by + 10, cw - 24, g_windows[i].title, OG_TEXT, &g_font_ui_bold);

        if (g_windows[i].cap_badge[0] != '\0') {
            uint32_t bcol = (g_windows[i].cap_badge[4] == 'N' && g_windows[i].cap_badge[5] == 'E')
                            ? acc_glow : OG_OK_GREEN;
            gfx_text_clipped(bx + 12, by + 34, 118, g_windows[i].cap_badge, bcol, &g_font_mono);
        }
        if (g_windows[i].shortcut[0] != '\0') {
            int sw = gfx_text_measure(g_windows[i].shortcut, &g_font_mono);
            gfx_text(bx + cw - sw - 10, by + 34, g_windows[i].shortcut, OG_TEXT_DIM, &g_font_mono);
        }
    }
}

static void draw_dock_icon(int idx, int ix, int iy, int hovered) {
    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();

    gfx_rounded_rect(ix, iy, 36, 32, 9,
                     hovered ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 240);
    gfx_rounded_outline(ix, iy, 36, 32, 9,
                        hovered ? OG_BORDER_LIGHT : OG_BORDER_SUBTLE);

    if (idx == -1) {
        /* Apps 2x2 grid icon */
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
    static const char *const labels[8] = {
        "Term", "Files", "Caps", "Web", "Pad", "Calc", "Set", "About"
    };
    int count = (g_win_count < 8) ? g_win_count : 8;
    if (count == 0) return;

    int slot_w = 62;
    int pad_x  = 12;
    g_apps_btn_w = 58;
    g_dock_w   = pad_x + g_apps_btn_w + 8 + count * slot_w + pad_x;
    g_dock_h   = WM_DOCK_H;
    g_dock_x   = (gfx_width() - g_dock_w) / 2;
    g_dock_y   = gfx_height() - g_dock_h - WM_DOCK_MARGIN;

    gfx_shadow_rounded(g_dock_x, g_dock_y, g_dock_w, g_dock_h, 16, 10, 115);
    gfx_blur_rect(g_dock_x, g_dock_y, g_dock_w, g_dock_h, 4);
    gfx_rounded_rect(g_dock_x, g_dock_y, g_dock_w, g_dock_h, 16, OG_SURFACE_DARK, 206);
    gfx_rounded_outline(g_dock_x, g_dock_y, g_dock_w, g_dock_h, 16, OG_BORDER_LIGHT);

    /* Apps Drawer trigger */
    int ax = g_dock_x + pad_x;
    int h_apps = (mx >= ax && mx < ax + g_apps_btn_w &&
                  my >= g_dock_y && my < g_dock_y + g_dock_h);
    if (h_apps || g_launcher_open) {
        gfx_rounded_rect(ax + 2, g_dock_y + 4, g_apps_btn_w - 4, g_dock_h - 8, 11,
                         og_accent_soft(), 190);
    }
    draw_dock_icon(-1, ax + (g_apps_btn_w - 36) / 2, g_dock_y + 7, h_apps || g_launcher_open);
    int alw = gfx_text_measure("Apps", &g_font_ui_bold);
    gfx_text(ax + (g_apps_btn_w - alw) / 2, g_dock_y + 40, "Apps", OG_TEXT, &g_font_ui_bold);

    /* Subtle divider */
    gfx_rect_alpha(ax + g_apps_btn_w + 3, g_dock_y + 12, 1, g_dock_h - 24, OG_BORDER_LIGHT, 150);

    int base_x = ax + g_apps_btn_w + 8;
    for (int i = 0; i < count; i++) {
        int sx = base_x + i * slot_w;
        int ix = sx + (slot_w - 36) / 2;
        int iy = g_dock_y + 7;
        int hovered = (mx >= sx && mx < sx + slot_w &&
                       my >= g_dock_y && my < g_dock_y + g_dock_h);

        if (hovered) {
            gfx_rounded_rect(sx + 4, g_dock_y + 4, slot_w - 8, g_dock_h - 8, 11,
                             og_accent_soft(), 160);
        }

        draw_dock_icon(i, ix, iy, hovered);

        int lw = gfx_text_measure(labels[i], &g_font_ui);
        gfx_text(sx + (slot_w - lw) / 2, g_dock_y + 40, labels[i],
                 g_windows[i].visible ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui);

        if (g_windows[i].visible) {
            int active = (!g_windows[i].minimized && g_windows[i].focused);
            int dot_w  = active ? 18 : 6;
            gfx_rounded_rect(sx + (slot_w - dot_w) / 2, g_dock_y + g_dock_h - 4, dot_w, 2, 1,
                             active ? og_accent_glow() : OG_TEXT_DIM, 255);
        }
    }
}

/* --------------------------------------------------------------------------
 * Floating Frosted-Glass Window Rendering (-, [], x + Resize Grip)
 * -------------------------------------------------------------------------- */

static void draw_window(win_t *w, int mx, int my) {
    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();

    gfx_shadow_rounded(w->x, w->y, w->w, w->h, 12, 10, w->focused ? 130 : 85);

    gfx_blur_rect(w->x, w->y, w->w, WM_TITLEBAR_H, 4);
    gfx_rounded_rect(w->x, w->y, w->w, w->h, 12, OG_SURFACE_GLASS, 232);

    gfx_rounded_rect(w->x, w->y, w->w, WM_TITLEBAR_H, 12,
                     w->focused ? 0x191922 : 0x13131A, 236);
    gfx_rect_alpha(w->x + 1, w->y + WM_TITLEBAR_H - 1, w->w - 2, 1, OG_BORDER_SUBTLE, 200);

    gfx_circle_aa(w->x + 18, w->y + WM_TITLEBAR_H / 2, 4,
                  w->focused ? acc_glow : OG_TEXT_DIM, 255);
    gfx_text(w->x + 30, w->y + 9, w->title,
             w->focused ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui_bold);

    /* Minimize ('-') */
    int mbx = w->x + w->w - (w->resizable ? 82 : 56);
    int mby = w->y + 7;
    int hover_min = (mx >= mbx && mx < mbx + 20 && my >= mby && my < mby + 20);
    gfx_rounded_rect(mbx, mby, 20, 20, 10,
                     hover_min ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 240);
    gfx_rect(mbx + 6, mby + 10, 8, 2, hover_min ? OG_TEXT : OG_TEXT_MUTED);

    /* Maximize/Restore ('[]') on resizable windows */
    if (w->resizable) {
        int xbx = w->x + w->w - 56;
        int xby = w->y + 7;
        int hover_max = (mx >= xbx && mx < xbx + 20 && my >= xby && my < xby + 20);
        gfx_rounded_rect(xbx, xby, 20, 20, 10,
                         hover_max ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, 240);
        gfx_rect_outline(xbx + 6, xby + 6, 8, 8, hover_max ? OG_TEXT : OG_TEXT_MUTED);
    }

    /* Close ('X') */
    int bx = w->x + w->w - 30;
    int by = w->y + 7;
    int hover_x = (mx >= bx && mx < bx + 20 && my >= by && my < by + 20);
    gfx_rounded_rect(bx, by, 20, 20, 10,
                     hover_x ? acc : OG_SURFACE_ELEVATED, 240);
    uint32_t xcol = hover_x ? OG_TEXT : OG_TEXT_MUTED;
    gfx_line_aa(bx + 6, by + 6, bx + 13, by + 13, xcol);
    gfx_line_aa(bx + 13, by + 6, bx + 6, by + 13, xcol);

    gfx_rounded_outline(w->x, w->y, w->w, w->h, 12,
                        w->focused ? acc : OG_BORDER_LIGHT);

    if (w->draw_fn) {
        w->draw_fn(w, w->x + 1, w->y + WM_TITLEBAR_H, w->w - 2, w->h - WM_TITLEBAR_H - 1);
    }

    if (w->resizable && !w->maximized) {
        uint32_t gcol = w->focused ? acc_glow : OG_TEXT_DIM;
        int gx = w->x + w->w - 14;
        int gy = w->y + w->h - 14;
        gfx_line(gx + 3, gy + 11, gx + 11, gy + 3, gcol);
        gfx_line(gx + 7, gy + 11, gx + 11, gy + 7, gcol);
    }
}

static void draw_lock_screen(int mx, int my) {
    uint32_t acc = og_accent();
    uint32_t acc_glow = og_accent_glow();
    int sw = gfx_width(), sh = gfx_height();

    gfx_rect_alpha(0, 0, sw, sh, 0x050508, 195);

    int cw = 360, ch = 220;
    int cx = (sw - cw) / 2, cy = (sh - ch) / 2;
    gfx_shadow_rounded(cx, cy, cw, ch, 16, 14, 160);
    gfx_blur_rect(cx, cy, cw, ch, 6);
    gfx_rounded_rect(cx, cy, cw, ch, 16, OG_SURFACE_GLASS, 240);
    gfx_rounded_outline(cx, cy, cw, ch, 16, acc);

    int tw = gfx_text_measure("NYX LOCKED", &g_font_display);
    gfx_text(cx + (cw - tw) / 2, cy + 24, "NYX LOCKED", acc_glow, &g_font_display);

    int uw = gfx_text_measure(config_get()->username, &g_font_ui_bold);
    gfx_text(cx + (cw - uw) / 2, cy + 62, config_get()->username, OG_TEXT_MUTED, &g_font_ui_bold);

    /* PIN field */
    gfx_rounded_rect(cx + 36, cy + 94, cw - 72, 36, 8, OG_SURFACE_DARK, 245);
    gfx_rounded_outline(cx + 36, cy + 94, cw - 72, 36, 8, g_lock_err ? OG_CRIMSON_GLOW : acc);

    char stars[NYX_PIN_MAX];
    size_t pl = w_strlen(g_lock_input);
    for (size_t i = 0; i < pl; i++) stars[i] = '*';
    stars[pl] = '\0';
    gfx_text(cx + 50, cy + 104, (pl > 0) ? stars : "Enter PIN...",
             (pl > 0) ? OG_TEXT : OG_TEXT_DIM, &g_font_mono);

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
    gfx_cursor_invalidate();
    gfx_begin_frame();

    int order[WM_MAX_WINDOWS];
    int n = 0;
    for (int i = 0; i < g_win_count; i++) {
        if (g_windows[i].visible && !g_windows[i].minimized) {
            order[n++] = i;
        }
    }
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (g_windows[order[j]].z_order < g_windows[order[i]].z_order) {
                int tmp = order[i];
                order[i] = order[j];
                order[j] = tmp;
            }
        }
    }

    for (int i = 0; i < n; i++) {
        draw_window(&g_windows[order[i]], mx, my);
    }

    draw_topbar(mx, my);
    draw_dock(mx, my);
    draw_launcher(mx, my);
    draw_power_menu(mx, my);

    if (setup_is_active()) {
        setup_draw(mx, my);
    }
    if (g_locked) {
        draw_lock_screen(mx, my);
    }

    gfx_cursor_draw_cached(mx, my);
    gfx_present();
    g_last_mx = mx;
    g_last_my = my;
    g_dirty = 0;
}

/* --------------------------------------------------------------------------
 * Input Routing & Main Event Loop
 * -------------------------------------------------------------------------- */

static void try_unlock(void) {
    if (config_verify_pin(g_lock_input)) {
        g_locked = 0;
        g_lock_input[0] = '\0';
        g_lock_err = 0;
    } else {
        g_lock_input[0] = '\0';
        g_lock_err = 1;
    }
    g_dirty = 1;
}

static void handle_mouse_press(int mx, int my) {
    if (g_locked) {
        int sw = gfx_width(), sh = gfx_height();
        int cw = 360, ch = 220;
        int cx = (sw - cw) / 2, cy = (sh - ch) / 2;
        if (mx >= cx + 110 && mx < cx + 250 && my >= cy + 166 && my < cy + 198) {
            try_unlock();
        }
        return;
    }

    if (setup_is_active()) {
        setup_handle_click(mx, my);
        return;
    }

    if (g_pwr_open) {
        if (mx >= g_pm_x && mx < g_pm_x + g_pm_w &&
            my >= g_pm_y && my < g_pm_y + g_pm_h) {
            int iy = g_pm_y + 8;
            if (config_has_pin()) {
                if (my >= iy && my < iy + 26) {
                    wm_lock_screen();
                    return;
                }
                iy += 32;
            }
            if (my >= iy && my < iy + 26) {
                g_pwr_open = 0;
                shell_execute("reboot");
                return;
            }
            iy += 32;
            if (my >= iy && my < iy + 26) {
                g_pwr_open = 0;
                shell_execute("halt");
                return;
            }
            return;
        }
        g_pwr_open = 0;
    }

    if (g_launcher_open) {
        if (mx >= g_ln_x && mx < g_ln_x + g_ln_w &&
            my >= g_ln_y && my < g_ln_y + g_ln_h) {
            int cols = 3, cw = (g_ln_w - 32 - 20) / cols, ch = 62;
            for (int i = 0; i < g_win_count && i < 12; i++) {
                int col = i % cols, row = i / cols;
                int bx = g_ln_x + 16 + col * (cw + 10);
                int by = g_ln_y + 50 + row * (ch + 8);
                if (mx >= bx && mx < bx + cw && my >= by && my < by + ch) {
                    wm_open_or_focus(i);
                    return;
                }
            }
            return;
        }
        g_launcher_open = 0;
    }

    if (mx >= g_pwr_x && mx < g_pwr_x + g_pwr_w &&
        my >= g_pwr_y && my < g_pwr_y + g_pwr_h) {
        g_pwr_open = !g_pwr_open;
        g_dirty = 1;
        return;
    }

    if (mx >= g_cli_x && mx < g_cli_x + g_cli_w &&
        my >= g_cli_y && my < g_cli_y + g_cli_h) {
        g_running = 0;
        return;
    }

    if (my >= g_dock_y && my < g_dock_y + g_dock_h &&
        mx >= g_dock_x && mx < g_dock_x + g_dock_w) {
        int pad_x = 12;
        int ax = g_dock_x + pad_x;
        if (mx >= ax && mx < ax + g_apps_btn_w) {
            g_launcher_open = !g_launcher_open;
            g_dirty = 1;
            return;
        }
        int base_x = ax + g_apps_btn_w + 8;
        int slot_w = 62;
        int rel_x  = mx - base_x;
        int count  = (g_win_count < 8) ? g_win_count : 8;
        if (rel_x >= 0) {
            int idx = rel_x / slot_w;
            if (idx >= 0 && idx < count) {
                wm_open_or_focus(idx);
            }
        }
        return;
    }

    int hit = hit_test_window(mx, my);
    if (hit < 0) return;

    win_t *w = &g_windows[hit];
    set_focus(hit);

    /* Minimize ('-') */
    int mbx = w->x + w->w - (w->resizable ? 82 : 56);
    int mby = w->y + 7;
    if (mx >= mbx && mx < mbx + 20 && my >= mby && my < mby + 20) {
        w->minimized = 1;
        w->focused   = 0;
        promote_next_visible();
        g_dirty = 1;
        return;
    }

    /* Maximize ('[]') */
    if (w->resizable) {
        int xbx = w->x + w->w - 56;
        int xby = w->y + 7;
        if (mx >= xbx && mx < xbx + 20 && my >= xby && my < xby + 20) {
            toggle_maximize(w);
            return;
        }
    }

    /* Close ('X') */
    int bx = w->x + w->w - 30;
    int by = w->y + 7;
    if (mx >= bx && mx < bx + 20 && my >= by && my < by + 20) {
        w->visible   = 0;
        w->minimized = 0;
        w->focused   = 0;
        promote_next_visible();
        g_dirty = 1;
        return;
    }

    /* Resize grip */
    if (w->resizable && !w->maximized &&
        mx >= w->x + w->w - 18 && my >= w->y + w->h - 18) {
        g_resize_win_id   = hit;
        g_resize_start_mx = mx;
        g_resize_start_my = my;
        g_resize_start_w  = w->w;
        g_resize_start_h  = w->h;
        return;
    }

    /* Titlebar drag */
    if (my >= w->y && my < w->y + WM_TITLEBAR_H) {
        if (!w->maximized) {
            g_drag_win_id = hit;
            g_drag_off_x  = mx - w->x;
            g_drag_off_y  = my - w->y;
        }
        return;
    }

    int rx = mx - (w->x + 1);
    int ry = my - (w->y + WM_TITLEBAR_H);
    if (w->click_fn) {
        w->click_fn(w, rx, ry, 0);
        g_dirty = 1;
    }
    if (w->drag_fn) {
        g_content_drag_id = hit;
    }
}

void wm_run(void) {
    if (!g_fb) return;

    if (gfx_init(g_fb) != 0) {
        fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
        fb_print("  [ERR] Failed to allocate Obsidian Glass backbuffers.\n");
        fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
        return;
    }

    if (!g_apps_created) {
        apps_create_all();
        g_apps_created = 1;
    }

    if (!config_is_setup_done() || g_open_setup_on_run) {
        g_open_setup_on_run = 0;
        setup_start();
    }
    if (g_lock_on_run) {
        g_lock_on_run = 0;
        g_locked = config_has_pin() ? 1 : 0;
    }

    keyboard_set_gui_mode(1);
    g_drag_win_id     = -1;
    g_resize_win_id   = -1;
    g_content_drag_id = -1;
    g_pwr_open        = 0;
    g_launcher_open   = 0;
    g_running         = 1;
    g_dirty           = 1;
    g_last_mx         = -1;
    g_last_my         = -1;

    uint64_t last_refresh_tick = pit_get_ticks();
    mouse_state_t ms;

    while (g_running) {
        mouse_get_state(&ms);

        if (ms.left_pressed) {
            handle_mouse_press(ms.x, ms.y);
            g_dirty = 1;
        }

        if (ms.left_released) {
            g_drag_win_id     = -1;
            g_resize_win_id   = -1;
            g_content_drag_id = -1;
        }

        if (g_resize_win_id >= 0 && ms.left && ms.moved) {
            win_t *rw = &g_windows[g_resize_win_id];
            int nw = g_resize_start_w + (ms.x - g_resize_start_mx);
            int nh = g_resize_start_h + (ms.y - g_resize_start_my);
            int max_w = gfx_width() - rw->x - 4;
            int max_h = gfx_height() - rw->y - WM_DOCK_H - WM_DOCK_MARGIN - 4;
            if (nw < rw->min_w) nw = rw->min_w;
            if (nh < rw->min_h) nh = rw->min_h;
            if (nw > max_w) nw = max_w;
            if (nh > max_h) nh = max_h;
            rw->w = nw;
            rw->h = nh;
            g_dirty = 1;
        } else if (g_drag_win_id >= 0 && ms.left && ms.moved) {
            win_t *dw = &g_windows[g_drag_win_id];
            int nx = ms.x - g_drag_off_x;
            int ny = ms.y - g_drag_off_y;
            if (nx < 0) nx = 0;
            if (ny < WM_TOPBAR_H) ny = WM_TOPBAR_H;
            if (nx > gfx_width() - 80) nx = gfx_width() - 80;
            if (ny > gfx_height() - WM_DOCK_H - 42) ny = gfx_height() - WM_DOCK_H - 42;
            dw->x = nx;
            dw->y = ny;
            g_dirty = 1;
        } else if (g_content_drag_id >= 0 && ms.left && ms.moved) {
            win_t *cw = &g_windows[g_content_drag_id];
            if (cw->drag_fn) {
                cw->drag_fn(cw, ms.x - (cw->x + 1), ms.y - (cw->y + WM_TITLEBAR_H));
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
                    g_lock_input[len] = key;
                    g_lock_input[len + 1] = '\0';
                    g_lock_err = 0;
                    g_dirty = 1;
                }
                continue;
            }

            if (setup_is_active()) {
                if (key == KEY_ESC) {
                    /* Allow ESC to skip setup smoothly */
                    setup_handle_key('\n');
                } else {
                    setup_handle_key(key);
                }
                continue;
            }

            if (key == KEY_ESC) {
                if (g_pwr_open) { g_pwr_open = 0; g_dirty = 1; }
                else if (g_launcher_open) { g_launcher_open = 0; g_dirty = 1; }
                else { g_running = 0; break; }
            } else if (key == KEY_ALT_TAB) {
                cycle_focus_alt_tab();
            } else if (key == KEY_CTRL_T) {
                wm_open_or_focus(0);
            } else if (key == KEY_CTRL_F) {
                wm_open_or_focus(1);
            } else if (key == KEY_CTRL_W) {
                wm_open_or_focus(3);
            } else if (key == KEY_CTRL_E) {
                wm_open_or_focus(4);
            } else if (key == KEY_CTRL_Q) {
                close_focused_window();
            } else {
                win_t *fw = get_focused_window();
                if (fw && fw->key_fn) {
                    fw->key_fn(fw, key);
                    g_dirty = 1;
                }
            }
        }

        uint64_t now = pit_get_ticks();
        if (now - last_refresh_tick >= 20) {
            last_refresh_tick = now;
            g_dirty = 1;
        }

        if (g_dirty && g_running) {
            render_frame(ms.x, ms.y);
        } else if (g_running && ms.moved && (ms.x != g_last_mx || ms.y != g_last_my)) {
            /* Ultra-smooth zero-flicker cursor-only fast blit (skips full redraw!) */
            gfx_cursor_restore_cached(1);
            gfx_cursor_draw_cached(ms.x, ms.y);
            gfx_present_rect(ms.x, ms.y, 12, 16);
            g_last_mx = ms.x;
            g_last_my = ms.y;
        } else if (g_running) {
            __asm__ volatile ("hlt");
        }
    }

    fb_set_capture_hook(0);
    keyboard_set_gui_mode(0);
    shell_execute("clear");
}
