#include "shell.h"
#include "framebuffer.h"
#include "serial.h"
#include "pmm.h"
#include "heap.h"
#include "vmm.h"
#include "idt.h"
#include "io.h"
#include "sched.h"
#include "caps.h"
#include "nyxfs.h"
#include "ata.h"
#include "pci.h"
#include "net.h"
#include "http.h"
#include "audio.h"
#include "hw_probe.h"
#include "compat_posix.h"
#include "elf.h"
#include "user_prog.h"
#include "wm.h"
#include "config.h"

extern uint8_t __kernel_start[];
extern uint8_t __kernel_end[];

static uint64_t g_fb_width  = 0;
static uint64_t g_fb_height = 0;
static uint16_t g_fb_bpp    = 0;

/* --------------------------------------------------------------------------
 * Minimal freestanding string helpers
 * -------------------------------------------------------------------------- */

static int str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static int str_starts_with(const char *s, const char *prefix) {
    while (*prefix) {
        if (*s != *prefix) {
            return 0;
        }
        s++;
        prefix++;
    }
    return 1;
}

static size_t str_len(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static size_t dec_len(uint64_t v) {
    size_t n = 1;
    while (v >= 10) {
        v /= 10;
        n++;
    }
    return n;
}

/* --------------------------------------------------------------------------
 * Dual output helpers (framebuffer + COM1 serial)
 * -------------------------------------------------------------------------- */

static void out_str(const char *s) {
    fb_print(s);
    serial_print(s);
}

static void out_color_str(uint32_t color, const char *s) {
    fb_set_colors(color, NYX_COLOR_OBSIDIAN);
    fb_print(s);
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    serial_print(s);
}

static void out_dec(uint64_t v) {
    fb_print_dec(v);
    serial_print_dec(v);
}

static void out_dec_pad2(uint64_t v) {
    if (v < 10) {
        fb_put_char('0');
        serial_write_char('0');
    }
    out_dec(v);
}

static void out_hex(uint64_t v) {
    fb_print_hex(v);
    serial_print_hex(v);
}

static void out_spaces(size_t count) {
    for (size_t i = 0; i < count; i++) {
        fb_put_char(' ');
        serial_write_char(' ');
    }
}

static void out_pad_str(const char *s, size_t width) {
    out_str(s);
    size_t len = str_len(s);
    if (len < width) {
        out_spaces(width - len);
    }
}

static void out_pad_dec(uint64_t v, size_t width) {
    out_dec(v);
    size_t len = dec_len(v);
    if (len < width) {
        out_spaces(width - len);
    }
}

/* --------------------------------------------------------------------------
 * Command implementations
 * -------------------------------------------------------------------------- */

static void cmd_help(void) {
    out_color_str(NYX_COLOR_CRIMSON, "  Nyx Built-in Shell Commands:\n");
    out_str("    help               - List available commands\n");
    out_str("    gui                - Launch Obsidian Glass 2.5 desktop (ESC returns)\n");
    out_str("    setup              - Launch guided Setup / OOBE wizard\n");
    out_str("    lock               - Lock desktop screen (requires local PIN)\n");
    out_str("    apps               - List bundled /bin/*.elf apps & capability masks\n");
    out_str("    disk-status        - Show Persistent ATA vs Live Ramdisk status\n");
    out_str("    mem                - Show PMM RAM and kernel heap usage\n");
    out_str("    uptime             - Show elapsed time since boot (100 Hz PIT)\n");
    out_str("    clear              - Clear screen and redraw compact NYX header\n");
    out_str("    echo <text>        - Print text to console and serial\n");
    out_str("    sysinfo            - Show version, arch, resolution, kernel size, CR3\n");
    out_str("    hwinfo             - Show CPUID brand/features and PCI readiness\n");
    out_str("    posix-info         - Show POSIX-lite syscall compatibility mapping\n");
    out_str("    beep <freq> <ms>   - Play PC speaker tone (e.g. beep 440 120)\n");
    out_str("    sound-test         - Play 3-note Nyx startup chord\n");
    out_str("    ps                 - List tasks with ring, CR3, caps, and name\n");
    out_str("    caps               - Show capability bitmasks for all active tasks\n");
    out_str("    spawn-demo         - Spawn bg-heartbeat and bg-counter workers\n");
    out_str("    ls                 - List files and directories in NyxFS\n");
    out_str("    mkdir <path>       - Create a directory in NyxFS\n");
    out_str("    cat <path>         - Print contents of a NyxFS file\n");
    out_str("    touch <path>       - Create an empty file in NyxFS\n");
    out_str("    write <path> <txt> - Create or overwrite a NyxFS file\n");
    out_str("    rm <path>          - Delete a NyxFS file\n");
    out_str("    sync               - Persist NyxFS to ATA disk\n");
    out_str("    disk-test          - Write/read/verify test sector on ATA disk\n");
    out_str("    lspci              - List detected PCI devices\n");
    out_str("    ifconfig           - Show E1000 MAC, IPv4, gateway, link status\n");
    out_str("    netstat            - Show link status, DNS server, TX/RX packets\n");
    out_str("    ping <ip>          - Send ICMP Echo Request (e.g. ping 10.0.2.2)\n");
    out_str("    dns <domain>       - Resolve IPv4 A record via 10.0.2.3:53\n");
    out_str("    curl <url>         - HTTP/1.0 GET client (alias: http <url>)\n");
    out_str("    test-net-privacy   - Run Ring 3 net_rogue (CON only) -> [DENY]\n");
    out_str("    exec <path>        - Load & run standalone ELF64 binary in Ring 3\n");
    out_str("    run-user           - Run Ring 3 user_hello (CON|CLK|FSR)\n");
    out_str("    test-privacy       - Run Ring 3 user_rogue (CON only) -> [DENY]\n");
    out_str("    test-heap          - Allocate, verify, free, and coalesce heap blocks\n");
    out_str("    panic              - Trigger #UD to verify crimson fault handler\n");
    out_str("    reboot             - Reset machine via 8042 controller\n");
    out_str("    halt               - Clean cli; hlt shutdown\n");
}

static void cmd_mem(void) {
    uint64_t pmm_total = pmm_get_total_bytes();
    uint64_t pmm_used  = pmm_get_used_bytes();
    uint64_t pmm_free  = pmm_get_free_bytes();

    size_t heap_total = heap_get_total_bytes();
    size_t heap_used  = heap_get_used_bytes();
    size_t heap_free  = (heap_total >= heap_used) ? (heap_total - heap_used) : 0;

    out_color_str(NYX_COLOR_CRIMSON, "  Physical Memory (PMM):\n");
    out_str("    Total : ");
    out_dec(pmm_total / (1024 * 1024));
    out_str(" MiB (");
    out_dec(pmm_total / 1024);
    out_str(" KiB)\n    Used  : ");
    out_dec(pmm_used / 1024);
    out_str(" KiB\n    Free  : ");
    out_dec(pmm_free / (1024 * 1024));
    out_str(" MiB (");
    out_dec(pmm_free / 1024);
    out_str(" KiB)\n");

    out_color_str(NYX_COLOR_CRIMSON, "  Kernel Heap:\n");
    out_str("    Total : ");
    out_dec(heap_total / 1024);
    out_str(" KiB (");
    out_dec(heap_total);
    out_str(" bytes)\n    Used  : ");
    out_dec(heap_used);
    out_str(" bytes\n    Free  : ");
    out_dec(heap_free);
    out_str(" bytes\n");
}

static void cmd_uptime(void) {
    uint64_t ticks = pit_get_ticks();
    uint64_t total_sec = ticks / PIT_TARGET_HZ;
    uint64_t centisec  = ticks % PIT_TARGET_HZ;
    uint64_t hours     = total_sec / 3600;
    uint64_t minutes   = (total_sec % 3600) / 60;
    uint64_t seconds   = total_sec % 60;

    out_str("  Uptime: ");
    out_dec_pad2(hours);
    out_str(":");
    out_dec_pad2(minutes);
    out_str(":");
    out_dec_pad2(seconds);
    out_str(".");
    out_dec_pad2(centisec);
    out_color_str(NYX_COLOR_MUTED, " (");
    out_dec(ticks);
    out_color_str(NYX_COLOR_MUTED, " ticks @ 100 Hz)\n");
}

static void cmd_clear(void) {
    fb_clear(NYX_COLOR_OBSIDIAN);

    uint64_t fb_w = fb_get_width();
    uint64_t rule_w = (fb_w > 32) ? (fb_w - 32) : fb_w;
    fb_draw_rect(0, 0, fb_w, 4, NYX_COLOR_CRIMSON);
    fb_draw_rect(16, 36, rule_w, 1, NYX_COLOR_CRIMSON);

    fb_set_cursor(2, 1);
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("NYX");
    fb_set_colors(NYX_COLOR_MUTED, NYX_COLOR_OBSIDIAN);
    fb_print("  |  CrixxLabs/nyx  |  v3.2: Splash + Settings Hub + 15 Apps\n");

    fb_set_cursor(0, 5);
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    serial_print("[screen cleared]\n");
}

static void cmd_sysinfo(void) {
    uint64_t kernel_bytes = (uint64_t)(__kernel_end - __kernel_start);
    uint64_t kernel_kib   = (kernel_bytes + 1023) / 1024;

    out_color_str(NYX_COLOR_CRIMSON, "  Nyx System Information:\n");
    out_str("    OS          : Nyx OS (CrixxLabs/nyx)\n");
    out_str("    Version     : v3.2 (Splash + Snapping + Settings Hub + 15 Apps)\n");
    out_str("    Arch        : x86_64 (SYSCALL/SYSRET + TSS + 4-level paging)\n");
    out_str("    Storage     : ");
    if (ata_is_present()) {
        out_str(ata_get_model());
        out_str(" (");
        out_dec((uint64_t)ata_get_sector_count() / 2048);
        out_str(" MiB)\n");
    } else {
        out_str("none (RAM-only NyxFS)\n");
    }
    out_str("    Resolution  : ");
    out_dec(g_fb_width);
    out_str("x");
    out_dec(g_fb_height);
    out_str(" @ ");
    out_dec(g_fb_bpp);
    out_str("bpp\n");
    out_str("    Kernel size : ");
    out_dec(kernel_kib);
    out_str(" KiB (");
    out_dec(kernel_bytes);
    out_str(" bytes in memory)\n");
    out_str("    Active CR3  : ");
    out_hex(vmm_get_kernel_pml4());
    out_str("\n");
}

static void worker_heartbeat(void) {
    for (;;) {
        sched_inc_current_counter();
        task_sleep(50);
    }
}

static void worker_counter(void) {
    for (;;) {
        sched_inc_current_counter();
        task_sleep(10);
    }
}

static void cmd_ps(void) {
    out_color_str(NYX_COLOR_CRIMSON,
        "  PID  RING  STATE     CR3         CAPS         NAME\n");

    char caps_buf[32];
    for (size_t i = 0; i < MAX_TASKS; i++) {
        const task_t *t = sched_get_task_slot(i);
        if (!t || t->state == TASK_UNUSED) {
            continue;
        }
        caps_format(t->caps, caps_buf, sizeof(caps_buf));

        out_str("  ");
        out_pad_dec(t->id, 5);
        out_pad_str(t->is_user ? "R3" : "R0", 6);
        out_pad_str(sched_state_name(t->state), 10);
        out_str("0x");
        for (int shift = 28; shift >= 0; shift -= 4) {
            static const char hx[] = "0123456789ABCDEF";
            char ch = hx[(t->pml4_phys >> shift) & 0xF];
            fb_put_char(ch);
            serial_write_char(ch);
        }
        out_str("  ");
        out_pad_str(caps_buf, 13);
        out_str(t->name);
        out_str("\n");
    }
}

static uint32_t parse_u32(const char **p) {
    while (**p == ' ') (*p)++;
    uint32_t v = 0;
    while (**p >= '0' && **p <= '9') {
        v = v * 10 + (uint32_t)(**p - '0');
        (*p)++;
    }
    return v;
}

static void cmd_hwinfo(void) {
    const hw_info_t *hw = hw_probe_get_info();
    out_color_str(NYX_COLOR_CRIMSON, "  Hardware & SMP Readiness:\n");
    out_str("    CPU Vendor  : ");
    out_str(hw->vendor);
    out_str("\n    CPU Brand   : ");
    out_str(hw->brand);
    out_str("\n    Logical CPU : ");
    out_dec(hw->logical_cpus);
    out_str("\n    Features    : ");
    if (hw->has_lm)   out_str("LM ");
    if (hw->has_sse)  out_str("SSE ");
    if (hw->has_sse2) out_str("SSE2 ");
    if (hw->has_avx)  out_str("AVX ");
    out_str("\n    PCI AHCI    : ");
    out_dec((uint64_t)hw->pci_ahci_count);
    out_str("  NVMe: ");
    out_dec((uint64_t)hw->pci_nvme_count);
    out_str("  xHCI/USB3: ");
    out_dec((uint64_t)hw->pci_xhci_count);
    out_str("  Audio: ");
    out_dec((uint64_t)hw->pci_audio_count);
    out_str("\n    Audio Ctrl  : ");
    out_str(audio_get_controller_name());
    out_str("\n");
}

static void cmd_posix_info(void) {
    out_color_str(NYX_COLOR_CRIMSON, "  POSIX-lite Compatibility Personality (COMPAT_POSIX):\n");
    out_str("    Isolation   : Per-process CR3 + Ring 3 capabilities enforced\n");
    out_str("    Mappings    : ");
    out_str(compat_posix_summary());
    out_str("\n");
}

static void cmd_beep(const char *args) {
    uint32_t freq = parse_u32(&args);
    uint32_t ms   = parse_u32(&args);
    if (freq == 0) freq = 440;
    if (ms == 0)   ms   = 120;
    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" Beep ");
    out_dec(freq);
    out_str(" Hz for ");
    out_dec(ms);
    out_str(" ms\n");
    audio_beep(freq, ms);
}

static void cmd_sound_test(void) {
    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" Playing 3-note Nyx chord (440/554/659 Hz)...\n");
    audio_startup_chord();
}

static void cmd_caps(void) {
    out_color_str(NYX_COLOR_CRIMSON,
        "  PID  RING  MASK                CAPABILITIES   NAME\n");

    char caps_buf[32];
    for (size_t i = 0; i < MAX_TASKS; i++) {
        const task_t *t = sched_get_task_slot(i);
        if (!t || t->state == TASK_UNUSED) {
            continue;
        }
        caps_format(t->caps, caps_buf, sizeof(caps_buf));

        out_str("  ");
        out_pad_dec(t->id, 5);
        out_pad_str(t->is_user ? "R3" : "R0", 6);
        out_hex(t->caps);
        out_str("  ");
        out_pad_str(caps_buf, 15);
        out_str(t->name);
        out_str("\n");
    }
}

static void cmd_spawn_demo(void) {
    int pid_hb  = task_create("bg-heartbeat", worker_heartbeat);
    int pid_cnt = task_create("bg-counter", worker_counter);

    if (pid_hb < 0 || pid_cnt < 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Failed to spawn demo tasks (table full or OOM).\n");
        return;
    }

    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" Spawned bg-heartbeat (PID ");
    out_dec((uint64_t)pid_hb);
    out_str(") and bg-counter (PID ");
    out_dec((uint64_t)pid_cnt);
    out_str("). Run 'ps' to watch live ticks.\n");
}

static void cmd_cat(const char *path) {
    while (*path == ' ') {
        path++;
    }
    if (*path == '\0') {
        out_str("  Usage: cat <path>\n");
        return;
    }

    char buf[1024];
    int64_t n = nyxfs_read(path, buf, sizeof(buf));
    if (n < 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" File not found: ");
        out_str(path);
        out_str("\n");
        return;
    }

    out_str(buf);
    if (n == 0 || buf[n - 1] != '\n') {
        out_str("\n");
    }
}

static void cmd_write(const char *args) {
    while (*args == ' ') {
        args++;
    }
    if (*args == '\0') {
        out_str("  Usage: write <path> <text>\n");
        return;
    }

    char path[NYXFS_MAX_PATH];
    size_t i = 0;
    while (args[i] != '\0' && args[i] != ' ' && i + 1 < NYXFS_MAX_PATH) {
        path[i] = args[i];
        i++;
    }
    path[i] = '\0';

    const char *text = args + i;
    while (*text == ' ') {
        text++;
    }

    if (nyxfs_write(path, text, str_len(text)) != 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Failed to write: ");
        out_str(path);
        out_str(" (path must start with '/')\n");
        return;
    }

    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" Wrote ");
    out_dec(str_len(text));
    out_str(" bytes to ");
    out_str(path);
    out_str("\n");
}

static void cmd_touch(const char *path) {
    while (*path == ' ') {
        path++;
    }
    if (*path == '\0') {
        out_str("  Usage: touch <path>\n");
        return;
    }
    if (nyxfs_create(path, NYXFS_FILE) != 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Cannot create file: ");
        out_str(path);
        out_str("\n");
        return;
    }
    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" Created ");
    out_str(path);
    out_str("\n");
}

static void cmd_mkdir(const char *path) {
    while (*path == ' ') path++;
    if (*path == '\0') {
        out_str("  Usage: mkdir <path>\n");
        return;
    }
    if (nyxfs_create(path, NYXFS_DIR) != 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Cannot create directory: ");
        out_str(path);
        out_str("\n");
        return;
    }
    if (ata_is_present() && !config_get()->live_mode) (void)nyxfs_sync();
    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" Created directory ");
    out_str(path);
    out_str("\n");
}

static void cmd_disk_status(void) {
    if (ata_is_present()) {
        out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
        out_str(" Persistent ATA (NYXFS001): ");
        out_str(ata_get_model());
        out_str(" (");
        out_dec((uint64_t)ata_get_sector_count() / 2048);
        out_str(" MiB) | live_mode=");
        out_str(config_get()->live_mode ? "yes" : "no");
        out_str("\n");
    } else {
        out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
        out_str(" Live Ramdisk mode (no ATA disk attached - changes stay in RAM)\n");
    }
    out_str("    Setup done : ");
    out_str(config_is_setup_done() ? "yes (/etc/nyx.setup_done)\n" : "no (OOBE armed)\n");
    out_str("    User       : ");
    out_str(config_get()->username);
    out_str("  |  Policy: ");
    out_str(config_profile_name(config_get()->profile));
    out_str("  |  Telemetry: disabled (locked)\n");
}

static void cmd_apps(void) {
    out_color_str(NYX_COLOR_CRIMSON, "  APP                 CAPS          DESCRIPTION\n");
    out_str("  /bin/hello.elf      CON|CLK|FSR   PID, caps, ticks, /etc/motd\n");
    out_str("  /bin/sysstat.elf    CON|CLK|FSR   Ring 3 isolated CR3 & uptime\n");
    out_str("  /bin/nyxcat.elf     CON|CLK|FSR   Read /etc/nyx.conf via CAP_FS_READ\n");
    out_str("  Nyx Web (Ctrl+W)    CAP_NET       HTTP/1.0 + DNS minimalist browser\n");
    out_str("  Nyx Pad (Ctrl+E)    CAP_FS_RW     Persistent text/code editor\n");
    out_str("  Nyx Calc / Draw     CAP_NONE      Offline calculator & sketch pad\n");
    out_str("  Nyx Monitor / Clock CAP_CLOCK     Live telemetry, stopwatch, timer\n");
}

static void cmd_sync(void) {
    if (!ata_is_present()) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" No ATA disk attached (running in RAM-only mode).\n");
        return;
    }
    if (nyxfs_sync() != 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Failed to persist NyxFS to ATA disk.\n");
        return;
    }
    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" NyxFS persisted to ATA disk (LBA 2048+).\n");
}

static void cmd_disk_test(void) {
    if (!ata_is_present()) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" No ATA disk attached.\n");
        return;
    }

    uint8_t wr[ATA_SECTOR_SIZE];
    uint8_t rd[ATA_SECTOR_SIZE];
    for (size_t i = 0; i < ATA_SECTOR_SIZE; i++) {
        wr[i] = (uint8_t)(0x4E ^ (i & 0xFF));
        rd[i] = 0;
    }

    if (ata_write_sectors(100, 1, wr) != 0 || ata_read_sectors(100, 1, rd) != 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" ATA PIO read/write failed at LBA 100.\n");
        return;
    }

    for (size_t i = 0; i < ATA_SECTOR_SIZE; i++) {
        if (wr[i] != rd[i]) {
            out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
            out_str(" Data mismatch at byte ");
            out_dec(i);
            out_str("\n");
            return;
        }
    }

    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" ATA PIO sector test passed (LBA 100, 512 B verified).\n");
}

static void wait_for_pid(int pid);

static void cmd_exec(const char *path) {
    while (*path == ' ') {
        path++;
    }
    if (*path == '\0') {
        out_str("  Usage: exec <path>\n");
        return;
    }

    uint64_t caps = CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ;
    int pid = elf_load_and_spawn(path, caps);
    if (pid < 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Failed to load ELF64 binary: ");
        out_str(path);
        out_str("\n");
        return;
    }
    wait_for_pid(pid);
}

static void cmd_rm(const char *path) {
    while (*path == ' ') {
        path++;
    }
    if (*path == '\0') {
        out_str("  Usage: rm <path>\n");
        return;
    }

    if (nyxfs_delete(path) != 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Not found: ");
        out_str(path);
        out_str("\n");
        return;
    }

    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" Deleted ");
    out_str(path);
    out_str("\n");
}

static void wait_for_pid(int pid) {
    for (int tries = 0; tries < 200; tries++) {
        if (!sched_is_task_alive(pid)) {
            break;
        }
        task_sleep(1);
    }
}

static void cmd_run_user(void) {
    int pid = user_spawn_hello();
    if (pid < 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Failed to spawn Ring 3 user_hello.\n");
        return;
    }
    wait_for_pid(pid);
}

static void out_hex16(uint16_t v) {
    static const char hex[] = "0123456789ABCDEF";
    for (int shift = 12; shift >= 0; shift -= 4) {
        fb_put_char(hex[(v >> shift) & 0xF]);
        serial_write_char(hex[(v >> shift) & 0xF]);
    }
}

static void out_hex8(uint8_t v) {
    static const char hex[] = "0123456789ABCDEF";
    fb_put_char(hex[(v >> 4) & 0xF]);
    fb_put_char(hex[v & 0xF]);
    serial_write_char(hex[(v >> 4) & 0xF]);
    serial_write_char(hex[v & 0xF]);
}

static void out_ipv4(uint32_t ip) {
    out_dec((ip >> 24) & 0xFF);
    out_str(".");
    out_dec((ip >> 16) & 0xFF);
    out_str(".");
    out_dec((ip >> 8) & 0xFF);
    out_str(".");
    out_dec(ip & 0xFF);
}

static void cmd_lspci(void) {
    out_color_str(NYX_COLOR_CRIMSON,
        "  BDF       VEN:DEV    CLS:SUB  IRQ  BAR0\n");
    size_t count = pci_get_device_count();
    for (size_t i = 0; i < count; i++) {
        const pci_device_t *d = pci_get_device(i);
        if (!d) {
            continue;
        }
        out_str("  ");
        out_hex8(d->bus);
        out_str(":");
        out_hex8(d->slot);
        out_str(".");
        out_dec(d->func);
        out_str("  ");
        out_hex16(d->vendor_id);
        out_str(":");
        out_hex16(d->device_id);
        out_str("  ");
        out_hex8(d->class_code);
        out_str(":");
        out_hex8(d->subclass);
        out_str("    ");
        out_pad_dec(d->irq_line, 5);
        out_hex(d->bar0);
        out_str("\n");
    }
}

static void cmd_ifconfig(void) {
    if (!net_is_up()) {
        out_color_str(NYX_COLOR_CRIMSON, "  [OFFLINE]");
        out_str(" No Intel E1000 (8086:100E) interface active.\n");
        return;
    }

    uint8_t mac[6];
    net_get_mac(mac);

    out_color_str(NYX_COLOR_CRIMSON, "  eth0 (Intel E1000 - LINK UP):\n");
    out_str("    MAC     : ");
    for (int i = 0; i < 6; i++) {
        out_hex8(mac[i]);
        if (i < 5) out_str(":");
    }
    out_str("\n    IPv4    : ");
    out_ipv4(net_get_ip());
    out_str("\n    Netmask : ");
    out_ipv4(net_get_netmask());
    out_str("\n    Gateway : ");
    out_ipv4(net_get_gateway());
    out_str("\n");
}

static void cmd_ping(const char *arg) {
    while (*arg == ' ') {
        arg++;
    }
    if (*arg == '\0') {
        out_str("  Usage: ping <ipv4> (e.g. ping 10.0.2.2)\n");
        return;
    }
    if (!net_is_up()) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Network interface offline.\n");
        return;
    }

    uint32_t ip = 0;
    if (net_parse_ipv4(arg, &ip) != 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Invalid IPv4 address: ");
        out_str(arg);
        out_str("\n");
        return;
    }

    out_str("  Pinging ");
    out_ipv4(ip);
    out_str(" (ICMP Echo)...\n");

    uint64_t rtt = 0;
    if (net_ping(ip, &rtt) == 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
        out_str(" Reply from ");
        out_ipv4(ip);
        out_str(" rtt=");
        out_dec(rtt * 10);
        out_str(" ms (");
        out_dec(rtt);
        out_str(" ticks)\n");
    } else {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Request timed out.\n");
    }
}

static void cmd_netstat(void) {
    if (!net_is_up()) {
        out_color_str(NYX_COLOR_CRIMSON, "  [OFFLINE]");
        out_str(" No active network interface.\n");
        return;
    }
    uint8_t mac[6];
    net_get_mac(mac);
    net_stats_t st;
    net_get_stats(&st);

    out_color_str(NYX_COLOR_CRIMSON, "  Nyx Network Status (eth0 - UP):\n");
    out_str("    MAC     : ");
    for (int i = 0; i < 6; i++) {
        out_hex8(mac[i]);
        if (i < 5) out_str(":");
    }
    out_str("\n    IPv4    : ");
    out_ipv4(net_get_ip());
    out_str("\n    Gateway : ");
    out_ipv4(net_get_gateway());
    out_str("\n    DNS     : ");
    out_ipv4(net_get_dns());
    out_str(":53\n    TOTAL   : TX=");
    out_dec(st.tx_total);
    out_str("  RX=");
    out_dec(st.rx_total);
    out_str("\n    ARP     : TX=");
    out_dec(st.arp_tx);
    out_str("  RX=");
    out_dec(st.arp_rx);
    out_str("   ICMP: TX=");
    out_dec(st.icmp_tx);
    out_str("  RX=");
    out_dec(st.icmp_rx);
    out_str("\n    UDP     : TX=");
    out_dec(st.udp_tx);
    out_str("  RX=");
    out_dec(st.udp_rx);
    out_str("   TCP : TX=");
    out_dec(st.tcp_tx);
    out_str("  RX=");
    out_dec(st.tcp_rx);
    out_str("\n");
}

static void cmd_curl(const char *url) {
    while (*url == ' ') url++;
    if (*url == '\0') {
        out_str("  Usage: curl http://<host>[:port][/path]\n");
        return;
    }
    if (!net_is_up()) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Network interface offline.\n");
        return;
    }

    out_str("  GET ");
    out_str(url);
    out_str(" ...\n");

    static char body[1024];
    http_response_t resp;
    int rc = http_get(url, &resp, body, sizeof(body));
    if (rc == -2) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" HTTPS/TLS is not yet supported in v0.2 (use http://).\n");
        return;
    }
    if (rc == -3) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" DNS resolution failed.\n");
        return;
    }
    if (rc == -4) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" TCP connect failed (3-way handshake timed out or reset).\n");
        return;
    }
    if (rc != 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" HTTP request failed (code ");
        out_dec((uint64_t)(rc < 0 ? -rc : rc));
        out_str(").\n");
        return;
    }

    out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
    out_str(" ");
    out_ipv4(resp.resolved_ip);
    out_str(" | ");
    out_str(resp.status_line);
    out_str(" (");
    out_dec(resp.body_len);
    out_str(" B body)\n");

    if (resp.headers_summary[0] != '\0') {
        out_str(resp.headers_summary);
    }

    /* Sanitized body preview (max 512 chars; non-ASCII rendered safely as '.') */
    out_str("  --- body preview ---\n  ");
    size_t max_show = (resp.body_len < 512) ? resp.body_len : 512;
    size_t col = 0;
    for (size_t i = 0; i < max_show && body[i] != '\0'; i++) {
        char c = body[i];
        if (c == '\r') continue;
        if (c == '\n') {
            out_str("\n  ");
            col = 0;
            continue;
        }
        if (c == '\t') c = ' ';
        if (c < 0x20 || c > 0x7E) c = '.';
        fb_put_char(c);
        serial_write_char(c);
        col++;
        if (col >= 78) {
            out_str("\n  ");
            col = 0;
        }
    }
    out_str("\n");
    if (resp.body_len > 512) {
        out_color_str(NYX_COLOR_MUTED, "  ... (truncated)\n");
    }
}

static void cmd_dns(const char *domain) {
    while (*domain == ' ') domain++;
    if (*domain == '\0') {
        out_str("  Usage: dns <domain> (e.g. dns example.com)\n");
        return;
    }
    if (!net_is_up()) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Network interface offline.\n");
        return;
    }

    out_str("  Resolving ");
    out_str(domain);
    out_str(" via ");
    out_ipv4(net_get_dns());
    out_str(":53...\n");

    uint32_t ip = 0;
    if (net_dns_resolve(domain, &ip) == 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
        out_str(" ");
        out_str(domain);
        out_str(" -> ");
        out_ipv4(ip);
        out_str("\n");
    } else {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" DNS lookup failed or timed out.\n");
    }
}

static void cmd_test_net_privacy(void) {
    int pid = user_spawn_net_rogue();
    if (pid < 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Failed to spawn Ring 3 net_rogue.\n");
        return;
    }
    wait_for_pid(pid);
}

static void cmd_test_privacy(void) {
    int pid = user_spawn_rogue();
    if (pid < 0) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Failed to spawn Ring 3 user_rogue.\n");
        return;
    }
    wait_for_pid(pid);
}

static void cmd_test_heap(void) {
    out_str("  Running kernel heap self-test...\n");

    size_t used_before = heap_get_used_bytes();
    uint8_t *a = (uint8_t *)kmalloc(32);
    uint8_t *b = (uint8_t *)kmalloc(128);
    uint8_t *c = (uint8_t *)kmalloc(1024);

    if (!a || !b || !c) {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR] Allocation failed!\n");
        kfree(a);
        kfree(b);
        kfree(c);
        return;
    }

    for (size_t i = 0; i < 32; i++)   a[i] = (uint8_t)(0xA0 ^ i);
    for (size_t i = 0; i < 128; i++)  b[i] = (uint8_t)(0x55 ^ i);
    for (size_t i = 0; i < 1024; i++) c[i] = (uint8_t)(i & 0xFF);

    int ok = 1;
    for (size_t i = 0; i < 32; i++)   if (a[i] != (uint8_t)(0xA0 ^ i)) ok = 0;
    for (size_t i = 0; i < 128; i++)  if (b[i] != (uint8_t)(0x55 ^ i)) ok = 0;
    for (size_t i = 0; i < 1024; i++) if (c[i] != (uint8_t)(i & 0xFF)) ok = 0;

    size_t used_peak = heap_get_used_bytes();

    kfree(b);
    kfree(a);
    kfree(c);

    size_t used_after = heap_get_used_bytes();

    if (ok && used_after == used_before) {
        out_color_str(NYX_COLOR_CRIMSON, "  [OK]");
        out_str(" Heap verified (peak ");
        out_dec(used_peak);
        out_str(" B, coalesced back to ");
        out_dec(used_after);
        out_str(" B)\n");
    } else {
        out_color_str(NYX_COLOR_CRIMSON, "  [ERR]");
        out_str(" Heap verification failed (data=");
        out_dec((uint64_t)ok);
        out_str(", leaked=");
        out_dec(used_after - used_before);
        out_str(" B)\n");
    }
}

static void cmd_panic(void) {
    out_color_str(NYX_COLOR_CRIMSON, "  Triggering intentional #UD exception...\n");
    __asm__ volatile ("ud2");
}

static void cmd_reboot(void) {
    out_color_str(NYX_COLOR_CRIMSON, "  Rebooting via 8042 controller...\n");
    __asm__ volatile ("cli");

    for (uint32_t i = 0; i < 100000; i++) {
        if ((inb(0x64) & 0x02) == 0) {
            break;
        }
    }
    outb(0x64, 0xFE);

    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static void cmd_halt(void) {
    out_color_str(NYX_COLOR_CRIMSON, "  Nyx shutting down. ");
    out_color_str(NYX_COLOR_MUTED, "CPU halted cleanly (cli; hlt).\n");
    __asm__ volatile ("cli");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

void shell_init(uint64_t fb_width, uint64_t fb_height, uint16_t fb_bpp) {
    g_fb_width  = fb_width;
    g_fb_height = fb_height;
    g_fb_bpp    = fb_bpp;
}

void shell_execute(const char *line) {
    if (!line) {
        return;
    }

    while (*line == ' ') {
        line++;
    }
    if (*line == '\0') {
        return;
    }

    if (str_eq(line, "help")) {
        cmd_help();
    } else if (str_eq(line, "gui")) {
        wm_run();
    } else if (str_eq(line, "setup") || str_eq(line, "installer")) {
        wm_open_setup();
        wm_run();
    } else if (str_eq(line, "lock")) {
        if (config_has_pin()) {
            wm_lock_screen();
            wm_run();
        } else {
            out_str("  No local PIN set. Configure one in 'setup' wizard first.\n");
        }
    } else if (str_eq(line, "disk-status")) {
        cmd_disk_status();
    } else if (str_eq(line, "apps")) {
        cmd_apps();
    } else if (str_eq(line, "mkdir")) {
        cmd_mkdir("");
    } else if (str_starts_with(line, "mkdir ")) {
        cmd_mkdir(line + 6);
    } else if (str_eq(line, "mem")) {
        cmd_mem();
    } else if (str_eq(line, "uptime")) {
        cmd_uptime();
    } else if (str_eq(line, "clear")) {
        cmd_clear();
    } else if (str_eq(line, "echo")) {
        out_str("\n");
    } else if (str_starts_with(line, "echo ")) {
        out_str("  ");
        out_str(line + 5);
        out_str("\n");
    } else if (str_eq(line, "sysinfo")) {
        cmd_sysinfo();
    } else if (str_eq(line, "hwinfo")) {
        cmd_hwinfo();
    } else if (str_eq(line, "posix-info")) {
        cmd_posix_info();
    } else if (str_eq(line, "beep")) {
        cmd_beep("");
    } else if (str_starts_with(line, "beep ")) {
        cmd_beep(line + 5);
    } else if (str_eq(line, "sound-test")) {
        cmd_sound_test();
    } else if (str_eq(line, "ps")) {
        cmd_ps();
    } else if (str_eq(line, "caps")) {
        cmd_caps();
    } else if (str_eq(line, "spawn-demo")) {
        cmd_spawn_demo();
    } else if (str_eq(line, "ls")) {
        nyxfs_list();
    } else if (str_eq(line, "cat")) {
        cmd_cat("");
    } else if (str_starts_with(line, "cat ")) {
        cmd_cat(line + 4);
    } else if (str_eq(line, "touch")) {
        cmd_touch("");
    } else if (str_starts_with(line, "touch ")) {
        cmd_touch(line + 6);
    } else if (str_eq(line, "write")) {
        cmd_write("");
    } else if (str_starts_with(line, "write ")) {
        cmd_write(line + 6);
    } else if (str_eq(line, "rm")) {
        cmd_rm("");
    } else if (str_starts_with(line, "rm ")) {
        cmd_rm(line + 3);
    } else if (str_eq(line, "sync")) {
        cmd_sync();
    } else if (str_eq(line, "disk-test")) {
        cmd_disk_test();
    } else if (str_eq(line, "lspci")) {
        cmd_lspci();
    } else if (str_eq(line, "ifconfig")) {
        cmd_ifconfig();
    } else if (str_eq(line, "netstat")) {
        cmd_netstat();
    } else if (str_eq(line, "ping")) {
        cmd_ping("");
    } else if (str_starts_with(line, "ping ")) {
        cmd_ping(line + 5);
    } else if (str_eq(line, "dns")) {
        cmd_dns("");
    } else if (str_starts_with(line, "dns ")) {
        cmd_dns(line + 4);
    } else if (str_eq(line, "curl")) {
        cmd_curl("");
    } else if (str_starts_with(line, "curl ")) {
        cmd_curl(line + 5);
    } else if (str_eq(line, "http")) {
        cmd_curl("");
    } else if (str_starts_with(line, "http ")) {
        cmd_curl(line + 5);
    } else if (str_eq(line, "test-net-privacy")) {
        cmd_test_net_privacy();
    } else if (str_eq(line, "exec")) {
        cmd_exec("");
    } else if (str_starts_with(line, "exec ")) {
        cmd_exec(line + 5);
    } else if (str_eq(line, "run-user")) {
        cmd_run_user();
    } else if (str_eq(line, "test-privacy")) {
        cmd_test_privacy();
    } else if (str_eq(line, "test-heap")) {
        cmd_test_heap();
    } else if (str_eq(line, "panic")) {
        cmd_panic();
    } else if (str_eq(line, "reboot")) {
        cmd_reboot();
    } else if (str_eq(line, "halt")) {
        cmd_halt();
    } else {
        out_str("  Unknown command: '");
        out_str(line);
        out_str("'. Type 'help' for available commands.\n");
    }
}
