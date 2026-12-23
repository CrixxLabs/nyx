#ifndef NYX_PMM_H
#define NYX_PMM_H

#include <stdint.h>
#include <stddef.h>
#include "limine.h"

#define PAGE_SIZE 4096ULL

void pmm_init(struct limine_memmap_response *memmap, uint64_t hhdm_offset);

/* Returns a zeroed 4 KiB physical page address (or NULL if out of memory). */
void *pmm_alloc_page(void);

/* Allocates `count` contiguous 4 KiB physical pages (zeroed), or NULL on failure. */
void *pmm_alloc_pages(size_t count);

/* Frees a single 4 KiB physical page previously allocated by pmm_alloc_page(s). */
void pmm_free_page(void *phys_addr);

uint64_t pmm_get_free_bytes(void);
uint64_t pmm_get_used_bytes(void);
uint64_t pmm_get_total_bytes(void);
uint64_t pmm_get_hhdm_offset(void);

#endif /* NYX_PMM_H */
