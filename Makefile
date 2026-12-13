UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)

# Auto-detect Homebrew LLVM on macOS
ifeq ($(UNAME_S),Darwin)
  LLVM_PREFIX := $(shell brew --prefix llvm 2>/dev/null)
  ifneq ($(LLVM_PREFIX),)
    LLVM_BIN := $(LLVM_PREFIX)/bin/
  endif
endif

NASM ?= nasm
QEMU ?= qemu-system-x86_64
CLANGXX ?= $(LLVM_BIN)clang++
LLD ?= $(LLVM_BIN)ld.lld
OBJCOPY ?= $(LLVM_BIN)llvm-objcopy
PYTHON ?= python3

BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj
USER_BUILD := $(BUILD_DIR)/user
SRC_DIR := src
BOOT_DIR := $(SRC_DIR)/boot
KERNEL_DIR := $(SRC_DIR)/kernel
USER_DIR := $(SRC_DIR)/user
ASSETS_DIR := $(SRC_DIR)/assets

BOOT_CFLAGS := \
	--target=i386-unknown-none-elf \
	-m32 \
	-std=gnu++17 \
	-ffreestanding \
	-fno-exceptions \
	-fno-rtti \
	-fno-pie \
	-mno-mmx \
	-mno-sse \
	-mno-sse2 \
	-Os \
	-Wall \
	-Wextra \
	-Isrc \
	-fno-builtin

CXXFLAGS := \
	--target=x86_64-unknown-none-elf \
	-std=gnu++17 \
	-ffreestanding \
	-fno-exceptions \
	-fno-rtti \
	-fno-pie \
	-mno-red-zone \
	-mno-mmx \
	-mno-sse \
	-mno-sse2 \
	-mno-avx \
	-mno-avx2 \
	-O2 \
	-Wall \
	-Wextra \
	-Isrc \
	-Isrc/kernel

LDFLAGS := \
	-m elf_x86_64 \
	-nostdlib \
	--no-pie \
	-T linker.ld

USER_CXXFLAGS := \
	--target=x86_64-unknown-none-elf \
	-std=gnu++17 \
	-ffreestanding \
	-fno-exceptions \
	-fno-rtti \
	-mstackrealign \
	-mno-red-zone \
	-fPIE \
	-O2 \
	-Wall \
	-Wextra \
	-I$(USER_DIR)/include

KERNEL_ASM_SRCS := \
	$(KERNEL_DIR)/arch/x86_64/kernel_entry.asm \
	$(KERNEL_DIR)/arch/x86_64/gdt.asm \
	$(KERNEL_DIR)/arch/x86_64/usermode.asm \
	$(KERNEL_DIR)/arch/x86_64/isr.asm \
	$(KERNEL_DIR)/arch/x86_64/syscall_entry.asm

KERNEL_CPP_SRCS := \
	$(KERNEL_DIR)/arch/x86_64/tss.cpp \
	$(KERNEL_DIR)/arch/x86_64/gdt.cpp \
	$(KERNEL_DIR)/arch/x86_64/stacks.cpp \
	$(KERNEL_DIR)/arch/x86_64/interrupt.cpp \
	$(KERNEL_DIR)/arch/x86_64/idt.cpp \
	$(KERNEL_DIR)/arch/x86_64/pic.cpp \
	$(KERNEL_DIR)/arch/x86_64/serial.cpp \
	$(KERNEL_DIR)/arch/x86_64/syscall_init.cpp \
	$(KERNEL_DIR)/arch/x86_64/acpi.cpp \
	$(KERNEL_DIR)/arch/x86_64/apic.cpp \
	$(KERNEL_DIR)/ipc/syscall.cpp \
	$(KERNEL_DIR)/ipc/sys_fs.cpp \
	$(KERNEL_DIR)/ipc/sys_proc.cpp \
	$(KERNEL_DIR)/ipc/sys_exit.cpp \
	$(KERNEL_DIR)/ipc/sys_mm.cpp \
	$(KERNEL_DIR)/ipc/sys_desktop.cpp \
	$(KERNEL_DIR)/ipc/sys_ipc.cpp \
	$(KERNEL_DIR)/ipc/sys_udm.cpp \
	$(KERNEL_DIR)/proc/scheduler.cpp \
	$(KERNEL_DIR)/proc/elf.cpp \
	$(KERNEL_DIR)/kernel.cpp \
	$(KERNEL_DIR)/panic.cpp \
	$(KERNEL_DIR)/mm/memory_manager.cpp \
	$(KERNEL_DIR)/mm/vmm.cpp \
	$(KERNEL_DIR)/mm/heap.cpp \
	$(KERNEL_DIR)/libk/memory.cpp \
	$(KERNEL_DIR)/libk/string.cpp \
	$(KERNEL_DIR)/libk/kprint.cpp \
	$(KERNEL_DIR)/libk/new.cpp \
	$(KERNEL_DIR)/drivers/kdm.cpp \
	$(KERNEL_DIR)/drivers/pci.cpp \
	$(KERNEL_DIR)/drivers/input/ps2.cpp \
	$(KERNEL_DIR)/drivers/input/ps2_kb.cpp \
	$(KERNEL_DIR)/drivers/input/ps2_mouse.cpp \
	$(KERNEL_DIR)/drivers/storage/ahci/ahci.cpp \
	$(KERNEL_DIR)/fs/vfs.cpp \
	$(KERNEL_DIR)/fs/cpfs.cpp \
	$(KERNEL_DIR)/gfx/graphics.cpp

# Keep .asm.o and .cpp.o distinct so gdt.asm and gdt.cpp never collide
KERNEL_OBJS := \
	$(patsubst $(SRC_DIR)/%.asm,$(OBJ_DIR)/%.asm.o,$(KERNEL_ASM_SRCS)) \
	$(patsubst $(SRC_DIR)/%.cpp,$(OBJ_DIR)/%.cpp.o,$(KERNEL_CPP_SRCS))

USER_LIBS := crt0 api font math string ui
USER_LIB_OBJS := $(patsubst %,$(USER_BUILD)/%.o,$(USER_LIBS))

USER_APPS := test_app login desktop terminal file_manager about settings
USER_APP_ELFS := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_APPS))

USER_DRIVERS := ac97
USER_DRV_ELFS := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_DRIVERS))

USER_ELFS := $(USER_APP_ELFS) $(USER_DRV_ELFS)

ASSETS := \
	$(ASSETS_DIR)/fonts/Inter-Regular.ttf \
	$(ASSETS_DIR)/cursors/arrow.bmp

STAGE1_BIN := $(BUILD_DIR)/stage1.bin
STAGE2_BIN := $(BUILD_DIR)/stage2.bin
KERNEL_ELF := $(BUILD_DIR)/kernel.elf
KERNEL_BIN := $(BUILD_DIR)/kernel.bin
DISK_IMG := $(BUILD_DIR)/disk.img

# QEMU acceleration and audio backend per host
QEMU_ACCEL :=
QEMU_AUDIO :=
ifeq ($(UNAME_S),Linux)
  ifeq ($(UNAME_M),x86_64)
    ifneq ($(wildcard /dev/kvm),)
      QEMU_ACCEL := -accel kvm
    endif
  endif
  QEMU_AUDIO := -audiodev pa,id=snd0 -device AC97,audiodev=snd0
else ifeq ($(UNAME_S),Darwin)
  ifeq ($(UNAME_M),x86_64)
    QEMU_ACCEL := -accel hvf
  endif
  QEMU_AUDIO := -audiodev coreaudio,id=snd0 -device AC97,audiodev=snd0
endif

QEMU_FLAGS := \
	-machine q35 \
	-m 2G \
	-serial stdio \
	-vga std \
	-device ich9-ahci,id=ahci \
	-drive id=disk,file=$(DISK_IMG),format=raw,if=none \
	-device ide-hd,drive=disk,bus=ahci.0 \
	-rtc base=utc \
	$(QEMU_ACCEL) \
	$(QEMU_AUDIO)

.PHONY: all run clean

all: $(DISK_IMG)

$(STAGE1_BIN): $(BOOT_DIR)/stage1.asm
	@mkdir -p $(dir $@)
	$(NASM) -f bin $< -o $@

$(BUILD_DIR)/cposload_entry.o: $(BOOT_DIR)/cposload_entry.asm
	@mkdir -p $(dir $@)
	$(NASM) -f elf32 $< -o $@

$(BUILD_DIR)/cposload.o: $(BOOT_DIR)/cposload.cpp
	@mkdir -p $(dir $@)
	$(CLANGXX) $(BOOT_CFLAGS) -c $< -o $@

$(BUILD_DIR)/cposload.elf: $(BUILD_DIR)/cposload_entry.o $(BUILD_DIR)/cposload.o $(BOOT_DIR)/cposload.ld
	$(LLD) -m elf_i386 -nostdlib --no-pie -T $(BOOT_DIR)/cposload.ld \
		$(BUILD_DIR)/cposload_entry.o $(BUILD_DIR)/cposload.o -o $@

$(STAGE2_BIN): $(BUILD_DIR)/cposload.elf
	$(OBJCOPY) -O binary $< $@

$(OBJ_DIR)/%.asm.o: $(SRC_DIR)/%.asm
	@mkdir -p $(dir $@)
	$(NASM) -f elf64 $< -o $@

$(OBJ_DIR)/%.cpp.o: $(SRC_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CLANGXX) $(CXXFLAGS) -c $< -o $@

$(KERNEL_ELF): $(KERNEL_OBJS) linker.ld
	@mkdir -p $(dir $@)
	$(LLD) $(LDFLAGS) $(KERNEL_OBJS) -o $@

$(KERNEL_BIN): $(KERNEL_ELF)
	$(OBJCOPY) -O binary $< $@

$(USER_BUILD)/%.o: $(USER_DIR)/lib/%.cpp
	@mkdir -p $(dir $@)
	$(CLANGXX) $(USER_CXXFLAGS) -c $< -o $@

$(USER_BUILD)/%_app.o: $(USER_DIR)/apps/%/main.cpp
	@mkdir -p $(dir $@)
	$(CLANGXX) $(USER_CXXFLAGS) -c $< -o $@

$(USER_BUILD)/%_drv.o: $(USER_DIR)/drivers/%/main.cpp
	@mkdir -p $(dir $@)
	$(CLANGXX) $(USER_CXXFLAGS) -c $< -o $@

$(USER_APP_ELFS): $(USER_BUILD)/%.elf: $(USER_LIB_OBJS) $(USER_BUILD)/%_app.o $(USER_DIR)/user.ld
	$(LLD) -T $(USER_DIR)/user.ld -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/$*_app.o

$(USER_DRV_ELFS): $(USER_BUILD)/%.elf: $(USER_LIB_OBJS) $(USER_BUILD)/%_drv.o $(USER_DIR)/user.ld
	$(LLD) -T $(USER_DIR)/user.ld -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/$*_drv.o

$(DISK_IMG): $(STAGE1_BIN) $(STAGE2_BIN) $(KERNEL_BIN) $(USER_ELFS) $(ASSETS) tools/mkdisk.py
	$(PYTHON) tools/mkdisk.py $(BUILD_DIR) $(SRC_DIR)

run: $(DISK_IMG)
	$(QEMU) $(QEMU_FLAGS)

clean:
	rm -rf $(BUILD_DIR)