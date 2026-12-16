#pragma once
#include <stdint.h>
#include <stddef.h>

namespace fat32 {
    bool mount(uint32_t disk_idx, uint64_t start_lba, const char* mount_prefix);
}