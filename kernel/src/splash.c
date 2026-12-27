#include "splash.h"
#include "compositor.h"
#include "font_aa.h"
#include "idt.h"

static void splash_draw_frame(int pct, const char *status, int pulse) {
    int sw = gfx_width();
    int sh = gfx_height();
    int cx = sw / 2;
    int cy = sh / 2 - 24;

    uint32_t acc      = og_accent();
    uint32_t acc_glow = og_accent_glow();

    /* Pure Obsidian dark backdrop (#08080C) */
    gfx_rect(0, 0, sw, sh, 0x08080C);

    /* Subtle atmospheric halo behind the NYX diamond emblem */
    gfx_circle_aa(cx, cy, 74 + pulse * 4, acc, (uint8_t)(16 + pulse * 4));
    gfx_circle_aa(cx, cy, 48 + pulse * 2, acc_glow, (uint8_t)(22 + pulse * 5));

    /* Glowing NYX Diamond emblem (matching dock/About geometry) */
    gfx_line_aa(cx,      cy - 34, cx + 34, cy,      acc_glow);
    gfx_line_aa(cx + 34, cy,      cx,      cy + 34, acc_glow);
    gfx_line_aa(cx,      cy + 34, cx - 34, cy,      acc_glow);
    gfx_line_aa(cx - 34, cy,      cx,      cy - 34, acc_glow);

    gfx_line_aa(cx,      cy - 22, cx + 22, cy,      acc);
    gfx_line_aa(cx + 22, cy,      cx,      cy + 22, acc);
    gfx_line_aa(cx,      cy + 22, cx - 22, cy,      acc);
    gfx_line_aa(cx - 22, cy,      cx,      cy - 22, acc);

    gfx_circle_aa(cx, cy, 7, OG_TEXT, 255);
    gfx_circle_aa(cx, cy, 3, acc_glow, 255);

    /* Brand label */
    const char *brand = "NYX";
    int bw = gfx_text_measure(brand, &g_font_display);
    gfx_text(cx - bw / 2, cy + 50, brand, OG_TEXT, &g_font_display);

    /* Smooth thin progress bar */
    int bar_w = 240;
    int bar_h = 4;
    int bx = cx - bar_w / 2;
    int by = cy + 92;
    gfx_rounded_rect(bx, by, bar_w, bar_h, 2, 0x1E1E28, 255);
    int fill = (bar_w * pct) / 100;
    if (fill > 0) {
        gfx_rounded_rect(bx, by, fill, bar_h, 2, acc_glow, 255);
    }

    /* Quiet status caption */
    int tw = gfx_text_measure(status, &g_font_ui);
    gfx_text(cx - tw / 2, by + 18, status, OG_TEXT_MUTED, &g_font_ui);

    gfx_present();
}

static void sleep_ticks(uint64_t ticks) {
    uint64_t target = pit_get_ticks() + ticks;
    while (pit_get_ticks() < target) {
        __asm__ volatile ("hlt");
    }
}

void splash_show_sequence(struct limine_framebuffer *fb) {
    if (!fb || gfx_init(fb) != 0) {
        return;
    }

    static const struct {
        int         pct;
        const char *msg;
        uint64_t    ticks;
    } stages[4] = {
        { 25,  "Initializing paging...",       28 }, /* ~0.28s */
        { 52,  "Starting capability core...",  28 }, /* ~0.28s */
        { 78,  "Mounting NyxFS...",            28 }, /* ~0.28s */
        { 100, "Launching Obsidian Glass...",  26 }, /* ~0.26s */
    };

    for (int i = 0; i < 4; i++) {
        splash_draw_frame(stages[i].pct, stages[i].msg, i & 1);
        sleep_ticks(stages[i].ticks);
    }
}
