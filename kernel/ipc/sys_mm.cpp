#include <stdint.h>
#include <stddef.h>
#include <kernel/libk/memory.hpp>
#include <kernel/mm/memory_manager.hpp>
#include <kernel/mm/vmm.hpp>
#include <kernel/proc/scheduler.hpp>

namespace {
    constexpr uint64_t PAGE_SIZE       = 4096;
    constexpr uint64_t MMAP_BASE       = 0x0000010000000000ULL;
    constexpr uint64_t USER_ADDR_LIMIT = 0x0000800000000000ULL;
    constexpr uint64_t MAX_MMAP_BYTES  = 64ULL * 1024 * 1024; // 64 MiB cap per call

    constexpr uint32_t PROT_WRITE = 1u << 1;

    uint64_t align_up(uint64_t val, uint64_t align) {
        return (val + align - 1) & ~(align - 1);
    }
}

extern "C" int64_t sys_mmap(uint64_t size, uint64_t prot, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || size == 0 || size > MAX_MMAP_BYTES) return -1;

    uint64_t aligned = align_up(size, PAGE_SIZE);
    uint64_t pages   = aligned / PAGE_SIZE;

    if (proc->mmap_next < MMAP_BASE) proc->mmap_next = MMAP_BASE;
    uint64_t base = proc->mmap_next;
    if (base + aligned < base || base + aligned >= USER_ADDR_LIMIT) return -1;

    uint64_t flags = vmm::PAGE_PRESENT | vmm::PAGE_USER;
    if (prot == 0 || (prot & PROT_WRITE)) {
        flags |= vmm::PAGE_RW;
    }

    for (uint64_t i = 0; i < pages; i++) {
        uint64_t phys = pmm::alloc_frame();
        if (!phys) {
            // Roll back any pages already mapped on OOM
            for (uint64_t j = 0; j < i; j++) {
                uint64_t va = base + j * PAGE_SIZE;
                uint64_t p  = vmm::translate(va);
                vmm::unmap_page(va);
                if (p) pmm::free_frame(p);
            }
            return -1;
        }

        memset(reinterpret_cast<void*>(phys), 0, PAGE_SIZE);

        if (!vmm::map_page(base + i * PAGE_SIZE, phys, flags)) {
            pmm::free_frame(phys);
            for (uint64_t j = 0; j < i; j++) {
                uint64_t va = base + j * PAGE_SIZE;
                uint64_t p  = vmm::translate(va);
                vmm::unmap_page(va);
                if (p) pmm::free_frame(p);
            }
            return -1;
        }
    }

    proc->mmap_next = base + aligned;
    return (int64_t)base;
}

extern "C" int64_t sys_munmap(uint64_t addr, uint64_t size, uint64_t, uint64_t, uint64_t) {
    if (size == 0 || (addr & 0xFFFULL) != 0) return -1;
    if (addr < MMAP_BASE || addr >= USER_ADDR_LIMIT) return -1;

    uint64_t aligned = align_up(size, PAGE_SIZE);
    if (addr + aligned < addr || addr + aligned > USER_ADDR_LIMIT) return -1;

    uint64_t pages = aligned / PAGE_SIZE;
    for (uint64_t i = 0; i < pages; i++) {
        uint64_t va   = addr + i * PAGE_SIZE;
        uint64_t phys = vmm::translate(va);
        if (phys) {
            vmm::unmap_page(va);
            pmm::free_frame(phys & ~0xFFFULL);
        }
    }

    return 0;
}