#pragma once
#include <stdint.h>

namespace stop {
    constexpr uint32_t make(uint16_t cat, uint16_t err) {
        return ((uint32_t)cat << 16) | (uint32_t)err;
    }

    // Categories
    constexpr uint16_t CAT_BOOT = 0x0001;
    constexpr uint16_t CAT_CPU = 0x0002;
    constexpr uint16_t CAT_MM = 0x0003;
    constexpr uint16_t CAT_INT = 0x0004;
    constexpr uint16_t CAT_FS = 0x0005;
    constexpr uint16_t CAT_PROC = 0x0006;
    constexpr uint16_t CAT_DRV = 0x0007;
    constexpr uint16_t CAT_SYS = 0x0008;

    // 0x0001 - Bootloader
    constexpr uint32_t BOOT_DISK_READ = make(CAT_BOOT, 0x0001);
    constexpr uint32_t BOOT_INVALID_CPFS = make(CAT_BOOT, 0x0002);
    constexpr uint32_t BOOT_KERNEL_NOT_FOUND = make(CAT_BOOT, 0x0003);
    constexpr uint32_t BOOT_KERNEL_INCOMPLETE = make(CAT_BOOT, 0x0004);

    // 0x0002 - CPU Exceptions
    constexpr uint32_t CPU_DIVIDE_ERROR = make(CAT_CPU, 0x0000);
    constexpr uint32_t CPU_INVALID_OPCODE = make(CAT_CPU, 0x0006);
    constexpr uint32_t CPU_DOUBLE_FAULT = make(CAT_CPU, 0x0008);
    constexpr uint32_t CPU_GENERAL_PROTECTION = make(CAT_CPU, 0x000D);
    constexpr uint32_t CPU_PAGE_FAULT = make(CAT_CPU, 0x000E);
    constexpr uint32_t CPU_UNHANDLED_EXCEPTION = make(CAT_CPU, 0x00FF);

    // 0x0003 - Memory
    constexpr uint32_t MM_OUT_OF_MEMORY = make(CAT_MM, 0x0001);
    constexpr uint32_t MM_PF_RESERVED_BIT = make(CAT_MM, 0x0002);
    constexpr uint32_t MM_PF_PROTECTION = make(CAT_MM, 0x0003);
    constexpr uint32_t MM_HEAP_CORRUPT = make(CAT_MM, 0x0004);

    // 0x0004 - Interrupts / APIC
    constexpr uint32_t INT_APIC_INIT_FAILED = make(CAT_INT, 0x0001);

    // 0x0005 - Storage / FS
    constexpr uint32_t FS_ROOT_MOUNT_FAILED = make(CAT_FS, 0x0001);

    // 0x0006 - Process / ELF
    constexpr uint32_t PROC_INIT_NOT_FOUND = make(CAT_PROC, 0x0001);
    constexpr uint32_t PROC_SCHEDULER_FAULT = make(CAT_PROC, 0x0002);

    // 0x0007 - Drivers
    constexpr uint32_t DRV_CRITICAL_FAILURE = make(CAT_DRV, 0x0001);

    // 0x0008 - System / Graphics
    constexpr uint32_t SYS_GFX_INIT_FAILED = make(CAT_SYS, 0x0001);
    constexpr uint32_t SYS_KERNEL_PANIC = make(CAT_SYS, 0x0002);

    inline const char* name(uint32_t code) {
        switch (code) {
            case BOOT_DISK_READ: return "BOOT_DISK_READ_FAILED";
            case BOOT_INVALID_CPFS: return "BOOT_INVALID_CPFS_VOLUME";
            case BOOT_KERNEL_NOT_FOUND: return "BOOT_KERNEL_NOT_FOUND";
            case BOOT_KERNEL_INCOMPLETE: return "BOOT_KERNEL_READ_INCOMPLETE";
            case CPU_DIVIDE_ERROR: return "CPU_DIVIDE_BY_ZERO";
            case CPU_INVALID_OPCODE: return "CPU_INVALID_OPCODE";
            case CPU_DOUBLE_FAULT: return "CPU_DOUBLE_FAULT";
            case CPU_GENERAL_PROTECTION: return "CPU_GENERAL_PROTECTION_FAULT";
            case CPU_PAGE_FAULT: return "CPU_PAGE_FAULT";
            case CPU_UNHANDLED_EXCEPTION: return "CPU_UNHANDLED_EXCEPTION";
            case MM_OUT_OF_MEMORY: return "MM_OUT_OF_MEMORY";
            case MM_PF_RESERVED_BIT: return "MM_PAGE_FAULT_RESERVED_BIT";
            case MM_PF_PROTECTION: return "MM_PAGE_FAULT_PROTECTION";
            case MM_HEAP_CORRUPT: return "MM_HEAP_CORRUPTION";
            case INT_APIC_INIT_FAILED: return "INT_APIC_INIT_FAILED";
            case FS_ROOT_MOUNT_FAILED: return "FS_ROOT_MOUNT_FAILED";
            case PROC_INIT_NOT_FOUND: return "PROC_INIT_NOT_FOUND";
            case PROC_SCHEDULER_FAULT: return "PROC_SCHEDULER_FAULT";
            case DRV_CRITICAL_FAILURE: return "DRV_CRITICAL_FAILURE";
            case SYS_GFX_INIT_FAILED: return "SYS_GFX_INIT_FAILED";
            case SYS_KERNEL_PANIC: return "SYS_KERNEL_PANIC";
            default: return "UNKNOWN_STOP_ERROR";
        }
    }
}