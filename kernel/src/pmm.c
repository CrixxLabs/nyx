#include "pmm.h"
#include "crypto.h"

extern void *memset(void *s, int c, size_t n);

static uint8_t  *g_bitmap       = NULL;
static uint64_t  g_bitmap_bytes = 0;
static uint64_t  g_total_pages  = 0; /* Number of addressable 4 KiB frames in bitmap */
static uint64_t  g_usable_pages = 0; /* Total usable pages reported by Limine */
static uint64_t  g_free_pages   = 0;
static uint64_t  g_last_index   = 1; /* Skip frame 0 (NULL physical address) */
static uint64_t  g_hhdm_offset  = 0;

static inline uint64_t align_up(uint64_t value, uint64_t align) {
    return (value + align - 1) & ~(align - 1);
}

static inline uint64_t align_down(uint64_t value, uint64_t align) {
    return value & ~(align - 1);
}

static inline void bitmap_set(uint64_t page) {
    g_bitmap[page / 8] |= (uint8_t)(1u << (page % 8));
}

static inline void bitmap_clear(uint64_t page) {
    g_bitmap[page / 8] &= (uint8_t)~(1u << (page % 8));
}

static inline int bitmap_test(uint64_t page) {
    return (g_bitmap[page / 8] >> (page % 8)) & 1u;
}

static void mark_range_free(uint64_t base, uint64_t length) {
    uint64_t start = align_up(base, PAGE_SIZE);
    uint64_t end   = align_down(base + length, PAGE_SIZE);
    if (end <= start) {
        return;
    }

    uint64_t first_page = start / PAGE_SIZE;
    uint64_t last_page  = end / PAGE_SIZE;
    if (last_page > g_total_pages) {
        last_page = g_total_pages;
    }

    for (uint64_t p = first_page; p < last_page; p++) {
        if (bitmap_test(p)) {
            bitmap_clear(p);
            g_free_pages++;
            g_usable_pages++;
        }
    }
}

static void mark_range_used(uint64_t base, uint64_t length) {
    uint64_t start = align_down(base, PAGE_SIZE);
    uint64_t end   = align_up(base + length, PAGE_SIZE);
    if (end <= start) {
        return;
    }

    uint64_t first_page = start / PAGE_SIZE;
    uint64_t last_page  = end / PAGE_SIZE;
    if (last_page > g_total_pages) {
        last_page = g_total_pages;
    }

    for (uint64_t p = first_page; p < last_page; p++) {
        if (!bitmap_test(p)) {
            bitmap_set(p);
            g_free_pages--;
        }
    }
}

void pmm_init(struct limine_memmap_response *memmap, uint64_t hhdm_offset) {
    g_hhdm_offset  = hhdm_offset;
    g_bitmap       = NULL;
    g_bitmap_bytes = 0;
    g_total_pages  = 0;
    g_usable_pages = 0;
    g_free_pages   = 0;
    g_last_index   = 1;

    if (!memmap || memmap->entry_count == 0) {
        return;
    }

    /* 1. Find the highest usable physical address */
    uint64_t highest_addr = 0;
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *entry = memmap->entries[i];
        if (entry && entry->type == LIMINE_MEMMAP_USABLE) {
            uint64_t top = entry->base + entry->length;
            if (top > highest_addr) {
                highest_addr = top;
            }
        }
    }

    g_total_pages  = align_up(highest_addr, PAGE_SIZE) / PAGE_SIZE;
    g_bitmap_bytes = (g_total_pages + 7) / 8;
    uint64_t bitmap_span = align_up(g_bitmap_bytes, PAGE_SIZE);

    /* 2. Place bitmap in the first usable region large enough (skipping frame 0) */
    uint64_t bitmap_phys = 0;
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *entry = memmap->entries[i];
        if (!entry || entry->type != LIMINE_MEMMAP_USABLE) {
            continue;
        }
        uint64_t start = align_up(entry->base, PAGE_SIZE);
        uint64_t end   = align_down(entry->base + entry->length, PAGE_SIZE);
        if (start == 0) {
            start = PAGE_SIZE;
        }
        if (end > start && (end - start) >= bitmap_span) {
            bitmap_phys = start;
            break;
        }
    }

    if (bitmap_phys == 0) {
        g_total_pages = 0;
        return;
    }

    g_bitmap = (uint8_t *)(bitmap_phys + g_hhdm_offset);

    /* 3. Start fail-safe: mark all frames used */
    memset(g_bitmap, 0xFF, g_bitmap_bytes);

    /* 4. Free all usable regions reported by Limine */
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *entry = memmap->entries[i];
        if (entry && entry->type == LIMINE_MEMMAP_USABLE) {
            mark_range_free(entry->base, entry->length);
        }
    }

    /* 5. Always reserve frame 0 and the frames holding the bitmap itself */
    mark_range_used(0, PAGE_SIZE);
    mark_range_used(bitmap_phys, bitmap_span);
}

static uint64_t find_contiguous_frames(size_t count, uint64_t start_page) {
    uint64_t run = 0;
    uint64_t run_start = start_page;

    for (uint64_t p = start_page; p < g_total_pages; p++) {
        if (!bitmap_test(p)) {
            if (run == 0) {
                run_start = p;
            }
            run++;
            if (run == count) {
                return run_start;
            }
        } else {
            run = 0;
        }
    }
    return 0;
}

void *pmm_alloc_pages(size_t count) {
    if (!g_bitmap || count == 0 || g_free_pages < count) {
        return NULL;
    }

    uint64_t start = find_contiguous_frames(count, g_last_index);
    if (start == 0) {
        start = find_contiguous_frames(count, 1);
    }
    if (start == 0) {
        return NULL;
    }

    for (size_t i = 0; i < count; i++) {
        bitmap_set(start + i);
        g_free_pages--;
    }

    g_last_index = start + count;
    if (g_last_index >= g_total_pages) {
        g_last_index = 1;
    }

    uint64_t phys = start * PAGE_SIZE;
    memset((void *)(phys + g_hhdm_offset), 0, count * PAGE_SIZE);
    return (void *)phys;
}

void *pmm_alloc_page(void) {
    return pmm_alloc_pages(1);
}

void pmm_free_page(void *phys_addr) {
    if (!g_bitmap || !phys_addr) {
        return;
    }

    uint64_t addr = (uint64_t)phys_addr;
    if ((addr & (PAGE_SIZE - 1)) != 0) {
        return;
    }

    uint64_t page = addr / PAGE_SIZE;
    if (page == 0 || page >= g_total_pages) {
        return;
    }

    /* Guard against double-free */
    if (!bitmap_test(page)) {
        return;
    }

    /* Securely zero freed frame before returning to free pool */
    crypto_memzero((void *)(addr + g_hhdm_offset), PAGE_SIZE);

    bitmap_clear(page);
    g_free_pages++;
    if (page < g_last_index) {
        g_last_index = page;
    }
}

uint64_t pmm_get_free_bytes(void) {
    return g_free_pages * PAGE_SIZE;
}

uint64_t pmm_get_total_bytes(void) {
    return g_usable_pages * PAGE_SIZE;
}

uint64_t pmm_get_used_bytes(void) {
    return (g_usable_pages - g_free_pages) * PAGE_SIZE;
}

uint64_t pmm_get_hhdm_offset(void) {
    return g_hhdm_offset;
}
