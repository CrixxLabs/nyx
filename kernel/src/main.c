#include <stdint.h>
#include <stddef.h>

#include "limine.h"
#include "serial.h"
#include "framebuffer.h"
#include "gdt.h"
#include "idt.h"
#include "pmm.h"
#include "heap.h"
#include "vmm.h"
#include "sched.h"
#include "syscall.h"
#include "caps.h"
#include "nyxfs.h"
#include "ata.h"
#include "pci.h"
#include "net.h"
#include "audio.h"
#include "hw_probe.h"
#include "elf.h"
#include "compositor.h"
#include "keyboard.h"
#include "mouse.h"
#include "wm.h"
#include "shell.h"

/* Set to 0 to stay at text CLI prompt on boot */
#define NYX_AUTO_GUI 1

/* --------------------------------------------------------------------------
 * Limine Boot Protocol requests
 * Placed in dedicated sections kept ordered by kernel/linker.ld.
 * -------------------------------------------------------------------------- */

__attribute__((used, section(".limine_requests_start")))
static volatile LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests")))
static volatile LIMINE_BASE_REVISION(3);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST,
    .revision = 0
};

__attribute__((used, section(".limine_requests_end")))
static volatile LIMINE_REQUESTS_END_MARKER;

/* --------------------------------------------------------------------------
 * Minimal freestanding memory primitives required by GCC/Clang (-ffreestanding)
 * -------------------------------------------------------------------------- */

void *memcpy(void *restrict dest, const void *restrict src, size_t n) {
    uint8_t *restrict pdest = (uint8_t *restrict)dest;
    const uint8_t *restrict psrc = (const uint8_t *restrict)src;
    for (size_t i = 0; i < n; i++) {
        pdest[i] = psrc[i];
    }
    return dest;
}

void *memset(void *s, int c, size_t n) {
    uint8_t *p = (uint8_t *)s;
    for (size_t i = 0; i < n; i++) {
        p[i] = (uint8_t)c;
    }
    return s;
}

void *memmove(void *dest, const void *src, size_t n) {
    uint8_t *pdest = (uint8_t *)dest;
    const uint8_t *psrc = (const uint8_t *)src;
    if (src > dest) {
        for (size_t i = 0; i < n; i++) {
            pdest[i] = psrc[i];
        }
    } else if (src < dest) {
        for (size_t i = n; i > 0; i--) {
            pdest[i - 1] = psrc[i - 1];
        }
    }
    return dest;
}

int memcmp(const void *s1, const void *s2, size_t n) {
    const uint8_t *p1 = (const uint8_t *)s1;
    const uint8_t *p2 = (const uint8_t *)s2;
    for (size_t i = 0; i < n; i++) {
        if (p1[i] != p2[i]) {
            return (p1[i] < p2[i]) ? -1 : 1;
        }
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * Helpers
 * -------------------------------------------------------------------------- */

static void hcf(void) {
    __asm__ volatile ("cli");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static void print_ok(const char *msg) {
    serial_print("[OK] ");
    serial_print(msg);
    serial_print("\n");

    fb_print("  ");
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("[OK]");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    fb_print(" ");
    fb_print(msg);
    fb_print("\n");
}

static void print_err_and_halt(const char *msg) {
    serial_print("[ERR] ");
    serial_print(msg);
    serial_print("\n");

    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("  [ERR] ");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    fb_print(msg);
    fb_print("\n");

    hcf();
}

static void print_pmm_status(void) {
    uint64_t free_mib  = pmm_get_free_bytes() / (1024 * 1024);
    uint64_t total_mib = pmm_get_total_bytes() / (1024 * 1024);
    uint64_t free_kib  = pmm_get_free_bytes() / 1024;

    serial_print("[OK] PMM online: ");
    serial_print_dec(free_mib);
    serial_print(" MiB free / ");
    serial_print_dec(total_mib);
    serial_print(" MiB usable (");
    serial_print_dec(free_kib);
    serial_print(" KiB)\n");

    fb_print("  ");
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("[OK]");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    fb_print(" PMM online: ");
    fb_print_dec(free_mib);
    fb_print(" MiB free / ");
    fb_print_dec(total_mib);
    fb_print(" MiB usable");
    fb_set_colors(NYX_COLOR_MUTED, NYX_COLOR_OBSIDIAN);
    fb_print(" (");
    fb_print_dec(free_kib);
    fb_print(" KiB)\n");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
}

/* --------------------------------------------------------------------------
 * Kernel entry point
 * -------------------------------------------------------------------------- */

void kmain(void) {
    /* 1. Verify Limine base revision support */
    if (!LIMINE_BASE_REVISION_SUPPORTED) {
        hcf();
    }

    /* 2. Initialize COM1 serial port for instant QEMU debug output */
    serial_init();
    serial_print("\n=== NYX OS (CrixxLabs/nyx) v3.0 - Isolated CR3 + libnyx + Obsidian 2.0 ===\n");

    /* 3. Verify required Limine responses */
    if (!framebuffer_request.response ||
        framebuffer_request.response->framebuffer_count < 1) {
        serial_print("[ERR] No Limine framebuffer available. Halting.\n");
        hcf();
    }
    if (!memmap_request.response || !hhdm_request.response) {
        serial_print("[ERR] Missing Limine memory map or HHDM response. Halting.\n");
        hcf();
    }

    struct limine_framebuffer *fb = framebuffer_request.response->framebuffers[0];
    if (fb_init(fb) != 0) {
        serial_print("[ERR] Unsupported framebuffer format (expected 32bpp). Halting.\n");
        hcf();
    }

    /* 4. Paint obsidian background and crisp crimson header accents */
    fb_clear(NYX_COLOR_OBSIDIAN);

    uint64_t fb_w = fb_get_width();
    uint64_t rule_w = (fb_w > 32) ? (fb_w - 32) : fb_w;
    fb_draw_rect(0, 0, fb_w, 4, NYX_COLOR_CRIMSON);
    fb_draw_rect(16, 108, rule_w, 1, NYX_COLOR_CRIMSON);

    /* 5. Print crimson ASCII "NYX" banner */
    fb_set_cursor(0, 2);
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("  _   _  __   __  __  __\n");
    fb_print("  | \\ | | \\ \\ / /  \\ \\/ /\n");
    fb_print("  |  \\| |  \\ V /    \\  / \n");
    fb_print("  | |\\  |   | |     /  \\ \n");
    fb_print("  |_| \\_|   |_|    /_/\\_\\\n");

    fb_set_cursor(2, 8);
    fb_set_colors(NYX_COLOR_MUTED, NYX_COLOR_OBSIDIAN);
    fb_print("CrixxLabs/nyx  |  v3.0  |  CR3 Isolation + libnyx\n");

    /* 6. Framebuffer & serial readiness */
    fb_set_cursor(0, 12);
    print_ok("Kernel entered Ring 0");
    print_ok("Serial COM1 online");

    serial_print("[OK] Framebuffer active (");
    serial_print_dec(fb->width);
    serial_print("x");
    serial_print_dec(fb->height);
    serial_print(" @ ");
    serial_print_dec(fb->bpp);
    serial_print("bpp)\n");

    fb_print("  ");
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("[OK]");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    fb_print(" Framebuffer active (");
    fb_print_dec(fb->width);
    fb_print("x");
    fb_print_dec(fb->height);
    fb_print(" @ ");
    fb_print_dec(fb->bpp);
    fb_print("bpp)\n");

    /* 7. Core kernel initialization: GDT -> IDT/PIC/PIT -> PMM -> Heap -> Keyboard */
    gdt_init();
    print_ok("GDT loaded (CS=0x08, DS=0x10, Ring 3 slots reserved)");

    idt_init();
    print_ok("IDT loaded (256 vectors, PIC 0x20/0x28, PIT 100 Hz)");

    pmm_init(memmap_request.response, hhdm_request.response->offset);
    if (pmm_get_total_bytes() == 0) {
        print_err_and_halt("PMM initialization failed.");
    }
    print_pmm_status();

    if (heap_init(512 * 1024) != 0) {
        print_err_and_halt("Kernel heap initialization failed.");
    }
    /* Quick allocation/free smoke check */
    uint8_t *test_buf = (uint8_t *)kmalloc(64);
    if (!test_buf) {
        print_err_and_halt("Kernel heap kmalloc smoke check failed.");
    }
    test_buf[0] = 0x4E;
    test_buf[63] = 0x58;
    if (test_buf[0] != 0x4E || test_buf[63] != 0x58) {
        print_err_and_halt("Kernel heap read/write verification failed.");
    }
    kfree(test_buf);
    print_ok("Kernel heap online (512 KiB, 16-byte aligned)");

    if (vmm_init(hhdm_request.response->offset) != 0) {
        print_err_and_halt("VMM 4-level paging initialization/self-test failed.");
    }
    print_ok("VMM online (4-level paging active, map/v2p/unmap verified)");

    /* Dedicated 8 KiB fallback rsp0 stack for TSS & initial syscall MSRs */
    void *tss_stack_phys = pmm_alloc_pages(TASK_STACK_PAGES);
    if (!tss_stack_phys) {
        print_err_and_halt("Failed to allocate TSS kernel stack.");
    }
    uint64_t boot_rsp0 = (uint64_t)tss_stack_phys +
                         hhdm_request.response->offset +
                         (TASK_STACK_PAGES * PAGE_SIZE);
    gdt_init_tss(boot_rsp0);
    print_ok("TSS loaded (selector 0x28, Ring 3 rsp0 armed)");

    sched_init();
    print_ok("Scheduler online (preemptive 100 Hz PIT, capability core armed)");

    syscall_init(boot_rsp0);
    print_ok("Syscalls online (SYSCALL/SYSRET, capability-gated)");

    if (ata_init() == 0) {
        serial_print("[OK] ATA PIO disk online (");
        serial_print(ata_get_model());
        serial_print(", ");
        serial_print_dec((uint64_t)ata_get_sector_count() / 2048);
        serial_print(" MiB)\n");

        fb_print("  ");
        fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
        fb_print("[OK]");
        fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
        fb_print(" ATA PIO disk online (");
        fb_print(ata_get_model());
        fb_print(", ");
        fb_print_dec((uint64_t)ata_get_sector_count() / 2048);
        fb_print(" MiB)\n");
    } else {
        print_ok("ATA disk not attached (RAM-only NyxFS mode)");
    }

    if (nyxfs_init() != 0) {
        print_err_and_halt("NyxFS initialization failed.");
    }
    if (nyxfs_was_loaded_from_disk()) {
        serial_print("[OK] NyxFS restored from ATA disk (");
        serial_print_dec(nyxfs_get_restored_count());
        serial_print(" nodes) + /bin/*.elf\n");
        fb_print("  ");
        fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
        fb_print("[OK]");
        fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
        fb_print(" NyxFS restored from disk (");
        fb_print_dec(nyxfs_get_restored_count());
        fb_print(" nodes) + /bin/*.elf\n");
    } else {
        print_ok("NyxFS seeded (defaults + /bin/*.elf)");
    }

    (void)pci_init();
    serial_print("[OK] PCI bus online (");
    serial_print_dec(pci_get_device_count());
    serial_print(" devices detected)\n");
    fb_print("  ");
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("[OK]");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    fb_print(" PCI bus online (");
    fb_print_dec(pci_get_device_count());
    fb_print(" devices detected)\n");

    if (net_init() == 0) {
        print_ok("Intel E1000 online (10.0.2.15, gw 10.0.2.2, CAP_NET gated)");
    } else {
        print_ok("Intel E1000 not found (offline mode)");
    }

    audio_init();
    serial_print("[OK] Audio subsystem ready (");
    serial_print(audio_get_controller_name());
    serial_print(")\n");

    hw_probe_init();
    const hw_info_t *hw = hw_probe_get_info();
    serial_print("[OK] Hardware probe: ");
    serial_print(hw->brand);
    serial_print(" | CPUs=");
    serial_print_dec(hw->logical_cpus);
    serial_print(" AHCI=");
    serial_print_dec((uint64_t)hw->pci_ahci_count);
    serial_print(" NVMe=");
    serial_print_dec((uint64_t)hw->pci_nvme_count);
    serial_print(" xHCI=");
    serial_print_dec((uint64_t)hw->pci_xhci_count);
    serial_print(" Audio=");
    serial_print_dec((uint64_t)hw->pci_audio_count);
    serial_print("\n");

    /* Load saved theme & audio preferences from /etc/nyx.conf if present */
    {
        char cfg[256];
        if (nyxfs_read("/etc/nyx.conf", cfg, sizeof(cfg)) > 0) {
            for (size_t i = 0; cfg[i] != '\0'; i++) {
                if (cfg[i] == 'u' && cfg[i + 1] == 'i' && cfg[i + 2] == '_' &&
                    cfg[i + 3] == 't' && cfg[i + 4] == 'h' && cfg[i + 5] == 'e' &&
                    cfg[i + 6] == 'm' && cfg[i + 7] == 'e' && cfg[i + 8] == '=') {
                    if (cfg[i + 9] == 'c' && cfg[i + 10] == 'y') gfx_set_theme(THEME_CYAN);
                    else if (cfg[i + 9] == 'e' && cfg[i + 10] == 'm') gfx_set_theme(THEME_EMERALD);
                    else gfx_set_theme(THEME_CRIMSON);
                }
                if (cfg[i] == 's' && cfg[i + 1] == 'o' && cfg[i + 2] == 'u' &&
                    cfg[i + 3] == 'n' && cfg[i + 4] == 'd' && cfg[i + 5] == '=') {
                    if (cfg[i + 6] == 'd') audio_set_enabled(0);
                    else audio_set_enabled(1);
                }
            }
        }
    }

    keyboard_init();
    print_ok("PS/2 Keyboard online (IRQ1, Scancode Set 1)");

    mouse_init((int32_t)fb->width, (int32_t)fb->height);
    print_ok("PS/2 Mouse online (IRQ12)");

    wm_init(fb);
    print_ok("Obsidian Glass compositor ready (auto-boot enabled)");

    shell_init(fb->width, fb->height, fb->bpp);

    /* 8. Show live prompt, then enable hardware interrupts (race-free) */
    print_ok("Interrupts enabled (sti)");

    __asm__ volatile ("sti");

    /* Boot-time verification: distinct CR3 isolation + libnyx C ELF64 + CAP_NET */
    {
        uint64_t caps_user = CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ;
        int p1 = elf_load_and_spawn("/bin/hello.elf", caps_user);
        int p2 = elf_load_and_spawn("/bin/sysstat.elf", caps_user);
        uint64_t cr3_1 = sched_get_task_pml4(p1);
        uint64_t cr3_2 = sched_get_task_pml4(p2);
        if (p1 > 0 && p2 > 0 && cr3_1 != 0 && cr3_2 != 0 && cr3_1 != cr3_2) {
            serial_print("[OK] CR3 isolation verified: pid");
            serial_print_dec((uint64_t)p1);
            serial_print("=");
            serial_print_hex(cr3_1);
            serial_print(" != pid");
            serial_print_dec((uint64_t)p2);
            serial_print("=");
            serial_print_hex(cr3_2);
            serial_print("\n");
        }
        while (sched_is_task_alive(p1) || sched_is_task_alive(p2)) {
            task_sleep(1);
        }
    }
    shell_execute("exec /bin/nyxcat.elf");
    shell_execute("test-net-privacy");

#if NYX_AUTO_GUI
    serial_print("[OK] Entering Obsidian Glass 2.0 desktop (ESC or CLI returns)...\n");
    wm_run();
#endif

    fb_print("\n  ");
    fb_set_colors(NYX_COLOR_MUTED, NYX_COLOR_OBSIDIAN);
    fb_print("Type 'gui' for Obsidian Glass desktop, or 'help' for CLI commands.\n\n");
    keyboard_print_prompt();

    char cmd_buf[128];
    for (;;) {
        if (keyboard_poll_line(cmd_buf, sizeof(cmd_buf))) {
            shell_execute(cmd_buf);
            keyboard_print_prompt();
        }
        __asm__ volatile ("hlt");
    }
}
