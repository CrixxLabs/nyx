#ifndef NYX_SPOTLIGHT_H
#define NYX_SPOTLIGHT_H

void spotlight_open(void);
void spotlight_close(void);
void spotlight_toggle(void);
int  spotlight_is_open(void);
void spotlight_draw(int mx, int my);
void spotlight_handle_click(int mx, int my);
void spotlight_handle_key(char key);

#endif /* NYX_SPOTLIGHT_H */
