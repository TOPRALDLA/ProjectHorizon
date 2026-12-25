# Build and test

## Requirements

Use a Linux host or a Linux environment such as WSL. On Debian or Ubuntu:

```sh
sudo apt install make gcc grub-common grub-efi-amd64-bin grub-pc-bin \
    xorriso mtools nodejs qemu-system-x86 ovmf
```

`grub-pc-bin` is needed only for BIOS boot. The build uses `x86_64-elf-gcc`
when it is on the path and the native GCC otherwise. Override `CC` on the make
command line to choose another compiler, and clean the build when changing it.

## Commands

| Command | Result |
| --- | --- |
| `make` | Build `build/horizon.elf` |
| `make check-elf` | Check ELF architecture, load segments, entry, and Multiboot2 header |
| `make doom-data` | Download Freedoom with curl and unzip and check its SHA-256, so that the ISO includes DOOM |
| `make iso` | Validate with GRUB and build `build/horizon.iso` (volume label `HORIZON`) |
| `make boot-test` | Run all QEMU boot scenarios |
| `make test` | Run the ELF check and the boot scenarios |
| `make run` | Run QEMU in a window, with the serial terminal on standard output |
| `make run-serial` | Run QEMU without a window |
| `make debug` | Start QEMU paused with its GDB server on port 1234 |
| `make clean` | Remove generated build files |

## Environment variables

- `HORIZON_CPUS`: number of CPUs for `make run` (default 4)
- `HORIZON_MEMORY`: QEMU memory size (default 512M)
- `HORIZON_DISK`: disk image for `make run` (default `build/disk.img`)
- `HORIZON_ACCEL=tcg`: use software emulation even when KVM is available
- `HORIZON_TEST_JOBS`: boot scenarios to run at the same time (default 3)
  The former `TTOS_*` names of these variables still work.
- `QEMU_BIN`, `OVMF_CODE`, `OVMF_VARS`: override the emulator and firmware
- `GRUB_FILE`, `GRUB_MKRESCUE`, `GRUB_EFI_DIR`: override GRUB. Setting
  `GRUB_EFI_DIR` builds a UEFI-only image from that module directory.

## Kernel parameters

Add these to the `multiboot2` line in `boot/grub/grub.cfg`:

- `keymap=tr` or `keymap=us`: keyboard layout
- `maxcpus=N`: limit the number of processors
- `text`: start without the desktop
- `kshell`: start the kernel shell without accounts or the desktop
- `noapic`: deliver device IRQs through the 8259 PIC

## Test interpretation

Each scenario boots the ISO, checks the boot log, and types commands into the
serial terminal. The desktop scenario also creates an account,
installs a package, restarts, and checks the saved files. Kernel shell scenarios
run `selftest`, which covers descriptors,
exceptions, ticks, memory, and locking across CPUs. Two scenarios crash the
kernel on purpose and check the report. Emulator tests do not prove that the
kernel works on physical hardware. Record actual results in the changelog.
