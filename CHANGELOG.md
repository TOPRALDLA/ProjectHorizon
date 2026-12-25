# Changelog

## v0.2.0-alpha.3 — USB and DOOM (experimental)

### Added

- xHCI (USB 3) driver for keyboards, mice with a wheel, and hubs, with hot
  plugging. `lsusb` lists the devices.
- DOOM as a desktop program with the Freedoom game data. It has no sound.
- Windows can receive key press and release events (`SYS_WINDOW_KEYS`).

### Limitations

- USB works only on xHCI controllers. USB storage, game controllers, touchpads,
  and tablets with absolute coordinates are not supported.
- USB was tested only with devices emulated by QEMU. Physical hardware and
  VirtualBox have not been tested.

### Verification

- `make test`: ELF check and ten QEMU boots, including one with only a USB
  keyboard and mouse behind a hub that also runs a DOOM demo.
- USB devices were also tested at full speed, behind two hubs, and while being
  unplugged and plugged in again. The HID parser was fuzzed with three million
  inputs.
- DOOM was played, saved, loaded, and closed with 512 MiB and 160 MiB RAM.

## v0.2.0-alpha.2 — Project Horizon (experimental)

### Changed

- The project is now called Project Horizon (formerly TTOS / TopraksThingsOS),
  and its kernel is the Horizon Kernel. MiyabiLand keeps its name.
- `ttfetch` is now `hfetch`. It has no separate OS field and shows the kernel
  version, resolution, and GUI.
- The default host name is `horizon`. First setup creates the account `user`
  when the user name is left empty.
- Build outputs are `build/horizon.elf` and `build/horizon.iso`, and the ISO
  volume label is `HORIZON`. `HORIZON_*` replaces the `TTOS_*` environment
  variables, which still work.

The on-disk signature, `ttpkg`, the `.ttp` format, and the `ttos/` header
directory are unchanged, so existing disks and programs keep working.

### Fixed

- A new thread that moved to another CPU while starting could run the function
  of a different thread. This occasionally opened two shells on one terminal.

### Limitations

- The limitations of v0.2.0-alpha.1 still apply. Physical hardware and
  VirtualBox have not been tested.

### Verification

- `make test`: ELF check and nine QEMU boots, including the default account
  and `hfetch`.
- The setup, desktop, settings, and lock screens were checked in screenshots.

## v0.2.0-alpha.1 — MiyabiLand (experimental)

### Added

- User mode: separate address spaces, ELF programs, system calls, and
  containment of crashing programs.
- Accounts, file permissions, `sudo`, and a login program on every terminal.
- In-memory file system with snapshots on a SATA disk.
- MiyabiLand-style desktop with windows, panel, start menu, notifications, and
  dark and light themes; MiyabiDM-style first setup, login, and lock screens.
- Applications: files, terminal, notes, packages, settings, and system monitor.
- `ttpkg` package manager with seven packages on the ISO.
- PS/2 mouse driver, terminal windows, and a shell with history and completion.

### Changed

- The first GRUB entry starts the desktop. The former in-kernel shell is
  available from the kernel shell entries.

### Limitations

- No networking, sound, USB, or NVMe support. Mice and keyboards must be PS/2
  or emulated as PS/2 by the firmware.
- Files are kept in memory, so their total size is limited by RAM.
- The clock shows the hardware clock without time zone conversion.
- Physical hardware and VirtualBox have not been tested.

### Verification

- `make test`: ELF check and nine QEMU boots, including account creation, a
  package installation, and files that survive a restart.
- `usertest`: 25 checks of crash containment, invalid system calls,
  permissions, file content, and memory use after 300 processes. It also passed
  with 32 CPUs and with 96 MiB RAM.
- The desktop was started with software emulation, and a disk holding data was
  byte-identical after a session.

## v0.1.0-alpha.2 — CPU Foundation (experimental)

### Added

- Per-CPU GDT and TSS, a 256-gate IDT, and validation of both at boot.
- Reports for all CPU exceptions with registers and a backtrace. Breakpoints
  are reported and resumed; other exceptions halt all CPUs.
- IRQ registration, 8259 PIC and I/O APIC support, and a PIT tick counter.
- Boot memory map parsing, page allocator, W^X page tables, and kernel heap.
- ACPI discovery, SMP startup, and preemptive kernel threads.
- Framebuffer and VGA text display, four virtual terminals, a serial terminal,
  and a PS/2 keyboard driver with Turkish Q and US layouts.
- Kernel shell with `ttfetch`, `credits`, `bench`, `selftest`, and other commands.
- ACPI power off and reset. GRUB entries for one CPU and for the legacy PIC.

### Changed

- The ISO also boots on BIOS when GRUB's `i386-pc` modules are installed.
- The build falls back to the native GCC if `x86_64-elf-gcc` is missing.
- `make run` opens a window; use `make run-serial` for the serial terminal only.

### Limitations

- There is no userspace, filesystem, networking, or USB driver. USB keyboards
  need PS/2 emulation by the firmware.
- All CPUs share one run queue, and kernel stacks have no guard pages.
- Neither physical hardware nor VirtualBox has been tested with this version.

### Verification

Tested in QEMU on an AMD Ryzen 7 250 host with Ubuntu GRUB 2.14 and a native GCC:

- `make test`: ELF checks and six KVM scenarios (UEFI with 1 and 4 CPUs, BIOS
  with 4 CPUs, legacy PIC, page fault report, and invalid opcode report).
- Additional boots: 12 and 32 CPUs, 6 GiB RAM, no display adapter, software
  emulation with 4 CPUs, reboot, and keyboard input with Turkish letters.
- Twelve consecutive `bench` and `selftest` rounds on 6 CPUs without a failure.
- The `x86_64-elf-gcc` cross compiler was not available for this run.

## v0.1.0-alpha.1 — First Boot (experimental)

### Added

- Freestanding x86_64 kernel entry with a Multiboot2 header and 32-bit to
  64-bit transition.
- Initial identity mapping, GDT, stack, and COM1 serial identification.
- GRUB EFI ISO, QEMU/OVMF run and boot-test targets, and ELF structure checks.
- Build, architecture, and milestone documentation.

### Limitations

The kernel halts after identification. Interrupt handling, memory management,
processes, and userspace remain unimplemented. UEFI boot results are recorded
only after an actual test run.

### Verification

- GCC 16.2.0 x86_64-elf compiled and linked the kernel. ELF and Multiboot2
  structure checks passed.
- QEMU 11.2.0 with EDK II firmware and Debian GRUB 2.12-9+deb13u4 produced
  all five expected serial lines. The test ISO was assembled with xorriso
  and GRUB EFI modules in the Windows environment.
- The `grub-mkrescue` path in `make iso` remains to be verified on Linux.

- VirtualBox UEFI boot was also reported successful by the project owner.
