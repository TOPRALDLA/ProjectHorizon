CC = x86_64-elf-gcc
NODE ?= node
BUILD := build
KERNEL := $(BUILD)/ttos.elf
ISO := $(BUILD)/ttos.iso
OBJECTS := $(BUILD)/boot.o $(BUILD)/main.o $(BUILD)/serial.o

COMMON_FLAGS := -m64 -ffreestanding -fno-pie -fno-stack-protector -mno-red-zone
CFLAGS := $(COMMON_FLAGS) -std=c11 -Wall -Wextra -Werror -O2 -g \
          -mgeneral-regs-only -fno-asynchronous-unwind-tables -Wa,--noexecstack -Iinclude
LDFLAGS := -nostdlib -static -no-pie -Wl,--build-id=none \
           -Wl,-z,max-page-size=0x1000 -Wl,-T,linker/x86_64.ld \
           $(EXTRA_LDFLAGS)

.PHONY: all iso run debug test check-elf boot-test clean
all: $(KERNEL)

$(BUILD):
	mkdir -p $@

$(BUILD)/boot.o: kernel/arch/x86_64/boot.S | $(BUILD)
	$(CC) $(COMMON_FLAGS) -g -MMD -MP -c $< -o $@

$(BUILD)/main.o: kernel/main.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/serial.o: kernel/arch/x86_64/serial.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(KERNEL): $(OBJECTS) linker/x86_64.ld
	$(CC) $(LDFLAGS) $(OBJECTS) -o $@

$(ISO): $(KERNEL) boot/grub/grub.cfg scripts/mkiso.sh
	sh scripts/mkiso.sh

iso: $(ISO)

run: $(ISO)
	$(NODE) scripts/qemu.mjs run

debug: $(ISO)
	$(NODE) scripts/qemu.mjs debug

check-elf: $(KERNEL)
	$(NODE) tests/elf.mjs $(KERNEL)

boot-test: $(ISO)
	$(NODE) scripts/qemu.mjs test

test: check-elf boot-test

clean:
	rm -rf $(BUILD)

-include $(OBJECTS:.o=.d)
