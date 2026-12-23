#include "nyx.h"

int main(void) {
    uint64_t pid   = nyx_get_pid();
    uint64_t caps  = nyx_get_caps();
    uint64_t ticks = nyx_get_ticks();

    nyx_print("  [sysstat.elf] PID=");
    nyx_print_dec(pid);
    nyx_print("  Ring 3 isolated CR3  CAPS=");
    nyx_print_hex(caps);
    nyx_print("  uptime=");
    nyx_print_dec(ticks * 10);
    nyx_print(" ms\n");
    return 0;
}
