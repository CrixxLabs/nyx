#ifndef NYX_KEYBOARD_H
#define NYX_KEYBOARD_H

#include <stddef.h>
#include <stdint.h>

/* Special non-ASCII hotkey codes returned by keyboard_poll_key() in GUI mode */
#define KEY_ESC      27
#define KEY_ALT_TAB  ((char)0x81)
#define KEY_CTRL_T   ((char)0x82)
#define KEY_CTRL_E   ((char)0x83)
#define KEY_CTRL_F   ((char)0x84)
#define KEY_CTRL_Q   ((char)0x85)
#define KEY_CTRL_W   ((char)0x86)
#define KEY_ALT_LEFT   ((char)0x87)
#define KEY_ALT_RIGHT  ((char)0x88)
#define KEY_CTRL_SPACE ((char)0x89)
#define KEY_UP         ((char)0x8A)
#define KEY_DOWN       ((char)0x8B)
#define KEY_LEFT       ((char)0x8C)
#define KEY_RIGHT      ((char)0x8D)
#define KEY_SUPER      ((char)0x8E)

void keyboard_init(void);
void keyboard_print_prompt(void);

int keyboard_poll_line(char *out, size_t max_len);

void keyboard_set_gui_mode(int enabled);
int keyboard_poll_key(char *out_char);

#endif /* NYX_KEYBOARD_H */
