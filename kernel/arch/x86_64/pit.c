#include <ttos/cpu.h>
#include <ttos/io.h>
#include <ttos/log.h>
#include <ttos/platform.h>

enum { PIT_CHANNEL0 = 0x40, PIT_COMMAND = 0x43, PIT_BASE_HZ = 1193182 };

static volatile uint64_t ticks;
static uint32_t frequency_hz;
static bool local_timer_source;

static void pit_interrupt(unsigned int irq, struct interrupt_frame *frame)
{
    (void)irq;
    (void)frame;
    if (!local_timer_source) {
        __atomic_fetch_add(&ticks, 1, __ATOMIC_RELAXED);
    }
}

bool pit_init(uint32_t frequency)
{
    /* 16 bitlik bölen 19 Hz altını desteklemez. */
    if (frequency < 19 || frequency > PIT_BASE_HZ) {
        return false;
    }
    uint32_t divisor = (PIT_BASE_HZ + frequency / 2) / frequency;
    out_byte(PIT_COMMAND, 0x34);
    out_byte(PIT_CHANNEL0, (uint8_t)divisor);
    out_byte(PIT_CHANNEL0, (uint8_t)(divisor >> 8));
    frequency_hz = frequency;
    if (!irq_register(0, pit_interrupt)) {
        return false;
    }
    irq_unmask(0);
    kprintf("PIT: initialized at %u Hz (divisor %u)\n", frequency, divisor);
    return true;
}

uint32_t pit_frequency(void)
{
    return frequency_hz;
}

uint64_t kernel_ticks(void)
{
    return __atomic_load_n(&ticks, __ATOMIC_RELAXED);
}

/* Bazı yeni bilgisayarlarda PIT kapalıdır; o zaman sayacı CPU 0'ın timer'ı artırır. */
void kernel_ticks_use_local_timer(void)
{
    local_timer_source = true;
}

void kernel_ticks_local(void)
{
    if (local_timer_source && this_cpu()->index == 0) {
        __atomic_fetch_add(&ticks, 1, __ATOMIC_RELAXED);
    }
}
