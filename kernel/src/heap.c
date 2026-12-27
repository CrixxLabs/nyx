#include "heap.h"
#include "pmm.h"
#include "serial.h"

/* 32-byte header keeps every returned payload pointer 16-byte aligned */
struct heap_block {
    size_t             size;        /* Span in bytes after header (incl. tail guard when allocated) */
    uint32_t           free;
    uint32_t           magic;
    struct heap_block *next;
    uint64_t           head_canary;
};

#define HEAP_MAGIC        0x4E595848U           /* "NYXH" */
#define HEAP_HEAD_CANARY  0xC0DEC0DE4E595831ULL
#define HEAP_TAIL_CANARY  0xDEADBABE4E595832ULL
#define HEAP_TAIL_BYTES   16ULL
#define HEAP_ALIGN        16ULL

static struct heap_block *g_heap_head  = NULL;
static size_t             g_heap_total = 0;
static uint64_t           g_canary_err = 0;

static inline size_t align16(size_t n) {
    return (n + (HEAP_ALIGN - 1)) & ~(HEAP_ALIGN - 1);
}

static void heap_alarm(const char *msg, const struct heap_block *blk) {
    g_canary_err++;
    serial_print("[FATAL][HEAP] ");
    serial_print(msg);
    serial_print(" blk=");
    serial_print_hex((uint64_t)blk);
    serial_print("\n");
}

static int verify_block(const struct heap_block *blk) {
    if (!blk || blk->magic != HEAP_MAGIC || blk->head_canary != HEAP_HEAD_CANARY) {
        heap_alarm("Header canary/magic corrupted!", blk);
        return 0;
    }
    if (!blk->free) {
        if (blk->size < HEAP_TAIL_BYTES) {
            heap_alarm("Allocated block size < tail guard!", blk);
            return 0;
        }
        const uint64_t *tail = (const uint64_t *)(
            (const uint8_t *)blk + sizeof(struct heap_block) + blk->size - HEAP_TAIL_BYTES
        );
        if (tail[0] != HEAP_TAIL_CANARY || tail[1] != (HEAP_TAIL_CANARY ^ blk->size)) {
            heap_alarm("Tail canary overflow detected!", blk);
            return 0;
        }
    }
    return 1;
}

static void write_tail_canary(struct heap_block *blk) {
    uint64_t *tail = (uint64_t *)(
        (uint8_t *)blk + sizeof(struct heap_block) + blk->size - HEAP_TAIL_BYTES
    );
    tail[0] = HEAP_TAIL_CANARY;
    tail[1] = HEAP_TAIL_CANARY ^ blk->size;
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
    if (total <= sizeof(struct heap_block) + HEAP_ALIGN + HEAP_TAIL_BYTES) {
        return -1;
    }

    uint64_t virt = (uint64_t)phys + pmm_get_hhdm_offset();
    g_heap_head              = (struct heap_block *)virt;
    g_heap_head->size        = total - sizeof(struct heap_block);
    g_heap_head->free        = 1;
    g_heap_head->magic       = HEAP_MAGIC;
    g_heap_head->next        = NULL;
    g_heap_head->head_canary = HEAP_HEAD_CANARY;
    g_heap_total             = total;
    g_canary_err             = 0;
    return 0;
}

void *kmalloc(size_t size) {
    if (!g_heap_head || size == 0) {
        return NULL;
    }

    size_t req = align16(size) + HEAP_TAIL_BYTES;
    struct heap_block *curr = g_heap_head;

    while (curr) {
        if (!verify_block(curr)) {
            return NULL;
        }
        if (curr->free && curr->size >= req) {
            /* Split block if the remainder can hold a header + minimum payload + tail guard */
            if (curr->size >= req + sizeof(struct heap_block) + HEAP_ALIGN + HEAP_TAIL_BYTES) {
                struct heap_block *split = (struct heap_block *)(
                    (uint8_t *)curr + sizeof(struct heap_block) + req
                );
                split->size        = curr->size - req - sizeof(struct heap_block);
                split->free        = 1;
                split->magic       = HEAP_MAGIC;
                split->next        = curr->next;
                split->head_canary = HEAP_HEAD_CANARY;

                curr->size = req;
                curr->next = split;
            }
            curr->free = 0;
            write_tail_canary(curr);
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
    if (!verify_block(block)) {
        return;
    }
    if (block->free) {
        heap_alarm("Double free detected!", block);
        return;
    }

    block->free = 1;

    /* Coalesce adjacent free blocks forward from the head */
    struct heap_block *curr = g_heap_head;
    while (curr && curr->next) {
        if (!verify_block(curr) || !verify_block(curr->next)) {
            return;
        }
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

uint64_t heap_get_canary_errors(void) {
    return g_canary_err;
}
