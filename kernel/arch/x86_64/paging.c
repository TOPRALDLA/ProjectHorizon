#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/multiboot.h>
#include <ttos/spinlock.h>

#define PTE_PRESENT (1UL << 0)
#define PTE_WRITE (1UL << 1)
#define PTE_PWT (1UL << 3)
#define PTE_PCD (1UL << 4)
#define PTE_LARGE (1UL << 7)
#define PTE_NX (1UL << 63)
#define PTE_ADDRESS 0x000ffffffffff000UL
#define LARGE_PAGE 0x200000UL
#define MAPPING_LIMIT (1UL << 47)

extern char __kernel_start[], __text_end[], __rodata_end[];

static uint64_t *root;
static spinlock_t paging_lock = SPINLOCK_INIT;

static uint64_t *new_table(void)
{
    uint64_t *table = pmm_alloc(1);
    if (table == NULL) {
        panic("out of memory for page tables");
    }
    memset(table, 0, PAGE_SIZE);
    return table;
}

static uint64_t *next_table(uint64_t *entry)
{
    if ((*entry & PTE_PRESENT) == 0) {
        *entry = (uint64_t)new_table() | PTE_PRESENT | PTE_WRITE;
    } else if ((*entry & PTE_LARGE) != 0) {
        uint64_t *table = new_table();
        uint64_t old = *entry & ~PTE_LARGE;
        for (uint64_t i = 0; i < 512; ++i) {
            table[i] = old + i * PAGE_SIZE;
        }
        *entry = (uint64_t)table | PTE_PRESENT | PTE_WRITE;
    }
    return (uint64_t *)(*entry & PTE_ADDRESS);
}

static void map_locked(uint64_t start, uint64_t end, uint64_t bits)
{
    while (start < end) {
        uint64_t *pdpt = next_table(&root[(start >> 39) & 511]);
        uint64_t *directory = next_table(&pdpt[(start >> 30) & 511]);
        uint64_t *entry = &directory[(start >> 21) & 511];
        bool replaceable = (*entry & PTE_PRESENT) == 0 || (*entry & PTE_LARGE) != 0;
        if ((start & (LARGE_PAGE - 1)) == 0 && end - start >= LARGE_PAGE && replaceable) {
            *entry = start | bits | PTE_LARGE;
            __asm__ volatile("invlpg (%0)" : : "r"(start) : "memory");
            start += LARGE_PAGE;
            continue;
        }
        uint64_t *table = next_table(entry);
        table[(start >> 12) & 511] = start | bits;
        __asm__ volatile("invlpg (%0)" : : "r"(start) : "memory");
        start += PAGE_SIZE;
    }
}

void paging_map(uint64_t physical, uint64_t size, unsigned int flags)
{
    uint64_t start = ALIGN_DOWN(physical, PAGE_SIZE);
    uint64_t end = ALIGN_UP(physical + size, PAGE_SIZE);
    if (end <= start || end > MAPPING_LIMIT) {
        return;
    }
    uint64_t bits = PTE_PRESENT;
    if ((flags & PAGE_WRITE) != 0) {
        bits |= PTE_WRITE;
    }
    if ((flags & PAGE_UNCACHED) != 0) {
        bits |= PTE_PCD | PTE_PWT;
    } else if ((flags & PAGE_WRITE_COMBINE) != 0) {
        bits |= PTE_PWT;
    }
    if ((flags & PAGE_EXEC) == 0 && cpu_identity.nx) {
        bits |= PTE_NX;
    }
    uint64_t irq = spin_lock_irqsave(&paging_lock);
    map_locked(start, end, bits);
    spin_unlock_irqrestore(&paging_lock, irq);
}

static bool is_mapped(uint64_t address)
{
    uint64_t entry = root[(address >> 39) & 511];
    for (int shift = 30; shift >= 12; shift -= 9) {
        if ((entry & PTE_PRESENT) == 0) {
            return false;
        }
        if ((entry & PTE_LARGE) != 0) {
            return true;
        }
        entry = ((uint64_t *)(entry & PTE_ADDRESS))[(address >> shift) & 511];
    }
    return (entry & PTE_PRESENT) != 0;
}

/* Var olan eşlemeleri değiştirmeden firmware verisini erişilebilir yapar. */
void paging_ensure(uint64_t physical, uint64_t size)
{
    uint64_t end = physical + size;
    for (uint64_t page = ALIGN_DOWN(physical, PAGE_SIZE); page < end; page += PAGE_SIZE) {
        if (page != 0 && page < MAPPING_LIMIT && !is_mapped(page)) {
            paging_map(page, PAGE_SIZE, PAGE_WRITE);
        }
    }
}

uint64_t paging_root(void)
{
    return (uint64_t)root;
}

void paging_init(void)
{
    root = new_table();
    /* Sıfırıncı sayfa boş kalır; NULL erişimi page fault üretir. */
    paging_map(PAGE_SIZE, 0x100000000UL - PAGE_SIZE, PAGE_WRITE);
    uint64_t text = (uint64_t)__kernel_start;
    uint64_t rodata = (uint64_t)__text_end;
    uint64_t data = (uint64_t)__rodata_end;
    paging_map(text, rodata - text, PAGE_EXEC);
    paging_map(rodata, data - rodata, 0);
    for (size_t i = 0; i < boot_info.region_count; ++i) {
        const struct memory_region *region = &boot_info.regions[i];
        uint64_t end = region->base + region->length;
        if (region->type != 1 || end <= 0x100000000UL) {
            continue;
        }
        uint64_t start = region->base < 0x100000000UL ? 0x100000000UL : region->base;
        paging_map(start, end - start, PAGE_WRITE);
    }
    __asm__ volatile("mov %0, %%cr3" : : "r"(root) : "memory");
}
