#ifndef NYX_LAUNCHPAD_H
#define NYX_LAUNCHPAD_H

/* Callback supplied by wm.c to render existing dock/app icon glyphs intact. */
typedef void (*launchpad_icon_fn_t)(int app_idx, int ix, int iy, int hovered);

void launchpad_set_icon_fn(launchpad_icon_fn_t fn);
int  launchpad_is_open(void);
int  launchpad_is_animating(void);
void launchpad_open(void);
void launchpad_close(void);
void launchpad_toggle(void);

/* Fixed 120 Hz spring animation step; returns 1 while animating. */
int  launchpad_step_anim(void);

/* Full draw (on open / search / page change / animation). */
void launchpad_draw(int mx, int my);

/* Fast single-tile hover update (ZERO full-screen redraws!). Returns 1 if changed. */
int  launchpad_handle_hover(int mx, int my, int *out_x0, int *out_y0, int *out_w0, int *out_h0,
                            int *out_x1, int *out_y1, int *out_w1, int *out_h1);

void launchpad_handle_click(int mx, int my);
void launchpad_handle_key(char key);

#endif /* NYX_LAUNCHPAD_H */
