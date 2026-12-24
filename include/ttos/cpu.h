#ifndef TTOS_CPU_H
#define TTOS_CPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_CPUS 256

enum {
    VECTOR_IRQ_BASE = 0x20,
    VECTOR_SYSCALL = 0x80,
    VECTOR_LOCAL_TIMER = 0xef,
    VECTOR_RESCHEDULE = 0xf0,
    VECTOR_SPURIOUS = 0xff,
};

struct thread;

struct tss {
    uint32_t reserved0;
    uint64_t rsp[3];
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t io_map_base;
} __attribute__((packed));

struct cpu {
    struct cpu *self;
    struct thread *current;
    struct thread *idle;
    uint32_t index;
    uint32_t apic_id;
    bool online;
    uint64_t ticks;
    uint64_t idle_ticks;
    uint64_t switches;
    uint64_t gdt[7];
    struct tss tss;
};

struct interrupt_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector, error;
    uint64_t rip, cs, rflags, rsp, ss;
};

enum { IST_COUNT = 3, IST_STACK_SIZE = 8192 };

struct cpu_identity {
    char vendor[13];
    char brand[49];
    char hypervisor[13];
    uint32_t family, model, stepping;
    uint32_t threads_per_core;
    bool nx;
};

extern struct cpu cpus[MAX_CPUS];
extern uint32_t cpu_count;
extern uint32_t cpu_online_count;
extern struct cpu_identity cpu_identity;

static inline struct cpu *this_cpu(void)
{
    struct cpu *cpu;
    __asm__ volatile("movq %%gs:0, %0" : "=r"(cpu));
    return cpu;
}

static inline uint64_t read_msr(uint32_t msr)
{
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
    return ((uint64_t)high << 32) | low;
}

static inline void write_msr(uint32_t msr, uint64_t value)
{
    __asm__ volatile("wrmsr" : : "a"((uint32_t)value), "d"((uint32_t)(value >> 32)),
                     "c"(msr) : "memory");
}

static inline void cpuid(uint32_t leaf, uint32_t subleaf, uint32_t registers[4])
{
    __asm__ volatile("cpuid" : "=a"(registers[0]), "=b"(registers[1]),
                     "=c"(registers[2]), "=d"(registers[3])
                     : "a"(leaf), "c"(subleaf));
}

static inline uint64_t read_tsc(void)
{
    uint32_t low, high;
    __asm__ volatile("lfence; rdtsc" : "=a"(low), "=d"(high));
    return ((uint64_t)high << 32) | low;
}

_Noreturn static inline void cpu_halt(void)
{
    for (;;) {
        __asm__ volatile("cli; hlt" : : : "memory");
    }
}

void cpu_identify(void);
void cpu_enable_features(void);
void gdt_init(struct cpu *cpu, char *interrupt_stacks);
bool gdt_validate(void);
void idt_init(void);
void idt_load(void);
bool idt_validate(void);
void exception_handle(struct interrupt_frame *frame);
extern volatile uint64_t breakpoint_count;
void smp_init(void);
_Noreturn void panic(const char *format, ...) __attribute__((format(printf, 1, 2)));
extern bool panic_in_progress;

#endif
