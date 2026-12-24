#include <ttos/cpu.h>
#include <ttos/platform.h>

/*
 * Donanım IRQ katmanı. Sürücüler yalnız IRQ numarasını bilir; hattın PIC'ten mi
 * I/O APIC'ten mi geldiğini burası gizler. Kayıtlar açılışta CPU 0'da yapılır.
 * Handler, kesmeler kapalıyken çalışır; EOI'yi bu katman verir.
 */

enum { IRQ_COUNT = 16 };

static irq_handler handlers[IRQ_COUNT];
static uint16_t enabled;
static bool use_ioapic;

void irq_init(void)
{
    pic_init(VECTOR_IRQ_BASE);
}

bool irq_register(unsigned int irq, irq_handler handler)
{
    if (irq >= IRQ_COUNT || handler == NULL || handlers[irq] != NULL) {
        return false;
    }
    handlers[irq] = handler;
    return true;
}

void irq_mask(unsigned int irq)
{
    enabled &= (uint16_t)~(1U << irq);
    if (use_ioapic) {
        ioapic_mask(irq);
    } else {
        pic_mask(irq);
    }
}

void irq_unmask(unsigned int irq)
{
    enabled |= (uint16_t)(1U << irq);
    if (use_ioapic) {
        ioapic_route(irq, (uint8_t)(VECTOR_IRQ_BASE + irq));
    } else {
        pic_unmask(irq);
    }
}

void irq_dispatch(struct interrupt_frame *frame)
{
    unsigned int irq = (unsigned int)(frame->vector - VECTOR_IRQ_BASE);
    if (!use_ioapic && pic_is_spurious(irq)) {
        return;
    }
    if (handlers[irq] != NULL) {
        handlers[irq](irq, frame);
    }
    if (use_ioapic) {
        apic_eoi();
    } else {
        pic_eoi(irq);
    }
}

void irq_switch_to_ioapic(void)
{
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
    pic_mask_all();
    apic_use_virtual_wire(false);
    use_ioapic = true;
    for (unsigned int irq = 0; irq < IRQ_COUNT; ++irq) {
        if ((enabled & (1U << irq)) != 0) {
            irq_unmask(irq);
        }
    }
    if ((flags & 0x200) != 0) {
        __asm__ volatile("sti");
    }
}

const char *irq_controller_name(void)
{
    return use_ioapic ? "I/O APIC" : "8259 PIC";
}
