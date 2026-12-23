# Changelog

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
