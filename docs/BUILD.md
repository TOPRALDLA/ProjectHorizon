# Build and test

## Requirements

Use a Linux host or a Linux environment such as WSL. Install GNU Make, a
freestanding x86_64-elf GCC cross toolchain with GNU Binutils, GRUB 2 utilities
and x86_64 EFI modules, xorriso, Node.js 18 or later, QEMU x86_64, and OVMF.
On Debian or Ubuntu, the host-side packages include
`make grub-common grub-efi-amd64-bin xorriso nodejs qemu-system-x86 ovmf`.
The cross compiler is separate from these packages. The default compiler is
`x86_64-elf-gcc`. Override `CC` on the make command line if it is installed
under another name. Clean the build when changing compilers.

## Commands

| Command | Result |
| --- | --- |
| `make` | Build `build/ttos.elf` |
| `make check-elf` | Check ELF architecture, load segments, entry, and Multiboot2 header |
| `make iso` | Validate with GRUB and build `build/ttos.iso` |
| `make boot-test` | Boot with OVMF and check the actual serial output |
| `make test` | Run the ELF and UEFI boot checks |
| `make run` | Run QEMU with serial output in the terminal |
| `make debug` | Start QEMU paused with its GDB server on port 1234 |
| `make clean` | Remove generated build files |

The ISO script expects GRUB EFI modules at `/usr/lib/grub/x86_64-efi`.
Set `GRUB_EFI_DIR`, `GRUB_FILE`, or `GRUB_MKRESCUE` to override locations.
QEMU automatically uses common Linux OVMF paths. Set `OVMF_CODE` and
`OVMF_VARS` to matching firmware files when needed. Set `QEMU_BIN` to
override the emulator executable. Each run uses a temporary copy of the
firmware variables.

## Test interpretation

The ELF check validates the image structure. The boot test requires the five
identification lines from the kernel over serial within 60 seconds. It does
not test interrupts, memory management, or userspace. Record actual results
and environment details in the changelog before publishing a release.
