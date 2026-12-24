#include <ttos/cpu.h>
#include <ttos/io.h>
#include <ttos/memory.h>
#include <ttos/platform.h>

enum {
    MSR_APIC_BASE = 0x1b,
    LAPIC_ID = 0x20,
    LAPIC_TPR = 0x80,
    LAPIC_EOI = 0xb0,
    LAPIC_SPURIOUS = 0xf0,
    LAPIC_ICR_LOW = 0x300,
    LAPIC_ICR_HIGH = 0x310,
    LAPIC_LVT_TIMER = 0x320,
    LAPIC_LVT_LINT0 = 0x350,
    LAPIC_LVT_ERROR = 0x370,
    LAPIC_TIMER_INITIAL = 0x380,
    LAPIC_TIMER_CURRENT = 0x390,
    LAPIC_TIMER_DIVIDE = 0x3e0,
    LVT_MASKED = 1 << 16,
    TIMER_PERIODIC = 1 << 17,
};

static bool x2apic;
static bool ready;
static uint32_t timer_period;

static uint32_t lapic_read(uint32_t reg)
{
    if (x2apic) {
        return (uint32_t)read_msr(0x800 + (reg >> 4));
    }
    return *(volatile uint32_t *)(acpi_info.lapic_address + reg);
}

static void lapic_write(uint32_t reg, uint32_t value)
{
    if (x2apic) {
        write_msr(0x800 + (reg >> 4), value);
    } else {
        *(volatile uint32_t *)(acpi_info.lapic_address + reg) = value;
    }
}

uint32_t apic_id(void)
{
    uint32_t id = lapic_read(LAPIC_ID);
    return x2apic ? id : id >> 24;
}

void apic_eoi(void)
{
    lapic_write(LAPIC_EOI, 0);
}

void apic_send_ipi(uint32_t destination, uint32_t command)
{
    if (x2apic) {
        __asm__ volatile("mfence; lfence");
        write_msr(0x830, ((uint64_t)destination << 32) | command);
        return;
    }
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags));
    lapic_write(LAPIC_ICR_HIGH, destination << 24);
    lapic_write(LAPIC_ICR_LOW, command);
    for (int i = 0; i < 1000000 && (lapic_read(LAPIC_ICR_LOW) & (1 << 12)) != 0; ++i) {
        __builtin_ia32_pause();
    }
    if ((flags & 0x200) != 0) {
        __asm__ volatile("sti");
    }
}

void apic_broadcast_nmi(void)
{
    if (ready && cpu_online_count > 1) {
        apic_send_ipi(0, 0xc4400);
    }
}

void apic_enable_cpu(void)
{
    uint64_t base = read_msr(MSR_APIC_BASE) | (1UL << 11);
    if (x2apic) {
        write_msr(MSR_APIC_BASE, base);
        base |= 1UL << 10;
    }
    write_msr(MSR_APIC_BASE, base);
    lapic_write(LAPIC_TPR, 0);
    lapic_write(LAPIC_LVT_TIMER, LVT_MASKED);
    lapic_write(LAPIC_LVT_LINT0, LVT_MASKED);
    lapic_write(LAPIC_LVT_ERROR, LVT_MASKED);
    lapic_write(LAPIC_SPURIOUS, 0x100 | VECTOR_SPURIOUS);
    lapic_write(LAPIC_TIMER_DIVIDE, 3);
}

static uint32_t ioapic_read(uint32_t address, uint32_t reg)
{
    *(volatile uint32_t *)(uintptr_t)address = reg;
    return *(volatile uint32_t *)(uintptr_t)(address + 0x10);
}

static void ioapic_write(uint32_t address, uint32_t reg, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = reg;
    *(volatile uint32_t *)(uintptr_t)(address + 0x10) = value;
}

void apic_init(void)
{
    uint32_t r[4];
    cpuid(1, 0, r);
    if ((r[3] & (1U << 9)) == 0) {
        panic("this processor has no local APIC");
    }
    x2apic = (read_msr(MSR_APIC_BASE) & (1UL << 10)) != 0;
    if (!x2apic) {
        paging_map(acpi_info.lapic_address, PAGE_SIZE, PAGE_WRITE | PAGE_UNCACHED);
    }
    for (size_t i = 0; i < acpi_info.ioapic_count; ++i) {
        uint32_t address = acpi_info.ioapics[i].address;
        paging_map(address, PAGE_SIZE, PAGE_WRITE | PAGE_UNCACHED);
        uint32_t pins = ((ioapic_read(address, 1) >> 16) & 0xff) + 1;
        for (uint32_t pin = 0; pin < pins; ++pin) {
            ioapic_write(address, 0x10 + pin * 2, LVT_MASKED);
        }
    }
    apic_enable_cpu();
    apic_use_virtual_wire(true);
    ready = true;
}

/* PIC'in INTR hattı CPU 0'a LINT0 üzerinden (ExtINT) ulaşır. */
void apic_use_virtual_wire(bool enable)
{
    lapic_write(LAPIC_LVT_LINT0, enable ? 0x700 : LVT_MASKED);
}

bool ioapic_present(void)
{
    return acpi_info.ioapic_count != 0;
}

static bool find_pin(unsigned int irq, uint32_t *address, uint32_t *reg)
{
    uint32_t gsi = irq < 16 && acpi_info.overrides[irq].present
                 ? acpi_info.overrides[irq].gsi : irq;
    for (size_t i = 0; i < acpi_info.ioapic_count; ++i) {
        uint32_t base = acpi_info.ioapics[i].gsi_base;
        uint32_t pins = ((ioapic_read(acpi_info.ioapics[i].address, 1) >> 16) & 0xff) + 1;
        if (gsi >= base && gsi < base + pins) {
            *address = acpi_info.ioapics[i].address;
            *reg = 0x10 + (gsi - base) * 2;
            return true;
        }
    }
    return false;
}

void ioapic_mask(unsigned int irq)
{
    uint32_t address, reg;
    if (find_pin(irq, &address, &reg)) {
        ioapic_write(address, reg, LVT_MASKED);
    }
}

void ioapic_route(unsigned int irq, uint8_t vector)
{
    uint32_t low = vector, address, reg;
    if (irq < 16 && acpi_info.overrides[irq].present) {
        uint16_t flags = acpi_info.overrides[irq].flags;
        if ((flags & 3) == 3) {
            low |= 1 << 13;
        }
        if (((flags >> 2) & 3) == 3) {
            low |= 1 << 15;
        }
    }
    if (find_pin(irq, &address, &reg)) {
        ioapic_write(address, reg + 1, cpus[0].apic_id << 24);
        ioapic_write(address, reg, low);
    }
}

void apic_timer_set(uint32_t initial)
{
    lapic_write(LAPIC_TIMER_INITIAL, initial);
}

uint32_t apic_timer_read(void)
{
    return lapic_read(LAPIC_TIMER_CURRENT);
}

void apic_timer_start(void)
{
    extern uint64_t time_lapic_hz;
    timer_period = (uint32_t)(time_lapic_hz / TIMER_HZ);
    lapic_write(LAPIC_LVT_TIMER, VECTOR_LOCAL_TIMER | TIMER_PERIODIC);
    lapic_write(LAPIC_TIMER_INITIAL, timer_period);
}
