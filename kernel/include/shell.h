#ifndef NYX_SHELL_H
#define NYX_SHELL_H

#include <stdint.h>

void shell_init(uint64_t fb_width, uint64_t fb_height, uint16_t fb_bpp);
void shell_execute(const char *line);

#endif /* NYX_SHELL_H */
