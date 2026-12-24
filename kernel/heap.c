#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/spinlock.h>

/* Adrese göre sıralı boş listeli heap; komşu boş bloklar birleştirilir. */

enum { HEAP_GROWTH_PAGES = 16, MAGIC_USED = 0x55534544, MAGIC_FREE = 0x46524545 };

struct block {
    uint64_t size;
    uint64_t magic;
    struct block *next;
    uint64_t padding;
};
_Static_assert(sizeof(struct block) == 32, "heap block header size");

static struct block *free_list;
static uint64_t used_bytes;
static spinlock_t heap_lock = SPINLOCK_INIT;

static void insert_free(struct block *block)
{
    struct block **link = &free_list, *previous = NULL;
    while (*link != NULL && *link < block) {
        previous = *link;
        link = &(*link)->next;
    }
    block->magic = MAGIC_FREE;
    block->next = *link;
    *link = block;
    if (block->next != NULL && (char *)block + block->size == (char *)block->next) {
        block->size += block->next->size;
        block->next = block->next->next;
    }
    if (previous != NULL && (char *)previous + previous->size == (char *)block) {
        previous->size += block->size;
        previous->next = block->next;
    }
}

static struct block *take_block(uint64_t size)
{
    for (struct block **link = &free_list; *link != NULL; link = &(*link)->next) {
        struct block *block = *link;
        if (block->magic != MAGIC_FREE) {
            panic("heap corruption at %p", (void *)block);
        }
        if (block->size < size) {
            continue;
        }
        if (block->size - size >= 2 * sizeof(struct block)) {
            struct block *rest = (struct block *)((char *)block + size);
            rest->size = block->size - size;
            rest->magic = MAGIC_FREE;
            rest->next = block->next;
            *link = rest;
            block->size = size;
        } else {
            *link = block->next;
        }
        return block;
    }
    return NULL;
}

void *kmalloc(size_t size)
{
    if (size == 0 || size > 0x40000000) {
        return NULL;
    }
    uint64_t needed = ALIGN_UP(size + sizeof(struct block), 16);
    uint64_t flags = spin_lock_irqsave(&heap_lock);
    struct block *block = take_block(needed);
    if (block == NULL) {
        uint64_t pages = ALIGN_UP(needed, PAGE_SIZE) / PAGE_SIZE;
        pages = pages < HEAP_GROWTH_PAGES ? HEAP_GROWTH_PAGES : pages;
        struct block *area = pmm_alloc(pages);
        if (area != NULL) {
            area->size = pages * PAGE_SIZE;
            insert_free(area);
            block = take_block(needed);
        }
    }
    if (block != NULL) {
        block->magic = MAGIC_USED;
        used_bytes += block->size;
    }
    spin_unlock_irqrestore(&heap_lock, flags);
    return block != NULL ? block + 1 : NULL;
}

void *kzalloc(size_t size)
{
    void *pointer = kmalloc(size);
    if (pointer != NULL) {
        memset(pointer, 0, size);
    }
    return pointer;
}

void kfree(void *pointer)
{
    if (pointer == NULL) {
        return;
    }
    struct block *block = (struct block *)pointer - 1;
    uint64_t flags = spin_lock_irqsave(&heap_lock);
    if (block->magic != MAGIC_USED) {
        spin_unlock_irqrestore(&heap_lock, flags);
        panic("invalid kfree(%p)", pointer);
    }
    used_bytes -= block->size;
    insert_free(block);
    spin_unlock_irqrestore(&heap_lock, flags);
}

uint64_t heap_bytes_used(void)
{
    return __atomic_load_n(&used_bytes, __ATOMIC_RELAXED);
}
