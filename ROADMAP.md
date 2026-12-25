# Roadmap

Each milestone requires a successful build, relevant tests, and a QEMU UEFI
boot check before the next milestone is considered complete.

Parts of later milestones that already exist are marked below.

1. **Toolchain and first boot** (done) — cross build, GRUB ISO, serial
   identification. Verified with OVMF.
2. **CPU foundation** (done) — GDT, IDT, exception handlers, IRQ registration,
   PIC, PIT, and CPU reporting.
3. **Memory** (done) — page allocator, page tables, heap, and separate address
   spaces.
4. **Multitasking** (done) — preemptive kernel threads and processes.
5. **SMP** (partly done) — ACPI discovery, per-CPU state, and spinlocks exist.
   Per-CPU run queues and TLB shootdown remain.
6. **Storage and VFS** (partly done) — an in-memory file system with AHCI disk
   snapshots exists. Remaining: tested FAT32 and EXT2 support.
7. **Userspace** (done) — establish user mode, system calls, ELF loading, and init.
8. **Shell** (done) — terminals, a user-mode shell, and a recovery kernel shell.
9. **Networking** — develop a tested network driver and TCP/IP stack.
10. **USB and modules** (partly done) — an xHCI driver supports keyboards, mice,
    and hubs. Remaining: USB storage and module loading.
11. **GUI foundation** (done) — develop graphics rendering and window management.
12. **Desktop** (first version done) — build the native desktop and applications.

## Release stages

Use Semantic Versioning. Start experimental work at `v0.1.0-alpha.1` and
advance prerelease identifiers as milestones justify. Beta requires a
feature set ready for broader testing. A release candidate must satisfy the
documented release criteria. Stable requires repeatable builds and boot tests,
working documented features, and resolution of known release-blocking defects.
Compilation alone does not establish stability.
