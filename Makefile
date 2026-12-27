# Nyx OS (CrixxLabs/nyx) - v4.2 Build System

BUILD_DIR    := build
USER_OUT_DIR := $(BUILD_DIR)/user
ISO_ROOT     := $(BUILD_DIR)/iso_root
KERNEL_ELF   := $(BUILD_DIR)/nyx.elf
ISO_IMAGE    := $(BUILD_DIR)/nyx.iso
DISK_IMAGE   := $(BUILD_DIR)/nyx_disk.img
LIMINE_DIR   := limine
LIMINE_BIN   := $(LIMINE_DIR)/limine
LIMINE_URL   := https://github.com/limine-bootloader/limine.git
LIMINE_VER   := v9.x-binary

CC           ?= $(if $(shell command -v x86_64-elf-gcc 2>/dev/null),x86_64-elf-gcc,gcc)
LD           ?= $(if $(shell command -v x86_64-elf-ld 2>/dev/null),x86_64-elf-ld,ld)
XORRISO      ?= xorriso
QEMU         ?= qemu-system-x86_64

QEMU_FLAGS   := -cdrom $(ISO_IMAGE) \
                -drive file=$(DISK_IMAGE),format=raw,if=ide,bus=0,unit=0,media=disk \
                -netdev user,id=net0 -device e1000,netdev=net0 \
                -m 256M -serial stdio -no-reboot -no-shutdown

# Kernel sources
C_SRCS       := $(wildcard kernel/src/*.c)
ARCH_SRCS    := $(wildcard kernel/arch/x86_64/*.c)
ASM_SRCS     := $(wildcard kernel/src/*.S)
HEADERS      := $(wildcard kernel/include/*.h) $(wildcard kernel/arch/x86_64/*.h)
C_OBJS       := $(patsubst kernel/src/%.c,$(BUILD_DIR)/obj/%.o,$(C_SRCS))
ARCH_OBJS    := $(patsubst kernel/arch/x86_64/%.c,$(BUILD_DIR)/obj/arch_%.o,$(ARCH_SRCS))
ASM_OBJS     := $(patsubst kernel/src/%.S,$(BUILD_DIR)/obj/%.S.o,$(ASM_SRCS))
OBJS         := $(C_OBJS) $(ARCH_OBJS) $(ASM_OBJS)

# Userland libnyx SDK + standalone C ELF64 programs (user/*.c -> build/user/*.elf)
LIBNYX_HDR   := user/libnyx/nyx.h
LIBNYX_OBJS  := $(BUILD_DIR)/user/obj/crt0.S.o \
                $(BUILD_DIR)/user/obj/syscall.o \
                $(BUILD_DIR)/user/obj/string.o
USER_SRCS    := $(wildcard user/*.c)
USER_ELFS    := $(patsubst user/%.c,$(USER_OUT_DIR)/%.elf,$(USER_SRCS))

CFLAGS       := -std=gnu11 -O2 -Wall -Wextra -Werror -pipe \
                -ffreestanding \
                -fno-stack-protector \
                -fno-stack-check \
                -fno-lto \
                -fno-PIC \
                -fno-pie \
                -ffunction-sections \
                -fdata-sections \
                -m64 \
                -march=x86-64 \
                -mabi=sysv \
                -mno-80387 \
                -mno-mmx \
                -mno-sse \
                -mno-sse2 \
                -mno-red-zone \
                -mcmodel=kernel \
                -Ikernel/include \
                -Ikernel/arch/x86_64 \
                $(if $(filter 1,$(DEBUG_PERF)),-DNYX_DEBUG_PERF,)

USER_CFLAGS  := -std=gnu11 -O2 -Wall -Wextra -Werror -pipe \
                -ffreestanding \
                -fno-stack-protector \
                -fno-stack-check \
                -fno-lto \
                -fno-PIC \
                -fno-pie \
                -ffunction-sections \
                -fdata-sections \
                -m64 \
                -march=x86-64 \
                -mabi=sysv \
                -mno-80387 \
                -mno-mmx \
                -mno-sse \
                -mno-sse2 \
                -mno-red-zone \
                -Iuser/libnyx

LDFLAGS      := -m elf_x86_64 \
                -nostdlib \
                -static \
                -z max-page-size=0x1000 \
                --gc-sections \
                -T kernel/linker.ld

USER_LDFLAGS := -m elf_x86_64 \
                -nostdlib \
                -static \
                -e _start \
                -Ttext=0x00900000 \
                -z max-page-size=0x1000 \
                --gc-sections

.PHONY: all userland iso disk run clean fetch-limine release

all: $(KERNEL_ELF)

userland: $(USER_ELFS)

$(BUILD_DIR)/user/obj/crt0.S.o: user/libnyx/crt0.S
	@mkdir -p $(dir $@)
	$(CC) -m64 -Wa,--noexecstack -c $< -o $@

$(BUILD_DIR)/user/obj/%.o: user/libnyx/%.c $(LIBNYX_HDR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@

$(USER_OUT_DIR)/%.elf: user/%.c $(LIBNYX_OBJS) $(LIBNYX_HDR)
	@mkdir -p $(USER_OUT_DIR) $(BUILD_DIR)/user/obj
	$(CC) $(USER_CFLAGS) -c $< -o $(BUILD_DIR)/user/obj/$*.o
	$(LD) $(USER_LDFLAGS) $(LIBNYX_OBJS) $(BUILD_DIR)/user/obj/$*.o -o $@

$(BUILD_DIR)/obj/embedded_elf.S.o: kernel/src/embedded_elf.S $(USER_ELFS)
	@mkdir -p $(dir $@)
	$(CC) -m64 -Wa,--noexecstack -c $< -o $@

$(BUILD_DIR)/obj/arch_%.o: kernel/arch/x86_64/%.c $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/obj/%.o: kernel/src/%.c $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/obj/%.S.o: kernel/src/%.S
	@mkdir -p $(dir $@)
	$(CC) -m64 -Wa,--noexecstack -c $< -o $@

$(KERNEL_ELF): $(USER_ELFS) $(OBJS) kernel/linker.ld
	@mkdir -p $(BUILD_DIR)
	$(LD) $(LDFLAGS) $(OBJS) -o $@

fetch-limine: $(LIMINE_BIN)

$(LIMINE_BIN):
	@if [ ! -d "$(LIMINE_DIR)" ]; then \
		git clone $(LIMINE_URL) --branch=$(LIMINE_VER) --depth=1 $(LIMINE_DIR); \
	fi
	$(MAKE) -C $(LIMINE_DIR)

disk:
	@mkdir -p $(BUILD_DIR)
	@if [ ! -f "$(DISK_IMAGE)" ]; then \
		dd if=/dev/zero of=$(DISK_IMAGE) bs=1M count=8 status=none; \
		echo "[OK] Created persistent 8 MiB disk image: $(DISK_IMAGE)"; \
	else \
		echo "[OK] Keeping existing persistent disk image: $(DISK_IMAGE)"; \
	fi

iso: $(KERNEL_ELF) $(LIMINE_BIN) disk
	@rm -rf $(ISO_ROOT)
	@mkdir -p $(ISO_ROOT)/boot/limine $(ISO_ROOT)/EFI/BOOT
	@cp $(KERNEL_ELF) $(ISO_ROOT)/boot/nyx.elf
	@cp limine.conf $(ISO_ROOT)/boot/limine/limine.conf
	@cp $(LIMINE_DIR)/limine-bios.sys \
	    $(LIMINE_DIR)/limine-bios-cd.bin \
	    $(LIMINE_DIR)/limine-uefi-cd.bin \
	    $(ISO_ROOT)/boot/limine/
	@cp $(LIMINE_DIR)/BOOTX64.EFI $(ISO_ROOT)/EFI/BOOT/
	@cp $(LIMINE_DIR)/BOOTIA32.EFI $(ISO_ROOT)/EFI/BOOT/
	$(XORRISO) -as mkisofs \
		-R -r -J \
		-b boot/limine/limine-bios-cd.bin \
		-no-emul-boot -boot-load-size 4 -boot-info-table \
		-hfsplus -apm-block-size 2048 \
		--efi-boot boot/limine/limine-uefi-cd.bin \
		-efi-boot-part --efi-boot-image --protective-msdos-label \
		$(ISO_ROOT) -o $(ISO_IMAGE)
	./$(LIMINE_BIN) bios-install $(ISO_IMAGE)
	@echo "[OK] Built bootable ISO: $(ISO_IMAGE)"

run: iso
	$(QEMU) $(QEMU_FLAGS)

release: clean iso
	@echo ""
	@echo "=== Nyx OS v4.2 Release Artifacts (CrixxLabs/nyx) ==="
	@ls -lh $(KERNEL_ELF) $(ISO_IMAGE) $(DISK_IMAGE) $(USER_ELFS)
	@echo "====================================================="

clean:
	@rm -rf $(BUILD_DIR)/obj $(BUILD_DIR)/user $(BUILD_DIR)/iso_root $(KERNEL_ELF) $(ISO_IMAGE) $(BUILD_DIR)/hello.elf
	@echo "[OK] Cleaned build artifacts (kept persistent $(DISK_IMAGE))."
