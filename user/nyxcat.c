#include "nyx.h"

int main(void) {
    char buf[256];
    int64_t n = nyx_fs_read("/etc/nyx.conf", buf, sizeof(buf));
    if (n < 0) {
        nyx_print("  [nyxcat.elf] Denied reading /etc/nyx.conf (missing CAP_FS_READ)\n");
        return 1;
    }

    nyx_print("  [nyxcat.elf] /etc/nyx.conf (");
    nyx_print_dec((uint64_t)n);
    nyx_print(" bytes):\n");
    nyx_print(buf);
    if (n == 0 || buf[n - 1] != '\n') nyx_print("\n");
    return 0;
}
