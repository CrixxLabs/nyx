#include "serial.h"
#include "io.h"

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
