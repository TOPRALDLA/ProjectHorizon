<div align="center">

# Project Horizon

**Horizon Kernel · MiyabiLand**

An independent Unix-like operating system built from scratch.

`x86_64` · `C / Assembly` · `GRUB 2 / Multiboot2` · `UEFI`

</div>

---

## Overview

Project Horizon is an experimental, monolithic operating system for x86_64. The
freestanding Horizon Kernel starts through GRUB 2, brings up every processor, and opens
a desktop on the screen and a terminal on the COM1 serial port.

The project is at `v0.2.0-alpha.3`, **MiyabiLand**. It boots to a graphical
desktop with user accounts, separately running programs, and a package manager.
There is no networking or sound support yet.

## Implemented

- Multiboot2 boot on UEFI and BIOS, with framebuffer or VGA text output
- Per-CPU GDT and TSS, 256-entry IDT, and reports for all CPU exceptions
- IRQ registration on top of the 8259 PIC or the I/O APIC, and a PIT tick counter
- Physical page allocator, W^X identity paging, and a kernel heap
- SMP startup through ACPI and preemptive kernel threads on all CPUs
- Four virtual terminals (Alt+F1 to Alt+F4), scrollback, and a serial terminal
- PS/2 and USB keyboards and mice, with Turkish Q and US layouts
- xHCI (USB 3) driver with hubs and hot plugging
- DOOM in a resizable desktop window, with the free Freedoom game data
- User mode processes, system calls, accounts, and file permissions
- MiyabiLand-style desktop and MiyabiDM-style login and lock screens
- Files, terminal, notes, packages, settings, and system monitor applications
- `ttpkg` package manager and optional storage on a SATA disk
- Recovery kernel shell with `hfetch`, `cpus`, `bench`, `ps`, `selftest`, and more

USB needs an xHCI controller; USB storage is not supported. See the
[changelog](CHANGELOG.md) for test results and limitations.

## Build and run

Use Linux or WSL with GCC (`x86_64-elf-gcc` is preferred, a native x86_64 GCC
also works), GNU Make, GRUB utilities and modules, xorriso, mtools, Node.js,
QEMU, and OVMF. Details are in the [build guide](docs/BUILD.md).

```sh
make             # Build the kernel
make doom-data   # Optional: download the Freedoom data to include DOOM
make iso         # Build the bootable ISO
make test        # Check the ELF and run all QEMU boot scenarios
make run         # Run in a QEMU window
make run-serial  # Run with only the serial terminal
```

`make run` creates `build/disk.img`, a blank virtual disk. Turn on the disk option
during first setup to keep files after a restart.

Type `help` at the prompt to list commands. Generated files are placed in
`build/` and excluded from Git.

## Project layout

```text
assets/               Fonts and icons
boot/grub/            GRUB configuration
kernel/               Memory, scheduler, terminals, shell, and tests
kernel/arch/x86_64/   Boot, descriptors, interrupts, SMP, and device drivers
include/ttos/         Kernel headers
linker/               ELF linker script
lib/                  Code shared by the kernel and programs
user/                 User library, commands, and applications
packages/             Packages placed in the ISO repository
ports/doom/           DOOM engine (GPL-2.0-or-later) and its Horizon port
scripts/              ISO and QEMU tooling
tests/                ELF validation
docs/                 Build and subsystem documentation
```

## Documentation

- [Architecture](ARCHITECTURE.md) — boot path and current limitations
- [Userspace](docs/USERSPACE.md) — processes, files, desktop, and packages
- [Interrupts](docs/INTERRUPTS.md) — descriptors, exceptions, IRQs, and timers
- [Roadmap](ROADMAP.md) — planned milestones
- [Changelog](CHANGELOG.md) — changes and verification results
- [Contributing](CONTRIBUTING.md) — development workflow

## Credits

- Toprak Baykuşlar
- Hakkı Demir

## License

Project Horizon is licensed under the [Apache License 2.0](LICENSE). The console font is
public domain and Miyabi Sans uses the SIL Open Font License; see [assets/README.md](assets/README.md).

DOOM is a separate program under the GNU GPL 2.0 or later, and Freedoom uses a
BSD license; see [ports/doom/README.md](ports/doom/README.md).
