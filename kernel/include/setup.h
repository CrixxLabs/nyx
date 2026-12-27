#ifndef NYX_SETUP_H
#define NYX_SETUP_H

void setup_start(void);
int  setup_is_active(void);
void setup_draw(int mx, int my);
void setup_handle_click(int mx, int my);
void setup_handle_key(char key);

#endif /* NYX_SETUP_H */
