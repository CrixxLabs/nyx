#ifndef NYX_SERIAL_H
#define NYX_SERIAL_H

#include <stdint.h>

/* Standard COM1 base I/O port for QEMU serial debugging */
#define COM1_PORT 0x3F8

void serial_init(void);
void serial_write_char(char c);
void serial_print(const char *str);
void serial_print_dec(uint64_t value);
void serial_print_hex(uint64_t value);

/* Non-blocking async COM1 TX ring buffer (safe inside render loop) */
void serial_async_write(const char *str);
void serial_tx_pump(uint32_t max_bytes);

#endif /* NYX_SERIAL_H */
