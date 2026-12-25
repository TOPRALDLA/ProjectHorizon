# Architecture

## Scope

Project Horizon is one integrated system built around the Horizon Kernel, a monolithic x86_64 kernel. Applications run in ring 3 in separate
address spaces. The desktop compositor and a recovery shell run in the kernel.
See [docs/USERSPACE.md](docs/USERSPACE.md).

## Boot path

GRUB reads the Multiboot2 header in the first 32 KiB of the ELF image and
enters 32-bit protected mode. `boot.S` checks the handoff magic and long-mode
support, maps the first 4 GiB with 2 MiB pages, loads a transition GDT, and
calls `kernel_main` on a 32 KiB stack. The kernel then initializes, in order:

1. COM1, the GDT and TSS, and the IDT; `int3` verifies exception delivery
2. Boot information, CPU identification, and NX/write protection
3. Page allocator, final page tables, display, and terminals
4. ACPI tables, SMBIOS, PIC, local APIC, clock calibration, and PIT
5. Interrupts are enabled; tick delivery is checked through the PIC and then
   through the I/O APIC
6. Scheduler, remaining processors, and keyboard
7. An init thread unpacks the initial files, mounts the Horizon disk if present,
   and starts the mouse, the desktop, and one login program per terminal

## Interrupts

See [docs/INTERRUPTS.md](docs/INTERRUPTS.md) for the GDT, IDT, exception, PIC,
and PIT design and the interrupt calling convention.

## Memory

The kernel image is linked at 1 MiB. RAM is identity mapped; kernel code is
read-only and executable, constants are read-only, and other memory is not
executable. Page zero is unmapped. See [docs/MEMORY.md](docs/MEMORY.md).

## Processors and threads

Processors listed in the ACPI MADT are started one at a time with
INIT-SIPI-SIPI through a trampoline below 1 MiB. Each CPU has its own GDT, TSS,
interrupt stacks, idle thread, and local APIC timer; `GS` points to its
`struct cpu`. See [docs/SCHEDULER.md](docs/SCHEDULER.md).

## Terminals

Each virtual terminal keeps a ring of character cells. Only changed cells of
the active terminal are drawn. Output is UTF-8 with a small set of ANSI escape
sequences, so the same shell also works on the serial port.

## Compilation

The kernel uses the System V calling convention without a host C library, red
zone, or SIMD registers. Interrupt entry therefore saves only general-purpose
registers.
