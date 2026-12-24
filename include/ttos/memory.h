#ifndef TTOS_MEMORY_H
#define TTOS_MEMORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PAGE_SIZE 4096UL

enum page_flags {
    PAGE_WRITE = 1 << 0,
    PAGE_EXEC = 1 << 1,
    PAGE_UNCACHED = 1 << 2,
    PAGE_WRITE_COMBINE = 1 << 3,
};

struct memory_stats {
    uint64_t total_pages;
    uint64_t free_pages;
    uint64_t heap_bytes;
};

void pmm_init(void);
void *pmm_alloc(size_t pages);
void *pmm_alloc_low(void);
void pmm_free(void *address, size_t pages);
void memory_get_stats(struct memory_stats *stats);

void paging_init(void);
void paging_map(uint64_t physical, uint64_t size, unsigned int flags);
void paging_ensure(uint64_t physical, uint64_t size);
uint64_t paging_root(void);

void *kmalloc(size_t size);
void *kzalloc(size_t size);
void kfree(void *pointer);
uint64_t heap_bytes_used(void);

#endif
