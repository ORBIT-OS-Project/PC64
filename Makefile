OUTPUT ?= build/orbit
PROJECT_ROOT := $(CURDIR)
ORBIT_DIR ?= libs/ORBIT
SYSTEM_DIR ?= $(ORBIT_DIR)/SYSTEM
USERSPACE_DIR ?= $(ORBIT_DIR)/USERSPACE
IMAGE := $(OUTPUT).iso
BUILD_DIR := $(dir $(OUTPUT))
ISO_ROOT := $(BUILD_DIR)iso-root
INITRD_TAR_GZ := $(BUILD_DIR)initrd.tar.gz
USERSPACE_BUILD := $(abspath $(BUILD_DIR)userspace)
LIMINE_SOURCE := vendor/Limine
LIMINE_DIR ?= $(BUILD_DIR)limine
LIMINE_BIN := $(LIMINE_DIR)/bin
LIMINE_BIOS_FILES := $(addprefix $(LIMINE_BIN)/,limine-bios.sys limine-bios-cd.bin)
LIMINE_UEFI_IMAGE := $(LIMINE_BIN)/limine-uefi-cd.bin
LIMINE_EFI := $(LIMINE_BIN)/BOOTX64.EFI
LIMINE_FILES := $(LIMINE_BIOS_FILES) $(LIMINE_UEFI_IMAGE) $(LIMINE_EFI)
LIMINE_GIT_DIR := $(shell if test -f $(LIMINE_SOURCE)/bootstrap; then git -C $(LIMINE_SOURCE) rev-parse --absolute-git-dir; fi)

TOOLCHAIN_TARGET ?= x86_64-elf
TOOLCHAIN_DIR ?= $(PROJECT_ROOT)/toolchain/$(TOOLCHAIN_TARGET)
TOOLCHAIN_CACHE_DIR ?= $(PROJECT_ROOT)/.cache/toolchain
CROSS_PREFIX ?= $(TOOLCHAIN_TARGET)-
TOOLCHAIN_READY := $(TOOLCHAIN_DIR)/.ready
ifeq ($(origin CC),default)
CC := $(TOOLCHAIN_DIR)/bin/$(CROSS_PREFIX)gcc
endif
ifeq ($(origin LD),default)
LD := $(TOOLCHAIN_DIR)/bin/$(CROSS_PREFIX)ld
endif
LIBGCC = $(shell $(CC) -print-libgcc-file-name)
NASM ?= nasm
HOSTCC ?= cc

INCLUDE_DIRS := -Iinclude -Ivendor/limine-protocol/include -I$(SYSTEM_DIR)/include -I$(ORBIT_DIR)/LIBS -Ivendor/Flanterm/src -isystem vendor/uACPI/include -isystem vendor/Tendril/include
CFLAGS := -std=c99 -O2 -Wall -Wextra -Wpedantic -m64 -mcmodel=kernel -mno-red-zone \
	-ffreestanding -fno-stack-protector -fno-stack-check -fno-pic -fno-pie \
	-ffunction-sections -fdata-sections -MMD -MP
LDFLAGS := -m elf_x86_64 -nostdlib -static --build-id=none --strip-all \
	-z max-page-size=0x1000 --gc-sections -T linker.ld

rwildcard = $(foreach directory,$(wildcard $(1)*/),$(call rwildcard,$(directory),$(2))) \
	$(wildcard $(1)$(2))
LOCAL_C := $(sort $(call rwildcard,src/,*.c))
LOCAL_ASM := $(sort $(call rwildcard,src/,*.asm))
CORE_C := $(sort $(wildcard $(SYSTEM_DIR)/src/CORE/*.c))
LIBS_C := $(ORBIT_DIR)/LIBS/libmemory.c
TMPFS_C := $(sort $(wildcard $(SYSTEM_DIR)/src/TMPFS/*.c))
VM_C := $(filter-out $(SYSTEM_DIR)/src/VM/emitter.c,$(sort $(wildcard $(SYSTEM_DIR)/src/VM/*.c)))
GFX_C := $(sort $(wildcard $(SYSTEM_DIR)/src/GFX/*.c))
GUI_C := $(sort $(wildcard $(SYSTEM_DIR)/src/GUI/*.c))
INPUT_C := $(sort $(wildcard $(SYSTEM_DIR)/src/INPUT/*.c))
FLANTERM_C := vendor/Flanterm/src/flanterm.c \
	vendor/Flanterm/src/flanterm_backends/fb.c
UACPI_C := $(sort $(wildcard vendor/uACPI/source/*.c))
TENDRIL_C := $(sort $(call rwildcard,vendor/Tendril/src/,*.c))
LOCAL_C_OBJECTS := $(patsubst src/%.c,$(BUILD_DIR)local/%.o,$(LOCAL_C))
LOCAL_ASM_OBJECTS := $(patsubst src/%.asm,$(BUILD_DIR)local/%.asm.o,$(LOCAL_ASM))
CORE_OBJECTS := $(patsubst $(SYSTEM_DIR)/src/CORE/%.c,$(BUILD_DIR)core/%.o,$(CORE_C))
LIBS_OBJECTS := $(patsubst $(ORBIT_DIR)/LIBS/%.c,$(BUILD_DIR)libs/%.o,$(LIBS_C))
TMPFS_OBJECTS := $(patsubst $(SYSTEM_DIR)/src/TMPFS/%.c,$(BUILD_DIR)tmpfs/%.o,$(TMPFS_C))
VM_OBJECTS := $(patsubst $(SYSTEM_DIR)/src/VM/%.c,$(BUILD_DIR)vm/%.o,$(VM_C))
GFX_OBJECTS := $(patsubst $(SYSTEM_DIR)/src/GFX/%.c,$(BUILD_DIR)gfx/%.o,$(GFX_C))
GUI_OBJECTS := $(patsubst $(SYSTEM_DIR)/src/GUI/%.c,$(BUILD_DIR)gui/%.o,$(GUI_C))
INPUT_OBJECTS := $(patsubst $(SYSTEM_DIR)/src/INPUT/%.c,$(BUILD_DIR)input/%.o,$(INPUT_C))
FLANTERM_OBJECTS := $(patsubst vendor/Flanterm/src/%.c,$(BUILD_DIR)flanterm/%.o,$(FLANTERM_C))
UACPI_OBJECTS := $(patsubst vendor/uACPI/source/%.c,$(BUILD_DIR)uacpi/%.o,$(UACPI_C))
TENDRIL_OBJECTS := $(patsubst vendor/Tendril/src/%.c,$(BUILD_DIR)tendril/%.o,$(TENDRIL_C))
OBJECTS := $(LOCAL_ASM_OBJECTS) $(LOCAL_C_OBJECTS) $(CORE_OBJECTS) $(LIBS_OBJECTS) $(TMPFS_OBJECTS) $(VM_OBJECTS) $(GFX_OBJECTS) $(INPUT_OBJECTS) $(GUI_OBJECTS) $(FLANTERM_OBJECTS) $(UACPI_OBJECTS) $(TENDRIL_OBJECTS)
DEPENDS := $(LOCAL_C_OBJECTS:.o=.d) $(CORE_OBJECTS:.o=.d) $(LIBS_OBJECTS:.o=.d) $(TMPFS_OBJECTS:.o=.d) $(VM_OBJECTS:.o=.d) $(GFX_OBJECTS:.o=.d) $(INPUT_OBJECTS:.o=.d) $(GUI_OBJECTS:.o=.d) $(FLANTERM_OBJECTS:.o=.d) $(UACPI_OBJECTS:.o=.d) $(TENDRIL_OBJECTS:.o=.d)

.PHONY: all kernel initrd iso run clean distclean toolchain compile_flags FORCE

all: $(IMAGE)

toolchain: $(TOOLCHAIN_READY)

$(TOOLCHAIN_READY):
	PROJECT_ROOT='$(PROJECT_ROOT)' \
	TOOLCHAIN_TARGET='$(TOOLCHAIN_TARGET)' \
	TOOLCHAIN_DIR='$(TOOLCHAIN_DIR)' \
	TOOLCHAIN_CACHE_DIR='$(TOOLCHAIN_CACHE_DIR)' \
	scripts/build-toolchain.sh

ifeq ($(CC),$(TOOLCHAIN_DIR)/bin/$(CROSS_PREFIX)gcc)
$(OBJECTS): | $(TOOLCHAIN_READY)
endif

$(OBJECTS): Makefile

kernel: $(OUTPUT)

iso: $(IMAGE)

initrd: $(INITRD_TAR_GZ)

$(OUTPUT): $(OBJECTS) linker.ld
	$(LD) $(LDFLAGS) $(OBJECTS) $(LIBGCC) -o $@

$(BUILD_DIR)local/%.asm.o: src/%.asm
	mkdir -p $(@D)
	$(NASM) -f elf64 $< -o $@

# Boot and low-level HAL code must not use SIMD before sse_init.
$(BUILD_DIR)local/%.o: src/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -mgeneral-regs-only -c $< -o $@

$(BUILD_DIR)core/%.o: $(SYSTEM_DIR)/src/CORE/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)libs/%.o: $(ORBIT_DIR)/LIBS/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)tmpfs/%.o: $(SYSTEM_DIR)/src/TMPFS/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)vm/%.o: $(SYSTEM_DIR)/src/VM/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)gfx/%.o: $(SYSTEM_DIR)/src/GFX/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)input/%.o: $(SYSTEM_DIR)/src/INPUT/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -mgeneral-regs-only -c $< -o $@

$(BUILD_DIR)gui/%.o: $(SYSTEM_DIR)/src/GUI/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)flanterm/%.o: vendor/Flanterm/src/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)uacpi/%.o: vendor/uACPI/source/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -Wno-pedantic -mgeneral-regs-only -c $< -o $@

$(BUILD_DIR)tendril/%.o: vendor/Tendril/src/%.c
	mkdir -p $(@D)
	$(CC) $(INCLUDE_DIRS) $(CFLAGS) -mgeneral-regs-only -c $< -o $@

$(INITRD_TAR_GZ): FORCE
	$(MAKE) -C "$(USERSPACE_DIR)" BUILD_DIR="$(USERSPACE_BUILD)" OUTPUT="$(abspath $@)"

FORCE:

$(LIMINE_SOURCE)/configure: $(LIMINE_SOURCE)/bootstrap $(wildcard $(LIMINE_SOURCE)/configure.ac $(addsuffix /HEAD,$(LIMINE_GIT_DIR)))
	$(LIMINE_SOURCE)/bootstrap

$(LIMINE_DIR)/.ready: private MAKEOVERRIDES =
$(LIMINE_DIR)/.ready: Makefile $(LIMINE_SOURCE)/configure $(wildcard $(LIMINE_SOURCE)/GNUmakefile.in)
	rm -rf "$(LIMINE_DIR)"
	mkdir -p "$(LIMINE_DIR)"
	cd "$(LIMINE_DIR)" && CC="$(HOSTCC)" "$(abspath $(LIMINE_SOURCE))/configure" \
		--enable-bios --enable-bios-cd --disable-bios-pxe --enable-uefi-x86-64 --enable-uefi-cd
	$(MAKE) -C "$(LIMINE_DIR)" limine-bios limine-uefi-x86-64
	$(MAKE) -C "$(LIMINE_DIR)" limine-uefi-cd
	for file in $(LIMINE_FILES); do test -s "$$file" || exit 1; done
	touch $@

ifneq ($(sort $(wildcard $(LIMINE_FILES))),$(sort $(LIMINE_FILES)))
$(LIMINE_DIR)/.ready: FORCE
endif

$(IMAGE): $(OUTPUT) $(INITRD_TAR_GZ) limine.conf $(LIMINE_DIR)/.ready
	rm -rf $(ISO_ROOT)
	mkdir -p $(ISO_ROOT)/boot/limine $(ISO_ROOT)/EFI/BOOT
	cp $(OUTPUT) $(ISO_ROOT)/boot/orbit
	cp $(INITRD_TAR_GZ) $(ISO_ROOT)/boot/initrd.tar.gz
	cp limine.conf $(ISO_ROOT)/boot/limine/limine.conf
	cp $(LIMINE_BIOS_FILES) $(LIMINE_UEFI_IMAGE) $(ISO_ROOT)/boot/limine/
	cp $(LIMINE_EFI) $(ISO_ROOT)/EFI/BOOT/
	xorriso -as mkisofs -R -r -J \
		-b boot/limine/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 \
		-boot-info-table -hfsplus -apm-block-size 2048 \
		--efi-boot boot/limine/limine-uefi-cd.bin \
		-efi-boot-part --efi-boot-image --protective-msdos-label \
		$(ISO_ROOT) -o $@
	rm -rf $(ISO_ROOT)

run: $(IMAGE)
	qemu-system-x86_64 -machine pc,i8042=off -cdrom $(IMAGE) -m 256M -serial stdio -enable-kvm \
		-device qemu-xhci -device usb-kbd -device usb-mouse

clean:
	rm -rf $(OUTPUT) $(IMAGE) $(OBJECTS) $(DEPENDS) $(ISO_ROOT) $(LIMINE_DIR) \
		"$(USERSPACE_BUILD)" "$(INITRD_TAR_GZ)"

compile_flags:
	@printf '%s\n' $(INCLUDE_DIRS) $(CFLAGS) > $@.txt

-include $(DEPENDS)

distclean: clean
	rm -rf $(TOOLCHAIN_DIR) $(TOOLCHAIN_CACHE_DIR)
