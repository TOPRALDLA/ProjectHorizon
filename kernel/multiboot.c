#include <ttos/lib.h>
#include <ttos/multiboot.h>

struct boot_info boot_info;

struct tag {
    uint32_t type, size;
};

struct framebuffer_tag {
    struct tag tag;
    uint64_t address;
    uint32_t pitch, width, height;
    uint8_t bpp, type;
    uint16_t reserved;
    uint8_t colors[6];
} __attribute__((packed));

static void parse_memory_map(const uint8_t *tag, uint32_t size)
{
    uint32_t entry_size;
    memcpy(&entry_size, tag + 8, 4);
    if (entry_size < 20) {
        return;
    }
    for (uint32_t offset = 16; offset + entry_size <= size; offset += entry_size) {
        if (boot_info.region_count == MAX_MEMORY_REGIONS) {
            return;
        }
        struct memory_region *region = &boot_info.regions[boot_info.region_count];
        memcpy(&region->base, tag + offset, 8);
        memcpy(&region->length, tag + offset + 8, 8);
        memcpy(&region->type, tag + offset + 16, 4);
        if (region->length != 0 && region->base + region->length > region->base) {
            ++boot_info.region_count;
        }
    }
}

static void parse_framebuffer(const uint8_t *data, uint32_t size)
{
    const struct framebuffer_tag *tag = (const struct framebuffer_tag *)data;
    if (size < 32) {
        return;
    }
    boot_info.framebuffer = (struct framebuffer_info){
        .address = tag->address, .pitch = tag->pitch,
        .width = tag->width, .height = tag->height,
        .bpp = tag->bpp, .type = tag->type,
    };
    if (tag->type == 1 && size >= sizeof(*tag)) {
        memcpy(&boot_info.framebuffer.red_shift, tag->colors, 6);
    }
    boot_info.has_framebuffer = true;
}

void multiboot_parse(uintptr_t address)
{
    uint32_t total;
    memcpy(&total, (const void *)address, 4);
    boot_info.address = address;
    boot_info.size = total;
    for (uint32_t offset = 8; offset + sizeof(struct tag) <= total;) {
        const uint8_t *data = (const uint8_t *)address + offset;
        const struct tag *tag = (const struct tag *)data;
        if (tag->type == 0 || tag->size < 8 || offset + tag->size > total) {
            break;
        }
        const char *text = (const char *)data + 8;
        switch (tag->type) {
        case 1:
            strlcpy(boot_info.command_line, text, sizeof(boot_info.command_line));
            break;
        case 2:
            strlcpy(boot_info.loader, text, sizeof(boot_info.loader));
            break;
        case 3:
            if (tag->size >= 16 && boot_info.module_end == 0) {
                uint32_t range[2];
                memcpy(range, data + 8, 8);
                boot_info.module_start = range[0];
                boot_info.module_end = range[1];
            }
            break;
        case 6:
            parse_memory_map(data, tag->size);
            break;
        case 8:
            parse_framebuffer(data, tag->size);
            break;
        case 12:
            memcpy(&boot_info.efi_system_table, data + 8, 8);
            break;
        case 14:
            if (!boot_info.has_rsdp && tag->size >= 28) {
                memcpy(boot_info.rsdp, data + 8, 20);
                boot_info.has_rsdp = true;
            }
            break;
        case 15:
            if (tag->size >= 44) {
                memcpy(boot_info.rsdp, data + 8, 36);
                boot_info.has_rsdp = true;
            }
            break;
        default:
            break;
        }
        offset = (uint32_t)ALIGN_UP(offset + tag->size, 8);
    }
}

/* "ad" ya da "ad=değer" biçimindeki çekirdek parametresini arar. */
bool boot_option(const char *name, char *value, size_t size)
{
    size_t length = strlen(name);
    const char *p = boot_info.command_line;
    while (*p != '\0') {
        while (*p == ' ') {
            ++p;
        }
        const char *end = p;
        while (*end != '\0' && *end != ' ') {
            ++end;
        }
        if (strncmp(p, name, length) == 0 && (p + length == end || p[length] == '=')) {
            size_t count = 0;
            for (p += length; p < end && value != NULL && count + 1 < size; ++p) {
                if (count != 0 || *p != '=') {
                    value[count++] = *p;
                }
            }
            if (value != NULL && size != 0) {
                value[count] = '\0';
            }
            return true;
        }
        p = end;
    }
    return false;
}
