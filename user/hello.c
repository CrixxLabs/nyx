#include "nyx.h"

int main(void) {
    uint64_t pid   = nyx_get_pid();
    uint64_t caps  = nyx_get_caps();
    uint64_t ticks = nyx_get_ticks();

    nyx_print("  [hello.elf] libnyx C app running in Ring 3 (PID ");
    nyx_print_dec(pid);
    nyx_print(", caps=");
    nyx_print_hex(caps);
    nyx_print(", ticks=");
    nyx_print_dec(ticks);
    nyx_print(")\n");

    char motd[160];
    int64_t n = nyx_fs_read("/etc/motd", motd, sizeof(motd));
    if (n > 0) {
        nyx_print("  [hello.elf] /etc/motd: ");
        nyx_print(motd);
    }
    return 0;
}
