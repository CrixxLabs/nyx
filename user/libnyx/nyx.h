#ifndef LIBNYX_H
#define LIBNYX_H

#include <stdint.h>
#include <stddef.h>

/* Nyx native syscall numbers */
#define SYS_EXIT      0
#define SYS_WRITE     1
#define SYS_GET_TICKS 2
#define SYS_FS_READ   3
#define SYS_YIELD     4
#define SYS_GET_CAPS  5
#define SYS_NET_PING     6
#define SYS_GET_PID      7
#define SYS_NET_UDP_SEND 8
#define SYS_GET_ARGS     9

/* Capability flags */
#define CAP_NONE       (0ULL)
#define CAP_CONSOLE    (1ULL << 0)
#define CAP_CLOCK      (1ULL << 1)
#define CAP_FS_READ    (1ULL << 2)
#define CAP_FS_WRITE   (1ULL << 3)
#define CAP_MEM_ALLOC  (1ULL << 4)
#define CAP_NET        (1ULL << 5)
#define CAP_ADMIN      (1ULL << 63)

/* Syscall wrappers */
void nyx_exit(int code);
int64_t nyx_write(const char *buf, size_t len);
uint64_t nyx_get_ticks(void);
int64_t nyx_fs_read(const char *path, char *buf, size_t max_len);
void nyx_yield(void);
uint64_t nyx_get_caps(void);
int64_t nyx_net_ping(uint32_t ip_host_order);
uint64_t nyx_get_pid(void);
int64_t nyx_net_udp_send(uint32_t dst_ip_host, uint16_t dst_port, const void *buf, size_t len);
int64_t nyx_get_args(char *buf, size_t max_len);

/* Freestanding helpers */
size_t nyx_strlen(const char *s);
int nyx_strcmp(const char *a, const char *b);
void *nyx_memcpy(void *dst, const void *src, size_t n);
void *nyx_memset(void *dst, int c, size_t n);

void nyx_print(const char *s);
void nyx_print_dec(uint64_t value);
void nyx_print_hex(uint64_t value);

#endif /* LIBNYX_H */
