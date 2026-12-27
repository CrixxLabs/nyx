#include "hardening.h"
#include "vmm.h"
#include "pmm.h"
#include "sched.h"
#include "serial.h"

#define MSR_EFER  0xC0000080U
#define EFER_NXE  (1ULL << 11)

#define CR0_WP    (1ULL << 16)
#define CR4_UMIP  (1ULL << 11)
#define CR4_SMEP  (1ULL << 20)
#define CR4_SMAP  (1ULL << 21)

extern char __text_start[];
extern char __text_end[];

static int g_has_wp   = 0;
static int g_has_nx   = 0;
static int g_has_smep = 0;
static int g_has_smap = 0;
static int g_has_umip = 0;

static inline void cpuid(uint32_t leaf, uint32_t subleaf,
                         uint32_t *eax, uint32_t *ebx, uint32_t *ecx, uint32_t *edx) {
    __asm__ volatile ("cpuid"
                      : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
                      : "a"(leaf), "c"(subleaf));
}

static inline uint64_t read_cr0(void) {
    uint64_t v;
    __asm__ volatile ("movq %%cr0, %0" : "=r"(v));
    return v;
}

static inline void write_cr0(uint64_t v) {
    __asm__ volatile ("movq %0, %%cr0" : : "r"(v) : "memory");
}

static inline uint64_t read_cr4(void) {
    uint64_t v;
    __asm__ volatile ("movq %%cr4, %0" : "=r"(v));
    return v;
}

static inline void write_cr4(uint64_t v) {
    __asm__ volatile ("movq %0, %%cr4" : : "r"(v) : "memory");
}

static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(uint32_t msr, uint64_t value) {
    uint32_t lo = (uint32_t)(value & 0xFFFFFFFFULL);
    uint32_t hi = (uint32_t)(value >> 32);
    __asm__ volatile ("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}

static inline void stac(void) {
    if (g_has_smap) {
        __asm__ volatile (".byte 0x0f, 0x01, 0xcb" : : : "memory"); /* stac */
    }
}

static inline void clac(void) {
    if (g_has_smap) {
        __asm__ volatile (".byte 0x0f, 0x01, 0xca" : : : "memory"); /* clac */
    }
}

void hardening_init(void) {
    uint32_t eax, ebx, ecx, edx;

    /* 1. Enable CR0.WP (ring 0 honors read-only pages) */
    uint64_t cr0 = read_cr0();
    cr0 |= CR0_WP;
    write_cr0(cr0);
    g_has_wp = ((read_cr0() & CR0_WP) != 0);

    /* 2. Query extended CPUID for NX support */
    cpuid(0x80000000U, 0, &eax, &ebx, &ecx, &edx);
    if (eax >= 0x80000001U) {
        cpuid(0x80000001U, 0, &eax, &ebx, &ecx, &edx);
        if (edx & (1U << 20)) {
            uint64_t efer = rdmsr(MSR_EFER);
            wrmsr(MSR_EFER, efer | EFER_NXE);
            g_has_nx = ((rdmsr(MSR_EFER) & EFER_NXE) != 0);
        }
    }

    /* 3. CPUID-gated CR4 protections: SMEP, SMAP, UMIP */
    cpuid(0, 0, &eax, &ebx, &ecx, &edx);
    if (eax >= 7) {
        cpuid(7, 0, &eax, &ebx, &ecx, &edx);
        uint64_t cr4 = read_cr4();
        if (ebx & (1U << 7)) {
            cr4 |= CR4_SMEP;
            g_has_smep = 1;
        }
        if (ebx & (1U << 20)) {
            cr4 |= CR4_SMAP;
            g_has_smap = 1;
        }
        if (ecx & (1U << 2)) {
            cr4 |= CR4_UMIP;
            g_has_umip = 1;
        }
        write_cr4(cr4);
        /* Verify hardware accepted bits */
        uint64_t verify = read_cr4();
        g_has_smep = ((verify & CR4_SMEP) != 0);
        g_has_smap = ((verify & CR4_SMAP) != 0);
        g_has_umip = ((verify & CR4_UMIP) != 0);
    }
}

int hardening_has_wp(void)   { return g_has_wp; }
int hardening_has_nx(void)   { return g_has_nx; }
int hardening_has_smep(void) { return g_has_smep; }
int hardening_has_smap(void) { return g_has_smap; }
int hardening_has_umip(void) { return g_has_umip; }

void hardening_log_status(void) {
    serial_print("[OK] hardening: WP=");
    serial_print_dec((uint64_t)g_has_wp);
    serial_print(" NX=");
    serial_print_dec((uint64_t)g_has_nx);
    serial_print(" SMEP=");
    serial_print_dec((uint64_t)g_has_smep);
    serial_print(" SMAP=");
    serial_print_dec((uint64_t)g_has_smap);
    serial_print(" UMIP=");
    serial_print_dec((uint64_t)g_has_umip);
    serial_print(" FMASK=");
    serial_print_hex(HARDENING_FMASK);
    serial_print("\n");
}

static uint64_t sign_extend_48(uint64_t v) {
    if (v & (1ULL << 47)) {
        return v | 0xFFFF000000000000ULL;
    }
    return v;
}

int hardening_audit_wx(uint64_t pml4_phys, uint64_t *out_user_wx, uint64_t *out_ktext_wx) {
    uint64_t hhdm = pmm_get_hhdm_offset();
    if (pml4_phys == 0 || hhdm == 0) {
        return -1;
    }

    uint64_t user_wx  = 0;
    uint64_t ktext_wx = 0;
    uint64_t kt_start = (uint64_t)__text_start;
    uint64_t kt_end   = (uint64_t)__text_end;

    uint64_t *pml4 = (uint64_t *)((pml4_phys & VMM_ADDR_MASK) + hhdm);

    for (uint64_t i = 0; i < 512; i++) {
        uint64_t pml4e = pml4[i];
        if (!(pml4e & VMM_FLAG_PRESENT)) continue;
        int is_user_half = (i < 256);

        uint64_t *pdpt = (uint64_t *)((pml4e & VMM_ADDR_MASK) + hhdm);
        for (uint64_t j = 0; j < 512; j++) {
            uint64_t pdpte = pdpt[j];
            if (!(pdpte & VMM_FLAG_PRESENT)) continue;
            if (pdpte & VMM_FLAG_HUGE) {
                uint64_t va = sign_extend_48((i << 39) | (j << 30));
                uint64_t va_end = va + (1ULL << 30);
                int writable = ((pdpte & VMM_FLAG_WRITE) != 0);
                int exec     = g_has_nx ? ((pdpte & VMM_FLAG_NX) == 0) : 1;
                if (writable && exec) {
                    if (is_user_half && (pdpte & VMM_FLAG_USER)) user_wx++;
                    if (!is_user_half && va < kt_end && va_end > kt_start) ktext_wx++;
                }
                continue;
            }

            uint64_t *pd = (uint64_t *)((pdpte & VMM_ADDR_MASK) + hhdm);
            for (uint64_t k = 0; k < 512; k++) {
                uint64_t pde = pd[k];
                if (!(pde & VMM_FLAG_PRESENT)) continue;
                if (pde & VMM_FLAG_HUGE) {
                    uint64_t va = sign_extend_48((i << 39) | (j << 30) | (k << 21));
                    uint64_t va_end = va + (1ULL << 21);
                    int writable = ((pde & VMM_FLAG_WRITE) != 0);
                    int exec     = g_has_nx ? ((pde & VMM_FLAG_NX) == 0) : 1;
                    if (writable && exec) {
                        if (is_user_half && (pde & VMM_FLAG_USER)) user_wx++;
                        if (!is_user_half && va < kt_end && va_end > kt_start) ktext_wx++;
                    }
                    continue;
                }

                uint64_t *pt = (uint64_t *)((pde & VMM_ADDR_MASK) + hhdm);
                for (uint64_t l = 0; l < 512; l++) {
                    uint64_t pte = pt[l];
                    if (!(pte & VMM_FLAG_PRESENT)) continue;
                    uint64_t va = sign_extend_48((i << 39) | (j << 30) | (k << 21) | (l << 12));
                    int writable = ((pte & VMM_FLAG_WRITE) != 0);
                    int exec     = g_has_nx ? ((pte & VMM_FLAG_NX) == 0) : 1;
                    if (writable && exec) {
                        if (is_user_half && (pte & VMM_FLAG_USER)) user_wx++;
                        if (!is_user_half && va >= kt_start && va < kt_end) ktext_wx++;
                    }
                }
            }
        }
    }

    if (out_user_wx)  *out_user_wx  = user_wx;
    if (out_ktext_wx) *out_ktext_wx = ktext_wx;
    return (user_wx == 0 && ktext_wx == 0) ? 0 : -1;
}

int hardening_is_canonical_user_rip(uint64_t rip) {
    return (rip != 0 && rip < HARDENING_USER_LIMIT);
}

static int verify_user_range_mapped(uint64_t uaddr, size_t len, int need_write) {
    if (uaddr == 0 || len == 0) return 0;
    uint64_t end = uaddr + (uint64_t)len;
    if (end < uaddr || end > HARDENING_USER_LIMIT) return 0;

    const task_t *self = sched_get_current_task();
    uint64_t pml4 = (self && self->pml4_phys) ? self->pml4_phys : vmm_get_kernel_pml4();
    if (pml4 == 0) return 0;

    uint64_t hhdm = pmm_get_hhdm_offset();
    uint64_t page = uaddr & ~(PAGE_SIZE - 1);
    uint64_t last = (end - 1) & ~(PAGE_SIZE - 1);

    for (; page <= last; page += PAGE_SIZE) {
        uint64_t *ptbl = (uint64_t *)((pml4 & VMM_ADDR_MASK) + hhdm);
        uint64_t e4 = ptbl[(page >> 39) & 0x1FFULL];
        if (!(e4 & VMM_FLAG_PRESENT) || !(e4 & VMM_FLAG_USER)) return 0;

        uint64_t *pdpt = (uint64_t *)((e4 & VMM_ADDR_MASK) + hhdm);
        uint64_t e3 = pdpt[(page >> 30) & 0x1FFULL];
        if (!(e3 & VMM_FLAG_PRESENT) || !(e3 & VMM_FLAG_USER)) return 0;
        if (e3 & VMM_FLAG_HUGE) {
            if (need_write && !(e3 & VMM_FLAG_WRITE)) return 0;
            continue;
        }

        uint64_t *pd = (uint64_t *)((e3 & VMM_ADDR_MASK) + hhdm);
        uint64_t e2 = pd[(page >> 21) & 0x1FFULL];
        if (!(e2 & VMM_FLAG_PRESENT) || !(e2 & VMM_FLAG_USER)) return 0;
        if (e2 & VMM_FLAG_HUGE) {
            if (need_write && !(e2 & VMM_FLAG_WRITE)) return 0;
            continue;
        }

        uint64_t *pt = (uint64_t *)((e2 & VMM_ADDR_MASK) + hhdm);
        uint64_t e1 = pt[(page >> 12) & 0x1FFULL];
        if (!(e1 & VMM_FLAG_PRESENT) || !(e1 & VMM_FLAG_USER)) return 0;
        if (need_write && !(e1 & VMM_FLAG_WRITE)) return 0;
    }

    return 1;
}

int copy_from_user(void *kdst, uint64_t uaddr, size_t len) {
    if (!kdst || len == 0) return -1;
    if (!verify_user_range_mapped(uaddr, len, 0)) return -1;

    uint8_t *dst = (uint8_t *)kdst;
    const uint8_t *src = (const uint8_t *)uaddr;
    stac();
    for (size_t i = 0; i < len; i++) {
        dst[i] = src[i];
    }
    clac();
    return 0;
}

int copy_to_user(uint64_t uaddr, const void *ksrc, size_t len) {
    if (!ksrc || len == 0) return -1;
    if (!verify_user_range_mapped(uaddr, len, 1)) return -1;

    uint8_t *dst = (uint8_t *)uaddr;
    const uint8_t *src = (const uint8_t *)ksrc;
    stac();
    for (size_t i = 0; i < len; i++) {
        dst[i] = src[i];
    }
    clac();
    return 0;
}

int copy_cstr_from_user(char *kdst, size_t max_len, uint64_t uaddr) {
    if (!kdst || max_len == 0 || uaddr == 0 || uaddr >= HARDENING_USER_LIMIT) {
        return -1;
    }

    for (size_t i = 0; i < max_len; i++) {
        uint64_t cur = uaddr + (uint64_t)i;
        if (cur >= HARDENING_USER_LIMIT) return -1;
        if (i == 0 || (cur & (PAGE_SIZE - 1)) == 0) {
            if (!verify_user_range_mapped(cur, 1, 0)) return -1;
        }
        char ch;
        stac();
        ch = *(const char *)cur;
        clac();
        kdst[i] = ch;
        if (ch == '\0') {
            return (int)i;
        }
    }
    kdst[max_len - 1] = '\0';
    return -1;
}

#define MSR_IA32_PAT 0x277U

static const char *pat_type_name(uint8_t t) {
    switch (t & 7U) {
        case 0: return "UC";
        case 1: return "WC";
        case 4: return "WT";
        case 5: return "WP";
        case 6: return "WB";
        case 7: return "UC-";
        default: return "RSV";
    }
}

static uint64_t *lookup_leaf_pte(uint64_t pml4_phys, uint64_t virt, int *out_is_huge) {
    uint64_t hhdm = pmm_get_hhdm_offset();
    if (pml4_phys == 0 || hhdm == 0) return NULL;
    uint64_t *pml4 = (uint64_t *)((pml4_phys & VMM_ADDR_MASK) + hhdm);
    uint64_t e4 = pml4[(virt >> 39) & 0x1FFULL];
    if (!(e4 & VMM_FLAG_PRESENT)) return NULL;

    uint64_t *pdpt = (uint64_t *)((e4 & VMM_ADDR_MASK) + hhdm);
    uint64_t e3 = pdpt[(virt >> 30) & 0x1FFULL];
    if (!(e3 & VMM_FLAG_PRESENT)) return NULL;
    if (e3 & VMM_FLAG_HUGE) { if (out_is_huge) *out_is_huge = 2; return &pdpt[(virt >> 30) & 0x1FFULL]; }

    uint64_t *pd = (uint64_t *)((e3 & VMM_ADDR_MASK) + hhdm);
    uint64_t e2 = pd[(virt >> 21) & 0x1FFULL];
    if (!(e2 & VMM_FLAG_PRESENT)) return NULL;
    if (e2 & VMM_FLAG_HUGE) { if (out_is_huge) *out_is_huge = 1; return &pd[(virt >> 21) & 0x1FFULL]; }

    uint64_t *pt = (uint64_t *)((e2 & VMM_ADDR_MASK) + hhdm);
    if (!(pt[(virt >> 12) & 0x1FFULL] & VMM_FLAG_PRESENT)) return NULL;
    if (out_is_huge) *out_is_huge = 0;
    return &pt[(virt >> 12) & 0x1FFULL];
}

void hardening_fb_wc_audit(uint64_t fb_virt, uint64_t fb_bytes) {
    uint64_t pml4 = vmm_get_kernel_pml4();
    if (fb_virt == 0 || fb_bytes == 0 || pml4 == 0) return;

    uint64_t pat = rdmsr(MSR_IA32_PAT);
    int huge = 0;
    uint64_t *pte = lookup_leaf_pte(pml4, fb_virt, &huge);
    if (!pte) {
        serial_print("[WARN] FB WC/PAT audit: leaf PTE not found for ");
        serial_print_hex(fb_virt);
        serial_print("\n");
        return;
    }

    uint64_t entry = *pte;
    uint32_t pwt = (entry & (1ULL << 3)) ? 1U : 0U;
    uint32_t pcd = (entry & (1ULL << 4)) ? 1U : 0U;
    uint32_t pat_bit = (huge > 0) ? ((entry & (1ULL << 12)) ? 1U : 0U)
                                  : ((entry & (1ULL << 7))  ? 1U : 0U);
    uint32_t pat_idx = (pat_bit << 2) | (pcd << 1) | pwt;
    uint8_t  memtype = (uint8_t)((pat >> (pat_idx * 8)) & 0xFFULL);

    serial_print("[OK] FB PAT=");
    serial_print_hex(pat);
    serial_print(" leaf=");
    serial_print(huge == 2 ? "1G" : (huge == 1 ? "2M" : "4K"));
    serial_print(" pte=");
    serial_print_hex(entry);
    serial_print(" type=");
    serial_print(pat_type_name(memtype));

    /* Ensure PA1 (index 1: PWT=1, PCD=0, PAT=0) is WC (0x01) and apply if framebuffer is not already WC */
    if (memtype != 1U) {
        uint64_t new_pat = (pat & ~(0xFFULL << 8)) | (0x01ULL << 8);
        wrmsr(MSR_IA32_PAT, new_pat);

        uint64_t step = (huge == 2) ? (1ULL << 30) : ((huge == 1) ? (1ULL << 21) : PAGE_SIZE);
        uint64_t end  = fb_virt + fb_bytes;
        for (uint64_t va = fb_virt & ~(step - 1); va < end; va += step) {
            int h2 = 0;
            uint64_t *p = lookup_leaf_pte(pml4, va, &h2);
            if (!p) continue;
            uint64_t e = *p;
            e |= (1ULL << 3);   /* PWT=1 */
            e &= ~(1ULL << 4);  /* PCD=0 */
            if (h2 > 0) e &= ~(1ULL << 12);
            else        e &= ~(1ULL << 7);
            *p = e;
            __asm__ volatile ("invlpg (%0)" : : "r"(va) : "memory");
        }
        serial_print(" -> enabled WC (PA1=0x01, PWT=1, PCD=0)");
    } else {
        serial_print(" (already WC)");
    }
    serial_print("\n");
}
