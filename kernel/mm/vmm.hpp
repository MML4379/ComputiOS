#pragma once
#include <stdint.h>
#include <stddef.h>

#define PAGE_CACHE_DISABLE (1ull << 4)
#define PAGE_WRITE_THROUGH (1ull << 3)

namespace vmm {
    enum PageFlags : uint64_t {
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

    static const uint64_t MMIO_PAGE_FLAGS = PAGE_RW | PAGE_CACHE_DISABLE | PAGE_WRITE_THROUGH;

    void init();
    uint64_t kernel_cr3();
    void init_ap_tlb();
    void on_tlb_shootdown_ipi();

    bool map_page(uint64_t virt, uint64_t phys, uint64_t flags);
    void unmap_page(uint64_t virt);
    uint64_t translate(uint64_t virt);

    uint64_t map_mmio(uint64_t phys, size_t size);
    void unmap_mmio(uint64_t virt, size_t size);

    uint64_t create_address_space();
    void destroy_address_space(uint64_t pml4_phys);
    uint64_t count_process_ram(uint64_t pml4_phys, uint64_t* out_private_bytes = nullptr);
    bool map_page_in(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags);
}