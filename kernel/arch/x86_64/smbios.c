#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/multiboot.h>
#include <ttos/platform.h>

struct machine_info machine_info;

static uint32_t get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t get64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

static void copy_string(char *output, size_t size, const uint8_t *strings,
                        const uint8_t *end, uint8_t index)
{
    if (index == 0) {
        return;
    }
    while (--index != 0) {
        while (strings < end && *strings != 0) {
            ++strings;
        }
        ++strings;
    }
    size_t length = 0;
    while (strings < end && *strings != 0 && length + 1 < size) {
        output[length++] = *strings >= 32 && *strings < 127 ? (char)*strings : '?';
        ++strings;
    }
    while (length > 0 && output[length - 1] == ' ') {
        --length;
    }
    output[length] = '\0';
}

static void parse_tables(uint64_t address, uint32_t length)
{
    if (address == 0 || length > 0x100000) {
        return;
    }
    paging_ensure(address, length);
    const uint8_t *p = (const uint8_t *)address, *end = p + length;
    while (p + 4 <= end && p[1] >= 4 && p + p[1] <= end) {
        const uint8_t *strings = p + p[1];
        if (p[0] == 0 && p[1] >= 6) {
            copy_string(machine_info.firmware, sizeof(machine_info.firmware), strings, end, p[5]);
        } else if (p[0] == 1 && p[1] >= 6) {
            copy_string(machine_info.vendor, sizeof(machine_info.vendor), strings, end, p[4]);
            copy_string(machine_info.product, sizeof(machine_info.product), strings, end, p[5]);
        } else if (p[0] == 127) {
            return;
        }
        while (strings + 1 < end && (strings[0] != 0 || strings[1] != 0)) {
            ++strings;
        }
        p = strings + 2;
    }
}

static bool parse_anchor(const uint8_t *p)
{
    if (memcmp(p, "_SM3_", 5) == 0) {
        parse_tables(get64(p + 16), get32(p + 12));
        return true;
    }
    if (memcmp(p, "_SM_", 4) == 0 && memcmp(p + 16, "_DMI_", 5) == 0) {
        parse_tables(get32(p + 24), (uint32_t)p[22] | ((uint32_t)p[23] << 8));
        return true;
    }
    return false;
}

static void search_efi(uint64_t system_table)
{
    static const uint8_t guids[2][16] = {
        { 0x44, 0x15, 0xfd, 0xf2, 0x94, 0x97, 0x2c, 0x4a,
          0x99, 0x2e, 0xe5, 0xbb, 0xcf, 0x20, 0xe3, 0x94 },
        { 0x31, 0x2d, 0x9d, 0xeb, 0x88, 0x2d, 0xd3, 0x11,
          0x9a, 0x16, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d },
    };
    paging_ensure(system_table, 120);
    const uint8_t *table = (const uint8_t *)system_table;
    if (memcmp(table, "IBI SYST", 8) != 0) {
        return;
    }
    uint64_t count = get64(table + 104), entries = get64(table + 112);
    if (count > 256 || entries == 0) {
        return;
    }
    paging_ensure(entries, count * 24);
    for (size_t g = 0; g < 2; ++g) {
        for (uint64_t i = 0; i < count; ++i) {
            const uint8_t *entry = (const uint8_t *)entries + i * 24;
            uint64_t anchor = get64(entry + 16);
            if (memcmp(entry, guids[g], 16) == 0 && anchor != 0) {
                paging_ensure(anchor, 32);
                if (parse_anchor((const uint8_t *)anchor)) {
                    return;
                }
            }
        }
    }
}

void smbios_init(void)
{
    if (boot_info.efi_system_table != 0) {
        search_efi(boot_info.efi_system_table);
        return;
    }
    for (uint64_t address = 0xf0000; address < 0x100000 - 32; address += 16) {
        if (parse_anchor((const uint8_t *)address)) {
            return;
        }
    }
}
