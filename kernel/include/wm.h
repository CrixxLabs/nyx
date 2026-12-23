#ifndef NYX_WM_H
#define NYX_WM_H

#include <stdint.h>
#include "limine.h"

#define WM_MAX_WINDOWS  8
#define WM_TOPBAR_H     32
#define WM_TITLEBAR_H   34
#define WM_DOCK_H       60
#define WM_DOCK_MARGIN  14

struct win;

typedef void (*win_draw_fn_t)(struct win *w, int cx, int cy, int cw, int ch);
typedef void (*win_click_fn_t)(struct win *w, int rx, int ry, int button);
typedef void (*win_key_fn_t)(struct win *w, char key);

typedef struct win {
    int            id;
    char           title[32];
    int            x;
    int            y;
    int            w;
    int            h;
    int            min_w;
    int            min_h;
    int            resizable;
    int            visible;
    int            minimized;
    int            z_order;
    int            focused;
    win_draw_fn_t  draw_fn;
    win_click_fn_t click_fn;
    win_key_fn_t   key_fn;
    void          *app_state;
} win_t;

void wm_init(struct limine_framebuffer *fb);
void wm_run(void);
void wm_request_exit(void);
void wm_request_redraw(void);

win_t *wm_create_window(const char *title, int x, int y, int w, int h,
                        int resizable, int min_w, int min_h,
                        win_draw_fn_t draw_fn, win_click_fn_t click_fn,
                        win_key_fn_t key_fn, void *app_state);
void wm_open_or_focus(int win_id);

#endif /* NYX_WM_H */
