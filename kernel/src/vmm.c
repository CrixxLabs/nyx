#include "vmm.h"
#include "pmm.h"

#define VMM_SELFTEST_VIRT  0xffffffff90000000ULL
#define VMM_SELFTEST_MAGIC 0x4E59585F564D4D21ULL /* "NYX_VMM!" */

static uint64_t g_kernel_pml4 = 0;
static uint64_t g_hhdm_offset = 0;

static inline uint64_t read_cr3(void) {
    uint64_t cr3;
    __asm__ volatile ("movq %%cr3, %0" : "=r"(cr3));
    return cr3;
}

static inline void write_cr3(uint64_t pml4_phys) {
    __asm__ volatile ("movq %0, %%cr3" : : "r"(pml4_phys & VMM_ADDR_MASK) : "memory");
}

static inline void invlpg(uint64_t virt) {
    __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
}

static inline uint64_t *phys_to_table(uint64_t phys) {
    return (uint64_t *)((phys & VMM_ADDR_MASK) + g_hhdm_offset);
}

static inline uint64_t pml4_index(uint64_t virt) { return (virt >> 39) & 0x1FFULL; }
static inline uint64_t pdpt_index(uint64_t virt) { return (virt >> 30) & 0x1FFULL; }
static inline uint64_t pd_index(uint64_t virt)   { return (virt >> 21) & 0x1FFULL; }
static inline uint64_t pt_index(uint64_t virt)   { return (virt >> 12) & 0x1FFULL; }

static uint64_t *get_or_create_table(uint64_t *parent, uint64_t idx, uint64_t user_flag) {
    uint64_t entry = parent[idx];
    if (entry & VMM_FLAG_PRESENT) {
        if (entry & VMM_FLAG_HUGE) {
            return NULL;
        }
        if (user_flag && !(entry & VMM_FLAG_USER)) {
            parent[idx] = entry | VMM_FLAG_USER;
        }
        return phys_to_table(entry);
    }

    void *new_phys = pmm_alloc_page();
    if (!new_phys) {
        return NULL;
    }

    uint64_t flags = VMM_FLAG_PRESENT | VMM_FLAG_WRITE | user_flag;
    parent[idx] = ((uint64_t)new_phys & VMM_ADDR_MASK) | flags;
    return phys_to_table((uint64_t)new_phys);
}

int vmm_map_page(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags) {
    if (pml4_phys == 0 || g_hhdm_offset == 0) {
        return -1;
    }

    uint64_t v = virt & VMM_ADDR_MASK;
    uint64_t p = phys & VMM_ADDR_MASK;
    uint64_t user_flag = flags & VMM_FLAG_USER;

    uint64_t *pml4 = phys_to_table(pml4_phys);
    uint64_t *pdpt = get_or_create_table(pml4, pml4_index(v), user_flag);
    if (!pdpt) return -1;

    uint64_t *pd = get_or_create_table(pdpt, pdpt_index(v), user_flag);
    if (!pd) return -1;

    uint64_t *pt = get_or_create_table(pd, pd_index(v), user_flag);
    if (!pt) return -1;

    pt[pt_index(v)] = p | (flags & ~VMM_FLAG_HUGE) | VMM_FLAG_PRESENT;
    if ((read_cr3() & VMM_ADDR_MASK) == (pml4_phys & VMM_ADDR_MASK)) {
        invlpg(v);
    }
    return 0;
}

int vmm_unmap_page(uint64_t pml4_phys, uint64_t virt) {
    if (pml4_phys == 0 || g_hhdm_offset == 0) {
        return -1;
    }

    uint64_t v = virt & VMM_ADDR_MASK;

    uint64_t *pml4 = phys_to_table(pml4_phys);
    uint64_t pml4e = pml4[pml4_index(v)];
    if (!(pml4e & VMM_FLAG_PRESENT)) return -1;

    uint64_t *pdpt = phys_to_table(pml4e);
    uint64_t pdpte = pdpt[pdpt_index(v)];
    if (!(pdpte & VMM_FLAG_PRESENT) || (pdpte & VMM_FLAG_HUGE)) return -1;

    uint64_t *pd = phys_to_table(pdpte);
    uint64_t pde = pd[pd_index(v)];
    if (!(pde & VMM_FLAG_PRESENT) || (pde & VMM_FLAG_HUGE)) return -1;

    uint64_t *pt = phys_to_table(pde);
    uint64_t idx = pt_index(v);
    if (!(pt[idx] & VMM_FLAG_PRESENT)) return -1;

    pt[idx] = 0;
    if ((read_cr3() & VMM_ADDR_MASK) == (pml4_phys & VMM_ADDR_MASK)) {
        invlpg(v);
    }
    return 0;
}

uint64_t vmm_virt_to_phys(uint64_t pml4_phys, uint64_t virt) {
    if (pml4_phys == 0 || g_hhdm_offset == 0) return 0;

    uint64_t *pml4 = phys_to_table(pml4_phys);
    uint64_t pml4e = pml4[pml4_index(virt)];
    if (!(pml4e & VMM_FLAG_PRESENT)) return 0;

    uint64_t *pdpt = phys_to_table(pml4e);
    uint64_t pdpte = pdpt[pdpt_index(virt)];
    if (!(pdpte & VMM_FLAG_PRESENT)) return 0;
    if (pdpte & VMM_FLAG_HUGE) {
        return (pdpte & 0x000FFFFFC0000000ULL) | (virt & 0x3FFFFFFFULL);
    }

    uint64_t *pd = phys_to_table(pdpte);
    uint64_t pde = pd[pd_index(virt)];
    if (!(pde & VMM_FLAG_PRESENT)) return 0;
    if (pde & VMM_FLAG_HUGE) {
        return (pde & 0x000FFFFFFFE00000ULL) | (virt & 0x1FFFFFULL);
    }

    uint64_t *pt = phys_to_table(pde);
    uint64_t pte = pt[pt_index(virt)];
    if (!(pte & VMM_FLAG_PRESENT)) return 0;

    return (pte & VMM_ADDR_MASK) | (virt & 0xFFFULL);
}

uint64_t vmm_create_user_pml4(void) {
    if (g_kernel_pml4 == 0 || g_hhdm_offset == 0) {
        return 0;
    }

    void *new_phys = pmm_alloc_page(); /* Zeroed: lower-half 0..255 completely empty */
    if (!new_phys) {
        return 0;
    }

    uint64_t *dst = phys_to_table((uint64_t)new_phys);
    uint64_t *src = phys_to_table(g_kernel_pml4);

    /* Share higher-half kernel mappings (indices 256..511) */
    for (int i = 256; i < 512; i++) {
        dst[i] = src[i];
    }

    return (uint64_t)new_phys;
}

void vmm_destroy_user_pml4(uint64_t pml4_phys) {
    if (pml4_phys == 0 || pml4_phys == g_kernel_pml4 || g_hhdm_offset == 0) {
        return;
    }

    /* Safety: never free the currently active CR3 */
    if ((read_cr3() & VMM_ADDR_MASK) == (pml4_phys & VMM_ADDR_MASK)) {
        write_cr3(g_kernel_pml4);
    }

    uint64_t *pml4 = phys_to_table(pml4_phys);

    /* Recursively free lower-half intermediate tables (indices 0..255 only).
     * Leaf user frames are freed by the task manager via user_maps[]. */
    for (int i = 0; i < 256; i++) {
        uint64_t pml4e = pml4[i];
        if (!(pml4e & VMM_FLAG_PRESENT)) continue;

        uint64_t *pdpt = phys_to_table(pml4e);
        for (int j = 0; j < 512; j++) {
            uint64_t pdpte = pdpt[j];
            if (!(pdpte & VMM_FLAG_PRESENT) || (pdpte & VMM_FLAG_HUGE)) continue;

            uint64_t *pd = phys_to_table(pdpte);
            for (int k = 0; k < 512; k++) {
                uint64_t pde = pd[k];
                if (!(pde & VMM_FLAG_PRESENT) || (pde & VMM_FLAG_HUGE)) continue;
                pmm_free_page((void *)(pde & VMM_ADDR_MASK));
            }
            pmm_free_page((void *)(pdpte & VMM_ADDR_MASK));
        }
        pmm_free_page((void *)(pml4e & VMM_ADDR_MASK));
    }

    pmm_free_page((void *)(pml4_phys & VMM_ADDR_MASK));
}

void vmm_switch_pml4(uint64_t pml4_phys) {
    if (pml4_phys != 0) {
        write_cr3(pml4_phys);
    }
}

uint64_t vmm_get_kernel_pml4(void) {
    return g_kernel_pml4;
}

int vmm_init(uint64_t hhdm_offset) {
    g_hhdm_offset = hhdm_offset;
    g_kernel_pml4 = read_cr3() & VMM_ADDR_MASK;

    if (g_kernel_pml4 == 0 || g_hhdm_offset == 0) {
        return -1;
    }

    if (vmm_virt_to_phys(g_kernel_pml4, VMM_SELFTEST_VIRT) != 0) {
        return -1;
    }

    void *test_phys_ptr = pmm_alloc_page();
    if (!test_phys_ptr) return -1;
    uint64_t test_phys = (uint64_t)test_phys_ptr;

    if (vmm_map_page(g_kernel_pml4, VMM_SELFTEST_VIRT, test_phys,
                     VMM_FLAG_PRESENT | VMM_FLAG_WRITE) != 0) {
        pmm_free_page(test_phys_ptr);
        return -1;
    }

    volatile uint64_t *mapped = (volatile uint64_t *)VMM_SELFTEST_VIRT;
    *mapped = VMM_SELFTEST_MAGIC;
    int data_ok  = (*mapped == VMM_SELFTEST_MAGIC);
    int v2p_ok   = (vmm_virt_to_phys(g_kernel_pml4, VMM_SELFTEST_VIRT) == test_phys);
    int unmap_ok = (vmm_unmap_page(g_kernel_pml4, VMM_SELFTEST_VIRT) == 0);
    int gone_ok  = (vmm_virt_to_phys(g_kernel_pml4, VMM_SELFTEST_VIRT) == 0);

    pmm_free_page(test_phys_ptr);
    return (data_ok && v2p_ok && unmap_ok && gone_ok) ? 0 : -1;
}
