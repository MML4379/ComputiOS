#pragma once
#include <kernel/libk/types.hpp>

#define PAGE_CACHE_DISABLE (1ull << 4)
#define PAGE_WRITE_THROUGH (1ull << 3)

namespace vmm {
    enum PageFlags : uint64 {
        PAGE_PRESENT = 1ull << 0,
        PAGE_RW = 1ull << 1,
        PAGE_USER = 1ull << 2,
        PAGE_PWT = 1ull << 3,
        PAGE_PCD = 1ull << 4,
        PAGE_ACCESSED = 1ull << 5,
        PAGE_DIRTY = 1ull << 6,
        PAGE_HUGE = 1ull << 7,
        PAGE_GLOBAL = 1ull << 8
    };

    static const uint64 MMIO_PAGE_FLAGS = PAGE_RW | PAGE_CACHE_DISABLE | PAGE_WRITE_THROUGH;

    void init();
    bool map_page(uint64 virt, uint64 phys, uint64 flags);
    void unmap_page(uint64 virt);
    uint64 translate(uint64 virt);

    uint64 map_mmio(uint64 phys, size_t size);
    void unmap_mmio(uint64 virt, size_t size);

    uint64 create_address_space();
    void destroy_address_space(uint64 pml4_phys);
    bool map_page_in(uint64 pml4_phys, uint64 virt, uint64 phys, uint64 flags);
}