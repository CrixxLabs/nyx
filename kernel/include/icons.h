#ifndef NYX_ICONS_H
#define NYX_ICONS_H

#include <stdint.h>

/* Crisp minimal anti-aliased vector UI icons (16x16 logical box centered at cx, cy). */
void icon_nyx_mark(int cx, int cy, uint32_t color);
void icon_search(int cx, int cy, uint32_t color);
void icon_sliders(int cx, int cy, uint32_t color);
void icon_ghost(int cx, int cy, uint32_t color);
void icon_net(int cx, int cy, uint32_t color, int online);
void icon_lock(int cx, int cy, uint32_t color);
void icon_sun(int cx, int cy, uint32_t color);
void icon_moon(int cx, int cy, uint32_t color);
void icon_speaker(int cx, int cy, uint32_t color, int enabled);
void icon_shield(int cx, int cy, uint32_t color);
void icon_terminal(int cx, int cy, uint32_t color);
void icon_gear(int cx, int cy, uint32_t color);
void icon_power(int cx, int cy, uint32_t color);
void icon_back(int cx, int cy, uint32_t color);
void icon_forward(int cx, int cy, uint32_t color);
void icon_reload(int cx, int cy, uint32_t color);
void icon_home(int cx, int cy, uint32_t color);
void icon_folder(int cx, int cy, uint32_t color);
void icon_file(int cx, int cy, uint32_t color);
void icon_binary(int cx, int cy, uint32_t color);
void icon_store(int cx, int cy, uint32_t color);
void icon_palette(int cx, int cy, uint32_t color);
void icon_image(int cx, int cy, uint32_t color);
void icon_dock(int cx, int cy, uint32_t color);
void icon_info(int cx, int cy, uint32_t color);
void icon_star(int cx, int cy, uint32_t color);
void icon_check(int cx, int cy, uint32_t color);

#endif /* NYX_ICONS_H */
