#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/multiboot.h>
#include <ttos/spinlock.h>

/* Fiziksel sayfa ayırıcı: her 4 KiB sayfa için bir bit, 1 = kullanımda. */

#define LOW_LIMIT 0x100000UL
#define EARLY_LIMIT 0x100000000UL
#define PHYSICAL_LIMIT (1UL << 46)

extern char __kernel_start[], __kernel_end[];

static uint64_t *bitmap;
static uint64_t page_limit, total_pages, free_pages, search_hint;
static uint64_t low_page;
static spinlock_t pmm_lock = SPINLOCK_INIT;

static bool page_used(uint64_t page)
{
    return (bitmap[page / 64] & (1UL << (page % 64))) != 0;
}

static void set_range(uint64_t start, uint64_t end, bool used)
{
    for (uint64_t page = start; page < end && page < page_limit; ++page) {
        if (page_used(page) == used) {
            continue;
        }
        bitmap[page / 64] ^= 1UL << (page % 64);
        free_pages = used ? free_pages - 1 : free_pages + 1;
    }
}

static bool overlaps(uint64_t start, uint64_t end, uint64_t base, uint64_t limit)
{
    return start < limit && base < end;
}

static bool region_bounds(size_t index, uint64_t *start, uint64_t *end)
{
    const struct memory_region *region = &boot_info.regions[index];
    if (region->type != 1) {
        return false;
    }
    *start = ALIGN_UP(region->base, PAGE_SIZE);
    *end = ALIGN_DOWN(region->base + region->length, PAGE_SIZE);
    if (*end > PHYSICAL_LIMIT) {
        *end = PHYSICAL_LIMIT;
    }
    return *start < *end;
}

static uint64_t find_space(uint64_t lowest, uint64_t highest, uint64_t size)
{
    uint64_t kernel_start = (uint64_t)__kernel_start, kernel_end = (uint64_t)__kernel_end;
    uint64_t info_start = ALIGN_DOWN(boot_info.address, PAGE_SIZE);
    uint64_t info_end = ALIGN_UP(boot_info.address + boot_info.size, PAGE_SIZE);
    for (size_t i = 0; i < boot_info.region_count; ++i) {
        uint64_t start, end;
        if (!region_bounds(i, &start, &end)) {
            continue;
        }
        start = start < lowest ? lowest : start;
        end = end > highest ? highest : end;
        uint64_t module_start = ALIGN_DOWN(boot_info.module_start, PAGE_SIZE);
        uint64_t module_end = ALIGN_UP(boot_info.module_end, PAGE_SIZE);
        for (int pass = 0; pass < 3; ++pass) {
            if (overlaps(start, start + size, module_start, module_end)) {
                start = module_end;
            }
            if (overlaps(start, start + size, kernel_start, kernel_end)) {
                start = kernel_end;
            }
            if (overlaps(start, start + size, info_start, info_end)) {
                start = info_end;
            }
        }
        if (start < end && end - start >= size
            && !overlaps(start, start + size, kernel_start, kernel_end)
            && !overlaps(start, start + size, module_start, module_end)) {
            return start;
        }
    }
    return 0;
}

void pmm_init(void)
{
    uint64_t start, end;
    for (size_t i = 0; i < boot_info.region_count; ++i) {
        if (region_bounds(i, &start, &end) && end / PAGE_SIZE > page_limit) {
            page_limit = end / PAGE_SIZE;
        }
    }
    uint64_t size = ALIGN_UP((page_limit + 63) / 64 * 8, PAGE_SIZE);
    uint64_t location = page_limit != 0 ? find_space(LOW_LIMIT, EARLY_LIMIT, size) : 0;
    if (location == 0) {
        panic("no usable memory in the boot memory map");
    }
    low_page = find_space(0x8000, LOW_LIMIT, PAGE_SIZE);
    bitmap = (uint64_t *)location;
    memset(bitmap, 0xff, size);
    for (size_t i = 0; i < boot_info.region_count; ++i) {
        if (region_bounds(i, &start, &end)) {
            total_pages += (end - start) / PAGE_SIZE;
            set_range(start / PAGE_SIZE, end / PAGE_SIZE, false);
        }
    }
    /* Firmware haritasında bölgeler çakışabilir; kullanılamaz olan kazanır. */
    for (size_t i = 0; i < boot_info.region_count; ++i) {
        const struct memory_region *region = &boot_info.regions[i];
        if (region->type != 1) {
            set_range(region->base / PAGE_SIZE,
                      ALIGN_UP(region->base + region->length, PAGE_SIZE) / PAGE_SIZE, true);
        }
    }
    set_range(0, LOW_LIMIT / PAGE_SIZE, true);
    set_range((uint64_t)__kernel_start / PAGE_SIZE, (uint64_t)__kernel_end / PAGE_SIZE, true);
    set_range(boot_info.address / PAGE_SIZE,
              ALIGN_UP(boot_info.address + boot_info.size, PAGE_SIZE) / PAGE_SIZE, true);
    set_range(boot_info.module_start / PAGE_SIZE,
              ALIGN_UP(boot_info.module_end, PAGE_SIZE) / PAGE_SIZE, true);
    set_range(location / PAGE_SIZE, (location + size) / PAGE_SIZE, true);
}

void *pmm_alloc(size_t pages)
{
    if (pages == 0) {
        return NULL;
    }
    uint64_t flags = spin_lock_irqsave(&pmm_lock);
    uint64_t run = 0;
    void *result = NULL;
    for (uint64_t page = search_hint; page < page_limit; ++page) {
        if (page % 64 == 0 && bitmap[page / 64] == UINT64_MAX) {
            run = 0;
            page += 63;
            continue;
        }
        run = page_used(page) ? 0 : run + 1;
        if (run == pages) {
            uint64_t first = page + 1 - pages;
            set_range(first, page + 1, true);
            if (pages == 1) {
                search_hint = page + 1;
            }
            result = (void *)(first * PAGE_SIZE);
            break;
        }
    }
    spin_unlock_irqrestore(&pmm_lock, flags);
    return result;
}

/* SMP trampoline'i için ayrılmış, gerçek kipten erişilebilen tek sayfa. */
void *pmm_alloc_low(void)
{
    void *page = (void *)low_page;
    low_page = 0;
    return page;
}

void pmm_free(void *address, size_t pages)
{
    uint64_t first = (uint64_t)address / PAGE_SIZE;
    if (address == NULL) {
        return;
    }
    uint64_t flags = spin_lock_irqsave(&pmm_lock);
    for (uint64_t page = first; page < first + pages; ++page) {
        if (page >= page_limit || !page_used(page)) {
            spin_unlock_irqrestore(&pmm_lock, flags);
            panic("double free of physical page %#lx", page * PAGE_SIZE);
        }
    }
    set_range(first, first + pages, false);
    if (first < search_hint) {
        search_hint = first;
    }
    spin_unlock_irqrestore(&pmm_lock, flags);
}

void memory_get_stats(struct memory_stats *stats)
{
    uint64_t flags = spin_lock_irqsave(&pmm_lock);
    stats->total_pages = total_pages;
    stats->free_pages = free_pages;
    spin_unlock_irqrestore(&pmm_lock, flags);
    stats->heap_bytes = heap_bytes_used();
}
