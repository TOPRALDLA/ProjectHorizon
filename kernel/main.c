#include <ttos/cpu.h>
#include <ttos/gui.h>
#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/memory.h>
#include <ttos/multiboot.h>
#include <ttos/platform.h>
#include <ttos/process.h>
#include <ttos/sched.h>
#include <ttos/serial.h>
#include <ttos/shell.h>
#include <ttos/storage.h>
#include <ttos/tty.h>
#include <ttos/usb.h>
#include <ttos/version.h>
#include <ttos/vfs.h>

static char boot_interrupt_stacks[IST_COUNT * IST_STACK_SIZE] __attribute__((aligned(16)));

static void init_descriptors(void)
{
    gdt_init(&cpus[0], boot_interrupt_stacks);
    idt_init();
    if (!gdt_validate()) {
        panic("GDT validation failed");
    }
    kprintf("GDT: loaded and validated\n");
    if (!idt_validate()) {
        panic("IDT validation failed");
    }
    kprintf("IDT: 256 gates loaded and validated\n");
    __asm__ volatile("int3");
    if (breakpoint_count != 1) {
        panic("breakpoint exception was not delivered");
    }
}

static void init_memory(void)
{
    pmm_init();
    paging_init();
    struct memory_stats stats;
    memory_get_stats(&stats);
    kprintf("Memory: %lu MiB usable, %lu MiB free, NX %s\n", stats.total_pages / 256,
            stats.free_pages / 256, cpu_identity.nx ? "on" : "unavailable");
}

static void init_display(void)
{
    char description[64];
    display_init();
    tty_init();
    if (tty_get(0) != NULL) {
        log_attach_tty(tty_get(0));
    }
    display_describe(description, sizeof(description));
    kprintf("Display: %s\n", description);
}

static bool ticks_advance(void)
{
    uint64_t before = kernel_ticks();
    time_delay_us(60000);
    return kernel_ticks() >= before + 3;
}

static void init_interrupts(void)
{
    irq_init();
    kprintf("PIC: remapped to vectors %#x-%#x\n", VECTOR_IRQ_BASE, VECTOR_IRQ_BASE + 15);
    apic_init();
    time_init();
    if (!pit_init(TIMER_HZ)) {
        panic("PIT initialization failed");
    }
    __asm__ volatile("sti");
    bool working = ticks_advance();
    kprintf("Timer: %s through 8259 PIC (%lu ticks)\n",
            working ? "interrupts received" : "no interrupts", kernel_ticks());
    if (ioapic_present() && !boot_option("noapic", NULL, 0)) {
        irq_switch_to_ioapic();
        working = ticks_advance();
        kprintf("Timer: %s through I/O APIC (%lu ticks)\n",
                working ? "interrupts received" : "no interrupts", kernel_ticks());
    }
    if (!working) {
        kernel_ticks_use_local_timer();
        kprintf("Timer: using the local APIC timer for kernel ticks\n");
    }
}

/* Her terminalde giriş programını çalışır tutar; başlamazsa çekirdek kabuğu açılır. */
static void session_thread(void *argument)
{
    struct tty *tty = argument;
    static const char *const argv[] = { "login", NULL };
    struct process_options options = { .path = "/bin/login", .argv = argv, .cwd = "/", .tty = tty,
                                       .detached = true };
    for (;;) {
        int pid = process_spawn(&options);
        if (pid < 0) {
            kprintf("%s: /bin/login failed (%d), starting the kernel shell\n", tty_name(tty), pid);
            shell_thread(tty);
        }
        bool running = true;
        while (running) {
            thread_sleep_ms(200);
            process_owner((uint32_t)pid, &running);
        }
    }
}

/* Zamanlayıcı gerektiren hizmetleri sırayla açar. */
static void init_thread(void *argument)
{
    (void)argument;
    vfs_init();
    vfs_unpack_tar((const void *)boot_info.module_start, boot_info.module_end - boot_info.module_start);
    storage_init();
    kprintf("Mouse: %s\n", mouse_init() ? "PS/2 ready" : "not found");
    usb_init();
    bool rescue = boot_option("kshell", NULL, 0) || boot_info.module_end == 0;
    if (!rescue && !boot_option("text", NULL, 0) && !gui_start()) {
        kprintf("MiyabiLand: no usable display, staying in text mode\n");
    }
    kprintf("Starting terminals\n");
    char name[24];
    for (unsigned int i = 0; i <= TTY_COUNT; ++i) {
        struct tty *tty = i < TTY_COUNT ? tty_get(i) : tty_serial();
        if (tty == NULL) {
            continue;
        }
        snprintf(name, sizeof(name), "%s/%s", rescue ? "shell" : "session", tty_name(tty));
        if (thread_create(name, rescue ? shell_thread : session_thread, tty) == NULL) {
            kprintf("Could not start %s\n", name);
        }
    }
}

_Noreturn void kernel_main(uint32_t magic, uintptr_t boot_information)
{
    serial_init();
    if (magic != 0x36d76289 || boot_information == 0) {
        serial_write(TTOS_KERNEL_NAME ": invalid Multiboot2 handoff\n");
        cpu_halt();
    }
    serial_write(TTOS_NAME "\n");
    serial_write(TTOS_KERNEL_NAME "\n");
    serial_write("Architecture: x86_64\n");
    serial_write("Boot protocol: Multiboot2\n");
    serial_write("Kernel initialized successfully.\n");

    kprintf("%s %s (%s)\n", TTOS_KERNEL_NAME, TTOS_VERSION, TTOS_CODENAME);
    init_descriptors();
    multiboot_parse(boot_information);
    cpu_identify();
    cpu_enable_features();
    init_memory();
    init_display();
    kprintf("CPU: %s (family %u model %u stepping %u)\n", cpu_identity.brand,
            cpu_identity.family, cpu_identity.model, cpu_identity.stepping);

    uint32_t registers[4];
    cpuid(1, 0, registers);
    cpus[0].apic_id = registers[1] >> 24;
    if ((read_msr(0x1b) & (1UL << 10)) != 0) {
        cpus[0].apic_id = (uint32_t)read_msr(0x802);
    }
    cpus[0].online = true;
    acpi_init();
    smbios_init();
    init_interrupts();
    sched_init_cpu(&cpus[0]);
    smp_init();

    char layout[8];
    if (boot_option("keymap", layout, sizeof(layout)) && !keyboard_set_layout(layout)) {
        kprintf("Keyboard: unknown layout '%s'\n", layout);
    }
    kprintf("Keyboard: %s, layout %s\n",
            keyboard_init() ? "PS/2 controller ready" : "no PS/2 controller", keyboard_layout());
    serial_enable_interrupts();
    apic_timer_start();
    if (thread_create("init", init_thread, NULL) == NULL) {
        panic("could not start init");
    }
    sched_idle();
}
