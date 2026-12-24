#include <ttos/cpu.h>
#include <ttos/io.h>
#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/memory.h>
#include <ttos/multiboot.h>
#include <ttos/platform.h>

struct acpi_header {
    char signature[4];
    uint32_t length;
    uint8_t revision, checksum;
    char oem_id[6], oem_table_id[8];
    uint32_t oem_revision, creator_id, creator_revision;
} __attribute__((packed));

struct acpi_info acpi_info;

static struct {
    bool valid;
    uint16_t pm1a_control, pm1b_control, smi_command;
    uint8_t enable_value, sleep_type_a, sleep_type_b;
    bool has_sleep_type;
    uint8_t reset_space, reset_value;
    uint64_t reset_address;
} power;

static uint16_t get16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t get64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

static const struct acpi_header *open_table(uint64_t address)
{
    if (address == 0) {
        return NULL;
    }
    paging_ensure(address, sizeof(struct acpi_header));
    const struct acpi_header *header = (const struct acpi_header *)address;
    if (header->length < sizeof(*header) || header->length > 0x1000000) {
        return NULL;
    }
    paging_ensure(address, header->length);
    uint8_t sum = 0;
    for (uint32_t i = 0; i < header->length; ++i) {
        sum = (uint8_t)(sum + ((const uint8_t *)header)[i]);
    }
    return sum == 0 ? header : NULL;
}

static void add_cpu(uint32_t id, uint32_t flags)
{
    if ((flags & 1) == 0 || id == cpus[0].apic_id) {
        return;
    }
    for (uint32_t i = 0; i < cpu_count; ++i) {
        if (cpus[i].apic_id == id) {
            return;
        }
    }
    if (cpu_count < MAX_CPUS) {
        cpus[cpu_count++].apic_id = id;
    }
}

static void parse_madt(const struct acpi_header *header)
{
    const uint8_t *table = (const uint8_t *)header;
    if (header->length < 44) {
        return;
    }
    acpi_info.lapic_address = get32(table + 36);
    for (uint32_t offset = 44; offset + 2 <= header->length;) {
        const uint8_t *e = table + offset;
        uint8_t length = e[1];
        if (length < 2 || offset + length > header->length) {
            break;
        }
        if (e[0] == 0 && length >= 8) {
            add_cpu(e[3], get32(e + 4));
        } else if (e[0] == 1 && length >= 12 && acpi_info.ioapic_count < MAX_IOAPICS) {
            acpi_info.ioapics[acpi_info.ioapic_count++] =
                (struct ioapic_info){ get32(e + 4), get32(e + 8) };
        } else if (e[0] == 2 && length >= 10 && e[3] < 16) {
            acpi_info.overrides[e[3]] =
                (struct irq_override){ true, get32(e + 4), get16(e + 8) };
        } else if (e[0] == 5 && length >= 12) {
            acpi_info.lapic_address = get64(e + 4);
        } else if (e[0] == 9 && length >= 16) {
            add_cpu(get32(e + 4), get32(e + 8));
        }
        offset += length;
    }
}

static const uint8_t *parse_sleep_value(const uint8_t *p, uint8_t *value)
{
    if (*p == 0x0a) {
        *value = p[1];
        return p + 2;
    }
    *value = *p == 0xff ? 0xff : *p == 1 ? 1 : 0;
    return p + 1;
}

static void find_sleep_type(const struct acpi_header *dsdt)
{
    const uint8_t *p = (const uint8_t *)dsdt;
    for (uint32_t i = sizeof(*dsdt); i + 16 < dsdt->length; ++i) {
        if (memcmp(p + i, "_S5_", 4) != 0 || p[i + 4] != 0x12) {
            continue;
        }
        const uint8_t *cursor = p + i + 5;
        cursor += (*cursor >> 6) + 2;
        cursor = parse_sleep_value(cursor, &power.sleep_type_a);
        parse_sleep_value(cursor, &power.sleep_type_b);
        power.has_sleep_type = true;
        return;
    }
}

static void parse_fadt(const struct acpi_header *header)
{
    const uint8_t *t = (const uint8_t *)header;
    if (header->length < 116) {
        return;
    }
    power.smi_command = (uint16_t)get32(t + 48);
    power.enable_value = t[52];
    power.pm1a_control = (uint16_t)get32(t + 64);
    power.pm1b_control = (uint16_t)get32(t + 68);
    acpi_info.pm_timer_port = t[91] == 4 ? get32(t + 76) : 0;
    if (header->length >= 129 && (get32(t + 112) & (1U << 10)) != 0) {
        power.reset_space = t[116];
        power.reset_address = get64(t + 120);
        power.reset_value = t[128];
    }
    power.valid = true;
    uint64_t dsdt_address = get32(t + 40);
    if (header->length >= 148 && get64(t + 140) != 0) {
        dsdt_address = get64(t + 140);
    }
    const struct acpi_header *dsdt = open_table(dsdt_address);
    if (dsdt != NULL) {
        find_sleep_type(dsdt);
    }
}

void acpi_init(void)
{
    acpi_info.lapic_address = 0xfee00000;
    if (!boot_info.has_rsdp) {
        kprintf("ACPI: no RSDP from the bootloader, using one CPU\n");
        return;
    }
    bool extended = boot_info.rsdp[15] >= 2 && get64(boot_info.rsdp + 24) != 0;
    const struct acpi_header *directory =
        open_table(extended ? get64(boot_info.rsdp + 24) : get32(boot_info.rsdp + 16));
    if (directory == NULL) {
        kprintf("ACPI: invalid root table, using one CPU\n");
        return;
    }
    acpi_info.present = true;
    size_t width = extended ? 8 : 4;
    const uint8_t *entries = (const uint8_t *)(directory + 1);
    size_t count = (directory->length - sizeof(*directory)) / width;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *entry = entries + i * width;
        const struct acpi_header *table = open_table(extended ? get64(entry) : get32(entry));
        if (table == NULL) {
            continue;
        }
        if (memcmp(table->signature, "APIC", 4) == 0) {
            parse_madt(table);
        } else if (memcmp(table->signature, "FACP", 4) == 0) {
            parse_fadt(table);
        }
    }
    kprintf("ACPI: %u processor(s), %zu I/O APIC(s), OEM %.6s\n",
            cpu_count, acpi_info.ioapic_count, directory->oem_id);
}

_Noreturn void power_off(void)
{
    __asm__ volatile("cli");
    if (power.valid && power.has_sleep_type && power.pm1a_control != 0) {
        if ((in_word(power.pm1a_control) & 1) == 0 && power.smi_command != 0
            && power.enable_value != 0) {
            out_byte(power.smi_command, power.enable_value);
            for (int i = 0; i < 300 && (in_word(power.pm1a_control) & 1) == 0; ++i) {
                time_delay_us(10000);
            }
        }
        uint16_t keep = in_word(power.pm1a_control) & (uint16_t)~0x3c00;
        out_word(power.pm1a_control,
                 (uint16_t)(keep | ((power.sleep_type_a & 7) << 10) | (1 << 13)));
        if (power.pm1b_control != 0) {
            keep = in_word(power.pm1b_control) & (uint16_t)~0x3c00;
            out_word(power.pm1b_control,
                     (uint16_t)(keep | ((power.sleep_type_b & 7) << 10) | (1 << 13)));
        }
        time_delay_us(1000000);
    }
    kprintf("It is now safe to turn off your computer.\n");
    cpu_halt();
}

_Noreturn void power_reboot(void)
{
    __asm__ volatile("cli");
    if (power.reset_address != 0 && power.reset_space == 1) {
        out_byte((uint16_t)power.reset_address, power.reset_value);
        time_delay_us(100000);
    } else if (power.reset_address != 0 && power.reset_space == 0) {
        paging_ensure(power.reset_address, 1);
        *(volatile uint8_t *)power.reset_address = power.reset_value;
        time_delay_us(100000);
    }
    for (int i = 0; i < 1000 && (in_byte(0x64) & 2) != 0; ++i) {
        time_delay_us(10);
    }
    out_byte(0x64, 0xfe);
    time_delay_us(100000);
    struct { uint16_t limit; uint64_t base; } __attribute__((packed)) empty = { 0, 0 };
    __asm__ volatile("lidt %0; int3" : : "m"(empty));
    cpu_halt();
}
