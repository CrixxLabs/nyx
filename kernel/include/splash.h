#ifndef NYX_SPLASH_H
#define NYX_SPLASH_H

#include "limine.h"

/* Renders the fast Obsidian Glass boot splash (~1.1s total across stages). */
void splash_show_sequence(struct limine_framebuffer *fb);

#endif /* NYX_SPLASH_H */
