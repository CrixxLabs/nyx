#include "nyx.h"

static inline int64_t nyx_syscall3(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    __asm__ volatile (
        "syscall"
        : "=a"(ret)
        : "a"(num), "D"(a1), "S"(a2), "d"(a3)
        : "rcx", "r11", "memory"
    );
    return ret;
}

void nyx_exit(int code) {
    (void)nyx_syscall3(SYS_EXIT, (uint64_t)code, 0, 0);
    for (;;) { }
}

int64_t nyx_write(const char *buf, size_t len) {
    return nyx_syscall3(SYS_WRITE, (uint64_t)buf, (uint64_t)len, 0);
}

uint64_t nyx_get_ticks(void) {
    return (uint64_t)nyx_syscall3(SYS_GET_TICKS, 0, 0, 0);
}

int64_t nyx_fs_read(const char *path, char *buf, size_t max_len) {
    return nyx_syscall3(SYS_FS_READ, (uint64_t)path, (uint64_t)buf, (uint64_t)max_len);
}

void nyx_yield(void) {
    (void)nyx_syscall3(SYS_YIELD, 0, 0, 0);
}

uint64_t nyx_get_caps(void) {
    return (uint64_t)nyx_syscall3(SYS_GET_CAPS, 0, 0, 0);
}

int64_t nyx_net_ping(uint32_t ip_host_order) {
    return nyx_syscall3(SYS_NET_PING, (uint64_t)ip_host_order, 0, 0);
}

uint64_t nyx_get_pid(void) {
    return (uint64_t)nyx_syscall3(SYS_GET_PID, 0, 0, 0);
}

int64_t nyx_net_udp_send(uint32_t dst_ip_host, uint16_t dst_port, const void *buf, size_t len) {
    uint64_t packed = (uint64_t)dst_ip_host | ((uint64_t)dst_port << 32);
    return nyx_syscall3(SYS_NET_UDP_SEND, packed, (uint64_t)buf, (uint64_t)len);
}

int64_t nyx_get_args(char *buf, size_t max_len) {
    return nyx_syscall3(SYS_GET_ARGS, (uint64_t)buf, (uint64_t)max_len, 0);
}
