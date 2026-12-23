#ifndef NYX_VMM_H
#define NYX_VMM_H

#include <stdint.h>

/* x86_64 page table entry flags */
#define VMM_FLAG_PRESENT    (1ULL << 0)
#define VMM_FLAG_WRITE      (1ULL << 1)
#define VMM_FLAG_USER       (1ULL << 2)
#define VMM_FLAG_WRITETHR   (1ULL << 3)
#define VMM_FLAG_NOCACHE    (1ULL << 4)
#define VMM_FLAG_HUGE       (1ULL << 7)
#define VMM_FLAG_NX         (1ULL << 63)

#define VMM_ADDR_MASK       0x000FFFFFFFFFF000ULL

int vmm_init(uint64_t hhdm_offset);

int vmm_map_page(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags);
int vmm_unmap_page(uint64_t pml4_phys, uint64_t virt);
uint64_t vmm_virt_to_phys(uint64_t pml4_phys, uint64_t virt);

/* Per-process address space isolation (clones higher-half 256..511, clears 0..255). */
uint64_t vmm_create_user_pml4(void);
void vmm_destroy_user_pml4(uint64_t pml4_phys);
void vmm_switch_pml4(uint64_t pml4_phys);

uint64_t vmm_get_kernel_pml4(void);

#endif /* NYX_VMM_H */
