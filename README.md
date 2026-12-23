# TopraksThingsOS

TTOS is an independent Unix-like operating system built from scratch. It targets
x86_64 and uses a freestanding C kernel with assembly for the initial CPU
transition. GRUB 2 loads the kernel using Multiboot2 on UEFI firmware.

## Current scope

The initial implementation contains a Multiboot2 entry, a transition to long
mode, a temporary identity mapping, a kernel stack, and COM1 serial output.
The kernel prints its identification and halts with interrupts disabled.
UEFI boot verification is tracked in the changelog. There is no scheduler,
filesystem, userspace, networking, or desktop yet.

## Build

Use a Linux environment with an x86_64-elf cross compiler, GNU Make, GRUB
EFI utilities, xorriso, Node.js, QEMU, and matching OVMF firmware files.
See [build instructions](docs/BUILD.md) for setup and commands.

```sh
make
make check-elf
make iso
make boot-test
make run
```

The kernel and ISO are generated under `build/` and are excluded from Git.
See [architecture](ARCHITECTURE.md), [roadmap](ROADMAP.md), and
[changelog](CHANGELOG.md) for the design and current progress.

## License

Licensed under the [Apache License 2.0](LICENSE).
