#include "hw_probe.h"
#include "pci.h"

extern void *memset(void *s, int c, size_t n);

static hw_info_t g_info;

static inline void cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d) {
    __asm__ volatile ("cpuid"
                      : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d)
                      : "a"(leaf), "c"(0));
}

static void put_u32_str(char *dst, uint32_t val) {
    dst[0] = (char)(val & 0xFF);
    dst[1] = (char)((val >> 8) & 0xFF);
    dst[2] = (char)((val >> 16) & 0xFF);
    dst[3] = (char)((val >> 24) & 0xFF);
}

void hw_probe_init(void) {
    memset(&g_info, 0, sizeof(g_info));
    g_info.logical_cpus = 1;

    uint32_t max_leaf = 0, b = 0, c = 0, d = 0;
    cpuid(0, &max_leaf, &b, &c, &d);
    put_u32_str(g_info.vendor + 0, b);
    put_u32_str(g_info.vendor + 4, d);
    put_u32_str(g_info.vendor + 8, c);
    g_info.vendor[12] = '\0';

    if (max_leaf >= 1) {
        uint32_t a1 = 0, b1 = 0, c1 = 0, d1 = 0;
        cpuid(1, &a1, &b1, &c1, &d1);
        g_info.has_sse  = (d1 & (1U << 25)) ? 1 : 0;
        g_info.has_sse2 = (d1 & (1U << 26)) ? 1 : 0;
        g_info.has_avx  = (c1 & (1U << 28)) ? 1 : 0;
        uint32_t lp = (b1 >> 16) & 0xFF;
        if (lp > 0) g_info.logical_cpus = lp;
    }

    uint32_t max_ext = 0;
    cpuid(0x80000000U, &max_ext, &b, &c, &d);
    if (max_ext >= 0x80000001U) {
        uint32_t ae = 0, be = 0, ce = 0, de = 0;
        cpuid(0x80000001U, &ae, &be, &ce, &de);
        g_info.has_lm = (de & (1U << 29)) ? 1 : 0;
    }

    if (max_ext >= 0x80000004U) {
        for (uint32_t i = 0; i < 3; i++) {
            uint32_t ra = 0, rb = 0, rc = 0, rd = 0;
            cpuid(0x80000002U + i, &ra, &rb, &rc, &rd);
            put_u32_str(g_info.brand + i * 16 + 0,  ra);
            put_u32_str(g_info.brand + i * 16 + 4,  rb);
            put_u32_str(g_info.brand + i * 16 + 8,  rc);
            put_u32_str(g_info.brand + i * 16 + 12, rd);
        }
        g_info.brand[48] = '\0';
        /* Trim leading spaces */
        int start = 0;
        while (g_info.brand[start] == ' ') start++;
        if (start > 0) {
            int k = 0;
            while (g_info.brand[start + k] != '\0') {
                g_info.brand[k] = g_info.brand[start + k];
                k++;
            }
            g_info.brand[k] = '\0';
        }
    } else {
        const char *fb = "x86_64 Processor";
        int k = 0;
        while (fb[k]) { g_info.brand[k] = fb[k]; k++; }
        g_info.brand[k] = '\0';
    }

    size_t count = pci_get_device_count();
    for (size_t i = 0; i < count; i++) {
        const pci_device_t *dev = pci_get_device(i);
        if (!dev) continue;
        if (dev->class_code == 0x01 && dev->subclass == 0x06) g_info.pci_ahci_count++;
        if (dev->class_code == 0x01 && dev->subclass == 0x08) g_info.pci_nvme_count++;
        if (dev->class_code == 0x0C && dev->subclass == 0x03) g_info.pci_xhci_count++;
        if (dev->class_code == 0x04)                          g_info.pci_audio_count++;
    }
}

const hw_info_t *hw_probe_get_info(void) {
    return &g_info;
}
