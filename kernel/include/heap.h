#ifndef NYX_HEAP_H
#define NYX_HEAP_H

#include <stddef.h>
#include <stdint.h>

/* Initializes the kernel heap backed by contiguous PMM frames mapped via HHDM. */
int heap_init(size_t initial_bytes);

void *kmalloc(size_t size);
void kfree(void *ptr);

size_t heap_get_total_bytes(void);
size_t heap_get_used_bytes(void);
uint64_t heap_get_canary_errors(void);

#endif /* NYX_HEAP_H */
