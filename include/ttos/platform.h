#ifndef TTOS_PLATFORM_H
#define TTOS_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TIMER_HZ 100
#define MAX_IOAPICS 16

struct ioapic_info {
    uint32_t address, gsi_base;
};

struct irq_override {
    bool present;
    uint32_t gsi;
    uint16_t flags;
};

struct acpi_info {
    bool present;
    uint64_t lapic_address;
    struct ioapic_info ioapics[MAX_IOAPICS];
    size_t ioapic_count;
    struct irq_override overrides[16];
    uint32_t pm_timer_port;
};

struct machine_info {
    char vendor[48];
    char product[64];
    char firmware[64];
};

struct rtc_time {
    unsigned int year, month, day, hour, minute, second;
};

struct pci_device {
    uint8_t bus, slot, function, class_code, subclass;
    uint16_t vendor, device;
};

extern struct acpi_info acpi_info;
extern struct machine_info machine_info;

void acpi_init(void);
_Noreturn void power_off(void);
_Noreturn void power_reboot(void);

void apic_init(void);
void apic_enable_cpu(void);
uint32_t apic_id(void);
void apic_eoi(void);
void apic_send_ipi(uint32_t destination, uint32_t command);
void apic_broadcast_nmi(void);
void apic_use_virtual_wire(bool enable);
void apic_timer_start(void);
void apic_timer_set(uint32_t initial);
uint32_t apic_timer_read(void);
bool ioapic_present(void);
void ioapic_route(unsigned int irq, uint8_t vector);
void ioapic_mask(unsigned int irq);

struct interrupt_frame;
typedef void (*irq_handler)(unsigned int irq, struct interrupt_frame *frame);
void irq_init(void);
bool irq_register(unsigned int irq, irq_handler handler);
void irq_mask(unsigned int irq);
void irq_unmask(unsigned int irq);
void irq_dispatch(struct interrupt_frame *frame);
void irq_switch_to_ioapic(void);
const char *irq_controller_name(void);

void pic_init(uint8_t vector_base);
void pic_mask(unsigned int irq);
void pic_unmask(unsigned int irq);
void pic_mask_all(void);
void pic_eoi(unsigned int irq);
bool pic_is_spurious(unsigned int irq);

bool pit_init(uint32_t frequency);
uint32_t pit_frequency(void);
uint64_t kernel_ticks(void);
void kernel_ticks_use_local_timer(void);
void kernel_ticks_local(void);

void time_init(void);
uint64_t time_ns(void);
uint64_t time_tsc_khz(void);
void time_delay_us(uint64_t microseconds);
void rtc_read(struct rtc_time *time);

void smbios_init(void);
typedef void (*pci_callback)(const struct pci_device *device, void *context);
uint32_t pci_read(const struct pci_device *device, uint32_t offset);
void pci_write(const struct pci_device *device, uint32_t offset, uint32_t value);
void pci_enumerate(pci_callback callback, void *context);
const char *pci_vendor_name(uint16_t vendor);
const char *pci_class_name(uint8_t class_code, uint8_t subclass);

bool keyboard_init(void);
void keyboard_scancode(uint8_t code, bool extended, bool pressed);
bool mouse_init(void);
bool keyboard_set_layout(const char *name);
const char *keyboard_layout(void);

#endif
