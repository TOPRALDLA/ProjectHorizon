# Driver guide

## Current state

| Driver | Source in `kernel/arch/x86_64/` |
| --- | --- |
| COM1 serial port | `serial.c` |
| 8259 PIC, local APIC and I/O APIC | `pic.c`, `apic.c` |
| PIT, TSC, and hardware clock | `pit.c`, `time.c` |
| PS/2 keyboard | `keyboard.c` |
| PCI enumeration, SMBIOS, ACPI | `pci.c`, `smbios.c`, `acpi.c` |

The framebuffer and VGA text display is in `kernel/display.c`.

The xHCI driver is in `kernel/xhci.c` and turns HID reports into the same
events as PS/2 devices through `kernel/hid.c`. One thread polls all controllers
every timer tick and does not use interrupts.

## Adding a driver

Keep hardware-specific code under the architecture directory. Bound every
polling loop so that missing hardware cannot stall the kernel. Map device
memory with `paging_map` and `PAGE_UNCACHED` before other CPUs start, because
TLB shootdown is not implemented.

For an ISA interrupt, call `irq_register` with a handler and then `irq_unmask`.
Handlers run with interrupts disabled and must not block; use `sched_wake` to
wake a waiting thread. Add an emulator test or record the hardware used.
