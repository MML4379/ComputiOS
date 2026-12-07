#include "vmm.hpp"
#include "memory_manager.hpp"
#include <kernel/libk/memory.hpp>
#include <kernel/libk/kprint.hpp>

static const uint64 PAGE_SIZE = 4096;

static inline uint64 pml4_index(uint64 addr) { return (addr >> 39) & 0x1FF; }
static inline uint64 pdpt_index(uint64 addr) { return (addr >> 30) & 0x1FF; }
static inline uint64 pd_index(uint64 addr) { return (addr >> 21) & 0x1FF; }
static inline uint64 pt_index(uint64 addr) { return (addr >> 12) & 0x1FF; }

static inline uint64* phys_to_virt(uint64 phys) { return (uint64*)phys; }

constexpr uint64 MMIO_BASE = 0xFFFF'8000'0000'0000;
constexpr uint64 MMIO_SIZE = 0x0000'1000'0000'0000; // 256GB

static inline uint64 get_cr3() {
    uint64 cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

static inline void invlpg(uint64 addr) {
    __asm__ __volatile__("invlpg (%0)" :: "r"(addr) : "memory");
}

static uint64* get_pml4() {
    uint64 cr3 = get_cr3();
    uint64 phys = cr3 & ~0xFFFULL;    // clear lower 12 bits
    return phys_to_virt(phys);
}

static inline uint64 align_up(uint64 addr, uint64 align) { return (addr + align - 1) & ~(align - 1); }

static uint64 mmio_next = MMIO_BASE;

extern "C" uint64 vmm_reserve_mmio_virtual_range(uint64 size) {
    size = align_up(size, PAGE_SIZE);

    uint64 addr = mmio_next;
    mmio_next += size;

    return addr;
}

namespace vmm {
    void init() {
        uint64 cr3 = get_cr3();
        kprintf("CPOS_VMM: CR3=%x\n", cr3);

        uint64* pml4 = get_pml4();
        uint64* pdpt = phys_to_virt(pml4[0] & ~0xFFFULL);

        // identity-map 0..4GiB using 2MiB huge pages (supervisor-only)
        for (uint64 gib = 0; gib < 4; gib++) {
            uint64 pd_phys = pmm::alloc_frame();
            if (!pd_phys) {
                kputs("CPOS_VMM: OOM while expanding identity map!");
                return;
            }
            uint64* pd = phys_to_virt(pd_phys);
            for (uint64 i = 0; i < 512; i++) {
                uint64 phys = (gib << 30) | (i << 21);
                pd[i] = phys | PAGE_PRESENT | PAGE_RW | PAGE_HUGE; 
            }
            pdpt[gib] = pd_phys | PAGE_PRESENT | PAGE_RW;
        }

        // Flush the TLB with updated identity map
        asm volatile("mov %0, %%cr3" :: "r"(cr3) : "memory");
    }

    static uint64* ensure_table(uint64* parent, uint64 index, bool user, bool& created) {
        uint64 entry = parent[index];
        created = false;

        if (entry & PAGE_PRESENT) {
            if (user && !(entry & PAGE_USER)) {
                parent[index] = entry | PAGE_USER;
            }
            uint64 phys = entry & ~0xFFFULL;
            return phys_to_virt(phys);
        }

        uint64 frame = pmm::alloc_frame();
        if (frame == 0) return nullptr;

        memset(phys_to_virt(frame), 0, PAGE_SIZE);

        uint64 pflags = PAGE_PRESENT | PAGE_RW | (user ? PAGE_USER : 0);
        parent[index] = frame | pflags;
        created = true;

        return phys_to_virt(frame);
    }

    bool map_page(uint64 virt, uint64 phys, uint64 flags) {
        if ((virt & 0xFFF) != 0 || (phys & 0xFFF) != 0) {
            kprintf("CPOS_VMM: map_page requires page-aligned addresses!\n");
            return false;
        }

        uint64* pml4 = get_pml4();
        bool user = (flags & PAGE_USER) != 0;

        bool created = false;
        uint64* pdpt = ensure_table(pml4, pml4_index(virt), user, created);
        if (!pdpt) return false;

        uint64* pd = ensure_table(pdpt, pdpt_index(virt), user, created);
        if (!pd) return false;

        uint64* pt = ensure_table(pd, pd_index(virt), user, created);
        if (!pt) return false;

        uint64 idx = pt_index(virt);
        if (pt[idx] & PAGE_PRESENT) {
            kprintf("CPOS_VMM: map_page: virtual address %x is already mapped!\n", virt);
            return false;
        }

        uint64 entry_flags = flags | PAGE_PRESENT;
        pt[idx] = (phys & ~0xFFFULL) | (entry_flags & 0xFFFULL);

        invlpg(virt);
        return true;
    }

    void unmap_page(uint64 virt) {
        uint64* pml4 = get_pml4();

        uint64 l4 = pml4_index(virt);
        uint64 l3 = pdpt_index(virt);
        uint64 l2 = pd_index(virt);
        uint64 l1 = pt_index(virt);

        if (!(pml4[l4] & PAGE_PRESENT)) return;
        uint64* pdpt = phys_to_virt(pml4[l4] & ~0xFFFULL);

        if (!(pdpt[l3] & PAGE_PRESENT)) return;
        uint64* pd = phys_to_virt(pdpt[l3] & ~0xFFFULL);

        if (!(pd[l2] & PAGE_PRESENT)) return;
        uint64* pt = phys_to_virt(pd[l2] & ~0xFFFULL);

        if (!(pt[l1] & PAGE_PRESENT)) return;

        pt[l1] = 0; // clear entry
        invlpg(virt);
    }

    uint64 translate(uint64 virt) {
        uint64* pml4 = get_pml4();

        uint64 l4 = pml4_index(virt);
        uint64 l3 = pdpt_index(virt);
        uint64 l2 = pd_index(virt);
        uint64 l1 = pt_index(virt);

        if (!(pml4[l4] & PAGE_PRESENT)) return 0;
        uint64* pdpt = phys_to_virt(pml4[l4] & ~0xFFFULL);

        if (!(pdpt[l3] & PAGE_PRESENT)) return 0;
        uint64* pd = phys_to_virt(pdpt[l3] & ~0xFFFULL);

        if (!(pd[l2] & PAGE_PRESENT)) return 0;

        // handle huge pages in PD (2MiB)
        if (pd[l2] & PAGE_HUGE) {
            uint64 base = pd[l2] & ~((1ull << 21) - 1); // clear low 21 bits
            uint64 offset = virt & ((1ull << 21) - 1);
            return base + offset;
        }

        uint64* pt = phys_to_virt(pd[l2] & ~0xFFFULL);
        if (!(pt[l1] & PAGE_PRESENT)) return 0;

        uint64 base = pt[l1] & ~0xFFFULL;
        uint64 offset = virt & 0xFFF;
        return base + offset;
    }

    uint64 map_mmio(uint64 phys, size_t size) {
        if ((phys & 0xFFF) != 0 || (size % PAGE_SIZE) != 0 || size == 0) {
            kprintf("CPOS_VMM: map_mmio requires page-aligned phys and page-multiple size!\n");
            return 0;
        }

        // Reserve a contiguous virtual address range for the MMIO region.
        uint64 virt_start = vmm_reserve_mmio_virtual_range(size);
        if (virt_start == 0) {
            kprintf("CPOS_VMM: map_mmio failed to reserve virtual address space.\n");
            return 0;
        }

        uint64 virt_current = virt_start;
        uint64 phys_current = phys;
        bool success = true;

        // Loop through and map each page individually.
        for (size_t i = 0; i < size / PAGE_SIZE; ++i) {
            if (!map_page(virt_current, phys_current, MMIO_PAGE_FLAGS)) {
                success = false;
                kprintf("CPOS_VMM: map_mmio failed to map page at virt=%x, phys=%x\n", 
                        virt_current, phys_current);
                break;
            }
            virt_current += PAGE_SIZE;
            phys_current += PAGE_SIZE;
        }

        if (!success) return 0;

        return virt_start;
    }

    void unmap_mmio(uint64 virt, size_t size) {
        if ((virt & 0xFFF) != 0 || (size % PAGE_SIZE) != 0 || size == 0) {
             kprintf("CPOS_VMM: unmap_mmio requires page-aligned virt and page-multiple size!\n");
             return;
        }

        for (size_t i = 0; i < size / PAGE_SIZE; ++i) {
            unmap_page(virt + i * PAGE_SIZE);
        }

        return (void)0;
    }

    uint64 create_address_space() {
        uint64 new_pml4_phys = pmm::alloc_frame();
        if (!new_pml4_phys) return 0;

        uint64* new_pml4 = phys_to_virt(new_pml4_phys);
        uint64* cur_pml4 = get_pml4();

        // Pre-allocate the shared PDPT for kernel heap & LFB so future demand-paged kmallocs and MMIO maps stay synced across all processes
        bool created = false;
        if (!ensure_table(cur_pml4, 256, false, created)) return 0;

        memset(new_pml4, 0, PAGE_SIZE);

        new_pml4[0] = cur_pml4[0];
        for (int i = 256; i < 512; i++) {
            new_pml4[i] = cur_pml4[i];
        }

        return new_pml4_phys;
    }

    void destroy_address_space(uint64 pml4_phys) {
        pml4_phys &= ~0xFFFULL;
        if (!pml4_phys) return;

        if ((get_cr3() & ~0xFFFULL) == pml4_phys) {
            kputs("CPOS_VMM: refused to destroy active CR3!");
            return;
        }

        uint64* pml4 = phys_to_virt(pml4_phys);

        // Only walk user-private PML4 slots [1..255].
        // Slot 0 (identity map) and slots 256..511 (kernel/heap/MMIO) are shared.
        for (int l4 = 1; l4 < 256; l4++) {
            if (!(pml4[l4] & PAGE_PRESENT)) continue;
            bool free_leaf_frames = (l4 != 3 && l4 != 4);
            uint64 pdpt_phys = pml4[l4] & ~0xFFFULL;
            uint64* pdpt = phys_to_virt(pdpt_phys);

            for (int l3 = 0; l3 < 512; l3++) {
                if (!(pdpt[l3] & PAGE_PRESENT) || (pdpt[l3] & PAGE_HUGE)) continue;
                uint64 pd_phys = pdpt[l3] & ~0xFFFULL;
                uint64* pd = phys_to_virt(pd_phys);

                for (int l2 = 0; l2 < 512; l2++) {
                    if (!(pd[l2] & PAGE_PRESENT) || (pd[l2] & PAGE_HUGE)) continue;
                    uint64 pt_phys = pd[l2] & ~0xFFFULL;
                    uint64* pt = phys_to_virt(pt_phys);

                    if (free_leaf_frames) {
                        for (int l1 = 0; l1 < 512; l1++) {
                            if (!(pt[l1] & PAGE_PRESENT)) continue;
                            pmm::free_frame(pt[l1] & ~0xFFFULL);
                        }
                    }
                    pmm::free_frame(pt_phys);
                }
                pmm::free_frame(pd_phys);
            }
            pmm::free_frame(pdpt_phys);
            pml4[l4] = 0;
        }

        pmm::free_frame(pml4_phys);
    }

    bool map_page_in(uint64 pml4_phys, uint64 virt, uint64 phys, uint64 flags) {
        if ((virt & 0xFFF) != 0 || (phys & 0xFFF) != 0) return false;

        uint64* pml4 = phys_to_virt(pml4_phys & ~0xFFFULL);
        bool user = (flags & PAGE_USER) != 0;
        bool created = false;

        uint64* pdpt = ensure_table(pml4, pml4_index(virt), user, created);
        if (!pdpt) return false;

        uint64* pd = ensure_table(pdpt, pdpt_index(virt), user, created);
        if (!pd) return false;

        uint64* pt = ensure_table(pd, pd_index(virt), user, created);
        if (!pt) return false;

        uint64 idx = pt_index(virt);
        pt[idx] = (phys & ~0xFFFULL) | ((flags | PAGE_PRESENT) & 0xFFFULL);

        if ((get_cr3() & ~0xFFFULL) == (pml4_phys & ~0xFFFULL)) {
            invlpg(virt);
        }
        return true;
    }
}