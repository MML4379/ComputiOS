#pragma once
#include <stdint.h>

namespace boot {
    constexpr uint32_t BOOT_INFO_MAGIC = 0x32425043u; // "CPB2"

    constexpr uint32_t BOOT_FLAG_UEFI = 1u << 0;
    constexpr uint32_t BOOT_FLAG_SAFE_MODE = 1u << 1;
    constexpr uint32_t BOOT_FLAG_VERBOSE = 1u << 2;
    constexpr uint32_t BOOT_FLAG_RAMDISK = 1u << 3;

    constexpr uint32_t FB_FMT_BGRX = 0;
    constexpr uint32_t FB_FMT_RGBX = 1;

    constexpr uint64_t CPFS_BIOS_START_LBA = 2048ULL;
    constexpr uint64_t CPFS_UEFI_START_LBA = 75776ULL; // After 36 MiB FAT32 ESP

    struct BootInfo {
        uint64_t phys_base; // 0: Framebuffer physical address
        uint32_t width; // 8: Width in pixels
        uint32_t height; // 12: Height in pixels
        uint32_t pitch; // 16: Bytes per scanline
        uint32_t bpp; // 20: Bits per pixel (32)
        uint32_t format; // 24: FB_FMT_BGRX or FB_FMT_RGBX
        uint32_t magic; // 28: BOOT_INFO_MAGIC
        uint32_t flags; // 32: BOOT_FLAG_* bitmask
        uint64_t acpi_rsdp_phys; // 36: Physical ACPI RSDP pointer (0 = BIOS scan)
        uint64_t cpfs_start_lba; // 44: Starting LBA of the CPFS v2 volume
        uint64_t bootdrv_phys; // 52: Physical address of preloaded BOOTDRV.PAK (0 = none)
        uint64_t bootdrv_size; // 60: Byte size of BOOTDRV.PAK
        uint64_t ramdisk_phys; // 68: Physical address of live CPFS RAM disk (0 = none)
        uint64_t ramdisk_size; // 76: Byte size of live CPFS RAM disk
    } __attribute__((packed));
}