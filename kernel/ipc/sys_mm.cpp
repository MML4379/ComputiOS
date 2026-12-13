#include <kernel/libk/types.hpp>
#include <kernel/libk/memory.hpp>
#include <kernel/mm/memory_manager.hpp>
#include <kernel/mm/vmm.hpp>
#include <kernel/proc/scheduler.hpp>

namespace {
    constexpr uint64 PAGE_SIZE       = 4096;
    constexpr uint64 MMAP_BASE       = 0x0000010000000000ULL;
    constexpr uint64 USER_ADDR_LIMIT = 0x0000800000000000ULL;
    constexpr uint64 MAX_MMAP_BYTES  = 64ULL * 1024 * 1024; // 64 MiB cap per call

    constexpr uint32 PROT_WRITE = 1u << 1;

    uint64 align_up(uint64 val, uint64 align) {
        return (val + align - 1) & ~(align - 1);
    }
}

extern "C" int64 sys_mmap(uint64 size, uint64 prot, uint64, uint64, uint64) {
    auto* proc = scheduler::current();
    if (!proc || size == 0 || size > MAX_MMAP_BYTES) return -1;

    uint64 aligned = align_up(size, PAGE_SIZE);
    uint64 pages   = aligned / PAGE_SIZE;

    if (proc->mmap_next < MMAP_BASE) proc->mmap_next = MMAP_BASE;
    uint64 base = proc->mmap_next;
    if (base + aligned < base || base + aligned >= USER_ADDR_LIMIT) return -1;

    uint64 flags = vmm::PAGE_PRESENT | vmm::PAGE_USER;
    if (prot == 0 || (prot & PROT_WRITE)) {
        flags |= vmm::PAGE_RW;
    }

    for (uint64 i = 0; i < pages; i++) {
        uint64 phys = pmm::alloc_frame();
        if (!phys) {
            // Roll back any pages already mapped on OOM
            for (uint64 j = 0; j < i; j++) {
                uint64 va = base + j * PAGE_SIZE;
                uint64 p  = vmm::translate(va);
                vmm::unmap_page(va);
                if (p) pmm::free_frame(p);
            }
            return -1;
        }

        memset(reinterpret_cast<void*>(phys), 0, PAGE_SIZE);

        if (!vmm::map_page(base + i * PAGE_SIZE, phys, flags)) {
            pmm::free_frame(phys);
            for (uint64 j = 0; j < i; j++) {
                uint64 va = base + j * PAGE_SIZE;
                uint64 p  = vmm::translate(va);
                vmm::unmap_page(va);
                if (p) pmm::free_frame(p);
            }
            return -1;
        }
    }

    proc->mmap_next = base + aligned;
    return (int64)base;
}

extern "C" int64 sys_munmap(uint64 addr, uint64 size, uint64, uint64, uint64) {
    if (size == 0 || (addr & 0xFFFULL) != 0) return -1;
    if (addr < MMAP_BASE || addr >= USER_ADDR_LIMIT) return -1;

    uint64 aligned = align_up(size, PAGE_SIZE);
    if (addr + aligned < addr || addr + aligned > USER_ADDR_LIMIT) return -1;

    uint64 pages = aligned / PAGE_SIZE;
    for (uint64 i = 0; i < pages; i++) {
        uint64 va   = addr + i * PAGE_SIZE;
        uint64 phys = vmm::translate(va);
        if (phys) {
            vmm::unmap_page(va);
            pmm::free_frame(phys & ~0xFFFULL);
        }
    }

    return 0;
}