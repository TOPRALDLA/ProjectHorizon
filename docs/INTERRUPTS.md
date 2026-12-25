# Interrupts

## GDT and TSS

`gdt.c` builds one GDT per CPU: null, kernel code (`0x08`), kernel data
(`0x10`), and a 64-bit TSS (`0x18`). `CS` is reloaded with a far return. The
TSS provides separate stacks for double fault, NMI, and machine check, so these
are reported even when the current stack is unusable. `gdt_validate` compares
the loaded GDTR, selectors, and descriptors with the expected values.

## IDT and calling convention

`idt.c` fills 256 interrupt gates that point to 16-byte stubs in
`interrupts.S`. A stub pushes a zero error code if the CPU did not push one,
then the vector number. The common path saves 15 general-purpose registers and
calls `interrupt_dispatch(struct interrupt_frame *)` with a 16-byte aligned
stack. Interrupts stay disabled until `iretq`.

| Vectors | Use |
| --- | --- |
| 0-31 | CPU exceptions |
| 32-47 | Device IRQ 0-15 |
| 239 | Local APIC timer, drives the scheduler |
| 240 | Reschedule request from another CPU |
| 255 | Spurious local APIC interrupt |

## Exceptions

`exceptions.c` prints the name, vector, error code, registers, and a backtrace,
stops the other CPUs with an NMI, and halts. A breakpoint is the exception: it
is reported and execution continues. Test this with `crash null`,
`crash opcode`, and `selftest`. Resolve addresses with
`addr2line -e build/horizon.elf ADDRESS`.

## Device IRQs

`irq.c` separates drivers from the interrupt controller. `irq_register` binds
one handler to an IRQ, `irq_unmask` enables it, and the layer sends the
End-of-Interrupt after the handler returns.

The 8259 pair in `pic.c` is remapped to vector 32 and used first. If ACPI
describes an I/O APIC, active IRQs move to it and the PIC is masked. The
`noapic` kernel parameter keeps the PIC. Spurious IRQ 7 and 15 are detected
through the in-service register.

## Timers

`pit.c` programs PIT channel 0 and counts IRQ 0 in `kernel_ticks()`; the
frequency is a `pit_init` argument, currently 100 Hz. If no PIT interrupt
arrives, CPU 0's local APIC timer advances the counter instead. `time_ns()`
uses the TSC, calibrated with the ACPI PM timer or the PIT.
