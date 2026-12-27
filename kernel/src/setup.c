#include <stddef.h>
#include "setup.h"
#include "compositor.h"
#include "font_aa.h"
#include "config.h"
#include "ata.h"
#include "audio.h"
#include "wm.h"

static int g_active    = 0;
static int g_step      = 0; /* 0..4 */
static int g_field     = 0; /* Step 1: 0=username, 1=pin */
static int g_saved_msg = 0;

static int wz_x(void) { return (gfx_width() - 620) / 2; }
static int wz_y(void) { return (gfx_height() - 440) / 2 - 8; }
static const int WZ_W = 620;
static const int WZ_H = 440;

static size_t s_len(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') n++;
    return n;
}

void setup_start(void) {
    g_active    = 1;
    g_step      = 0;
    g_field     = 0;
    g_saved_msg = 0;
    wm_request_redraw();
}

int setup_is_active(void) {
    return g_active;
}

static void draw_pill_btn(int x, int y, int w, int h, const char *label,
                          int primary, int hovered) {
    uint32_t acc = og_accent();
    uint32_t bg  = primary ? (hovered ? og_accent_glow() : acc)
                           : (hovered ? OG_SURFACE_HOVER : OG_SURFACE_ELEVATED);
    uint32_t br  = primary ? acc : (hovered ? OG_BORDER_LIGHT : OG_BORDER_SUBTLE);
    gfx_rounded_rect(x, y, w, h, 8, bg, 240);
    gfx_rounded_outline(x, y, w, h, 8, br);
    int tw = gfx_text_measure(label, &g_font_ui_bold);
    gfx_text(x + (w - tw) / 2, y + (h - 14) / 2 - 1, label, OG_TEXT, &g_font_ui_bold);
}

static void draw_step_welcome(int x, int y, int mx, int my) {
    nyx_config_t *cfg = config_get();
    uint32_t acc = og_accent();
    uint32_t acc_soft = og_accent_soft();
    uint32_t acc_glow = og_accent_glow();

    gfx_text(x + 28, y + 66, "Welcome to Nyx OS v4.1", OG_TEXT, &g_font_display);
    gfx_text(x + 28, y + 98, "Privacy-first, offline-ready, zero-bloat x86_64 desktop.",
             OG_TEXT_MUTED, &g_font_ui);

    /* Storage detection badge */
    gfx_rounded_rect(x + 28, y + 128, WZ_W - 56, 40, 8, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(x + 28, y + 128, WZ_W - 56, 40, 8, 0x24242E);
    gfx_circle_aa(x + 48, y + 148, 4, ata_is_present() ? OG_OK_GREEN : acc_glow, 255);
    gfx_text(x + 62, y + 140,
             ata_is_present() ? "Detected Storage: Persistent ATA Disk (NYXFS002)"
                              : "Detected Storage: Live Ramdisk (no ATA disk attached)",
             ata_is_present() ? OG_OK_GREEN : OG_TEXT, &g_font_ui_bold);

    /* Mode cards */
    int cw = (WZ_W - 56 - 16) / 2;
    int cy = y + 186;
    int ch = 128;

    int sel_live = cfg->live_mode ? 1 : 0;
    int h_live = (mx >= x + 28 && mx < x + 28 + cw && my >= cy && my < cy + ch);
    gfx_rounded_rect(x + 28, cy, cw, ch, 10,
                     sel_live ? acc_soft : (h_live ? OG_SURFACE_HOVER : OG_SURFACE_DARK), 240);
    gfx_rounded_outline(x + 28, cy, cw, ch, 10, sel_live ? acc : OG_BORDER_SUBTLE);
    gfx_circle_aa(x + 50, cy + 28, 7, sel_live ? acc_glow : OG_TEXT_DIM, 255);
    gfx_text(x + 66, cy + 20, "Try Live", OG_TEXT, &g_font_ui_bold);
    gfx_text(x + 44, cy + 52, "No disk changes.", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(x + 44, cy + 70, "Runs fully from RAM disk.", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(x + 44, cy + 92, "Best for Live ISO testing.", OG_TEXT_DIM, &g_font_ui);

    int ix = x + 28 + cw + 16;
    int h_inst = (mx >= ix && mx < ix + cw && my >= cy && my < cy + ch);
    gfx_rounded_rect(ix, cy, cw, ch, 10,
                     (!sel_live) ? acc_soft : (h_inst ? OG_SURFACE_HOVER : OG_SURFACE_DARK), 240);
    gfx_rounded_outline(ix, cy, cw, ch, 10, (!sel_live) ? acc : OG_BORDER_SUBTLE);
    gfx_circle_aa(ix + 22, cy + 28, 7, (!sel_live) ? acc_glow : OG_TEXT_DIM, 255);
    gfx_text(ix + 38, cy + 20, "Install / Configure Disk", OG_TEXT, &g_font_ui_bold);
    gfx_text(ix + 16, cy + 52, "Persists config & files", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(ix + 16, cy + 70, "to NYXFS002 when ATA disk", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(ix + 16, cy + 92, "is attached (safe fallback).", OG_TEXT_DIM, &g_font_ui);
}

static void draw_step_account(int x, int y) {
    nyx_config_t *cfg = config_get();
    uint32_t acc = og_accent();
    uint32_t acc_glow = og_accent_glow();

    gfx_text(x + 28, y + 66, "Local Account Setup", OG_TEXT, &g_font_display);
    gfx_text(x + 28, y + 98, "100% offline. No cloud account, no email, no telemetry.",
             OG_TEXT_MUTED, &g_font_ui);

    /* Username box */
    gfx_text(x + 28, y + 138, "USERNAME", acc_glow, &g_font_ui_bold);
    gfx_rounded_rect(x + 28, y + 160, WZ_W - 56, 38, 8, OG_SURFACE_DARK, 245);
    gfx_rounded_outline(x + 28, y + 160, WZ_W - 56, 38, 8,
                        (g_field == 0) ? acc : OG_BORDER_SUBTLE);
    gfx_text(x + 42, y + 171, cfg->username, OG_TEXT, &g_font_mono);
    if (g_field == 0) {
        int cx = x + 42 + gfx_text_measure(cfg->username, &g_font_mono) + 2;
        gfx_rounded_rect(cx, y + 171, 7, 14, 2, acc_glow, 235);
    }

    /* Optional PIN box */
    gfx_text(x + 28, y + 216, "OPTIONAL LOCAL PIN / PASSPHRASE (leave empty to skip)",
             acc_glow, &g_font_ui_bold);
    gfx_rounded_rect(x + 28, y + 238, WZ_W - 56, 38, 8, OG_SURFACE_DARK, 245);
    gfx_rounded_outline(x + 28, y + 238, WZ_W - 56, 38, 8,
                        (g_field == 1) ? acc : OG_BORDER_SUBTLE);

    char stars[NYX_PIN_MAX];
    size_t pl = s_len(cfg->pin);
    for (size_t i = 0; i < pl; i++) stars[i] = '*';
    stars[pl] = '\0';
    gfx_text(x + 42, y + 249, (pl > 0) ? stars : "(no lock PIN set)",
             (pl > 0) ? OG_TEXT : OG_TEXT_DIM, &g_font_mono);
    if (g_field == 1) {
        int cx = x + 42 + ((pl > 0) ? gfx_text_measure(stars, &g_font_mono) + 2 : 0);
        gfx_rounded_rect(cx, y + 249, 7, 14, 2, acc_glow, 235);
    }

    gfx_text(x + 28, y + 296, "Click a field (or press Tab) to switch. Enables PWR -> Lock Screen.",
             OG_TEXT_DIM, &g_font_ui);
}

static void draw_step_privacy(int x, int y, int mx, int my) {
    nyx_config_t *cfg = config_get();
    uint32_t acc = og_accent();
    uint32_t acc_soft = og_accent_soft();
    uint32_t acc_glow = og_accent_glow();

    gfx_text(x + 28, y + 66, "Privacy & Capability Profile", OG_TEXT, &g_font_display);
    gfx_text(x + 28, y + 98, "Choose the default capability posture for Ring 3 applications.",
             OG_TEXT_MUTED, &g_font_ui);

    static const char *const names[3] = { "Strict (Recommended)", "Balanced", "Developer" };
    static const char *const desc[3]  = {
        "default_caps=CAP_NONE  |  Zero FS/NET unless granted",
        "CAP_FS_READ allowed    |  CAP_NET remains gated",
        "CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ enabled"
    };

    for (int i = 0; i < 3; i++) {
        int py = y + 128 + i * 54;
        int sel = ((int)cfg->profile == i);
        int hov = (mx >= x + 28 && mx < x + WZ_W - 28 && my >= py && my < py + 46);
        gfx_rounded_rect(x + 28, py, WZ_W - 56, 46, 8,
                         sel ? acc_soft : (hov ? OG_SURFACE_HOVER : OG_SURFACE_DARK), 240);
        gfx_rounded_outline(x + 28, py, WZ_W - 56, 46, 8, sel ? acc : OG_BORDER_SUBTLE);
        gfx_circle_aa(x + 48, py + 23, 6, sel ? acc_glow : OG_TEXT_DIM, 255);
        gfx_text(x + 64, py + 7, names[i], OG_TEXT, &g_font_ui_bold);
        gfx_text(x + 64, py + 24, desc[i], OG_TEXT_MUTED, &g_font_mono);
    }

    /* Sound toggle */
    int sy = y + 298;
    gfx_rounded_rect(x + 28, sy, 236, 34, 8,
                     audio_is_enabled() ? OG_GREEN_SOFT : OG_SURFACE_DARK, 240);
    gfx_rounded_outline(x + 28, sy, 236, 34, 8,
                        audio_is_enabled() ? OG_OK_GREEN : OG_BORDER_SUBTLE);
    gfx_text(x + 44, sy + 9, audio_is_enabled() ? "Sound: Enabled (PIT ch2)" : "Sound: Disabled",
             audio_is_enabled() ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui_bold);

    /* Hardcoded telemetry notice */
    gfx_rounded_rect(x + 278, sy, WZ_W - 306, 34, 8, OG_GREEN_SOFT, 210);
    gfx_rounded_outline(x + 278, sy, WZ_W - 306, 34, 8, OG_OK_GREEN);
    gfx_text(x + 292, sy + 9, "telemetry=disabled (locked)", OG_OK_GREEN, &g_font_ui_bold);
}

static void draw_step_personalize(int x, int y, int mx, int my) {
    uint32_t acc_glow = og_accent_glow();
    og_theme_t cur_t = gfx_get_theme();
    og_wallpaper_t cur_w = gfx_get_wallpaper();

    gfx_text(x + 28, y + 66, "Personalize Desktop", OG_TEXT, &g_font_display);
    gfx_text(x + 28, y + 98, "Preview live accent themes and procedural wallpapers right behind this card.",
             OG_TEXT_MUTED, &g_font_ui);

    gfx_text(x + 28, y + 132, "ACCENT THEME", acc_glow, &g_font_ui_bold);
    static const char *const tnames[3] = { "Crimson", "Ice Cyan", "Emerald" };
    static const uint32_t tcols[3]     = { 0xDC143C, 0x38BDF8, 0x34D399 };
    int bw = (WZ_W - 56 - 24) / 3;
    for (int i = 0; i < 3; i++) {
        int bx = x + 28 + i * (bw + 12);
        int by = y + 154;
        int sel = ((int)cur_t == i);
        int hov = (mx >= bx && mx < bx + bw && my >= by && my < by + 40);
        gfx_rounded_rect(bx, by, bw, 40, 9,
                         sel ? OG_SURFACE_HOVER : (hov ? OG_SURFACE_ELEVATED : OG_SURFACE_DARK), 240);
        gfx_rounded_outline(bx, by, bw, 40, 9, sel ? tcols[i] : OG_BORDER_SUBTLE);
        gfx_circle_aa(bx + 20, by + 20, 7, tcols[i], 255);
        gfx_text(bx + 36, by + 12, tnames[i], OG_TEXT, &g_font_ui_bold);
    }

    gfx_text(x + 28, y + 214, "WALLPAPER", acc_glow, &g_font_ui_bold);
    int ww = (WZ_W - 56 - 16) / 2;
    for (int i = 0; i < 4; i++) {
        int col = i % 2;
        int row = i / 2;
        int bx = x + 28 + col * (ww + 16);
        int by = y + 236 + row * 48;
        int sel = ((int)cur_w == i);
        int hov = (mx >= bx && mx < bx + ww && my >= by && my < by + 38);
        gfx_rounded_rect(bx, by, ww, 38, 8,
                         sel ? og_accent_soft() : (hov ? OG_SURFACE_HOVER : OG_SURFACE_DARK), 240);
        gfx_rounded_outline(bx, by, ww, 38, 8, sel ? og_accent() : OG_BORDER_SUBTLE);
        gfx_circle_aa(bx + 18, by + 19, 5, sel ? acc_glow : OG_TEXT_DIM, 255);
        gfx_text(bx + 32, by + 11, gfx_wallpaper_label((og_wallpaper_t)i),
                 sel ? OG_TEXT : OG_TEXT_MUTED, &g_font_ui_bold);
    }
}

static void draw_step_finish(int x, int y) {
    nyx_config_t *cfg = config_get();
    uint32_t acc_glow = og_accent_glow();

    gfx_text(x + 28, y + 66, "Ready to Boot Nyx OS", OG_TEXT, &g_font_display);
    gfx_text(x + 28, y + 98, "Review your local configuration before entering Obsidian Glass 2.5.",
             OG_TEXT_MUTED, &g_font_ui);

    gfx_rounded_rect(x + 28, y + 132, WZ_W - 56, 174, 10, OG_SURFACE_DARK, 240);
    gfx_rounded_outline(x + 28, y + 132, WZ_W - 56, 174, 10, 0x24242E);

    int lx = x + 46, vx = x + 214, sy = y + 150;
    gfx_text(lx, sy, "Mode", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, cfg->live_mode ? "Try Live (RAM disk only)"
                     : (ata_is_present() ? "Persistent ATA (NYXFS001)" : "Live Ramdisk (fallback)"),
             OG_TEXT, &g_font_ui_bold);

    sy += 24;
    gfx_text(lx, sy, "Local User", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, cfg->username, OG_TEXT, &g_font_ui_bold);

    sy += 24;
    gfx_text(lx, sy, "Lock Screen PIN", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, config_has_pin() ? "Configured (PWR -> Lock)" : "Disabled",
             config_has_pin() ? OG_OK_GREEN : OG_TEXT_MUTED, &g_font_ui_bold);

    sy += 24;
    gfx_text(lx, sy, "Privacy Profile", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, config_profile_name(cfg->profile), acc_glow, &g_font_ui_bold);

    sy += 24;
    gfx_text(lx, sy, "Theme / Wallpaper", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, gfx_theme_name(gfx_get_theme()), OG_TEXT, &g_font_ui_bold);
    gfx_text(vx + 72, sy, "/", OG_TEXT_DIM, &g_font_ui);
    gfx_text(vx + 86, sy, gfx_wallpaper_label(gfx_get_wallpaper()), OG_TEXT, &g_font_ui_bold);

    sy += 24;
    gfx_text(lx, sy, "Telemetry", OG_TEXT_MUTED, &g_font_ui);
    gfx_text(vx, sy, "DISABLED (hardcoded zero-telemetry)", OG_OK_GREEN, &g_font_ui_bold);

    if (g_saved_msg != 0) {
        gfx_text(x + 28, y + 320, "Configuration saved.", OG_OK_GREEN, &g_font_ui_bold);
    }
}

void setup_draw(int mx, int my) {
    if (!g_active) return;

    int x = wz_x();
    int y = wz_y();
    uint32_t acc = og_accent();
    uint32_t acc_glow = og_accent_glow();

    /* Subtle backdrop dim so wizard pops cleanly while live wallpaper stays visible */
    gfx_rect_alpha(0, 0, gfx_width(), gfx_height(), 0x050508, 128);

    gfx_shadow_rounded(x, y, WZ_W, WZ_H, 16, 14, 150);
    gfx_blur_rect(x, y, WZ_W, WZ_H, 5);
    gfx_rounded_rect(x, y, WZ_W, WZ_H, 16, OG_SURFACE_GLASS, 238);
    gfx_rounded_outline(x, y, WZ_W, WZ_H, 16, acc);

    /* Wizard header strip */
    gfx_circle_aa(x + 30, y + 30, 5, acc_glow, 255);
    gfx_text(x + 44, y + 22, "NYX SETUP WIZARD", OG_TEXT, &g_font_ui_bold);

    /* 5 step progress dots */
    for (int i = 0; i < 5; i++) {
        int dx = x + WZ_W - 118 + i * 20;
        gfx_rounded_rect(dx, y + 27, (i == g_step) ? 14 : 6, 6, 3,
                         (i <= g_step) ? acc_glow : OG_BORDER_LIGHT, 255);
    }
    gfx_rect_alpha(x + 18, y + 48, WZ_W - 36, 1, OG_BORDER_SUBTLE, 200);

    if (g_step == 0)      draw_step_welcome(x, y, mx, my);
    else if (g_step == 1) draw_step_account(x, y);
    else if (g_step == 2) draw_step_privacy(x, y, mx, my);
    else if (g_step == 3) draw_step_personalize(x, y, mx, my);
    else                  draw_step_finish(x, y);

    /* Footer navigation */
    gfx_rect_alpha(x + 18, y + WZ_H - 64, WZ_W - 36, 1, OG_BORDER_SUBTLE, 200);

    int h_skip = (mx >= x + 28 && mx < x + 118 && my >= y + WZ_H - 48 && my < y + WZ_H - 16);
    if (g_step == 0) {
        draw_pill_btn(x + 28, y + WZ_H - 48, 96, 32, "Skip Setup", 0, h_skip);
    } else {
        draw_pill_btn(x + 28, y + WZ_H - 48, 90, 32, "Back", 0, h_skip);
    }

    int nx = x + WZ_W - 160;
    int h_next = (mx >= nx && mx < nx + 132 && my >= y + WZ_H - 48 && my < y + WZ_H - 16);
    draw_pill_btn(nx, y + WZ_H - 48, 132, 32,
                  (g_step == 4) ? "Finish & Launch" : "Next Step", 1, h_next);
}

void setup_handle_click(int mx, int my) {
    if (!g_active) return;
    int x = wz_x();
    int y = wz_y();
    nyx_config_t *cfg = config_get();

    /* Footer Back / Skip */
    if (mx >= x + 28 && mx < x + 124 && my >= y + WZ_H - 48 && my < y + WZ_H - 16) {
        if (g_step == 0) {
            cfg->live_mode = 1;
            g_active = 0;
        } else {
            g_step--;
        }
        wm_request_redraw();
        return;
    }

    /* Footer Next / Finish */
    int nx = x + WZ_W - 160;
    if (mx >= nx && mx < nx + 132 && my >= y + WZ_H - 48 && my < y + WZ_H - 16) {
        if (g_step < 4) {
            g_step++;
        } else {
            int sync = cfg->live_mode ? 0 : 1;
            (void)config_mark_setup_done(sync);
            g_saved_msg = 1;
            g_active = 0;
        }
        wm_request_redraw();
        return;
    }

    if (g_step == 0) {
        int cw = (WZ_W - 56 - 16) / 2;
        if (my >= y + 186 && my < y + 314) {
            if (mx >= x + 28 && mx < x + 28 + cw) cfg->live_mode = 1;
            else if (mx >= x + 28 + cw + 16 && mx < x + WZ_W - 28) cfg->live_mode = 0;
            wm_request_redraw();
        }
    } else if (g_step == 1) {
        if (mx >= x + 28 && mx < x + WZ_W - 28) {
            if (my >= y + 160 && my < y + 198) g_field = 0;
            else if (my >= y + 238 && my < y + 276) g_field = 1;
            wm_request_redraw();
        }
    } else if (g_step == 2) {
        for (int i = 0; i < 3; i++) {
            int py = y + 128 + i * 54;
            if (mx >= x + 28 && mx < x + WZ_W - 28 && my >= py && my < py + 46) {
                cfg->profile = (nyx_privacy_profile_t)i;
                wm_request_redraw();
                return;
            }
        }
        int sy = y + 298;
        if (mx >= x + 28 && mx < x + 264 && my >= sy && my < sy + 34) {
            audio_set_enabled(!audio_is_enabled());
            cfg->sound_enabled = audio_is_enabled();
            wm_request_redraw();
        }
    } else if (g_step == 3) {
        int bw = (WZ_W - 56 - 24) / 3;
        if (my >= y + 154 && my < y + 194) {
            for (int i = 0; i < 3; i++) {
                int bx = x + 28 + i * (bw + 12);
                if (mx >= bx && mx < bx + bw) {
                    gfx_set_theme((og_theme_t)i);
                    cfg->theme = (og_theme_t)i;
                    wm_request_redraw();
                    return;
                }
            }
        }
        int ww = (WZ_W - 56 - 16) / 2;
        for (int i = 0; i < 4; i++) {
            int col = i % 2, row = i / 2;
            int bx = x + 28 + col * (ww + 16);
            int by = y + 236 + row * 48;
            if (mx >= bx && mx < bx + ww && my >= by && my < by + 38) {
                gfx_set_wallpaper((og_wallpaper_t)i);
                cfg->wallpaper = (og_wallpaper_t)i;
                wm_request_redraw();
                return;
            }
        }
    }
}

void setup_handle_key(char key) {
    if (!g_active) return;
    nyx_config_t *cfg = config_get();

    if (key == '\n') {
        if (g_step < 4) g_step++;
        else {
            int sync = cfg->live_mode ? 0 : 1;
            (void)config_mark_setup_done(sync);
            g_active = 0;
        }
        wm_request_redraw();
        return;
    }

    if (g_step != 1) return;

    if (key == '\t') {
        g_field = !g_field;
        wm_request_redraw();
        return;
    }

    char *dst = (g_field == 0) ? cfg->username : cfg->pin;
    size_t max = (g_field == 0) ? (NYX_USER_MAX - 1) : (NYX_PIN_MAX - 1);
    size_t len = s_len(dst);

    if (key == '\b') {
        if (len > 0) dst[len - 1] = '\0';
        wm_request_redraw();
        return;
    }
    if (key >= 0x20 && key <= 0x7E && len < max) {
        dst[len] = key;
        dst[len + 1] = '\0';
        wm_request_redraw();
    }
}
