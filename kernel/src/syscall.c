#include "syscall.h"
#include "hardening.h"
#include "gdt.h"
#include "caps.h"
#include "sched.h"
#include "idt.h"
#include "nyxfs.h"
#include "net.h"
#include "compat_posix.h"
#include "framebuffer.h"
#include "serial.h"

#define MSR_EFER   0xC0000080U
#define MSR_STAR   0xC0000081U
#define MSR_LSTAR  0xC0000082U
#define MSR_SFMASK 0xC0000084U

#define EFER_SCE   (1ULL << 0)

extern void syscall_entry(void);
extern uint64_t g_kernel_syscall_rsp;

static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(uint32_t msr, uint64_t value) {
    uint32_t lo = (uint32_t)(value & 0xFFFFFFFFULL);
    uint32_t hi = (uint32_t)(value >> 32);
    __asm__ volatile ("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}

void syscall_set_kernel_rsp(uint64_t kernel_rsp) {
    g_kernel_syscall_rsp = kernel_rsp;
}

void syscall_kill_bad_return_rip(uint64_t bad_rip) {
    const task_t *self = sched_get_current_task();
    serial_print("[FAULT] Non-canonical SYSRET RIP blocked pid=");
    serial_print_dec(self ? self->id : 0);
    serial_print(" rip=");
    serial_print_hex(bad_rip);
    serial_print(" - killed\n");
    task_exit();
}

void syscall_init(uint64_t initial_kernel_rsp) {
    g_kernel_syscall_rsp = initial_kernel_rsp;

    uint64_t efer = rdmsr(MSR_EFER);
    wrmsr(MSR_EFER, efer | EFER_SCE);

    uint64_t star = ((uint64_t)GDT_KERNEL_DATA_SEL << 48) |
                    ((uint64_t)GDT_KERNEL_CODE_SEL << 32);
    wrmsr(MSR_STAR, star);
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);
    /* Clear AC (SMAP), DF, IF, and TF on SYSCALL entry */
    wrmsr(MSR_SFMASK, HARDENING_FMASK);
}

int64_t syscall_dispatch_native(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3) {
    const task_t *self = sched_get_current_task();

    switch (num) {
        case SYS_EXIT:
            (void)arg1;
            task_exit();
            return 0;

        case SYS_WRITE: {
            if (!caps_check(self, CAP_CONSOLE, "SYS_WRITE")) return -EPERM;
            size_t len = (size_t)arg2;
            if (len == 0) return 0;
            if (len > 1024) len = 1024;
            char kbuf[1024];
            if (copy_from_user(kbuf, arg1, len) != 0) return -1;
            for (size_t i = 0; i < len; i++) {
                fb_put_char(kbuf[i]);
                serial_write_char(kbuf[i]);
            }
            return (int64_t)len;
        }

        case SYS_GET_TICKS:
            if (!caps_check(self, CAP_CLOCK, "SYS_GET_TICKS")) return -EPERM;
            return (int64_t)pit_get_ticks();

        case SYS_FS_READ: {
            if (!caps_check(self, CAP_FS_READ, "SYS_FS_READ")) return -EPERM;
            char kpath[NYXFS_MAX_PATH];
            if (copy_cstr_from_user(kpath, sizeof(kpath), arg1) < 0) return -1;
            size_t max_len = (size_t)arg3;
            if (max_len == 0) return 0;
            if (max_len > 1024) max_len = 1024;
            char kbuf[1024];
            int64_t got = nyxfs_read(kpath, kbuf, max_len);
            if (got < 0) return got;
            if (got > 0) {
                size_t to_copy = (size_t)got;
                if (to_copy > max_len) to_copy = max_len;
                if (copy_to_user(arg2, kbuf, to_copy) != 0) return -1;
            }
            return got;
        }

        case SYS_YIELD:
            task_yield();
            return 0;

        case SYS_GET_CAPS:
            return self ? (int64_t)self->caps : 0;

        case SYS_NET_PING: {
            if (!caps_check(self, CAP_NET, "SYS_NET_PING")) return -EPERM;
            uint64_t rtt = 0;
            if (net_ping((uint32_t)arg1, &rtt) != 0) return -1;
            return (int64_t)rtt;
        }

        case SYS_GET_PID:
            return self ? (int64_t)self->id : -1;

        case SYS_NET_UDP_SEND: {
            if (!caps_check(self, CAP_NET, "SYS_NET_UDP_SEND")) return -EPERM;
            /* arg1 = dst_ip_host | ((uint64_t)dst_port << 32), arg2 = ubuf, arg3 = len */
            uint32_t dst_ip   = (uint32_t)(arg1 & 0xFFFFFFFFULL);
            uint16_t dst_port = (uint16_t)((arg1 >> 32) & 0xFFFFULL);
            size_t len = (size_t)arg3;
            if (len == 0 || len > 512) return -1;
            uint8_t kbuf[512];
            if (copy_from_user(kbuf, arg2, len) != 0) return -1;
            if (net_udp_send(dst_ip, 51337, dst_port, kbuf, len) != 0) return -1;
            return (int64_t)len;
        }

        case SYS_GET_ARGS: {
            if (!self) return -1;
            size_t max_len = (size_t)arg2;
            if (max_len == 0) return -1;
            if (max_len > sizeof(self->cmdline)) max_len = sizeof(self->cmdline);
            size_t clen = 0;
            while (clen + 1 < max_len && self->cmdline[clen] != '\0') clen++;
            char tmp[32];
            for (size_t i = 0; i < clen; i++) tmp[i] = self->cmdline[i];
            tmp[clen] = '\0';
            if (copy_to_user(arg1, tmp, clen + 1) != 0) return -1;
            return (int64_t)clen;
        }

        default:
            return -1;
    }
}

int64_t syscall_dispatch(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3) {
    const task_t *self = sched_get_current_task();
    if (self && self->personality == PERSONALITY_COMPAT_POSIX) {
        return compat_posix_dispatch(num, arg1, arg2, arg3);
    }
    return syscall_dispatch_native(num, arg1, arg2, arg3);
}
