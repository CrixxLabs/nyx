#include "wm.h"
#include "compositor.h"
#include "font_aa.h"
#include "icons.h"
#include "launchpad.h"
#include "appstore.h"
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

#define DOCK_ITEMS 9
static const int k_dock_ids[DOCK_ITEMS] = { 0, 1, 2, 3, 4, 5, 6, 7, 15 };

static struct limine_framebuffer *g_fb          = NULL;
static win_t    g_windows[WM_MAX_WINDOWS];
static int      g_win_count                     = 0;
static int      g_apps_created                  = 0;
static int      g_top_z                         = 1;
static int      g_running                       = 0;
static int      g_dirty                         = 1;
static int      g_cc_open                       = 0;
static int      g_cc_closing                    = 0;
static int      g_sys_open                      = 0;
static int      g_sys_closing                   = 0;
static int      g_menu_open                     = 0; /* 0=none, 1=File, 2=Edit, 3=View */
static int      g_locked                        = 0;
static char     g_lock_input[NYX_PIN_MAX];
static int      g_lock_err                      = 0;
static int      g_open_setup_on_run             = 0;
static int      g_lock_on_run                   = 0;
static int      g_perfdrag_on_run               = 0;
static int      g_full_damage                   = 1;
static int      g_hovered_dock                  = -1;
static int      g_glass_dragging                = 0;

/* FPU-free 16.16 fixed-point springs (stepped at 120 Hz) */
static spring_t g_dock_lift[DOCK_ITEMS];
static spring_t g_cc_spr;
static spring_t g_sys_spr;
static spring_t g_snd_spr;
static spring_t g_win_anim[WM_MAX_WINDOWS];

static uint64_t g_next_sim_us                   = 0;
static uint64_t g_next_present_us               = 0;
static int      g_prev_win_x = 0, g_prev_win_y = 0, g_prev_win_w = 0, g_prev_win_h = 0;

static inline void damage_win_padded(int x, int y, int w, int h) {
    gfx_damage_add(x - 16, y - 16, w + 32, h + 36);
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
static int    g_dock_slot_w = 60;
static int    g_apps_btn_w = 56;
static int    g_nyx_x = 0, g_nyx_w = 34;
static int    g_menu_x[3], g_menu_w[3];
static int    g_ghost_x = 0, g_ghost_w = 28;
static int    g_net_x = 0, g_net_w = 28;
static int    g_srch_x = 0, g_srch_w = 28;
static int    g_cc_trig_x = 0, g_cc_trig_w = 28;
static int    g_clk_x = 0, g_clk_w = 48;
static int    g_priv_x = 0, g_priv_w = 0, g_priv_pid = -1;
static uint64_t g_priv_cap = 0;

static int    g_sys_x = 8, g_sys_y = WM_TOPBAR_H + 6, g_sys_w = 216, g_sys_h = 224;
static int    g_cc_x = 0, g_cc_y = WM_TOPBAR_H + 6, g_cc_w = 324, g_cc_h = 312;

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

static void format_ram_mib(char out[20], uint64_t mib) {
    char rev[12]; int r = 0;
    if (mib == 0) rev[r++] = '0';
    else while (mib > 0 && r < 11) { rev[r++] = (char)('0' + (mib % 10)); mib /= 10; }
    int k = 0;
    while (r > 0) out[k++] = rev[--r];
    const char *suf = "M free";
    for (int i = 0; suf[i] != '\0'; i++) out[k++] = suf[i];
    out[k] = '\0';
}

static int dock_slot_width_for_cfg(void) {
    int ds = config_get()->dock_size;
    if (ds == 0) return 52;
    if (ds == 2) return 68;
    return 60;
}

static int dock_height_for_cfg(void) {
    int ds = config_get()->dock_size;
    if (ds == 0) return 54;
    if (ds == 2) return 66;
    return WM_DOCK_H;
}

/* Forward declaration for launchpad icon callback */
static void draw_dock_icon(int idx, int ix, int iy, int hovered);

static void open_cc(void) {
    g_cc_open = 1; g_cc_closing = 0;
    g_sys_open = 0; g_sys_closing = 0; g_menu_open = 0;
    spring_init(&g_cc_spr, 0);
    spring_init(&g_snd_spr, audio_is_enabled() ? 100 : 0);
    g_full_damage = 1; g_dirty = 1;
}

static void close_cc(void) {
    if (!g_cc_open) return;
    g_cc_closing = 1;
    g_glass_dragging = 0;
    g_full_damage = 1; g_dirty = 1;
}

static void open_sys_menu(void) {
    g_sys_open = 1; g_sys_closing = 0;
    g_cc_open = 0; g_cc_closing = 0; g_menu_open = 0;
    spring_init(&g_sys_spr, 0);
    g_full_damage = 1; g_dirty = 1;
}

static void close_sys_menu(void) {
    if (!g_sys_open) return;
    g_sys_closing = 1;
    g_full_damage = 1; g_dirty = 1;
}

void wm_init(struct limine_framebuffer *fb) {
    g_fb = fb; g_win_count = 0; g_apps_created = 0; g_top_z = 1;
    g_drag_win_id = -1; g_resize_win_id = -1; g_content_drag_id = -1;
    g_snap_preview = 0; g_cc_open = 0; g_cc_closing = 0;
    g_sys_open = 0; g_sys_closing = 0; g_menu_open = 0;
    g_locked = 0; g_lock_input[0] = '\0'; g_lock_err = 0;
    g_glass_dragging = 0;
    spring_init(&g_cc_spr, 0);
    spring_init(&g_sys_spr, 0);
    spring_init(&g_snd_spr, audio_is_enabled() ? 100 : 0);
    for (int i = 0; i < DOCK_ITEMS; i++) spring_init(&g_dock_lift[i], 0);
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        g_windows[i].id = i; g_windows[i].visible = 0; g_windows[i].minimized = 0;
        g_windows[i].maximized = 0; g_windows[i].focused = 0; g_windows[i].z_order = 0;
        g_windows[i].title[0] = '\0'; g_windows[i].shortcut[0] = '\0'; g_windows[i].cap_badge[0] = '\0';
        g_windows[i].draw_fn = 0; g_windows[i].click_fn = 0; g_windows[i].drag_fn = 0;
        g_windows[i].key_fn = 0; g_windows[i].app_state = 0;
        spring_init(&g_win_anim[i], 100);
    }
    launchpad_set_icon_fn(draw_dock_icon);
}

void wm_request_exit(void)   { g_running = 0; }
void wm_request_redraw(void) { g_full_damage = 1; g_dirty = 1; }

void wm_lock_screen(void) {
    if (!config_has_pin()) return;
    g_lock_input[0] = '\0'; g_lock_err = 0;
    g_cc_open = 0; g_cc_closing = 0; g_sys_open = 0; g_sys_closing = 0; g_menu_open = 0;
    launchpad_close();
    g_locked = 1; g_lock_on_run = 1; g_full_damage = 1; g_dirty = 1;
}

void wm_open_setup(void) {
    launchpad_close();
    g_cc_open = 0; g_cc_closing = 0; g_sys_open = 0; g_sys_closing = 0; g_menu_open = 0;
    g_open_setup_on_run = 1; setup_start(); g_full_damage = 1; g_dirty = 1;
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
    int was_hidden = (!g_windows[win_id].visible || g_windows[win_id].minimized);
    g_windows[win_id].visible = 1;
    g_windows[win_id].minimized = 0;
    if (was_hidden) spring_init(&g_win_anim[win_id], 0);
    if (launchpad_is_open()) launchpad_close();
    g_cc_open = 0; g_cc_closing = 0; g_sys_open = 0; g_sys_closing = 0; g_menu_open = 0;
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
            promote_next_visible(); g_full_damage = 1; g_dirty = 1; return;
        }
    }
}

static void snap_window(win_t *w, int mode) {
    if (!w) return;
    int sw = gfx_width();
    int dh = dock_height_for_cfg();
    int usable_h = gfx_height() - WM_TOPBAR_H - dh - WM_DOCK_MARGIN - 16;
    if (mode == 3) {
        if (!w->maximized) { w->saved_x = w->x; w->saved_y = w->y; w->saved_w = w->w; w->saved_h = w->h; }
        w->x = 8; w->y = WM_TOPBAR_H + 6; w->w = sw - 16; w->h = usable_h; w->maximized = 1;
    } else if (mode == 1) {
        w->x = 6; w->y = WM_TOPBAR_H + 6; w->w = sw / 2 - 9; w->h = usable_h; w->maximized = 0;
    } else if (mode == 2) {
        w->x = sw / 2 + 3; w->y = WM_TOPBAR_H + 6; w->w = sw / 2 - 9; w->h = usable_h; w->maximized = 0;
    }
    g_full_damage = 1; g_dirty = 1;
}

static void toggle_maximize(win_t *w) {
    if (!w || !w->resizable) return;
    if (!w->maximized) snap_window(w, 3);
    else {
        w->x = w->saved_x; w->y = w->saved_y; w->w = w->saved_w; w->h = w->saved_h;
        w->maximized = 0; g_full_damage = 1; g_dirty = 1;
    }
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
    spring_init(&g_win_anim[id], 100);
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

/* Subtle capability trust tier dot (Emerald=LOCAL, Cyan=FS, Rose=NET, Amber=GHOST) */
static void get_trust_tier(const win_t *w, uint32_t *out_color, const char **out_tag) {
    const char *b = w->cap_badge;
    if (b[0] == 'C' && b[4] == 'N' && b[5] == 'E' && b[6] == 'T') {
        if (ghost_mode_enabled()) {
            *out_color = 0xD97706;
            *out_tag   = "GHOST";
        } else {
            *out_color = 0xE11D48;
            *out_tag   = "NET";
        }
        return;
    }
    if ((b[0] == 'C' && b[4] == 'F' && b[5] == 'S') ||
        (b[0] == 'C' && b[4] == 'A' && b[5] == 'D')) {
        *out_color = 0x0284C7;
        *out_tag   = "FS";
        return;
    }
    *out_color = 0x059669;
    *out_tag   = "LOCAL";
}

/* --------------------------------------------------------------------------
 * macOS-Style Menu Bar (Calm, unboxed monochrome items at rest)
 * -------------------------------------------------------------------------- */

static void draw_topbar(int mx, int my) {
    int sw = gfx_width();
    int lt = gfx_is_light();
    uint32_t acc = og_accent();

    gfx_frosted_rect(0, 0, sw, WM_TOPBAR_H, 0, og_chrome_bg(), gfx_glass_alpha(lt ? 168 : 185));
    gfx_rect_alpha(0, 0, sw, 1, 0xFFFFFF, lt ? 200 : 48);
    gfx_rect_alpha(0, WM_TOPBAR_H - 1, sw, 1, og_border_strong(), lt ? 110 : 120);

    /* Left: Nyx diamond emblem -> Apple-style System Menu */
    g_nyx_x = 6; g_nyx_w = 34;
    int h_nyx = g_sys_open || (mx >= g_nyx_x && mx < g_nyx_x + g_nyx_w && my >= 2 && my < WM_TOPBAR_H - 2);
    if (h_nyx) gfx_rounded_rect(g_nyx_x, 4, g_nyx_w, 24, 6, og_accent_soft_ui(), lt ? 190 : 210);
    icon_nyx_mark(g_nyx_x + g_nyx_w / 2, 16, h_nyx ? acc : og_ink());

    /* Bold active app name */
    win_t *fw = get_focused_window();
    const char *aname = fw ? fw->title : "Finder";
    int aw = gfx_text_measure(aname, &g_font_ui_bold);
    if (aw > 150) aw = 150;
    gfx_text_clipped(48, 8, 150, aname, og_ink(), &g_font_ui_bold);

    /* Muted File / Edit / View menus (hover highlight ONLY when hovered/open) */
    static const char *const ml[3] = { "File", "Edit", "View" };
    int mx_pos = 48 + aw + 16;
    for (int i = 0; i < 3; i++) {
        int mw = gfx_text_measure(ml[i], &g_font_ui) + 16;
        g_menu_x[i] = mx_pos;
        g_menu_w[i] = mw;
        int hov = (g_menu_open == i + 1) || (mx >= mx_pos && mx < mx_pos + mw && my >= 2 && my < WM_TOPBAR_H - 2);
        if (hov) gfx_rounded_rect(mx_pos, 4, mw, 24, 6, lt ? 0x000000 : 0xFFFFFF, lt ? 22 : 28);
        gfx_text(mx_pos + 8, 8, ml[i], hov ? og_ink() : og_ink_muted(), &g_font_ui);
        mx_pos += mw + 2;
    }

    /* Right: Unboxed monochrome macOS-style menu icons + HH:MM clock */
    char clk[6]; format_clock(clk, pit_get_ticks() / PIT_TARGET_HZ);
    g_clk_w = gfx_text_measure(clk, &g_font_ui_bold) + 14;
    g_clk_x = sw - g_clk_w - 8;
    int h_clk = (mx >= g_clk_x && mx < g_clk_x + g_clk_w && my >= 2 && my < WM_TOPBAR_H - 2);
    if (h_clk) gfx_rounded_rect(g_clk_x, 4, g_clk_w, 24, 6, lt ? 0x000000 : 0xFFFFFF, lt ? 20 : 28);
    gfx_text(g_clk_x + 7, 8, clk, og_ink(), &g_font_ui_bold);

    /* Control Center toggle (two sliders glyph) */
    g_cc_trig_w = 28; g_cc_trig_x = g_clk_x - g_cc_trig_w - 4;
    int h_cc = g_cc_open || (mx >= g_cc_trig_x && mx < g_cc_trig_x + g_cc_trig_w && my >= 2 && my < WM_TOPBAR_H - 2);
    if (h_cc) gfx_rounded_rect(g_cc_trig_x, 4, g_cc_trig_w, 24, 6, lt ? 0x000000 : 0xFFFFFF, lt ? 24 : 32);
    icon_sliders(g_cc_trig_x + 14, 16, g_cc_open ? acc : og_ink());

    /* Search magnifying glass -> Spotlight */
    g_srch_w = 28; g_srch_x = g_cc_trig_x - g_srch_w - 2;
    int h_srch = spotlight_is_open() || (mx >= g_srch_x && mx < g_srch_x + g_srch_w && my >= 2 && my < WM_TOPBAR_H - 2);
    if (h_srch) gfx_rounded_rect(g_srch_x, 4, g_srch_w, 24, 6, lt ? 0x000000 : 0xFFFFFF, lt ? 24 : 32);
    icon_search(g_srch_x + 14, 16, spotlight_is_open() ? acc : og_ink());

    /* Network signal bars icon */
    g_net_w = 28; g_net_x = g_srch_x - g_net_w - 2;
    int h_net = (mx >= g_net_x && mx < g_net_x + g_net_w && my >= 2 && my < WM_TOPBAR_H - 2);
    if (h_net) gfx_rounded_rect(g_net_x, 4, g_net_w, 24, 6, lt ? 0x000000 : 0xFFFFFF, lt ? 20 : 28);
    int gh_on = ghost_mode_enabled();
    int online = (!gh_on && net_is_up());
    icon_net(g_net_x + 14, 16, online ? og_ink() : og_ink_dim(), online);

    /* Subtle Ghost shield icon (soft amber glow only when Ghost Mode is ON) */
    g_ghost_w = 28; g_ghost_x = g_net_x - g_ghost_w - 2;
    int h_gh = (mx >= g_ghost_x && mx < g_ghost_x + g_ghost_w && my >= 2 && my < WM_TOPBAR_H - 2);
    if (gh_on) {
        gfx_rounded_rect(g_ghost_x, 4, g_ghost_w, 24, 6, lt ? 0xFEF3C7 : 0x382809, lt ? 200 : 210);
    } else if (h_gh) {
        gfx_rounded_rect(g_ghost_x, 4, g_ghost_w, 24, 6, lt ? 0x000000 : 0xFFFFFF, lt ? 20 : 28);
    }
    icon_ghost(g_ghost_x + 14, 16, gh_on ? (lt ? 0xD97706 : 0xFBBF24) : og_ink_dim());

    /* Quiet Active Privacy Indicator (only when a live user task holds sensitive cap) */
    char pill[40];
    g_priv_w = 0; g_priv_pid = -1; g_priv_cap = 0;
    if (perm_get_active_pill(pill, sizeof(pill), &g_priv_pid, &g_priv_cap)) {
        int pw = gfx_text_measure(pill, &g_font_ui) + 22;
        if (pw > 160) pw = 160;
        int px = g_ghost_x - pw - 6;
        if (px > mx_pos + 12) {
            g_priv_x = px; g_priv_w = pw;
            uint32_t pc = (g_priv_cap & CAP_NET) ? 0xE11D48 : 0x0284C7;
            gfx_rounded_rect(px, 6, pw, 20, 10, lt ? 0xFFFFFF : 0x1D2230, lt ? 160 : 190);
            gfx_circle_aa(px + 9, 16, 3, pc, 255);
            gfx_text_clipped(px + 16, 8, pw - 22, pill, og_ink(), &g_font_ui);
        }
    }
}

/* --------------------------------------------------------------------------
 * Apple-Style System Menu Dropdown (from top-left Nyx emblem)
 * -------------------------------------------------------------------------- */

static void draw_sys_menu(int mx, int my) {
    if (!g_sys_open) return;
    int pct = spring_to_int(&g_sys_spr);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int y_off = -((100 - pct) * 14) / 100;

    int lt = gfx_is_light();
    int r = gfx_radius(12);
    g_sys_x = 8; g_sys_y = WM_TOPBAR_H + 4 + y_off; g_sys_w = 216; g_sys_h = 224;

    gfx_shadow_rounded(g_sys_x, g_sys_y, g_sys_w, g_sys_h, r, 10, lt ? 55 : 130);
    gfx_frosted_rect(g_sys_x, g_sys_y, g_sys_w, g_sys_h, r, og_glass_bg(), gfx_glass_alpha(lt ? 185 : 205));
    gfx_rect_alpha(g_sys_x + r, g_sys_y + 1, g_sys_w - r * 2, 1, 0xFFFFFF, lt ? 230 : 75);
    gfx_rounded_outline_alpha(g_sys_x, g_sys_y, g_sys_w, g_sys_h, r, lt ? 0xFFFFFF : og_border_strong(), lt ? 210 : 170);

    static const char *const labels[7] = {
        "About Nyx", "System Settings...", "App Store...",
        "Lock Screen", "Safe CLI", "Restart", "Shut Down"
    };
    int iy = g_sys_y + 8;
    for (int i = 0; i < 7; i++) {
        if (i == 3 || i == 5) {
            gfx_rect_alpha(g_sys_x + 12, iy + 2, g_sys_w - 24, 1, og_border_col(), 160);
            iy += 6;
        }
        int row_h = 27;
        int hov = (mx >= g_sys_x + 6 && mx < g_sys_x + g_sys_w - 6 && my >= iy && my < iy + row_h);
        if (hov) gfx_rounded_rect(g_sys_x + 6, iy, g_sys_w - 12, row_h, 6, og_accent(), 220);
        uint32_t fg = hov ? 0xFFFFFF : og_ink();
        int icx = g_sys_x + 22, icy = iy + row_h / 2;
        if (i == 0) icon_info(icx, icy, fg);
        else if (i == 1) icon_gear(icx, icy, fg);
        else if (i == 2) icon_store(icx, icy, fg);
        else if (i == 3) icon_lock(icx, icy, (!config_has_pin() && !hov) ? og_ink_dim() : fg);
        else if (i == 4) icon_terminal(icx, icy, fg);
        else if (i == 5) icon_reload(icx, icy, fg);
        else icon_power(icx, icy, hov ? 0xFFFFFF : (lt ? 0xE11D48 : 0xFB7185));

        uint32_t tfg = (i == 3 && !config_has_pin() && !hov) ? og_ink_dim() : fg;
        gfx_text(g_sys_x + 38, iy + 6, labels[i], tfg, &g_font_ui);
        iy += row_h + 1;
    }
}

static void draw_menu_dropdown(int mx, int my) {
    if (g_menu_open < 1 || g_menu_open > 3) return;
    int x = g_menu_x[g_menu_open - 1];
    int y = WM_TOPBAR_H + 4;
    int w = 158;
    int count = (g_menu_open == 1) ? 3 : ((g_menu_open == 2) ? 1 : 5);
    int h = 12 + count * 27;

    int lt = gfx_is_light();
    int r = gfx_radius(11);
    gfx_shadow_rounded(x, y, w, h, r, 8, lt ? 55 : 130);
    gfx_frosted_rect(x, y, w, h, r, og_glass_bg(), gfx_glass_alpha(lt ? 185 : 205));
    gfx_rect_alpha(x + r, y + 1, w - r * 2, 1, 0xFFFFFF, lt ? 230 : 75);
    gfx_rounded_outline_alpha(x, y, w, h, r, lt ? 0xFFFFFF : og_border_strong(), lt ? 210 : 170);

    static const char *const m1[3] = { "New", "Save", "Close Window" };
    static const char *const m2[1] = { "Clear" };
    static const char *const m3[5] = { "Maximize", "Snap Left", "Snap Right", "Minimize", "Cycle Accent" };
    const char *const *items = (g_menu_open == 1) ? m1 : ((g_menu_open == 2) ? m2 : m3);

    for (int i = 0; i < count; i++) {
        int iy = y + 6 + i * 27;
        int hov = (mx >= x + 6 && mx < x + w - 6 && my >= iy && my < iy + 24);
        if (hov) gfx_rounded_rect(x + 6, iy, w - 12, 24, 6, og_accent(), 220);
        gfx_text(x + 14, iy + 5, items[i], hov ? 0xFFFFFF : og_ink(), &g_font_ui);
    }
}

/* --------------------------------------------------------------------------
 * macOS-Style Bento Control Center Popover (Frosted Glass + Spring Slide)
 * -------------------------------------------------------------------------- */

static void draw_cc_conn_row(int cx, int cy, int cw, int ch, int active, uint32_t act_col,
                             int kind, const char *title, const char *sub) {
    int lt = gfx_is_light();
    uint32_t cbg = active ? act_col : (lt ? 0xE2E8F0 : 0x2F3647);
    uint32_t cfg = active ? 0xFFFFFF : og_ink_muted();
    gfx_circle_aa(cx + 18, cy + ch / 2, 13, cbg, 255);
    if (kind == 0)      icon_net(cx + 18, cy + ch / 2, cfg, 1);
    else if (kind == 1) icon_ghost(cx + 18, cy + ch / 2, cfg);
    else if (kind == 2) icon_shield(cx + 18, cy + ch / 2, cfg);
    else                icon_terminal(cx + 18, cy + ch / 2, cfg);
    gfx_text_clipped(cx + 36, cy + 4, cw - 38, title, og_ink(), &g_font_ui_bold);
    gfx_text_clipped(cx + 36, cy + 19, cw - 38, sub, og_ink_muted(), &g_font_ui);
}

static void draw_control_center(int mx, int my) {
    if (!g_cc_open) return;
    int pct = spring_to_int(&g_cc_spr);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int y_off = -((100 - pct) * 18) / 100;

    int lt = gfx_is_light();
    uint32_t acc = og_accent();
    int r = gfx_radius(16);
    g_cc_w = 324; g_cc_h = 312;
    g_cc_x = gfx_width() - g_cc_w - 10;
    g_cc_y = WM_TOPBAR_H + 6 + y_off;

    gfx_shadow_rounded(g_cc_x, g_cc_y, g_cc_w, g_cc_h, r, 12, lt ? 60 : 145);
    gfx_frosted_rect(g_cc_x, g_cc_y, g_cc_w, g_cc_h, r, og_glass_bg(), gfx_glass_alpha(lt ? 172 : 196));
    gfx_rect_alpha(g_cc_x + r, g_cc_y + 1, g_cc_w - r * 2, 1, 0xFFFFFF, lt ? 235 : 85);
    gfx_rounded_outline_alpha(g_cc_x, g_cc_y, g_cc_w, g_cc_h, r, lt ? 0xFFFFFF : og_border_strong(), lt ? 210 : 175);

    int pad = 12, gap = 10;
    int card_bg = (int)(lt ? 0xFFFFFF : 0x1E2433);
    uint8_t card_a = (uint8_t)(lt ? 168 : 195);
    int left_w = 192, left_h = 114;
    int lx = g_cc_x + pad, ly = g_cc_y + pad;

    /* Top-left 2x2 Connectivity Bento Card */
    gfx_rounded_rect(lx, ly, left_w, left_h, 12, (uint32_t)card_bg, card_a);
    gfx_rounded_outline_alpha(lx, ly, left_w, left_h, 12, lt ? 0xFFFFFF : og_border_col(), 180);

    int gh = ghost_mode_enabled();
    int online = (!gh && net_is_up());
    draw_cc_conn_row(lx + 6, ly + 10, 88, 38, online, acc, 0,
                     "Net", gh ? "Blocked" : (online ? "Online" : "Offline"));
    draw_cc_conn_row(lx + 98, ly + 10, 88, 38, gh, 0xD97706, 1,
                     "Ghost", gh ? "Killed" : "Off");
    draw_cc_conn_row(lx + 6, ly + 62, 88, 38, 1, 0x059669, 2,
                     "Caps", "Active");
    draw_cc_conn_row(lx + 98, ly + 62, 88, 38, 0, acc, 3,
                     "CLI", "Safe");

    /* Top-right stacked cards: Appearance (Light/Dark) + Lock Screen */
    int rx = lx + left_w + gap;
    int rw = g_cc_w - pad * 2 - left_w - gap;
    int rh = (left_h - gap) / 2;

    int h_app = (mx >= rx && mx < rx + rw && my >= ly && my < ly + rh);
    gfx_rounded_rect(rx, ly, rw, rh, 12, h_app ? og_tile_hover() : (uint32_t)card_bg, card_a);
    gfx_rounded_outline_alpha(rx, ly, rw, rh, 12, lt ? 0xFFFFFF : og_border_col(), 180);
    gfx_circle_aa(rx + 22, ly + rh / 2, 13, lt ? 0xF59E0B : acc, 255);
    if (lt) icon_sun(rx + 22, ly + rh / 2, 0xFFFFFF);
    else    icon_moon(rx + 22, ly + rh / 2, 0xFFFFFF);
    gfx_text(rx + 42, ly + 10, "Style", og_ink(), &g_font_ui_bold);
    gfx_text(rx + 42, ly + 26, lt ? "Light" : "Dark", og_ink_muted(), &g_font_ui);

    int ly2 = ly + rh + gap;
    int h_lock = (mx >= rx && mx < rx + rw && my >= ly2 && my < ly2 + rh);
    gfx_rounded_rect(rx, ly2, rw, rh, 12, h_lock ? og_tile_hover() : (uint32_t)card_bg, card_a);
    gfx_rounded_outline_alpha(rx, ly2, rw, rh, 12, lt ? 0xFFFFFF : og_border_col(), 180);
    gfx_circle_aa(rx + 22, ly2 + rh / 2, 13, config_has_pin() ? acc : (lt ? 0xCBD5E1 : 0x2F3647), 255);
    icon_lock(rx + 22, ly2 + rh / 2, config_has_pin() ? 0xFFFFFF : og_ink_muted());
    gfx_text(rx + 42, ly2 + 10, "Lock", og_ink(), &g_font_ui_bold);
    gfx_text(rx + 42, ly2 + 26, config_has_pin() ? "Ready" : "No PIN", og_ink_muted(), &g_font_ui);

    /* Full-width Glass Intensity interactive slider card */
    int gy = ly + left_h + gap;
    int gw = g_cc_w - pad * 2, gh_card = 58;
    gfx_rounded_rect(lx, gy, gw, gh_card, 12, (uint32_t)card_bg, card_a);
    gfx_rounded_outline_alpha(lx, gy, gw, gh_card, 12, lt ? 0xFFFFFF : og_border_col(), 180);
    static const char *const gn[3] = { "Subtle", "Balanced", "Frosted" };
    int gi = (int)gfx_get_glass_intensity();
    gfx_text(lx + 12, gy + 8, "Glass Intensity", og_ink(), &g_font_ui_bold);
    int gnw = gfx_text_measure(gn[gi], &g_font_ui);
    gfx_text(lx + gw - gnw - 12, gy + 8, gn[gi], og_ink_muted(), &g_font_ui);

    int sl_x = lx + 12, sl_y = gy + 32, sl_w = gw - 24, sl_h = 16;
    gfx_rounded_rect(sl_x, sl_y, sl_w, sl_h, 8, lt ? 0xDCE3EE : 0x0F131D, 220);
    int fill_w = (gi == 0) ? (sl_w / 3) : ((gi == 1) ? (sl_w * 2 / 3) : sl_w);
    if (fill_w < 24) fill_w = 24;
    gfx_rounded_rect(sl_x, sl_y, fill_w, sl_h, 8, lt ? 0xFFFFFF : acc, 250);
    gfx_circle_aa(sl_x + fill_w - 8, sl_y + 8, 7, 0xFFFFFF, 255);
    icon_sun(sl_x + 12, sl_y + 8, lt ? 0x64748B : 0xFFFFFF);

    /* Full-width Sound toggle card with spring knob animation */
    int sy = gy + gh_card + gap;
    int sh_card = 48;
    gfx_rounded_rect(lx, sy, gw, sh_card, 12, (uint32_t)card_bg, card_a);
    gfx_rounded_outline_alpha(lx, sy, gw, sh_card, 12, lt ? 0xFFFFFF : og_border_col(), 180);
    int son = audio_is_enabled();
    gfx_circle_aa(lx + 24, sy + sh_card / 2, 13, son ? acc : (lt ? 0xE2E8F0 : 0x2F3647), 255);
    icon_speaker(lx + 24, sy + sh_card / 2, son ? 0xFFFFFF : og_ink_muted(), son);
    gfx_text(lx + 46, sy + 9, "Sound Effects", og_ink(), &g_font_ui_bold);
    gfx_text(lx + 46, sy + 25, son ? "Enabled" : "Muted", og_ink_muted(), &g_font_ui);

    int tw_sw = 42, th_sw = 22, sx_sw = lx + gw - tw_sw - 12, sy_sw = sy + (sh_card - th_sw) / 2;
    int sp = spring_to_int(&g_snd_spr);
    if (sp < 0) sp = 0;
    if (sp > 100) sp = 100;
    gfx_rounded_rect(sx_sw, sy_sw, tw_sw, th_sw, 11, son ? acc : (lt ? 0xCBD5E1 : 0x333B4D), 240);
    int kx = sx_sw + 3 + ((tw_sw - 22) * sp) / 100;
    gfx_circle_aa(kx + 8, sy_sw + 11, 8, 0xFFFFFF, 255);

    /* Footer: Live RAM + System Settings... link */
    int fy = sy + sh_card + 14;
    char ram_buf[20];
    format_ram_mib(ram_buf, pmm_get_free_bytes() / (1024 * 1024));
    gfx_text(lx + 4, fy + 4, ram_buf, og_ink_muted(), &g_font_ui);
    int h_set = (mx >= lx + gw - 146 && mx < lx + gw && my >= fy && my < fy + 24);
    if (h_set) gfx_rounded_rect(lx + gw - 146, fy, 146, 24, 6, og_accent_soft_ui(), 210);
    icon_gear(lx + gw - 134, fy + 12, h_set ? acc : og_ink_muted());
    gfx_text(lx + gw - 120, fy + 4, "System Settings...", h_set ? acc : og_ink(), &g_font_ui);
}

static void draw_perm_modal(int mx, int my) {
    const perm_req_t *r = perm_peek();
    if (!r) return;

    uint64_t guard_ms = 0;
    int guarded = perm_is_guard_active(&guard_ms);

    gfx_rect_alpha(0, 0, gfx_width(), gfx_height(), 0x040407, 175);

    int mw = 468, mh = 196;
    int mx0 = (gfx_width() - mw) / 2;
    int my0 = (gfx_height() - mh) / 3;

    gfx_shadow_rounded(mx0, my0, mw, mh, 16, 16, 170);
    gfx_frosted_rect(mx0, my0, mw, mh, 16, 0x161B26, 232);
    gfx_rect_alpha(mx0 + 16, my0 + 1, mw - 32, 1, 0xFFFFFF, 75);
    gfx_rounded_outline(mx0, my0, mw, mh, 16, r->ghost_blocked ? 0xFBBF24 : og_accent());

    gfx_circle_aa(mx0 + 26, my0 + 28, 6, r->ghost_blocked ? 0xFBBF24 : og_accent_glow(), 255);
    gfx_text(mx0 + 40, my0 + 20, r->ghost_blocked ? "Blocked by Ghost Mode" : "Permission Request",
             OG_TEXT, &g_font_ui_bold);
    if (guarded) gfx_text(mx0 + mw - 122, my0 + 22, "Guard: wait", 0xFBBF24, &g_font_mono);
    else         gfx_text(mx0 + mw - 132, my0 + 22, "SYSTEM SHEET", OG_TEXT_DIM, &g_font_mono);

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
        gfx_rounded_rect(mx0 + mw - 124, by, 100, 32, 8, hov ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, guarded ? 130 : 240);
        gfx_rounded_outline(mx0 + mw - 124, by, 100, 32, 8, guarded ? OG_BORDER_SUBTLE : 0xFBBF24);
        gfx_text(mx0 + mw - 84, by + 8, "OK", guarded ? OG_TEXT_DIM : OG_TEXT, &g_font_ui_bold);
    } else {
        int h1 = (!guarded && mx >= mx0 + 24 && mx < mx0 + 148 && my >= by && my < by + 32);
        int h2 = (!guarded && mx >= mx0 + 160 && mx < mx0 + 300 && my >= by && my < by + 32);
        int h3 = (!guarded && mx >= mx0 + 312 && mx < mx0 + 444 && my >= by && my < by + 32);
        gfx_rounded_rect(mx0 + 24, by, 124, 32, 8, h1 ? og_accent_glow() : og_accent_soft(), guarded ? 120 : 240);
        gfx_rounded_outline(mx0 + 24, by, 124, 32, 8, guarded ? OG_BORDER_SUBTLE : og_accent());
        gfx_text(mx0 + 48, by + 8, "Allow Once", guarded ? OG_TEXT_DIM : OG_TEXT, &g_font_ui_bold);

        gfx_rounded_rect(mx0 + 160, by, 140, 32, 8, h2 ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, guarded ? 120 : 240);
        gfx_rounded_outline(mx0 + 160, by, 140, 32, 8, guarded ? OG_BORDER_SUBTLE : 0x38BDF8);
        gfx_text(mx0 + 188, by + 8, "While Open", guarded ? OG_TEXT_DIM : OG_TEXT, &g_font_ui_bold);

        gfx_rounded_rect(mx0 + 312, by, 132, 32, 8, h3 ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED, guarded ? 120 : 240);
        gfx_rounded_outline(mx0 + 312, by, 132, 32, 8, guarded ? OG_BORDER_SUBTLE : OG_BORDER_LIGHT);
        gfx_text(mx0 + 360, by + 8, "Deny", guarded ? OG_TEXT_DIM : OG_TEXT, &g_font_ui_bold);
    }
}

/* --------------------------------------------------------------------------
 * Dock Icons (EXISTING -1..7 glyphs preserved verbatim; 8..15 added cleanly)
 * -------------------------------------------------------------------------- */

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
    } else if (idx == 7) {
        gfx_line_aa(ix + 18, iy + 6, ix + 27, iy + 16, acc_glow);
        gfx_line_aa(ix + 27, iy + 16, ix + 18, iy + 26, acc_glow);
        gfx_line_aa(ix + 18, iy + 26, ix + 9, iy + 16, acc_glow);
        gfx_line_aa(ix + 9, iy + 16, ix + 18, iy + 6, acc_glow);
        gfx_circle_aa(ix + 18, iy + 16, 3, OG_TEXT, 255);
    } else if (idx == 8) {
        gfx_line_aa(ix + 9, iy + 20, ix + 14, iy + 14, 0x34D399);
        gfx_line_aa(ix + 14, iy + 14, ix + 18, iy + 18, 0x34D399);
        gfx_line_aa(ix + 18, iy + 18, ix + 23, iy + 10, acc_glow);
        gfx_line_aa(ix + 23, iy + 10, ix + 27, iy + 16, acc_glow);
    } else if (idx == 9) {
        gfx_circle_aa(ix + 18, iy + 16, 9, OG_TEXT_MUTED, 230);
        gfx_circle_aa(ix + 18, iy + 16, 7, OG_SURFACE_ELEVATED, 255);
        gfx_line_aa(ix + 18, iy + 16, ix + 18, iy + 11, acc_glow);
        gfx_line_aa(ix + 18, iy + 16, ix + 22, iy + 18, OG_TEXT);
    } else if (idx == 10) {
        icon_palette(ix + 18, iy + 16, acc_glow);
    } else if (idx == 11) {
        icon_binary(ix + 18, iy + 16, 0x38BDF8);
    } else if (idx == 12) {
        icon_lock(ix + 18, iy + 16, 0x34D399);
    } else if (idx == 13) {
        icon_file(ix + 18, iy + 16, OG_TEXT);
    } else if (idx == 14) {
        icon_reload(ix + 18, iy + 16, 0x38BDF8);
    } else if (idx == 15) {
        icon_store(ix + 18, iy + 16, acc_glow);
    }
}

static void draw_dock(int mx, int my) {
    static const char *const labels[DOCK_ITEMS] = {
        "Term", "Files", "Caps", "Web", "Pad", "Calc", "Set", "About", "Store"
    };
    int pad_x = 12;
    g_apps_btn_w = 56;
    g_dock_slot_w = dock_slot_width_for_cfg();
    g_dock_h = dock_height_for_cfg();
    g_dock_w = pad_x + g_apps_btn_w + 8 + DOCK_ITEMS * g_dock_slot_w + pad_x;
    g_dock_x = (gfx_width() - g_dock_w) / 2;
    g_dock_y = gfx_height() - g_dock_h - WM_DOCK_MARGIN;

    int lt = gfx_is_light();
    int r = gfx_radius(18);
    gfx_shadow_rounded(g_dock_x, g_dock_y, g_dock_w, g_dock_h, r, 12, lt ? 60 : 120);
    gfx_frosted_rect(g_dock_x, g_dock_y, g_dock_w, g_dock_h, r, og_chrome_bg(), gfx_glass_alpha(lt ? 158 : 184));
    gfx_rect_alpha(g_dock_x + r, g_dock_y + 1, g_dock_w - r * 2, 1, 0xFFFFFF, lt ? 235 : 75);
    gfx_rounded_outline_alpha(g_dock_x, g_dock_y, g_dock_w, g_dock_h, r, lt ? 0xFFFFFF : OG_BORDER_LIGHT, lt ? 210 : 155);

    int iy_base = g_dock_y + (g_dock_h - 49) / 2 + 2;
    int label_y = iy_base + 33;

    int ax = g_dock_x + pad_x;
    int h_apps = (mx >= ax && mx < ax + g_apps_btn_w && my >= g_dock_y && my < g_dock_y + g_dock_h);
    if (h_apps || launchpad_is_open()) {
        gfx_rounded_rect(ax + 2, g_dock_y + 4, g_apps_btn_w - 4, g_dock_h - 8, 12, og_accent_soft_ui(), 195);
    }
    draw_dock_icon(-1, ax + (g_apps_btn_w - 36) / 2, iy_base, h_apps || launchpad_is_open());
    int alw = gfx_text_measure("Apps", &g_font_ui_bold);
    gfx_text(ax + (g_apps_btn_w - alw) / 2, label_y, "Apps", og_ink(), &g_font_ui_bold);
    gfx_rect_alpha(ax + g_apps_btn_w + 3, g_dock_y + 12, 1, g_dock_h - 24, og_border_strong(), 130);

    int base_x = ax + g_apps_btn_w + 8, tip_x = -1;
    const char *tip_str = 0;
    for (int i = 0; i < DOCK_ITEMS; i++) {
        int wid = k_dock_ids[i];
        if (wid < 0 || wid >= g_win_count) continue;
        int sx = base_x + i * g_dock_slot_w, ix = sx + (g_dock_slot_w - 36) / 2;
        int lift = spring_to_int(&g_dock_lift[i]);
        int iy = iy_base - lift;
        int hov = (mx >= sx && mx < sx + g_dock_slot_w && my >= g_dock_y && my < g_dock_y + g_dock_h);
        if (hov) {
            tip_x = sx + g_dock_slot_w / 2;
            tip_str = g_windows[wid].title;
        }
        draw_dock_icon(wid, ix, iy, hov);
        int lw = gfx_text_measure(labels[i], &g_font_ui);
        gfx_text(sx + (g_dock_slot_w - lw) / 2, label_y, labels[i],
                 g_windows[wid].visible ? og_ink() : og_ink_muted(), &g_font_ui);
        if (g_windows[wid].visible) {
            int active = (!g_windows[wid].minimized && g_windows[wid].focused);
            int dot_w = active ? 16 : 4;
            gfx_rounded_rect(sx + (g_dock_slot_w - dot_w) / 2, g_dock_y + g_dock_h - 4, dot_w, 2, 1,
                             active ? og_accent() : og_ink_muted(), 255);
        }
    }

    if (tip_str && !launchpad_is_open() && !setup_is_active() && !spotlight_is_open() && !g_cc_open && !g_sys_open) {
        int tw = gfx_text_measure(tip_str, &g_font_ui_bold) + 18;
        int tx = tip_x - tw / 2, ty = g_dock_y - 30;
        gfx_frosted_rect(tx, ty, tw, 22, 8, og_glass_bg(), 220);
        gfx_rounded_outline_alpha(tx, ty, tw, 22, 8, lt ? 0xFFFFFF : og_border_strong(), 200);
        gfx_text(tx + 9, ty + 4, tip_str, og_ink(), &g_font_ui_bold);
    }
}

static void draw_snap_preview(void) {
    if (g_snap_preview == 0) return;
    int sw = gfx_width(), dh = dock_height_for_cfg();
    int usable_h = gfx_height() - WM_TOPBAR_H - dh - WM_DOCK_MARGIN - 16;
    int x = 6, y = WM_TOPBAR_H + 6, w = sw / 2 - 9, h = usable_h;
    if (g_snap_preview == 2) x = sw / 2 + 3;
    else if (g_snap_preview == 3) { x = 8; w = sw - 16; }
    gfx_rounded_rect(x, y, w, h, gfx_radius(14), og_accent(), 42);
    gfx_rounded_outline(x, y, w, h, gfx_radius(14), og_accent());
}

static void draw_window(win_t *w, int mx, int my) {
    int lt = gfx_is_light();
    int r = gfx_radius(14);
    uint32_t acc = og_accent();
    uint32_t trust_col = 0; const char *trust_tag = "";
    get_trust_tier(w, &trust_col, &trust_tag);

    /* Subtle open/restore spring settle offset */
    int apct = spring_to_int(&g_win_anim[w->id]);
    if (apct < 0) apct = 0;
    if (apct > 100) apct = 100;
    int y_off = ((100 - apct) * 18) / 100;
    int wx = w->x, wy = w->y + y_off, ww = w->w, wh = w->h;

    /* Soft layered drop shadow (deeper when focused) */
    gfx_shadow_rounded(wx, wy, ww, wh, r, w->focused ? 14 : 8,
                       w->focused ? (lt ? 68 : 135) : (lt ? 38 : 80));

    /* Frosted titlebar surface */
    gfx_frosted_rect(wx, wy, ww, WM_TITLEBAR_H + 10, r,
                     lt ? (w->focused ? 0xF3F6FB : 0xE7EDF6) : (w->focused ? 0x1E2330 : 0x161A24),
                     gfx_glass_alpha(lt ? 210 : 225));
    gfx_rect_alpha(wx + r, wy + 1, ww - r * 2, 1, 0xFFFFFF, lt ? 235 : 70);

    /* Unified Light/Dark content body (Terminal keeps dark console aesthetic gracefully) */
    uint32_t body_bg = (w->id == 0) ? 0x11151E : og_window_bg();
    gfx_rect(wx, wy + WM_TITLEBAR_H, ww, wh - WM_TITLEBAR_H - r, body_bg);
    gfx_rounded_rect(wx, wy + wh - r * 2, ww, r * 2, r, body_bg, 255);
    gfx_rect_alpha(wx + 1, wy + WM_TITLEBAR_H - 1, ww - 2, 1, og_border_col(), 190);

    /* Subtle capability trust dot + title (NO harsh red outer border!) */
    gfx_circle_aa(wx + 18, wy + WM_TITLEBAR_H / 2, 4, trust_col, 255);
    gfx_text(wx + 30, wy + 9, w->title, w->focused ? og_ink() : og_ink_muted(), &g_font_ui_bold);
    int tw = gfx_text_measure(w->title, &g_font_ui_bold);
    gfx_text(wx + 38 + tw, wy + 10, trust_tag, og_ink_dim(), &g_font_mono);

    /* Window controls (-, [], x) */
    int mbx = wx + ww - (w->resizable ? 82 : 56), mby = wy + 7;
    int hmin = (mx >= mbx && mx < mbx + 20 && my >= mby && my < mby + 20);
    gfx_rounded_rect(mbx, mby, 20, 20, 10, hmin ? og_tile_hover() : og_tile_bg(), 230);
    gfx_rect(mbx + 6, mby + 10, 8, 2, hmin ? og_ink() : og_ink_muted());

    if (w->resizable) {
        int xbx = wx + ww - 56, xby = wy + 7;
        int hmax = (mx >= xbx && mx < xbx + 20 && my >= xby && my < xby + 20);
        gfx_rounded_rect(xbx, xby, 20, 20, 10, hmax ? og_tile_hover() : og_tile_bg(), 230);
        gfx_rect_outline(xbx + 6, xby + 6, 8, 8, hmax ? og_ink() : og_ink_muted());
    }

    int bx = wx + ww - 30, by = wy + 7;
    int hx = (mx >= bx && mx < bx + 20 && my >= by && my < by + 20);
    gfx_rounded_rect(bx, by, 20, 20, 10, hx ? 0xE11D48 : og_tile_bg(), 230);
    gfx_line_aa(bx + 6, by + 6, bx + 13, by + 13, hx ? 0xFFFFFF : og_ink_muted());
    gfx_line_aa(bx + 13, by + 6, bx + 6, by + 13, hx ? 0xFFFFFF : og_ink_muted());

    /* Clean subtle outer border (macOS-style, never harsh red) */
    gfx_rounded_outline_alpha(wx, wy, ww, wh, r,
                              w->focused ? (lt ? 0xFFFFFF : og_border_strong()) : og_border_col(),
                              w->focused ? (lt ? 215 : 190) : 130);

    if (w->draw_fn) w->draw_fn(w, wx + 1, wy + WM_TITLEBAR_H, ww - 2, wh - WM_TITLEBAR_H - 1);

    if (w->resizable && !w->maximized) {
        int gx = wx + ww - 14, gy = wy + wh - 14;
        gfx_line(gx + 3, gy + 11, gx + 11, gy + 3, w->focused ? acc : og_ink_dim());
        gfx_line(gx + 7, gy + 11, gx + 11, gy + 7, w->focused ? acc : og_ink_dim());
    }
}

static void draw_lock_screen(int mx, int my) {
    uint32_t acc = og_accent(), acc_glow = og_accent_glow();
    int sw = gfx_width(), sh = gfx_height();
    gfx_frosted_backdrop_fullscreen(0x05070D, 180);
    int cw = 360, ch = 220, cx = (sw - cw) / 2, cy = (sh - ch) / 2;
    gfx_shadow_rounded(cx, cy, cw, ch, 18, 16, 160);
    gfx_frosted_rect(cx, cy, cw, ch, 18, 0x161B26, 224);
    gfx_rect_alpha(cx + 18, cy + 1, cw - 36, 1, 0xFFFFFF, 75);
    gfx_rounded_outline(cx, cy, cw, ch, 18, acc);

    int tw = gfx_text_measure("NYX LOCKED", &g_font_display);
    gfx_text(cx + (cw - tw) / 2, cy + 24, "NYX LOCKED", OG_TEXT, &g_font_display);
    int uw = gfx_text_measure(config_get()->username, &g_font_ui_bold);
    gfx_text(cx + (cw - uw) / 2, cy + 62, config_get()->username, OG_TEXT_MUTED, &g_font_ui_bold);

    gfx_rounded_rect(cx + 36, cy + 94, cw - 72, 36, 9, OG_SURFACE_DARK, 245);
    gfx_rounded_outline(cx + 36, cy + 94, cw - 72, 36, 9, g_lock_err ? OG_CRIMSON_GLOW : acc);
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
    gfx_text(bx + (bw - lw) / 2, by + 8, "Unlock", 0xFFFFFF, &g_font_ui_bold);
}

static void render_frame(int mx, int my) {
    uint64_t t0 = perf_now_us();

    /* ALWAYS restore previous cursor pixels BEFORE any dirty-rect composite! */
    gfx_cursor_restore_cached(0);
    if (g_last_mx >= 0 && g_last_my >= 0) {
        gfx_damage_add(g_last_mx, g_last_my, 12, 16);
    }

    int overlays = (launchpad_is_open() || g_menu_open || g_sys_open || g_cc_open ||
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
            if (rect_intersects(w->x - 16, w->y - 16, w->w + 32, w->h + 52, &dr)) {
                draw_window(w, mx, my);
            }
        }

        if (launchpad_is_open()) launchpad_draw(mx, my);
        if (rect_intersects(0, 0, gfx_width(), WM_TOPBAR_H + 2, &dr)) {
            draw_topbar(mx, my);
        }
        if (rect_intersects(g_dock_x - 16, g_dock_y - 36, g_dock_w + 32, g_dock_h + 56, &dr)) {
            draw_dock(mx, my);
        }
        if (g_sys_open)           draw_sys_menu(mx, my);
        if (g_menu_open)          draw_menu_dropdown(mx, my);
        if (g_cc_open)            draw_control_center(mx, my);
        if (spotlight_is_open())  spotlight_draw(mx, my);
        if (setup_is_active())    setup_draw(mx, my);
        if (perm_peek() != 0)     draw_perm_modal(mx, my);
        if (g_locked)             draw_lock_screen(mx, my);
    }

    gfx_reset_clip();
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
    g_full_damage = 1; g_dirty = 1;
}

static void apply_glass_slider(int mx) {
    int sl_x = g_cc_x + 24, sl_w = g_cc_w - 48;
    int rel = mx - sl_x;
    og_glass_t g = GLASS_BALANCED;
    if (rel < sl_w / 3) g = GLASS_SUBTLE;
    else if (rel >= (sl_w * 2) / 3) g = GLASS_FROSTED;
    gfx_set_glass_intensity(g);
    config_get()->glass_intensity = g;
    g_full_damage = 1; g_dirty = 1;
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
        if (perm_is_guard_active(0)) { g_dirty = 1; return; }
        int mw = 468, mh = 196;
        int mx0 = (gfx_width() - mw) / 2, my0 = (gfx_height() - mh) / 3;
        int by = my0 + mh - 48;
        if (mx >= mx0 && mx < mx0 + mw && my >= my0 && my < my0 + mh) {
            if (pr->ghost_blocked) {
                if (mx >= mx0 + mw - 124 && mx < mx0 + mw - 24 && my >= by && my < by + 32) perm_resolve_deny();
            } else if (my >= by && my < by + 32) {
                if (mx >= mx0 + 24 && mx < mx0 + 148) perm_resolve_allow_once();
                else if (mx >= mx0 + 160 && mx < mx0 + 300) perm_resolve_allow_session();
                else if (mx >= mx0 + 312 && mx < mx0 + 444) perm_resolve_deny();
            }
            g_full_damage = 1; g_dirty = 1;
        }
        return;
    }

    /* Apple-style System Menu */
    if (g_sys_open && !g_sys_closing) {
        if (mx >= g_sys_x && mx < g_sys_x + g_sys_w && my >= g_sys_y && my < g_sys_y + g_sys_h) {
            int iy = g_sys_y + 8;
            for (int i = 0; i < 7; i++) {
                if (i == 3 || i == 5) iy += 6;
                if (my >= iy && my < iy + 27) {
                    g_sys_open = 0; g_sys_closing = 0;
                    if (i == 0) wm_open_or_focus(7);       /* About Nyx */
                    else if (i == 1) wm_open_or_focus(6);  /* System Settings */
                    else if (i == 2) wm_open_or_focus(15); /* App Store */
                    else if (i == 3 && config_has_pin()) wm_lock_screen();
                    else if (i == 4) g_running = 0;        /* Safe CLI */
                    else if (i == 5) shell_execute("reboot");
                    else if (i == 6) shell_execute("halt");
                    g_full_damage = 1; g_dirty = 1;
                    return;
                }
                iy += 28;
            }
            return;
        }
        close_sys_menu();
    }

    /* Menu bar dropdowns */
    if (g_menu_open >= 1 && g_menu_open <= 3) {
        int x = g_menu_x[g_menu_open - 1], y = WM_TOPBAR_H + 4, w = 158;
        int count = (g_menu_open == 1) ? 3 : ((g_menu_open == 2) ? 1 : 5);
        int h = 12 + count * 27;
        if (mx >= x && mx < x + w && my >= y && my < y + h) {
            int idx = (my - (y + 6)) / 27;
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
                else if (idx == 4) { og_theme_t nt = (og_theme_t)(((int)gfx_get_theme() + 1) % 6); gfx_set_theme(nt); config_get()->theme = nt; }
            }
            g_full_damage = 1; g_dirty = 1;
            return;
        }
        g_menu_open = 0;
    }

    /* Bento Control Center */
    if (g_cc_open && !g_cc_closing) {
        if (mx >= g_cc_x && mx < g_cc_x + g_cc_w && my >= g_cc_y && my < g_cc_y + g_cc_h) {
            int pad = 12, gap = 10, lx = g_cc_x + pad, ly = g_cc_y + pad;
            int left_w = 192, left_h = 114;
            int rx = lx + left_w + gap, rw = g_cc_w - pad * 2 - left_w - gap, rh = (left_h - gap) / 2;

            /* 2x2 Connectivity card */
            if (mx >= lx && mx < lx + left_w && my >= ly && my < ly + left_h) {
                int col = (mx >= lx + 96) ? 1 : 0;
                int row = (my >= ly + 56) ? 1 : 0;
                if (row == 0 && col == 0) ghost_mode_set(!ghost_mode_enabled());
                else if (row == 0 && col == 1) ghost_mode_set(!ghost_mode_enabled());
                else if (row == 1 && col == 0) wm_open_or_focus(2); /* Privacy & Caps */
                else if (row == 1 && col == 1) g_running = 0;       /* Safe CLI */
                g_full_damage = 1; g_dirty = 1; return;
            }
            /* Appearance Light/Dark card */
            if (mx >= rx && mx < rx + rw && my >= ly && my < ly + rh) {
                og_style_t ns = gfx_is_light() ? STYLE_DARK_OBSIDIAN : STYLE_LIGHT_GLASS;
                gfx_set_style(ns); config_get()->style = ns;
                g_full_damage = 1; g_dirty = 1; return;
            }
            /* Lock Screen card */
            int ly2 = ly + rh + gap;
            if (mx >= rx && mx < rx + rw && my >= ly2 && my < ly2 + rh) {
                if (config_has_pin()) wm_lock_screen();
                return;
            }
            /* Glass Intensity interactive slider */
            int gy = ly + left_h + gap, gw = g_cc_w - pad * 2;
            if (mx >= lx && mx < lx + gw && my >= gy && my < gy + 58) {
                apply_glass_slider(mx);
                g_glass_dragging = 1;
                return;
            }
            /* Sound toggle card */
            int sy = gy + 58 + gap;
            if (mx >= lx && mx < lx + gw && my >= sy && my < sy + 48) {
                int en = !audio_is_enabled();
                audio_set_enabled(en);
                config_get()->sound_enabled = en;
                g_full_damage = 1; g_dirty = 1; return;
            }
            /* System Settings footer link */
            int fy = sy + 48 + 14;
            if (mx >= lx + gw - 150 && mx < lx + gw && my >= fy && my < fy + 26) {
                wm_open_or_focus(6); return;
            }
            return;
        }
        close_cc();
    }

    /* Topbar hits */
    if (my >= 0 && my < WM_TOPBAR_H) {
        if (mx >= g_nyx_x && mx < g_nyx_x + g_nyx_w) {
            if (g_sys_open && !g_sys_closing) close_sys_menu();
            else open_sys_menu();
            return;
        }
        for (int i = 0; i < 3; i++) {
            if (mx >= g_menu_x[i] && mx < g_menu_x[i] + g_menu_w[i]) {
                g_menu_open = (g_menu_open == i + 1) ? 0 : (i + 1);
                g_cc_open = 0; g_sys_open = 0; g_full_damage = 1; g_dirty = 1; return;
            }
        }
        if (g_priv_w > 0 && mx >= g_priv_x && mx < g_priv_x + g_priv_w) {
            if (g_priv_pid > 0 && g_priv_cap != 0) (void)task_revoke_cap(g_priv_pid, g_priv_cap);
            g_full_damage = 1; g_dirty = 1; return;
        }
        if (mx >= g_ghost_x && mx < g_ghost_x + g_ghost_w) {
            ghost_mode_set(!ghost_mode_enabled()); g_full_damage = 1; g_dirty = 1; return;
        }
        if (mx >= g_net_x && mx < g_net_x + g_net_w) {
            apps_open_settings_tab(5); return;
        }
        if (mx >= g_srch_x && mx < g_srch_x + g_srch_w) {
            spotlight_toggle(); return;
        }
        if (mx >= g_cc_trig_x && mx < g_cc_trig_x + g_cc_trig_w + g_clk_w + 8) {
            if (g_cc_open && !g_cc_closing) close_cc();
            else open_cc();
            return;
        }
        return;
    }

    /* Dock hits */
    if (my >= g_dock_y && my < g_dock_y + g_dock_h && mx >= g_dock_x && mx < g_dock_x + g_dock_w) {
        int ax = g_dock_x + 12;
        if (mx >= ax && mx < ax + g_apps_btn_w) {
            launchpad_toggle();
            g_full_damage = 1; g_dirty = 1; return;
        }
        int rel_x = mx - (ax + g_apps_btn_w + 8);
        if (rel_x >= 0) {
            int idx = rel_x / g_dock_slot_w;
            if (idx >= 0 && idx < DOCK_ITEMS) wm_open_or_focus(k_dock_ids[idx]);
        }
        return;
    }

    if (launchpad_is_open()) {
        launchpad_handle_click(mx, my);
        g_full_damage = 1; g_dirty = 1;
        return;
    }

    int hit = hit_test_window(mx, my);
    if (hit < 0) return;
    win_t *w = &g_windows[hit];
    set_focus(hit);

    int mbx = w->x + w->w - (w->resizable ? 82 : 56), mby = w->y + 7;
    if (mx >= mbx && mx < mbx + 20 && my >= mby && my < mby + 20) {
        w->minimized = 1; w->focused = 0; promote_next_visible(); g_full_damage = 1; g_dirty = 1; return;
    }
    if (w->resizable && mx >= w->x + w->w - 56 && mx < w->x + w->w - 36 && my >= w->y + 7 && my < w->y + 27) {
        toggle_maximize(w); return;
    }
    if (mx >= w->x + w->w - 30 && mx < w->x + w->w - 10 && my >= w->y + 7 && my < w->y + 27) {
        w->visible = 0; w->minimized = 0; w->focused = 0; promote_next_visible(); g_full_damage = 1; g_dirty = 1; return;
    }
    if (w->resizable && !w->maximized && mx >= w->x + w->w - 18 && my >= w->y + w->h - 18) {
        g_resize_win_id = hit; g_resize_start_mx = mx; g_resize_start_my = my;
        g_resize_start_w = w->w; g_resize_start_h = w->h; return;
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
        fb_print("  [ERR] Failed to allocate Liquid Glass backbuffers.\n");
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

    launchpad_set_icon_fn(draw_dock_icon);
    privacy_set_desktop_mode(1);
    keyboard_set_gui_mode(1);
    for (int i = 0; i < DOCK_ITEMS; i++) spring_init(&g_dock_lift[i], 0);
    g_drag_win_id = -1; g_resize_win_id = -1; g_content_drag_id = -1; g_snap_preview = 0;
    g_cc_open = 0; g_cc_closing = 0; g_sys_open = 0; g_sys_closing = 0; g_menu_open = 0;
    g_glass_dragging = 0;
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
            g_drag_win_id = -1; g_resize_win_id = -1; g_content_drag_id = -1;
            g_snap_preview = 0; g_glass_dragging = 0;
        }
        if (g_glass_dragging && ms.left && ms.moved) {
            apply_glass_slider(ms.x);
        } else if (g_resize_win_id >= 0 && ms.left && ms.moved) {
            win_t *rw = &g_windows[g_resize_win_id];
            damage_win_padded(rw->x, rw->y, rw->w, rw->h);
            int nw = g_resize_start_w + (ms.x - g_resize_start_mx);
            int nh = g_resize_start_h + (ms.y - g_resize_start_my);
            int max_w = gfx_width() - rw->x - 4;
            int max_h = gfx_height() - rw->y - dock_height_for_cfg() - WM_DOCK_MARGIN - 4;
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
            if (ny > gfx_height() - dock_height_for_cfg() - 42) ny = gfx_height() - dock_height_for_cfg() - 42;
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
            if (launchpad_is_open() && !launchpad_is_animating()) {
                int ox = g_last_mx, oy = g_last_my;
                int x0 = 0, y0 = 0, w0 = 0, h0 = 0, x1 = 0, y1 = 0, w1 = 0, h1 = 0;
                gfx_cursor_restore_cached(0);
                if (launchpad_handle_hover(ms.x, ms.y, &x0, &y0, &w0, &h0, &x1, &y1, &w1, &h1)) {
                    gfx_damage_reset();
                    if (w0 > 0) gfx_damage_add(x0, y0, w0, h0);
                    if (w1 > 0) gfx_damage_add(x1, y1, w1, h1);
                    if (ox >= 0 && oy >= 0) gfx_damage_add(ox, oy, 12, 16);
                    gfx_cursor_draw_cached(ms.x, ms.y);
                    gfx_damage_add(ms.x, ms.y, 12, 16);
                    gfx_damage_merge();
                    (void)gfx_present_damage();
                    gfx_damage_reset();
                    g_last_mx = ms.x; g_last_my = ms.y;
                } else {
                    gfx_damage_reset();
                    if (ox >= 0 && oy >= 0) gfx_damage_add(ox, oy, 12, 16);
                    gfx_cursor_draw_cached(ms.x, ms.y);
                    gfx_damage_add(ms.x, ms.y, 12, 16);
                    gfx_damage_merge();
                    (void)gfx_present_damage();
                    gfx_damage_reset();
                    g_last_mx = ms.x; g_last_my = ms.y;
                }
            }
            int new_hov = -1;
            if (ms.y >= g_dock_y && ms.y < g_dock_y + g_dock_h &&
                ms.x >= g_dock_x + 12 + g_apps_btn_w + 8 && ms.x < g_dock_x + g_dock_w) {
                int idx = (ms.x - (g_dock_x + 12 + g_apps_btn_w + 8)) / g_dock_slot_w;
                if (idx >= 0 && idx < DOCK_ITEMS) new_hov = idx;
            }
            if (new_hov != g_hovered_dock) {
                g_hovered_dock = new_hov;
                gfx_damage_add(g_dock_x - 16, g_dock_y - 36, g_dock_w + 32, g_dock_h + 56);
                g_dirty = 1;
            }
            if (ms.y < WM_TOPBAR_H || g_sys_open || g_menu_open || g_cc_open) {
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
            if (key == KEY_SUPER) {
                launchpad_toggle();
                g_full_damage = 1; g_dirty = 1;
                continue;
            }
            if (spotlight_is_open()) {
                spotlight_handle_key(key);
                g_full_damage = 1; g_dirty = 1;
                continue;
            }
            if (launchpad_is_open()) {
                launchpad_handle_key(key);
                g_full_damage = 1; g_dirty = 1;
                continue;
            }
            if (key == KEY_ESC) {
                if (g_menu_open) { g_menu_open = 0; g_full_damage = 1; g_dirty = 1; }
                else if (g_sys_open) { close_sys_menu(); }
                else if (g_cc_open) { close_cc(); }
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

            /* Bell-curve neighboring dock magnification */
            int mag = config_get()->dock_mag;
            for (int i = 0; i < DOCK_ITEMS; i++) {
                int lift = 0;
                if (g_hovered_dock >= 0) {
                    int dist = i - g_hovered_dock;
                    if (dist < 0) dist = -dist;
                    if (dist == 0) lift = mag ? 7 : 3;
                    else if (mag && dist == 1) lift = 3;
                    else if (mag && dist == 2) lift = 1;
                }
                int32_t target = spring_from_int(lift);
                spring_step(&g_dock_lift[i], target);
                if (spring_is_active(&g_dock_lift[i], target)) anim_active = 1;
            }

            if (g_cc_open) {
                int32_t tgt = g_cc_closing ? 0 : spring_from_int(100);
                spring_step(&g_cc_spr, tgt);
                int act = spring_is_active(&g_cc_spr, tgt);
                if (!act && g_cc_closing) { g_cc_open = 0; g_cc_closing = 0; }
                if (act || g_cc_closing) { anim_active = 1; g_full_damage = 1; }

                int32_t stgt = spring_from_int(audio_is_enabled() ? 100 : 0);
                spring_step(&g_snd_spr, stgt);
                if (spring_is_active(&g_snd_spr, stgt)) { anim_active = 1; g_full_damage = 1; }
            }

            if (g_sys_open) {
                int32_t tgt = g_sys_closing ? 0 : spring_from_int(100);
                spring_step(&g_sys_spr, tgt);
                int act = spring_is_active(&g_sys_spr, tgt);
                if (!act && g_sys_closing) { g_sys_open = 0; g_sys_closing = 0; }
                if (act || g_sys_closing) { anim_active = 1; g_full_damage = 1; }
            }

            if (launchpad_step_anim()) { anim_active = 1; g_full_damage = 1; }

            for (int i = 0; i < g_win_count; i++) {
                if (g_windows[i].visible && !g_windows[i].minimized &&
                    g_win_anim[i].pos != spring_from_int(100)) {
                    spring_step(&g_win_anim[i], spring_from_int(100));
                    if (spring_is_active(&g_win_anim[i], spring_from_int(100))) {
                        anim_active = 1; g_full_damage = 1;
                    }
                }
            }
            steps++;
        }
        if (now_us >= g_next_sim_us) {
            g_next_sim_us = now_us + 8333ULL;
        }
        if (anim_active) {
            if (!g_full_damage) {
                gfx_damage_add(g_dock_x - 16, g_dock_y - 36, g_dock_w + 32, g_dock_h + 56);
            }
            g_dirty = 1;
        }

        int px = ms.x, py = ms.y;
        if (perf_drag_active()) {
            int dx = 0, dy = 0;
            if (perf_drag_step(&dx, &dy)) {
                win_t *fw = get_focused_window();
                if (fw && !fw->maximized) {
                    if (g_prev_win_w > 0) damage_win_padded(g_prev_win_x, g_prev_win_y, g_prev_win_w, g_prev_win_h);
                    else                  damage_win_padded(fw->x, fw->y, fw->w, fw->h);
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
            int ox = g_last_mx, oy = g_last_my;
            gfx_cursor_restore_cached(0);
            gfx_cursor_draw_cached(ms.x, ms.y);
            gfx_damage_reset();
            if (ox >= 0 && oy >= 0) gfx_damage_add(ox, oy, 12, 16);
            gfx_damage_add(ms.x, ms.y, 12, 16);
            gfx_damage_merge();
            (void)gfx_present_damage();
            gfx_damage_reset();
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
