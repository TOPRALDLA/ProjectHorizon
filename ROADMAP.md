# Roadmap

Each milestone requires a successful build, relevant tests, and a QEMU UEFI
boot check before the next milestone is considered complete.

1. **Toolchain and first boot** — establish the cross build, GRUB EFI ISO,
   serial identification, and safe halt. Verify with OVMF.
2. **CPU foundation** — install an IDT, exception handlers, timer support,
   and basic CPU reporting.
3. **Memory** — parse the boot memory map and implement physical allocation,
   virtual mappings, and a kernel heap.
4. **Multitasking** — implement threads, context switching, and preemption.
5. **SMP** — discover CPUs through ACPI and introduce per-CPU state and
   synchronization.
6. **Storage and VFS** — implement the VFS and tested FAT32 and EXT2 support.
7. **Userspace** — establish user mode, system calls, ELF loading, and init.
8. **Shell** — provide a terminal, keyboard input, and native commands.
9. **Networking** — develop a tested network driver and TCP/IP stack.
10. **USB and modules** — implement and test USB support and module loading.
11. **GUI foundation** — develop framebuffer rendering and window management.
12. **Desktop** — build the native desktop and applications.

## Release stages

Use Semantic Versioning. Start experimental work at `v0.1.0-alpha.1` and
advance prerelease identifiers as milestones justify. Beta requires a
feature set ready for broader testing. A release candidate must satisfy the
documented release criteria. Stable requires repeatable builds and boot tests,
working documented features, and resolution of known release-blocking defects.
Compilation alone does not establish stability.
