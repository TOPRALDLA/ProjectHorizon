CROSS ?= x86_64-elf-
# The cross compiler is preferred; a native x86_64 GCC also works because the
# kernel is built freestanding.
ifeq ($(origin CC),default)
CC := $(shell command -v $(CROSS)gcc 2>/dev/null || echo gcc)
endif
NODE ?= node
BUILD := build
KERNEL := $(BUILD)/horizon.elf
ISO := $(BUILD)/horizon.iso

SOURCES := $(wildcard kernel/*.c lib/*.c kernel/arch/x86_64/*.c kernel/arch/x86_64/*.S)
OBJECTS := $(patsubst %,$(BUILD)/obj/%.o,$(SOURCES))

COMMON_FLAGS := -m64 -ffreestanding -fno-pie -fno-stack-protector -mno-red-zone \
                -fcf-protection=none -ffile-prefix-map=$(CURDIR)=.
CFLAGS := $(COMMON_FLAGS) -std=c11 -Wall -Wextra -Werror -O2 -g \
          -mgeneral-regs-only -fno-omit-frame-pointer -fno-tree-loop-distribute-patterns \
          -fno-asynchronous-unwind-tables -Wa,--noexecstack -Iinclude
LDFLAGS := -nostdlib -static -no-pie -Wl,--build-id=none \
           -Wl,-z,max-page-size=0x1000 -Wl,-T,linker/x86_64.ld \
           $(EXTRA_LDFLAGS)

.PHONY: doom-data all iso run run-serial debug test check-elf boot-test clean
all: $(KERNEL)

$(BUILD)/obj/%.c.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/obj/%.S.o: %.S Makefile
	@mkdir -p $(@D)
	$(CC) $(COMMON_FLAGS) -g -MMD -MP -c $< -o $@

$(BUILD)/obj/kernel/arch/x86_64/interrupts.S.o: assets/fixed-8x16.psf assets/miyabi.fnt

$(KERNEL): $(OBJECTS) linker/x86_64.ld
	$(CC) $(LDFLAGS) $(OBJECTS) -o $@

# User programs run in ring 3 at a fixed address; see user/user.ld.
USER_LIBRARY := $(patsubst %,$(BUILD)/user/obj/%.o,$(wildcard user/lib/*.c lib/*.c))
USER_PROGRAMS := $(patsubst user/%.c,$(BUILD)/user/%,$(wildcard user/bin/*.c user/apps/*.c)) \
                 $(patsubst packages/%/main.c,$(BUILD)/user/packages/%,$(wildcard packages/*/main.c))
USER_CFLAGS := $(CFLAGS) -mcmodel=large -ffunction-sections -fdata-sections
INITRD := $(BUILD)/initrd.tar

# DOOM is GPL-2.0-or-later and stays a separate program; see ports/doom/README.md.
DOOM_DATA := ports/doom/data/freedoom1.wad
DOOM_OBJECTS := $(patsubst %,$(BUILD)/user/obj/%.o,$(wildcard ports/doom/*.c ports/doom/engine/*.c))
DOOM_CFLAGS := $(filter-out -std=c11 -Wall -Wextra -Werror,$(USER_CFLAGS)) -std=gnu11 -fno-strict-aliasing \
               -nostdinc -isystem $(shell $(CC) -print-file-name=include) -Iports/doom/include -Iports/doom \
               -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 -DNORMALUNIX -DLINUX

$(BUILD)/user/obj/%.c.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(USER_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/user/obj/ports/doom/engine/%.c.o: ports/doom/engine/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(DOOM_CFLAGS) -w -MMD -MP -c $< -o $@

$(BUILD)/user/obj/ports/doom/%.c.o: ports/doom/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(DOOM_CFLAGS) -Wall -Wextra -Werror -MMD -MP -c $< -o $@

$(BUILD)/user/bin/doom: $(DOOM_OBJECTS) $(USER_LIBRARY) user/user.ld
	@mkdir -p $(@D)
	$(CC) -nostdlib -static -no-pie -Wl,--build-id=none,--gc-sections,-s,-z,max-page-size=0x1000 \
		-Wl,-T,user/user.ld $(DOOM_OBJECTS) $(USER_LIBRARY) -o $@

doom-data:
	sh ports/doom/fetch-data.sh

define user_link
@mkdir -p $(@D)
$(CC) -nostdlib -static -no-pie -Wl,--build-id=none,--gc-sections,-s,-z,max-page-size=0x1000 \
	-Wl,-T,user/user.ld $< $(USER_LIBRARY) -o $@
endef

$(BUILD)/user/packages/%: $(BUILD)/user/obj/packages/%/main.c.o $(USER_LIBRARY) user/user.ld
	$(user_link)

$(BUILD)/user/%: $(BUILD)/user/obj/user/%.c.o $(USER_LIBRARY) user/user.ld
	$(user_link)

$(INITRD): $(USER_PROGRAMS) $(if $(wildcard $(DOOM_DATA)),$(BUILD)/user/bin/doom) scripts/mkinitrd.sh \
           $(wildcard assets/* user/share/* packages/*/* ports/doom/doom.app ports/doom/data/*)
	sh scripts/mkinitrd.sh

.SECONDARY:

$(ISO): $(KERNEL) $(INITRD) boot/grub/grub.cfg scripts/mkiso.sh include/ttos/version.h
	sh scripts/mkiso.sh

iso: $(ISO)

run: $(ISO)
	$(NODE) scripts/qemu.mjs run

run-serial: $(ISO)
	$(NODE) scripts/qemu.mjs run-serial

debug: $(ISO)
	$(NODE) scripts/qemu.mjs debug

check-elf: $(KERNEL)
	$(NODE) tests/elf.mjs $(KERNEL)

boot-test: $(ISO)
	$(NODE) scripts/qemu.mjs test

test: check-elf boot-test

clean:
	rm -rf $(BUILD)

-include $(OBJECTS:.o=.d) $(shell find $(BUILD)/user/obj -name '*.d' 2>/dev/null)
