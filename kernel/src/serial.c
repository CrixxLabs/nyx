#include "serial.h"
#include "io.h"

#define SERIAL_TX_RING_SIZE 1024U
#define SERIAL_TX_RING_MASK (SERIAL_TX_RING_SIZE - 1U)

static char              g_tx_ring[SERIAL_TX_RING_SIZE];
static volatile uint32_t g_tx_head = 0;
static volatile uint32_t g_tx_tail = 0;

static int serial_is_transmit_empty(void) {
    return inb(COM1_PORT + 5) & 0x20;
}

void serial_init(void) {
    outb(COM1_PORT + 1, 0x00); /* Disable all interrupts */
    outb(COM1_PORT + 3, 0x80); /* Enable DLAB (set baud rate divisor) */
    outb(COM1_PORT + 0, 0x03); /* Divisor low byte:  38400 baud */
    outb(COM1_PORT + 1, 0x00); /* Divisor high byte */
    outb(COM1_PORT + 3, 0x03); /* 8 bits, no parity, one stop bit (8N1) */
    outb(COM1_PORT + 2, 0xC7); /* Enable FIFO, clear them, 14-byte threshold */
    outb(COM1_PORT + 4, 0x0B); /* IRQs enabled, RTS/DSR set */

    /* Perform quick loopback self-test; ignore failure on virtualized ports */
    outb(COM1_PORT + 4, 0x1E);
    outb(COM1_PORT + 0, 0xAE);
    (void)inb(COM1_PORT + 0);

    /* Restore normal operation mode (OUT1, OUT2, RTS, DTR) */
    outb(COM1_PORT + 4, 0x0F);

    g_tx_head = 0;
    g_tx_tail = 0;
}

static void serial_write_raw(char c) {
    while (!serial_is_transmit_empty()) {
        __asm__ volatile ("pause");
    }
    outb(COM1_PORT, (uint8_t)c);
}

void serial_write_char(char c) {
    if (c == '\n') {
        serial_write_raw('\r');
    }
    serial_write_raw(c);
}

void serial_print(const char *str) {
    if (!str) {
        return;
    }
    while (*str) {
        serial_write_char(*str++);
    }
}

static void tx_ring_push(char c) {
    uint32_t next = (g_tx_head + 1U) & SERIAL_TX_RING_MASK;
    if (next == g_tx_tail) {
        return; /* Drop oldest/excess non-blocking rather than stalling render loop */
    }
    g_tx_ring[g_tx_head] = c;
    g_tx_head = next;
}

void serial_async_write(const char *str) {
    if (!str) return;
    while (*str) {
        char c = *str++;
        if (c == '\n') {
            tx_ring_push('\r');
        }
        tx_ring_push(c);
    }
}

void serial_tx_pump(uint32_t max_bytes) {
    uint32_t sent = 0;
    while (g_tx_tail != g_tx_head && sent < max_bytes) {
        if (!serial_is_transmit_empty()) {
            break;
        }
        outb(COM1_PORT, (uint8_t)g_tx_ring[g_tx_tail]);
        g_tx_tail = (g_tx_tail + 1U) & SERIAL_TX_RING_MASK;
        sent++;
    }
}

void serial_print_dec(uint64_t value) {
    char buf[21];
    int i = 0;

    if (value == 0) {
        serial_write_char('0');
        return;
    }
    while (value > 0) {
        buf[i++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (i > 0) {
        serial_write_char(buf[--i]);
    }
}

void serial_print_hex(uint64_t value) {
    static const char hex[] = "0123456789ABCDEF";
    serial_print("0x");
    for (int shift = 60; shift >= 0; shift -= 4) {
        serial_write_char(hex[(value >> shift) & 0xF]);
    }
}
