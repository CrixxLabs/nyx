#ifndef NYX_CAPS_H
#define NYX_CAPS_H

#include <stdint.h>
#include <stddef.h>

/* Capability bitmask flags (least-privilege security model) */
#define CAP_NONE       (0ULL)
#define CAP_CONSOLE    (1ULL << 0)
#define CAP_CLOCK      (1ULL << 1)
#define CAP_FS_READ    (1ULL << 2)
#define CAP_FS_WRITE   (1ULL << 3)
#define CAP_MEM_ALLOC  (1ULL << 4)
#define CAP_NET        (1ULL << 5)
#define CAP_ADMIN      (1ULL << 63)

#define CAP_ALL_USER   (CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ | CAP_FS_WRITE | CAP_MEM_ALLOC | CAP_NET)

#define EPERM          1

struct task;

/* Checks whether `task` holds `required` capability bit(s) (or CAP_ADMIN).
 * If denied, logs a crimson [DENY] audit message to COM1 + framebuffer and returns 0. */
int caps_check(const struct task *task, uint64_t required, const char *syscall_name);

/* Returns human-readable name for a single capability bit. */
const char *caps_bit_name(uint64_t cap_bit);

/* Formats a capability bitmask into a short space-separated tag string. */
void caps_format(uint64_t caps, char *buf, size_t max_len);

#endif /* NYX_CAPS_H */
