#pragma once
#include <stdint.h>
#include <stddef.h>
#include <drivers/kdm.hpp>

namespace ahci {
    void register_driver();

    bool read_sectors(uint32_t disk_idx, uint64_t lba, uint32_t count, void* buf);
    bool write_sectors(uint32_t disk_idx, uint64_t lba, uint32_t count, const void* buf);
}