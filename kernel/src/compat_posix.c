#include "compat_posix.h"
#include "syscall.h"
#include "sched.h"
#include "caps.h"
#include "idt.h"

/* Routes POSIX/Linux-style syscall numbers strictly through Nyx's capability-gated
 * native syscall dispatcher - zero bypass of Nyx's privacy model. */
int64_t compat_posix_dispatch(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3) {
    const task_t *self = sched_get_current_task();

    switch (num) {
        case POSIX_SYS_WRITE:
            /* write(fd=1/2, buf, count) -> SYS_WRITE(buf, count) */
            if (arg1 != 1 && arg1 != 2) {
                return -1;
            }
            return syscall_dispatch_native(SYS_WRITE, arg2, arg3, 0);

        case POSIX_SYS_EXIT:
            return syscall_dispatch_native(SYS_EXIT, arg1, 0, 0);

        case POSIX_SYS_GETPID:
            return self ? (int64_t)self->id : -1;

        case POSIX_SYS_SCHED_YIELD:
            return syscall_dispatch_native(SYS_YIELD, 0, 0, 0);

        case POSIX_SYS_CLOCK_GETTIME:
            if (!caps_check(self, CAP_CLOCK, "POSIX_CLOCK_GETTIME")) {
                return -EPERM;
            }
            return (int64_t)pit_get_ticks();

        case POSIX_SYS_OPEN:
            if (!caps_check(self, CAP_FS_READ, "POSIX_OPEN")) {
                return -EPERM;
            }
            /* Minimal placeholder handle for read-only NyxFS checks */
            return 3;

        case POSIX_SYS_READ:
            if (!caps_check(self, CAP_FS_READ, "POSIX_READ")) {
                return -EPERM;
            }
            return 0;

        default:
            return -1;
    }
}

const char *compat_posix_summary(void) {
    return "write(1)->SYS_WRITE, exit(60)->SYS_EXIT, getpid(39), "
           "yield(24)->SYS_YIELD, clock_gettime(228)->CAP_CLOCK, "
           "open(2)/read(0)->CAP_FS_READ";
}
