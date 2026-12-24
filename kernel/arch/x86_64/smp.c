#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/memory.h>
#include <ttos/multiboot.h>
#include <ttos/platform.h>
#include <ttos/sched.h>

enum { AP_STACK_PAGES = 4, IPI_INIT = 0x4500, IPI_STARTUP = 0x4600, MSR_EFER = 0xc0000080 };

extern char trampoline_start[], trampoline_end[], trampoline_long[], trampoline_gdt_pointer[];
extern char trampoline_target[], trampoline_cr3[], trampoline_efer[];
extern char trampoline_stack[], trampoline_cpu[], trampoline_entry[];

static uint8_t *page;

static void patch(const char *symbol, uint64_t value, size_t size)
{
    memcpy(page + (symbol - trampoline_start), &value, size);
}

_Noreturn static void ap_main(struct cpu *cpu)
{
    cpu_enable_features();
    gdt_init(cpu, (char *)cpu->tss.ist[0]);
    idt_load();
    apic_enable_cpu();
    sched_init_cpu(cpu);
    __atomic_fetch_add(&cpu_online_count, 1, __ATOMIC_SEQ_CST);
    __atomic_store_n(&cpu->online, true, __ATOMIC_RELEASE);
    apic_timer_start();
    sched_idle();
}

static bool wait_online(const struct cpu *cpu, unsigned int milliseconds)
{
    for (unsigned int i = 0; i < milliseconds * 20; ++i) {
        if (__atomic_load_n(&cpu->online, __ATOMIC_ACQUIRE)) {
            return true;
        }
        time_delay_us(50);
    }
    return false;
}

static bool start_cpu(struct cpu *cpu)
{
    char *stack = pmm_alloc(AP_STACK_PAGES);
    char *interrupt_stacks = pmm_alloc(IST_COUNT * IST_STACK_SIZE / PAGE_SIZE);
    if (stack == NULL || interrupt_stacks == NULL) {
        return false;
    }
    cpu->tss.ist[0] = (uint64_t)interrupt_stacks;
    patch(trampoline_stack, (uint64_t)stack + AP_STACK_PAGES * PAGE_SIZE, 8);
    patch(trampoline_cpu, (uint64_t)cpu, 8);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);

    uint32_t startup = IPI_STARTUP | (uint32_t)((uint64_t)page >> 12);
    apic_send_ipi(cpu->apic_id, IPI_INIT);
    time_delay_us(10000);
    apic_send_ipi(cpu->apic_id, startup);
    if (wait_online(cpu, 5)) {
        return true;
    }
    apic_send_ipi(cpu->apic_id, startup);
    if (wait_online(cpu, 200)) {
        return true;
    }
    /* Geç uyanıp trampoline'i bozmasın diye işlemci yeniden bekletilir. */
    apic_send_ipi(cpu->apic_id, IPI_INIT);
    time_delay_us(10000);
    return false;
}

void smp_init(void)
{
    uint64_t limit = MAX_CPUS;
    char value[16];
    if (boot_option("maxcpus", value, sizeof(value))) {
        parse_u64(value, &limit);
    }
    if (cpu_count > 1 && limit > 1) {
        page = pmm_alloc_low();
        if (page == NULL) {
            kprintf("SMP: no free page below 1 MiB, using one CPU\n");
            return;
        }
        paging_map((uint64_t)page, PAGE_SIZE, PAGE_WRITE | PAGE_EXEC);
        memcpy(page, trampoline_start, (size_t)(trampoline_end - trampoline_start));
        uint64_t base = (uint64_t)page;
        uint32_t gdt;
        memcpy(&gdt, trampoline_gdt_pointer + 2, 4);
        patch(trampoline_gdt_pointer + 2, base + gdt, 4);
        patch(trampoline_target, base + (uint64_t)(trampoline_long - trampoline_start), 4);
        patch(trampoline_cr3, paging_root(), 8);
        patch(trampoline_efer, read_msr(MSR_EFER) & ~(1UL << 10), 8);
        patch(trampoline_entry, (uint64_t)ap_main, 8);
        for (uint32_t i = 1; i < cpu_count && cpu_online_count < limit; ++i) {
            if (!start_cpu(&cpus[i])) {
                kprintf("SMP: CPU %u (APIC %u) did not start\n", i, cpus[i].apic_id);
            }
        }
        paging_map((uint64_t)page, PAGE_SIZE, PAGE_WRITE);
    }
    kprintf("SMP: %u/%u CPUs online\n", cpu_online_count, cpu_count);
}
