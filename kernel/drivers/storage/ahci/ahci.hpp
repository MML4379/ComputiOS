#pragma once
#include <libk/types.hpp>
#include <drivers/kdm.hpp>

namespace ahci {
    void register_driver();

    bool read_sectors(uint32 disk_idx, uint64 lba, uint32 count, void* buf);
    bool write_sectors(uint32 disk_idx, uint64 lba, uint32 count, const void* buf);
}