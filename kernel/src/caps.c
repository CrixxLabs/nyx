#include "caps.h"
#include "privacy.h"
#include "sched.h"
#include "serial.h"
#include "framebuffer.h"

const char *caps_bit_name(uint64_t cap_bit) {
    switch (cap_bit) {
        case CAP_CONSOLE:   return "CAP_CONSOLE";
        case CAP_CLOCK:     return "CAP_CLOCK";
        case CAP_FS_READ:   return "CAP_FS_READ";
        case CAP_FS_WRITE:  return "CAP_FS_WRITE";
        case CAP_MEM_ALLOC: return "CAP_MEM_ALLOC";
        case CAP_NET:       return "CAP_NET";
        case CAP_ADMIN:     return "CAP_ADMIN";
        default:            return "CAP_UNKNOWN";
    }
}

static void append_str(char *dst, size_t max_len, size_t *pos, const char *s) {
    while (*s && *pos + 1 < max_len) {
        dst[(*pos)++] = *s++;
    }
    if (max_len > 0) {
        dst[*pos] = '\0';
    }
}

void caps_format(uint64_t caps, char *buf, size_t max_len) {
    if (!buf || max_len == 0) {
        return;
    }
    size_t pos = 0;
    buf[0] = '\0';

    if (caps == CAP_NONE) {
        append_str(buf, max_len, &pos, "NONE");
        return;
    }
    if (caps & CAP_ADMIN) {
        append_str(buf, max_len, &pos, "ADMIN");
        return;
    }

    static const struct {
        uint64_t    bit;
        const char *tag;
    } table[] = {
        { CAP_CONSOLE,   "CON" },
        { CAP_CLOCK,     "CLK" },
        { CAP_FS_READ,   "FSR" },
        { CAP_FS_WRITE,  "FSW" },
        { CAP_MEM_ALLOC, "MEM" },
        { CAP_NET,       "NET" },
    };

    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        if (caps & table[i].bit) {
            if (pos > 0) {
                append_str(buf, max_len, &pos, "|");
            }
            append_str(buf, max_len, &pos, table[i].tag);
        }
    }
}

int caps_check(const struct task *task, uint64_t required, const char *syscall_name) {
    if (!task) {
        return 0;
    }

    /* Layer 2 Ghost Mode: unconditionally block CAP_NET syscalls while Ghost Mode is ON */
    if ((required & CAP_NET) && ghost_mode_enabled()) {
        serial_print("[DENY] ghost_mode=ON pid=");
        serial_print_dec(task->id);
        serial_print(" syscall=");
        serial_print(syscall_name);
        serial_print("\n");
        perm_enqueue((int)task->id, task->name, CAP_NET, syscall_name, 1);
        return 0;
    }

    if ((task->caps & CAP_ADMIN) || ((task->caps & required) == required)) {
        return 1;
    }

    /* One-shot grant granted previously via Permission Request modal */
    if (perm_consume_once((int)task->id, required)) {
        return 1;
    }

    const char *missing = caps_bit_name(required);

    /* Dual security audit log (COM1 serial + crimson framebuffer banner) */
    serial_print("[DENY] pid=");
    serial_print_dec(task->id);
    serial_print(" (");
    serial_print(task->name);
    serial_print(") syscall=");
    serial_print(syscall_name);
    serial_print(" missing=");
    serial_print(missing);
    serial_print("\n");

    fb_print("  ");
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("[DENY]");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    fb_print(" pid=");
    fb_print_dec(task->id);
    fb_print(" (");
    fb_print(task->name);
    fb_print(") syscall=");
    fb_print(syscall_name);
    fb_print(" missing=");
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print(missing);
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    fb_print("\n");

    /* Non-blocking enqueue for floating Permission Request modal (desktop mode only) */
    perm_enqueue((int)task->id, task->name, required, syscall_name, 0);

    return 0;
}
