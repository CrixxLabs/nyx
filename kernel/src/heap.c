#include "heap.h"
#include "pmm.h"

/* 32-byte header keeps every returned payload pointer 16-byte aligned */
struct heap_block {
    size_t             size; /* Payload size in bytes (excluding header) */
    uint32_t           free;
    uint32_t           magic;
    struct heap_block *next;
    uint64_t           reserved;
};

#define HEAP_MAGIC      0x4E595848U /* "NYXH" */
#define HEAP_ALIGN      16ULL

static struct heap_block *g_heap_head  = NULL;
static size_t             g_heap_total = 0;

static inline size_t align16(size_t n) {
    return (n + (HEAP_ALIGN - 1)) & ~(HEAP_ALIGN - 1);
}

int heap_init(size_t initial_bytes) {
    size_t pages = (initial_bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    if (pages == 0) {
        return -1;
    }

    void *phys = pmm_alloc_pages(pages);
    if (!phys) {
        return -1;
    }

    size_t total = pages * PAGE_SIZE;
    if (total <= sizeof(struct heap_block) + HEAP_ALIGN) {
        return -1;
    }

    uint64_t virt = (uint64_t)phys + pmm_get_hhdm_offset();
    g_heap_head           = (struct heap_block *)virt;
    g_heap_head->size     = total - sizeof(struct heap_block);
    g_heap_head->free     = 1;
    g_heap_head->magic    = HEAP_MAGIC;
    g_heap_head->next     = NULL;
    g_heap_head->reserved = 0;
    g_heap_total          = total;
    return 0;
}

void *kmalloc(size_t size) {
    if (!g_heap_head || size == 0) {
        return NULL;
    }

    size_t req = align16(size);
    struct heap_block *curr = g_heap_head;

    while (curr) {
        if (curr->free && curr->size >= req) {
            /* Split block if the remainder can hold a header + minimum payload */
            if (curr->size >= req + sizeof(struct heap_block) + HEAP_ALIGN) {
                struct heap_block *split = (struct heap_block *)(
                    (uint8_t *)curr + sizeof(struct heap_block) + req
                );
                split->size     = curr->size - req - sizeof(struct heap_block);
                split->free     = 1;
                split->magic    = HEAP_MAGIC;
                split->next     = curr->next;
                split->reserved = 0;

                curr->size = req;
                curr->next = split;
            }
            curr->free = 0;
            return (void *)((uint8_t *)curr + sizeof(struct heap_block));
        }
        curr = curr->next;
    }

    return NULL;
}

void kfree(void *ptr) {
    if (!ptr || !g_heap_head) {
        return;
    }

    struct heap_block *block = (struct heap_block *)(
        (uint8_t *)ptr - sizeof(struct heap_block)
    );
    if (block->magic != HEAP_MAGIC || block->free) {
        return;
    }

    block->free = 1;

    /* Coalesce adjacent free blocks forward from the head */
    struct heap_block *curr = g_heap_head;
    while (curr && curr->next) {
        if (curr->free && curr->next->free) {
            curr->size += sizeof(struct heap_block) + curr->next->size;
            curr->next = curr->next->next;
            continue;
        }
        curr = curr->next;
    }
}

size_t heap_get_total_bytes(void) {
    return g_heap_total;
}

size_t heap_get_used_bytes(void) {
    size_t used = 0;
    struct heap_block *curr = g_heap_head;
    while (curr) {
        if (!curr->free) {
            used += curr->size;
        }
        curr = curr->next;
    }
    return used;
}
