#pragma once
#include <stdint.h>
#include <stddef.h>

struct __attribute__((packed)) E820Entry {
    uint64_t base;
    uint64_t length;
    uint32_t type;
};

namespace pmm {
    void init(uint64_t rsv1_phys = 0, uint64_t rsv1_size = 0, uint64_t rsv2_phys = 0, uint64_t rsv2_size = 0);
    uint64_t alloc_frame(); // returns a physical address, 4KiB aligned, or 0 if it fails
    void free_frame(uint64_t addr); // free a previously allocated frame

    uint64_t total_memory(); // in bytes
    uint64_t total_frames();
    uint64_t free_frames();
    void reserve_range(uint64_t phys, uint64_t size);
}