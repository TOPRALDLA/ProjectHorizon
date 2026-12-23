#!/bin/sh
set -eu

GRUB_FILE=${GRUB_FILE:-grub-file}
GRUB_MKRESCUE=${GRUB_MKRESCUE:-grub-mkrescue}
GRUB_EFI_DIR=${GRUB_EFI_DIR:-/usr/lib/grub/x86_64-efi}

command -v "$GRUB_FILE" >/dev/null || { echo "Missing $GRUB_FILE" >&2; exit 1; }
command -v "$GRUB_MKRESCUE" >/dev/null || { echo "Missing $GRUB_MKRESCUE" >&2; exit 1; }
test -f "$GRUB_EFI_DIR/modinfo.sh" || { echo "Missing GRUB EFI modules: $GRUB_EFI_DIR" >&2; exit 1; }
"$GRUB_FILE" --is-x86-multiboot2 build/ttos.elf
mkdir -p build/iso/boot/grub
cp build/ttos.elf build/iso/boot/ttos.elf
cp boot/grub/grub.cfg build/iso/boot/grub/grub.cfg
"$GRUB_MKRESCUE" -d "$GRUB_EFI_DIR" -o build/ttos.iso build/iso
