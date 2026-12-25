#pragma once
#include <stdint.h>

namespace ramdisk {
    int32_t init(uint64_t phys_base, uint64_t size_bytes);
}