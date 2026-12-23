<div align="center">

# TTOS

**TopraksThingsOS**

An independent Unix-like operating system built from scratch.

`x86_64` · `C / Assembly` · `GRUB 2 / Multiboot2` · `UEFI`

</div>

---

## Overview

TTOS is an experimental, monolithic operating system for x86_64. Its
freestanding kernel starts through GRUB 2, transitions to 64-bit long mode,
and writes its identification to the COM1 serial port.

The project is at **First Boot**, the `v0.1.0-alpha.1` development milestone.
The kernel halts after printing its identification. Interrupt handling,
memory allocation, scheduling, filesystems, and userspace are planned.

## Implemented

- Multiboot2 entry and 32-bit to 64-bit transition
- Initial GDT, temporary identity mapping, and kernel stack
- Freestanding C kernel and polled COM1 serial output
- ELF structure checks and a QEMU UEFI serial boot test

QEMU UEFI boot was verified using EDK II firmware and a separately assembled
GRUB EFI test ISO. The Linux `grub-mkrescue` path remains unverified.
See the [changelog](CHANGELOG.md) for test details.

## Build and run

Use Linux or WSL with an `x86_64-elf` GCC toolchain, GNU Make, GRUB EFI
utilities and modules, xorriso, Node.js, QEMU, and OVMF. Setup and firmware
paths are documented in the [build guide](docs/BUILD.md).

```sh
make             # Build the kernel
make check-elf   # Check the ELF and Multiboot2 header
make iso         # Build the GRUB EFI ISO
make boot-test   # Verify serial output in QEMU with UEFI
make run         # Run with serial output in the terminal
```

Generated files are placed in `build/` and excluded from Git.

## Project layout

```text
boot/grub/          GRUB configuration
kernel/             Kernel entry and x86_64 serial driver
include/ttos/       Kernel headers
linker/             ELF linker script
scripts/            ISO and QEMU tooling
tests/              ELF validation
docs/               Build and subsystem documentation
```

## Documentation

- [Architecture](ARCHITECTURE.md) — boot path and current limitations
- [Roadmap](ROADMAP.md) — planned milestones
- [Changelog](CHANGELOG.md) — changes and verification results
- [Contributing](CONTRIBUTING.md) — development workflow

## License

TTOS is licensed under the [Apache License 2.0](LICENSE).