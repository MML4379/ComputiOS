#pragma once
#include <stdint.h>

namespace cpos::ioctl {
    constexpr uint64_t FB_GET_INFO = 0x0101; // arg -> DevFbInfo*
    constexpr uint64_t DISK_GET_INFO = 0x0201; // arg -> DevDiskInfo*

    struct DevFbInfo {
        uint32_t width;
        uint32_t height;
        uint32_t pitch;
        uint32_t bpp;
    };

    struct DevDiskInfo {
        uint32_t sector_size;
        uint32_t _pad;
        uint64_t sector_count;
    };
}