#include <stddef.h>
#include "keyboard.h"
#include "idt.h"
#include "io.h"
#include "perf.h"
#include "serial.h"
#include "framebuffer.h"

#define PS2_DATA_PORT   0x60
#define PS2_STATUS_PORT 0x64
#define LINE_BUF_SIZE   128
#define KEY_QUEUE_SIZE  64

/* Scancode Set 1 -> ASCII (unshifted) */
static const char g_scancode_normal[128] = {
    0,    27,   '1',  '2',  '3',  '4',  '5',  '6',  /* 0x00 - 0x07 */
    '7',  '8',  '9',  '0',  '-',  '=',  '\b', '\t', /* 0x08 - 0x0F */
    'q',  'w',  'e',  'r',  't',  'y',  'u',  'i',  /* 0x10 - 0x17 */
    'o',  'p',  '[',  ']',  '\n', 0,    'a',  's',  /* 0x18 - 0x1F */
    'd',  'f',  'g',  'h',  'j',  'k',  'l',  ';',  /* 0x20 - 0x27 */
    '\'', '`',  0,    '\\', 'z',  'x',  'c',  'v',  /* 0x28 - 0x2F */
    'b',  'n',  'm',  ',',  '.',  '/',  0,    '*',  /* 0x30 - 0x37 */
    0,    ' ',  0,    0,    0,    0,    0,    0,    /* 0x38 - 0x3F */
    0,    0,    0,    0,    0,    0,    0,    '7',  /* 0x40 - 0x47 */
    '8',  '9',  '-',  '4',  '5',  '6',  '+',  '1',  /* 0x48 - 0x4F */
    '2',  '3',  '0',  '.',  0,    0,    0,    0,    /* 0x50 - 0x57 */
};

/* Scancode Set 1 -> ASCII (shifted) */
static const char g_scancode_shift[128] = {
    0,    27,   '!',  '@',  '#',  '$',  '%',  '^',  /* 0x00 - 0x07 */
    '&',  '*',  '(',  ')',  '_',  '+',  '\b', '\t', /* 0x08 - 0x0F */
    'Q',  'W',  'E',  'R',  'T',  'Y',  'U',  'I',  /* 0x10 - 0x17 */
    'O',  'P',  '{',  '}',  '\n', 0,    'A',  'S',  /* 0x18 - 0x1F */
    'D',  'F',  'G',  'H',  'J',  'K',  'L',  ':',  /* 0x20 - 0x27 */
    '"',  '~',  0,    '|',  'Z',  'X',  'C',  'V',  /* 0x28 - 0x2F */
    'B',  'N',  'M',  '<',  '>',  '?',  0,    '*',  /* 0x30 - 0x37 */
    0,    ' ',  0,    0,    0,    0,    0,    0,    /* 0x38 - 0x3F */
    0,    0,    0,    0,    0,    0,    0,    '7',  /* 0x40 - 0x47 */
    '8',  '9',  '-',  '4',  '5',  '6',  '+',  '1',  /* 0x48 - 0x4F */
    '2',  '3',  '0',  '.',  0,    0,    0,    0,    /* 0x50 - 0x57 */
};

static int    g_shift_left  = 0;
static int    g_shift_right = 0;
static int    g_ctrl        = 0;
static int    g_alt         = 0;
static int    g_caps_lock   = 0;
static int    g_extended    = 0;
static char          g_line[LINE_BUF_SIZE];
static size_t        g_line_len    = 0;
static char          g_pending_line[LINE_BUF_SIZE];
static volatile int  g_line_ready  = 0;

static volatile int  g_gui_mode    = 0;
static char          g_key_queue[KEY_QUEUE_SIZE];
static volatile size_t g_key_head  = 0;
static volatile size_t g_key_tail  = 0;

void keyboard_set_gui_mode(int enabled) {
    uint64_t rflags;
    __asm__ volatile ("pushfq\n\tpopq %0\n\tcli" : "=r"(rflags) : : "memory");
    g_gui_mode   = enabled ? 1 : 0;
    g_key_head   = 0;
    g_key_tail   = 0;
    g_line_len   = 0;
    g_line_ready = 0;
    __asm__ volatile ("pushq %0\n\tpopfq" : : "r"(rflags) : "memory", "cc");
}

int keyboard_poll_key(char *out_char) {
    if (!out_char) {
        return 0;
    }

    uint64_t rflags;
    __asm__ volatile ("pushfq\n\tpopq %0\n\tcli" : "=r"(rflags) : : "memory");

    if (g_key_head == g_key_tail) {
        __asm__ volatile ("pushq %0\n\tpopfq" : : "r"(rflags) : "memory", "cc");
        return 0;
    }

    *out_char  = g_key_queue[g_key_tail];
    g_key_tail = (g_key_tail + 1) % KEY_QUEUE_SIZE;
    __asm__ volatile ("pushq %0\n\tpopfq" : : "r"(rflags) : "memory", "cc");
    return 1;
}

void keyboard_print_prompt(void) {
    fb_print("  ");
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("nyx> ");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);

    serial_print("nyx> ");
}

int keyboard_poll_line(char *out, size_t max_len) {
    if (!out || max_len == 0) {
        return 0;
    }

    __asm__ volatile ("cli");
    if (!g_line_ready) {
        __asm__ volatile ("sti");
        return 0;
    }

    size_t i = 0;
    while (i < max_len - 1 && g_pending_line[i] != '\0') {
        out[i] = g_pending_line[i];
        i++;
    }
    out[i] = '\0';
    g_line_ready = 0;
    __asm__ volatile ("sti");
    return 1;
}

static char translate_scancode(uint8_t scancode) {
    int shift = g_shift_left || g_shift_right;
    char base = g_scancode_normal[scancode];

    if (base >= 'a' && base <= 'z') {
        if (shift ^ g_caps_lock) {
            return (char)(base - ('a' - 'A'));
        }
        return base;
    }

    return shift ? g_scancode_shift[scancode] : base;
}

static void keyboard_irq_handler(struct interrupt_frame *frame) {
    (void)frame;

    uint8_t status = inb(PS2_STATUS_PORT);
    if (!(status & 0x01)) {
        return;
    }
    /* Ignore auxiliary PS/2 mouse bytes (handled by IRQ12) */
    if (status & 0x20) {
        return;
    }

    uint8_t scancode = inb(PS2_DATA_PORT);
    perf_mark_input_irq();

    /* Handle extended 0xE0 prefix sequences (Alt+Left / Alt+Right window snapping) */
    if (scancode == 0xE0) {
        g_extended = 1;
        return;
    }
    if (g_extended) {
        g_extended = 0;
        /* Track extended Right Ctrl / Right Alt press & release */
        if (scancode == 0x1D) { g_ctrl = 1; return; }
        if (scancode == 0x9D) { g_ctrl = 0; return; }
        if (scancode == 0x38) { g_alt  = 1; return; }
        if (scancode == 0xB8) { g_alt  = 0; return; }
        if (g_gui_mode && !(scancode & 0x80)) {
            char gch = 0;
            if (g_alt && scancode == 0x4B)      gch = KEY_ALT_LEFT;
            else if (g_alt && scancode == 0x4D) gch = KEY_ALT_RIGHT;
            else if (scancode == 0x4B)          gch = KEY_LEFT;
            else if (scancode == 0x4D)          gch = KEY_RIGHT;
            else if (scancode == 0x48)          gch = KEY_UP;
            else if (scancode == 0x50)          gch = KEY_DOWN;
            else if (scancode == 0x5B || scancode == 0x5C) gch = KEY_SUPER;
            if (gch != 0) {
                size_t next = (g_key_head + 1) % KEY_QUEUE_SIZE;
                if (next != g_key_tail) {
                    g_key_queue[g_key_head] = gch;
                    g_key_head = next;
                }
            }
        }
        return;
    }

    /* Track modifier press/release and Caps Lock toggle */
    switch (scancode) {
        case 0x2A: g_shift_left  = 1; return;
        case 0xAA: g_shift_left  = 0; return;
        case 0x36: g_shift_right = 1; return;
        case 0xB6: g_shift_right = 0; return;
        case 0x1D: g_ctrl        = 1; return;
        case 0x9D: g_ctrl        = 0; return;
        case 0x38: g_alt         = 1; return;
        case 0xB8: g_alt         = 0; return;
        case 0x3A: g_caps_lock   = !g_caps_lock; return;
        default:   break;
    }

    /* Ignore remaining key release (break) codes */
    if (scancode & 0x80) {
        return;
    }

    if (g_gui_mode) {
        char gch = 0;
        if (g_alt && scancode == 0x0F) {
            gch = KEY_ALT_TAB;
        } else if (g_ctrl && scancode == 0x14) {
            gch = KEY_CTRL_T;
        } else if (g_ctrl && scancode == 0x12) {
            gch = KEY_CTRL_E;
        } else if (g_ctrl && scancode == 0x21) {
            gch = KEY_CTRL_F;
        } else if (g_ctrl && scancode == 0x11) {
            gch = KEY_CTRL_W;
        } else if (g_ctrl && scancode == 0x39) {
            gch = KEY_CTRL_SPACE;
        } else if (g_ctrl && scancode == 0x10) {
            gch = KEY_CTRL_Q;
        } else {
            gch = translate_scancode(scancode);
        }
        if (gch != 0) {
            size_t next = (g_key_head + 1) % KEY_QUEUE_SIZE;
            if (next != g_key_tail) {
                g_key_queue[g_key_head] = gch;
                g_key_head = next;
            }
        }
        return;
    }

    /* Ignore new keystrokes until the main loop consumes the pending command */
    if (g_line_ready) {
        return;
    }

    char ch = translate_scancode(scancode);
    if (ch == 0) {
        return;
    }

    if (ch == '\b') {
        if (g_line_len > 0) {
            g_line_len--;
            fb_put_char('\b');
            serial_print("\b \b");
        }
        return;
    }

    if (ch == '\n') {
        g_line[g_line_len] = '\0';
        for (size_t i = 0; i <= g_line_len; i++) {
            g_pending_line[i] = g_line[i];
        }
        g_line_len = 0;
        g_line_ready = 1;
        fb_put_char('\n');
        serial_write_char('\n');
        return;
    }

    if (ch >= 0x20 && ch <= 0x7E) {
        if (g_line_len < LINE_BUF_SIZE - 1) {
            g_line[g_line_len++] = ch;
            fb_put_char(ch);
            serial_write_char(ch);
        }
    }
}

void keyboard_init(void) {
    /* Flush any stale bytes sitting in the PS/2 controller output buffer */
    while (inb(PS2_STATUS_PORT) & 0x01) {
        (void)inb(PS2_DATA_PORT);
    }

    g_shift_left  = 0;
    g_shift_right = 0;
    g_ctrl        = 0;
    g_alt         = 0;
    g_caps_lock   = 0;
    g_extended    = 0;
    g_line_len    = 0;
    g_line_ready  = 0;

    irq_register_handler(1, keyboard_irq_handler);
}
