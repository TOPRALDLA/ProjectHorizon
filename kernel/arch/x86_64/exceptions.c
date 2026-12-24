#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/platform.h>
#include <ttos/process.h>
#include <ttos/sched.h>
#include <ttos/serial.h>
#include <ttos/tty.h>

enum { EXCEPTION_NMI = 2, EXCEPTION_BREAKPOINT = 3, EXCEPTION_PAGE_FAULT = 14 };

bool panic_in_progress;
volatile uint64_t breakpoint_count;

static const char *const exception_names[32] = {
    "Divide error", "Debug", "Non-maskable interrupt", "Breakpoint",
    "Overflow", "Bound range exceeded", "Invalid opcode", "Device not available",
    "Double fault", "Coprocessor segment overrun", "Invalid TSS", "Segment not present",
    "Stack-segment fault", "General protection fault", "Page fault", "Reserved",
    "x87 floating-point error", "Alignment check", "Machine check", "SIMD floating-point error",
    "Virtualization exception", "Control protection exception", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved",
    "Hypervisor injection exception", "VMM communication exception", "Security exception", "Reserved",
};

static void panic_begin(void)
{
    __asm__ volatile("cli");
    if (__atomic_exchange_n(&panic_in_progress, true, __ATOMIC_SEQ_CST)) {
        cpu_halt();
    }
    apic_broadcast_nmi();
    time_delay_us(2000);
    log_break_lock();
    tty_break_locks();
    serial_break_lock();
}

static void print_backtrace(uint64_t rbp)
{
    kprintf("Backtrace:");
    for (int depth = 0; depth < 12; ++depth) {
        if (rbp < 0x1000 || (rbp & 7) != 0 || rbp >= 0x100000000UL) {
            break;
        }
        const uint64_t *frame = (const uint64_t *)rbp;
        if (frame[1] == 0) {
            break;
        }
        kprintf(" %lx", frame[1]);
        if (frame[0] <= rbp) {
            break;
        }
        rbp = frame[0];
    }
    kprintf("\n\033[1;31mSystem halted.\033[0m\n");
}

_Noreturn void panic(const char *format, ...)
{
    char message[256];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    panic_begin();
    kprintf("\n\033[1;31mKERNEL PANIC:\033[0m %s\n", message);
    print_backtrace((uint64_t)__builtin_frame_address(0));
    cpu_halt();
}

_Noreturn static void exception_panic(const struct interrupt_frame *f)
{
    uint64_t cr2;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    panic_begin();
    struct cpu *cpu = this_cpu();
    kprintf("\n\033[1;31mKERNEL PANIC:\033[0m %s (vector %lu, error %#lx) on CPU %u, thread %s\n",
            exception_names[f->vector], f->vector, f->error, cpu->index,
            cpu->current != NULL ? cpu->current->name : "none");
    if (f->vector == EXCEPTION_PAGE_FAULT) {
        kprintf("Invalid %s at address %#lx\n",
                (f->error & 16) != 0 ? "execute" : (f->error & 2) != 0 ? "write" : "read", cr2);
    }
    kprintf("RIP %016lx RSP %016lx RFLAGS %016lx\n", f->rip, f->rsp, f->rflags);
    kprintf("RAX %016lx RBX %016lx RCX %016lx\n", f->rax, f->rbx, f->rcx);
    kprintf("RDX %016lx RSI %016lx RDI %016lx\n", f->rdx, f->rsi, f->rdi);
    kprintf("RBP %016lx R8  %016lx R9  %016lx\n", f->rbp, f->r8, f->r9);
    kprintf("R10 %016lx R11 %016lx R12 %016lx\n", f->r10, f->r11, f->r12);
    kprintf("R13 %016lx R14 %016lx R15 %016lx\n", f->r13, f->r14, f->r15);
    print_backtrace(f->rbp);
    cpu_halt();
}

void exception_handle(struct interrupt_frame *frame)
{
    if (frame->vector == EXCEPTION_NMI && panic_in_progress) {
        cpu_halt();
    }
    if (frame->vector == EXCEPTION_BREAKPOINT) {
        /* int3 bir trap'tir: RIP sonraki komutu gösterir, güvenle dönülür. */
        if ((frame->cs & 3) != 0) {
            process_fault("Breakpoint", frame->rip);
        }
        ++breakpoint_count;
        kprintf("Exception: Breakpoint (vector 3) at RIP %#lx, continuing\n", frame->rip);
        return;
    }
    if ((frame->cs & 3) != 0 && frame->vector != EXCEPTION_NMI && frame->vector != 8
        && frame->vector != 18) {
        process_fault(exception_names[frame->vector], frame->rip);
    }
    exception_panic(frame);
}
