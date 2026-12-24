#include <ttos/cpu.h>
#include <ttos/platform.h>
#include <ttos/process.h>
#include <ttos/sched.h>

enum { STUB_SIZE = 16, INTERRUPT_GATE = 0x8e, USER_GATE = 0xee };

struct idt_entry {
    uint16_t offset_low, selector;
    uint8_t ist, type;
    uint16_t offset_middle;
    uint32_t offset_high, reserved;
};
_Static_assert(sizeof(struct idt_entry) == 16, "IDT entry size");

struct descriptor_pointer {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

extern char interrupt_stubs[], interrupt_stubs_end[];

static struct idt_entry idt[256];

static uint64_t gate_address(const struct idt_entry *entry)
{
    return entry->offset_low | ((uint64_t)entry->offset_middle << 16)
         | ((uint64_t)entry->offset_high << 32);
}

void idt_init(void)
{
    for (uint64_t i = 0; i < 256; ++i) {
        uint64_t address = (uint64_t)interrupt_stubs + i * STUB_SIZE;
        idt[i] = (struct idt_entry){
            .offset_low = (uint16_t)address,
            .selector = 0x08,
            .type = INTERRUPT_GATE,
            .offset_middle = (uint16_t)(address >> 16),
            .offset_high = (uint32_t)(address >> 32),
        };
    }
    idt[VECTOR_SYSCALL].type = USER_GATE;
    idt[8].ist = 1;
    idt[2].ist = 2;
    idt[18].ist = 3;
    idt_load();
}

void idt_load(void)
{
    struct descriptor_pointer idtr = { sizeof(idt) - 1, (uint64_t)idt };
    __asm__ volatile("lidt %0" : : "m"(idtr));
}

bool idt_validate(void)
{
    struct descriptor_pointer idtr;
    __asm__ volatile("sidt %0" : "=m"(idtr));
    if (idtr.base != (uint64_t)idt || idtr.limit != sizeof(idt) - 1
        || interrupt_stubs_end - interrupt_stubs != 256 * STUB_SIZE) {
        return false;
    }
    for (uint64_t i = 0; i < 256; ++i) {
        if (gate_address(&idt[i]) != (uint64_t)interrupt_stubs + i * STUB_SIZE
            || idt[i].type != (i == VECTOR_SYSCALL ? USER_GATE : INTERRUPT_GATE) || idt[i].selector != 0x08) {
            return false;
        }
    }
    return true;
}

/* interrupts.S buraya System V kuralıyla, ilk parametrede frame ile gelir. */
void interrupt_dispatch(struct interrupt_frame *frame)
{
    if (frame->vector < 32) {
        exception_handle(frame);
    } else if (frame->vector < VECTOR_IRQ_BASE + 16) {
        irq_dispatch(frame);
    } else if (frame->vector == VECTOR_LOCAL_TIMER) {
        /* EOI, thread değişiminden önce verilmeli; yoksa timer susar. */
        apic_eoi();
        kernel_ticks_local();
        sched_tick();
    } else if (frame->vector == VECTOR_RESCHEDULE) {
        apic_eoi();
        sched_reschedule_interrupt();
    } else if (frame->vector == VECTOR_SYSCALL) {
        syscall_handle(frame);
    } else if (frame->vector != VECTOR_SPURIOUS) {
        apic_eoi();
    }
    if ((frame->cs & 3) != 0) {
        process_check_killed();
    }
}
