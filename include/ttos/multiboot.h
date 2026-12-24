#ifndef TTOS_MULTIBOOT_H
#define TTOS_MULTIBOOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_MEMORY_REGIONS 256

struct memory_region {
    uint64_t base;
    uint64_t length;
    uint32_t type;
};

struct framebuffer_info {
    uint64_t address;
    uint32_t pitch, width, height;
    uint8_t bpp, type;
    uint8_t red_shift, red_size, green_shift, green_size, blue_shift, blue_size;
};

struct boot_info {
    uint64_t address, size;
    char loader[64];
    char command_line[256];
    struct memory_region regions[MAX_MEMORY_REGIONS];
    size_t region_count;
    bool has_framebuffer;
    struct framebuffer_info framebuffer;
    uint8_t rsdp[36];
    bool has_rsdp;
    uint64_t efi_system_table;
    uint64_t module_start, module_end;
};

extern struct boot_info boot_info;

void multiboot_parse(uintptr_t address);
bool boot_option(const char *name, char *value, size_t size);

#endif
