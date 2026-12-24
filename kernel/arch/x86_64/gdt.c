#include <ttos/cpu.h>

/*
 * Her işlemcinin kendi GDT'si ve TSS'i vardır. TSS'teki IST yığınları, normal
 * yığın bozuk olsa bile NMI, double fault ve machine check'in çalışmasını sağlar.
 */

enum {
    KERNEL_CODE = 0x08,
    KERNEL_DATA = 0x10,
    KERNEL_TSS = 0x18,
    MSR_GS_BASE = 0xc0000101,
};

#define CODE_DESCRIPTOR 0x00af9a000000ffffUL
#define DATA_DESCRIPTOR 0x00cf92000000ffffUL
#define ACCESSED_BIT (1UL << 40)
#define RING3 (3UL << 45)

struct descriptor_pointer {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

void gdt_init(struct cpu *cpu, char *interrupt_stacks)
{
    cpu->self = cpu;
    cpu->index = (uint32_t)(cpu - cpus);
    cpu->tss.io_map_base = sizeof(cpu->tss);
    for (uint64_t i = 0; i < IST_COUNT; ++i) {
        cpu->tss.ist[i] = (uint64_t)interrupt_stacks + (i + 1) * IST_STACK_SIZE;
    }

    uint64_t base = (uint64_t)&cpu->tss;
    cpu->gdt[0] = 0;
    cpu->gdt[1] = CODE_DESCRIPTOR;
    cpu->gdt[2] = DATA_DESCRIPTOR;
    cpu->gdt[3] = (sizeof(cpu->tss) - 1) | ((base & 0xffffff) << 16)
                | (0x89UL << 40) | (((base >> 24) & 0xff) << 56);
    cpu->gdt[4] = base >> 32;
    cpu->gdt[5] = DATA_DESCRIPTOR | RING3;
    cpu->gdt[6] = CODE_DESCRIPTOR | RING3;

    struct descriptor_pointer gdtr = { sizeof(cpu->gdt) - 1, (uint64_t)cpu->gdt };
    /* CS doğrudan yazılamaz; far return ile yeniden yüklenir. */
    __asm__ volatile(
        "lgdt %0\n\t"
        "pushq $0x08\n\t"
        "leaq 1f(%%rip), %%rax\n\t"
        "pushq %%rax\n\t"
        "lretq\n"
        "1:\n\t"
        "movw $0x10, %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%ss\n\t"
        "xorl %%eax, %%eax\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        "movw $0x18, %%ax\n\t"
        "ltr %%ax"
        : : "m"(gdtr) : "rax", "memory");
    /* GS seçicisini yazmak tabanı sıfırlar; taban bu yüzden en son ayarlanır. */
    write_msr(MSR_GS_BASE, (uint64_t)cpu);
}

bool gdt_validate(void)
{
    struct cpu *cpu = this_cpu();
    struct descriptor_pointer gdtr;
    uint16_t cs, ds, ss, tr;
    __asm__ volatile("sgdt %0" : "=m"(gdtr));
    __asm__ volatile("mov %%cs, %0; mov %%ds, %1; mov %%ss, %2; str %3"
                     : "=r"(cs), "=r"(ds), "=r"(ss), "=r"(tr));
    return gdtr.base == (uint64_t)cpu->gdt && gdtr.limit == sizeof(cpu->gdt) - 1
        && (cpu->gdt[1] | ACCESSED_BIT) == (CODE_DESCRIPTOR | ACCESSED_BIT)
        && (cpu->gdt[2] | ACCESSED_BIT) == (DATA_DESCRIPTOR | ACCESSED_BIT)
        && ((cpu->gdt[3] >> 40) & 0xff) == 0x8b
        && cs == KERNEL_CODE && ds == KERNEL_DATA && ss == KERNEL_DATA && tr == KERNEL_TSS;
}
