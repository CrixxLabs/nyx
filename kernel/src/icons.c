#include "icons.h"
#include "compositor.h"

void icon_nyx_mark(int cx, int cy, uint32_t color) {
    gfx_line_aa(cx, cy - 6, cx + 6, cy, color);
    gfx_line_aa(cx + 6, cy, cx, cy + 6, color);
    gfx_line_aa(cx, cy + 6, cx - 6, cy, color);
    gfx_line_aa(cx - 6, cy, cx, cy - 6, color);
    gfx_circle_aa(cx, cy, 2, color, 255);
}

void icon_search(int cx, int cy, uint32_t color) {
    gfx_circle_aa(cx - 2, cy - 2, 5, color, 255);
    gfx_circle_aa(cx - 2, cy - 2, 3, og_chrome_bg(), 255);
    gfx_line_aa(cx + 2, cy + 2, cx + 6, cy + 6, color);
    gfx_line_aa(cx + 1, cy + 2, cx + 5, cy + 6, color);
}

void icon_sliders(int cx, int cy, uint32_t color) {
    /* macOS two-toggle Control Center glyph */
    gfx_rounded_outline(cx - 7, cy - 6, 14, 5, 2, color);
    gfx_circle_aa(cx + 4, cy - 4, 2, color, 255);
    gfx_rounded_outline(cx - 7, cy + 1, 14, 5, 2, color);
    gfx_circle_aa(cx - 4, cy + 3, 2, color, 255);
}

void icon_ghost(int cx, int cy, uint32_t color) {
    /* Shield / Ghost emblem */
    gfx_line_aa(cx, cy - 6, cx + 5, cy - 3, color);
    gfx_line_aa(cx + 5, cy - 3, cx + 4, cy + 2, color);
    gfx_line_aa(cx + 4, cy + 2, cx, cy + 6, color);
    gfx_line_aa(cx, cy + 6, cx - 4, cy + 2, color);
    gfx_line_aa(cx - 4, cy + 2, cx - 5, cy - 3, color);
    gfx_line_aa(cx - 5, cy - 3, cx, cy - 6, color);
    gfx_circle_aa(cx - 2, cy - 1, 1, color, 255);
    gfx_circle_aa(cx + 2, cy - 1, 1, color, 255);
}

void icon_net(int cx, int cy, uint32_t color, int online) {
    /* 3 ascending signal bars */
    uint8_t a = online ? 255 : 100;
    gfx_rounded_rect(cx - 6, cy + 1, 3, 4, 1, color, a);
    gfx_rounded_rect(cx - 1, cy - 2, 3, 7, 1, color, a);
    gfx_rounded_rect(cx + 4, cy - 5, 3, 10, 1, color, online ? 255 : 70);
}

void icon_lock(int cx, int cy, uint32_t color) {
    gfx_rounded_outline(cx - 3, cy - 6, 6, 6, 2, color);
    gfx_rounded_rect(cx - 5, cy - 1, 10, 7, 2, color, 255);
}

void icon_sun(int cx, int cy, uint32_t color) {
    gfx_circle_aa(cx, cy, 3, color, 255);
    gfx_rect(cx, cy - 7, 1, 2, color);
    gfx_rect(cx, cy + 5, 1, 2, color);
    gfx_rect(cx - 7, cy, 2, 1, color);
    gfx_rect(cx + 5, cy, 2, 1, color);
    gfx_pixel(cx - 5, cy - 5, color);
    gfx_pixel(cx + 4, cy - 5, color);
    gfx_pixel(cx - 5, cy + 4, color);
    gfx_pixel(cx + 4, cy + 4, color);
}

void icon_moon(int cx, int cy, uint32_t color) {
    gfx_circle_aa(cx, cy, 5, color, 255);
    gfx_circle_aa(cx + 2, cy - 2, 4, og_tile_bg(), 255);
}

void icon_speaker(int cx, int cy, uint32_t color, int enabled) {
    gfx_rect(cx - 6, cy - 2, 3, 4, color);
    gfx_line_aa(cx - 3, cy - 2, cx + 1, cy - 5, color);
    gfx_line_aa(cx - 3, cy + 2, cx + 1, cy + 5, color);
    gfx_rect(cx + 1, cy - 5, 1, 11, color);
    if (enabled) {
        gfx_line_aa(cx + 4, cy - 2, cx + 5, cy, color);
        gfx_line_aa(cx + 5, cy, cx + 4, cy + 2, color);
    } else {
        gfx_line_aa(cx + 3, cy - 2, cx + 6, cy + 2, color);
        gfx_line_aa(cx + 6, cy - 2, cx + 3, cy + 2, color);
    }
}

void icon_shield(int cx, int cy, uint32_t color) {
    gfx_line_aa(cx, cy - 6, cx + 5, cy - 3, color);
    gfx_line_aa(cx + 5, cy - 3, cx + 4, cy + 2, color);
    gfx_line_aa(cx + 4, cy + 2, cx, cy + 6, color);
    gfx_line_aa(cx, cy + 6, cx - 4, cy + 2, color);
    gfx_line_aa(cx - 4, cy + 2, cx - 5, cy - 3, color);
    gfx_line_aa(cx - 5, cy - 3, cx, cy - 6, color);
    gfx_line_aa(cx - 2, cy, cx, cy + 2, color);
    gfx_line_aa(cx, cy + 2, cx + 3, cy - 2, color);
}

void icon_terminal(int cx, int cy, uint32_t color) {
    gfx_rounded_outline(cx - 7, cy - 5, 14, 11, 2, color);
    gfx_line_aa(cx - 4, cy - 2, cx - 1, cy + 1, color);
    gfx_line_aa(cx - 1, cy + 1, cx - 4, cy + 3, color);
    gfx_rect(cx + 1, cy + 3, 4, 1, color);
}

void icon_gear(int cx, int cy, uint32_t color) {
    gfx_circle_aa(cx, cy, 5, color, 255);
    gfx_circle_aa(cx, cy, 2, og_chrome_bg(), 255);
    gfx_rect(cx - 1, cy - 7, 2, 2, color);
    gfx_rect(cx - 1, cy + 5, 2, 2, color);
    gfx_rect(cx - 7, cy - 1, 2, 2, color);
    gfx_rect(cx + 5, cy - 1, 2, 2, color);
}

void icon_power(int cx, int cy, uint32_t color) {
    gfx_circle_aa(cx, cy + 1, 5, color, 255);
    gfx_circle_aa(cx, cy + 1, 3, og_chrome_bg(), 255);
    gfx_rect(cx - 1, cy - 6, 3, 6, og_chrome_bg());
    gfx_rect(cx, cy - 6, 2, 6, color);
}

void icon_back(int cx, int cy, uint32_t color) {
    gfx_line_aa(cx + 3, cy - 4, cx - 2, cy, color);
    gfx_line_aa(cx - 2, cy, cx + 3, cy + 4, color);
}

void icon_forward(int cx, int cy, uint32_t color) {
    gfx_line_aa(cx - 3, cy - 4, cx + 2, cy, color);
    gfx_line_aa(cx + 2, cy, cx - 3, cy + 4, color);
}

void icon_reload(int cx, int cy, uint32_t color) {
    gfx_circle_aa(cx, cy, 5, color, 255);
    gfx_circle_aa(cx, cy, 3, og_tile_bg(), 255);
    gfx_rect(cx + 1, cy - 5, 5, 4, og_tile_bg());
    gfx_line_aa(cx + 2, cy - 5, cx + 5, cy - 2, color);
    gfx_line_aa(cx + 5, cy - 2, cx + 1, cy - 2, color);
}

void icon_home(int cx, int cy, uint32_t color) {
    gfx_line_aa(cx, cy - 5, cx + 6, cy, color);
    gfx_line_aa(cx, cy - 5, cx - 6, cy, color);
    gfx_rect_outline(cx - 4, cy, 9, 6, color);
    gfx_rect(cx - 1, cy + 2, 3, 4, color);
}

void icon_folder(int cx, int cy, uint32_t color) {
    gfx_rounded_rect(cx - 6, cy - 5, 6, 3, 1, color, 255);
    gfx_rounded_rect(cx - 6, cy - 3, 13, 9, 2, color, 235);
}

void icon_file(int cx, int cy, uint32_t color) {
    gfx_rounded_outline(cx - 5, cy - 6, 10, 12, 2, color);
    gfx_rect(cx - 3, cy - 2, 6, 1, color);
    gfx_rect(cx - 3, cy + 1, 6, 1, color);
    gfx_rect(cx - 3, cy + 3, 4, 1, color);
}

void icon_binary(int cx, int cy, uint32_t color) {
    gfx_rounded_rect(cx - 5, cy - 6, 10, 12, 2, color, 220);
    gfx_rect(cx - 3, cy - 3, 2, 2, 0xFFFFFF);
    gfx_rect(cx + 1, cy - 3, 2, 2, 0xFFFFFF);
    gfx_rect(cx - 3, cy + 1, 6, 2, 0xFFFFFF);
}

void icon_store(int cx, int cy, uint32_t color) {
    gfx_rounded_rect(cx - 6, cy - 6, 12, 12, 3, color, 255);
    gfx_line_aa(cx, cy - 3, cx - 3, cy + 3, 0xFFFFFF);
    gfx_line_aa(cx, cy - 3, cx + 3, cy + 3, 0xFFFFFF);
    gfx_rect(cx - 2, cy + 1, 4, 1, 0xFFFFFF);
}

void icon_palette(int cx, int cy, uint32_t color) {
    gfx_circle_aa(cx, cy, 5, color, 255);
    gfx_circle_aa(cx - 2, cy - 1, 1, 0xFFFFFF, 255);
    gfx_circle_aa(cx + 1, cy - 2, 1, 0xFFFFFF, 255);
    gfx_circle_aa(cx + 2, cy + 1, 1, 0xFFFFFF, 255);
}

void icon_image(int cx, int cy, uint32_t color) {
    gfx_rounded_outline(cx - 6, cy - 5, 12, 10, 2, color);
    gfx_circle_aa(cx - 3, cy - 2, 1, color, 255);
    gfx_line_aa(cx - 4, cy + 3, cx, cy - 1, color);
    gfx_line_aa(cx, cy - 1, cx + 4, cy + 3, color);
}

void icon_dock(int cx, int cy, uint32_t color) {
    gfx_rounded_outline(cx - 7, cy - 5, 14, 10, 2, color);
    gfx_rounded_rect(cx - 5, cy + 2, 10, 2, 1, color, 255);
}

void icon_info(int cx, int cy, uint32_t color) {
    gfx_circle_aa(cx, cy, 5, color, 255);
    gfx_rect(cx, cy - 3, 1, 1, 0xFFFFFF);
    gfx_rect(cx, cy - 1, 1, 4, 0xFFFFFF);
}

void icon_star(int cx, int cy, uint32_t color) {
    gfx_line_aa(cx, cy - 6, cx, cy + 6, color);
    gfx_line_aa(cx - 6, cy, cx + 6, cy, color);
    gfx_line_aa(cx - 4, cy - 4, cx + 4, cy + 4, color);
    gfx_line_aa(cx + 4, cy - 4, cx - 4, cy + 4, color);
}

void icon_check(int cx, int cy, uint32_t color) {
    gfx_line_aa(cx - 4, cy, cx - 1, cy + 3, color);
    gfx_line_aa(cx - 1, cy + 3, cx + 5, cy - 3, color);
}
