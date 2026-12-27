#ifndef NYX_MOUSE_H
#define NYX_MOUSE_H

#include <stdint.h>

typedef struct mouse_state {
    int32_t x;
    int32_t y;
    int     left;
    int     right;
    int     middle;
    int     left_pressed;   /* Edge-triggered press since last poll */
    int     left_released;  /* Edge-triggered release since last poll */
    int     moved;          /* Movement occurred since last poll */
} mouse_state_t;

void mouse_init(int32_t screen_w, int32_t screen_h);
void mouse_set_bounds(int32_t screen_w, int32_t screen_h);
void mouse_get_state(mouse_state_t *out);
int  mouse_get_rate_hz(void);

#endif /* NYX_MOUSE_H */
