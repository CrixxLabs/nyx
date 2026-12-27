#ifndef NYX_SYSCALL_H
#define NYX_SYSCALL_H

#include <stdint.h>

/* Nyx native syscall numbers */
#define SYS_EXIT         0
#define SYS_WRITE        1
#define SYS_GET_TICKS    2
#define SYS_FS_READ      3
#define SYS_YIELD        4
#define SYS_GET_CAPS     5
#define SYS_NET_PING     6
#define SYS_GET_PID      7
#define SYS_NET_UDP_SEND 8
#define SYS_GET_ARGS     9

void syscall_init(uint64_t initial_kernel_rsp);
void syscall_set_kernel_rsp(uint64_t kernel_rsp);
void syscall_kill_bad_return_rip(uint64_t bad_rip);

int64_t syscall_dispatch_native(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3);
int64_t syscall_dispatch(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3);

#endif /* NYX_SYSCALL_H */
