# Architecture

## Scope

TTOS is designed as a monolithic x86_64 kernel with a future userspace.
Only the initial boot path and serial output are implemented.

## Boot path

GRUB reads the Multiboot2 header in the first 32 KiB of the ELF image.
The standard Multiboot2 entry begins in 32-bit protected mode. The entry
checks the handoff magic, checks long-mode support, builds identity mappings
for the first GiB using 2 MiB pages, and loads a minimal GDT. It enables
PAE and long mode, then transfers to 64-bit code on a 32 KiB stack.
The boot information address is passed to the C entry as the second argument.

The linker places the image at 1 MiB and asserts that it fits in the initial
mapping. The kernel uses the System V x86_64 calling convention and is compiled
without a host C library or red zone. COM1 output is polled and bounded so an
unavailable transmitter does not stall the kernel forever.

## Current limitations

Interrupts remain disabled. The transition GDT has no userspace descriptors,
and no IDT or exception handlers are installed. The kernel checks that the
boot information pointer is nonzero but does not yet parse its contents.
The initial mapping is temporary and covers only the first GiB. The kernel
halts after writing its identification.

## Next steps

Install an IDT and exception handlers before enabling interrupts. Parse and
validate the Multiboot2 memory map before introducing a physical allocator.
Further subsystem work follows [ROADMAP.md](ROADMAP.md).

The handoff follows the
[Multiboot2 specification](https://www.gnu.org/software/grub/manual/multiboot2/multiboot.html).
