#ifndef NYX_COMPAT_POSIX_H
#define NYX_COMPAT_POSIX_H

#include <stdint.h>

/* Linux/POSIX x86_64 syscall numbers mapped onto Nyx's capability-gated core */
#define POSIX_SYS_READ          0
#define POSIX_SYS_WRITE         1
#define POSIX_SYS_OPEN          2
#define POSIX_SYS_SCHED_YIELD   24
#define POSIX_SYS_GETPID        39
#define POSIX_SYS_EXIT          60
#define POSIX_SYS_CLOCK_GETTIME 228

int64_t compat_posix_dispatch(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3);
const char *compat_posix_summary(void);

#endif /* NYX_COMPAT_POSIX_H */
