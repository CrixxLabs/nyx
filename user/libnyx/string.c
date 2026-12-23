#include "nyx.h"

size_t nyx_strlen(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') n++;
    return n;
}

int nyx_strcmp(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) return (*a < *b) ? -1 : 1;
        a++;
        b++;
    }
    return (*a == *b) ? 0 : ((*a < *b) ? -1 : 1);
}

void *nyx_memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *nyx_memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) d[i] = (uint8_t)c;
    return dst;
}

/* Provide standard names for compiler-generated calls under -O2 -ffreestanding */
void *memcpy(void *dst, const void *src, size_t n) { return nyx_memcpy(dst, src, n); }
void *memset(void *dst, int c, size_t n)           { return nyx_memset(dst, c, n); }

void nyx_print(const char *s) {
    size_t len = nyx_strlen(s);
    if (len > 0) (void)nyx_write(s, len);
}

void nyx_print_dec(uint64_t value) {
    char buf[21];
    char rev[21];
    int r = 0;
    if (value == 0) {
        nyx_print("0");
        return;
    }
    while (value > 0) {
        rev[r++] = (char)('0' + (value % 10));
        value /= 10;
    }
    int k = 0;
    while (r > 0) buf[k++] = rev[--r];
    buf[k] = '\0';
    nyx_print(buf);
}

void nyx_print_hex(uint64_t value) {
    static const char hex[] = "0123456789ABCDEF";
    char buf[19];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 16; i++) {
        buf[2 + i] = hex[(value >> (60 - i * 4)) & 0xF];
    }
    buf[18] = '\0';
    nyx_print(buf);
}
