#!/bin/sh
set -eu

GRUB_FILE=${GRUB_FILE:-grub-file}
GRUB_MKRESCUE=${GRUB_MKRESCUE:-grub-mkrescue}
GRUB_EFI_DIR=${GRUB_EFI_DIR:-}

command -v "$GRUB_FILE" >/dev/null || { echo "Missing $GRUB_FILE" >&2; exit 1; }
command -v "$GRUB_MKRESCUE" >/dev/null || { echo "Missing $GRUB_MKRESCUE" >&2; exit 1; }
"$GRUB_FILE" --is-x86-multiboot2 build/horizon.elf
rm -rf build/iso
mkdir -p build/iso/boot/grub
version=$(sed -n 's/^#define TTOS_VERSION "\(.*\)"$/\1/p' include/ttos/version.h)
application="PROJECT HORIZON $version"
cp build/horizon.elf build/iso/boot/horizon.elf
cp build/initrd.tar build/iso/boot/initrd.tar
cp boot/grub/grub.cfg build/iso/boot/grub/grub.cfg

# Without GRUB_EFI_DIR the image includes every installed GRUB platform, so it
# boots on both UEFI and BIOS when grub-pc-bin is present.
if [ -n "$GRUB_EFI_DIR" ]; then
    test -f "$GRUB_EFI_DIR/modinfo.sh" || { echo "Missing GRUB EFI modules: $GRUB_EFI_DIR" >&2; exit 1; }
    "$GRUB_MKRESCUE" -d "$GRUB_EFI_DIR" -o build/horizon.iso build/iso -- -volid HORIZON -application_id "$application"
else
    test -f /usr/lib/grub/x86_64-efi/modinfo.sh || { echo "Missing GRUB EFI modules" >&2; exit 1; }
    "$GRUB_MKRESCUE" -o build/horizon.iso build/iso -- -volid HORIZON -application_id "$application"
fi
