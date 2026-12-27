#include "mouse.h"
#include "idt.h"
#include "io.h"
#include "perf.h"

#define PS2_DATA_PORT   0x60
#define PS2_STATUS_PORT 0x64
#define PS2_CMD_PORT    0x64

static int32_t g_max_w = 1280;
static int32_t g_max_h = 800;

static volatile int32_t g_mouse_x       = 640;
static volatile int32_t g_mouse_y       = 400;
static volatile int     g_left          = 0;
static volatile int     g_right         = 0;
static volatile int     g_middle        = 0;
static volatile int     g_left_pressed  = 0;
static volatile int     g_left_released = 0;
static volatile int     g_moved         = 0;

static int     g_mouse_rate_hz = 100;
static uint8_t g_cycle = 0;
static uint8_t g_packet[3];

static void ps2_wait_write(void) {
    for (uint32_t i = 0; i < 100000; i++) {
        if ((inb(PS2_STATUS_PORT) & 0x02) == 0) {
            return;
        }
    }
}

static void ps2_wait_read(void) {
    for (uint32_t i = 0; i < 100000; i++) {
        if ((inb(PS2_STATUS_PORT) & 0x01) != 0) {
            return;
        }
    }
}

static void mouse_write(uint8_t value) {
    ps2_wait_write();
    outb(PS2_CMD_PORT, 0xD4); /* Route next byte to auxiliary PS/2 device (mouse) */
    ps2_wait_write();
    outb(PS2_DATA_PORT, value);
}

static uint8_t mouse_read(void) {
    ps2_wait_read();
    return inb(PS2_DATA_PORT);
}

static void mouse_irq_handler(struct interrupt_frame *frame) {
    (void)frame;

    uint8_t status = inb(PS2_STATUS_PORT);
    if (!(status & 0x01)) {
        return;
    }
    /* Bit 5 must be set to confirm this byte came from the PS/2 mouse */
    if (!(status & 0x20)) {
        return;
    }

    uint8_t data = inb(PS2_DATA_PORT);

    /* Byte 0 MUST have bit 3 set; otherwise stay safely resynchronized */
    if (g_cycle == 0 && !(data & 0x08)) {
        return;
    }

    g_packet[g_cycle++] = data;
    if (g_cycle < 3) {
        return;
    }
    g_cycle = 0;

    uint8_t b0 = g_packet[0];
    /* Discard overflowed packets */
    if (b0 & 0xC0) {
        return;
    }

    int32_t dx = (int32_t)g_packet[1];
    int32_t dy = (int32_t)g_packet[2];
    if (b0 & 0x10) {
        dx -= 256;
    }
    if (b0 & 0x20) {
        dy -= 256;
    }

    int32_t nx = g_mouse_x + dx;
    int32_t ny = g_mouse_y - dy; /* PS/2 Y axis is inverted relative to screen Y */

    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx >= g_max_w) nx = g_max_w - 1;
    if (ny >= g_max_h) ny = g_max_h - 1;

    if (nx != g_mouse_x || ny != g_mouse_y) {
        g_mouse_x = nx;
        g_mouse_y = ny;
        g_moved = 1;
        perf_mark_input_irq();
    }

    int new_left   = (b0 & 0x01) ? 1 : 0;
    int new_right  = (b0 & 0x02) ? 1 : 0;
    int new_middle = (b0 & 0x04) ? 1 : 0;

    if (new_left && !g_left) {
        g_left_pressed = 1;
    } else if (!new_left && g_left) {
        g_left_released = 1;
    }

    g_left   = new_left;
    g_right  = new_right;
    g_middle = new_middle;
}

void mouse_set_bounds(int32_t screen_w, int32_t screen_h) {
    if (screen_w > 0 && screen_h > 0) {
        g_max_w = screen_w;
        g_max_h = screen_h;
        g_mouse_x = screen_w / 2;
        g_mouse_y = screen_h / 2;
    }
}

void mouse_get_state(mouse_state_t *out) {
    if (!out) {
        return;
    }

    uint64_t rflags;
    __asm__ volatile ("pushfq\n\tpopq %0\n\tcli" : "=r"(rflags) : : "memory");

    out->x             = g_mouse_x;
    out->y             = g_mouse_y;
    out->left          = g_left;
    out->right         = g_right;
    out->middle        = g_middle;
    out->left_pressed  = g_left_pressed;
    out->left_released = g_left_released;
    out->moved         = g_moved;

    g_left_pressed  = 0;
    g_left_released = 0;
    g_moved         = 0;

    __asm__ volatile ("pushq %0\n\tpopfq" : : "r"(rflags) : "memory", "cc");
}

void mouse_init(int32_t screen_w, int32_t screen_h) {
    mouse_set_bounds(screen_w, screen_h);

    g_cycle         = 0;
    g_left          = 0;
    g_right         = 0;
    g_middle        = 0;
    g_left_pressed  = 0;
    g_left_released = 0;
    g_moved         = 0;

    /* Flush any stale bytes first */
    for (uint32_t i = 0; i < 16; i++) {
        if (inb(PS2_STATUS_PORT) & 0x01) {
            (void)inb(PS2_DATA_PORT);
        } else {
            break;
        }
    }

    /* Enable PS/2 auxiliary (mouse) port */
    ps2_wait_write();
    outb(PS2_CMD_PORT, 0xA8);

    /* Read controller configuration byte, enable IRQ12 (bit 1), clear mouse clock disable (bit 5) */
    ps2_wait_write();
    outb(PS2_CMD_PORT, 0x20);
    ps2_wait_read();
    uint8_t cfg = (uint8_t)((inb(PS2_DATA_PORT) | 0x02) & ~0x20);

    ps2_wait_write();
    outb(PS2_CMD_PORT, 0x60);
    ps2_wait_write();
    outb(PS2_DATA_PORT, cfg);

    /* Set default parameters (0xF6) */
    mouse_write(0xF6);
    (void)mouse_read();

    /* Request 200 Hz sample rate (fall back cleanly if unsupported) */
    g_mouse_rate_hz = 100;
    mouse_write(0xF3);
    if (mouse_read() == 0xFA) {
        mouse_write(200);
        if (mouse_read() == 0xFA) {
            g_mouse_rate_hz = 200;
        }
    }

    /* Enable packet streaming (0xF4) */
    mouse_write(0xF4);
    (void)mouse_read();

    irq_register_handler(12, mouse_irq_handler);
    pic_unmask_irq(2);  /* Slave cascade line on master PIC */
    pic_unmask_irq(12); /* PS/2 mouse IRQ on slave PIC */
}

int mouse_get_rate_hz(void) {
    return g_mouse_rate_hz;
}
