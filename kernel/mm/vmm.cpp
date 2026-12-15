#include "vmm.hpp"
#include "memory_manager.hpp"
#include <kernel/libk/memory.hpp>
#include <kernel/libk/kprint.hpp>

static const uint64_t PAGE_SIZE = 4096;

static inline uint64_t pml4_index(uint64_t addr) { return (addr >> 39) & 0x1FF; }
static inline uint64_t pdpt_index(uint64_t addr) { return (addr >> 30) & 0x1FF; }
static inline uint64_t pd_index(uint64_t addr) { return (addr >> 21) & 0x1FF; }
static inline uint64_t pt_index(uint64_t addr) { return (addr >> 12) & 0x1FF; }

static inline uint64_t* phys_to_virt(uint64_t phys) { return (uint64_t*)phys; }

constexpr uint64_t MMIO_BASE = 0xFFFF'8000'0000'0000;
constexpr uint64_t MMIO_SIZE = 0x0000'1000'0000'0000; // 256GB

static inline uint64_t get_cr3() {
    uint64_t cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

static inline void invlpg(uint64_t addr) {
    __asm__ __volatile__("invlpg (%0)" :: "r"(addr) : "memory");
}

static uint64_t* get_pml4() {
    uint64_t cr3 = get_cr3();
    uint64_t phys = cr3 & ~0xFFFULL;    // clear lower 12 bits
    return phys_to_virt(phys);
}

static inline uint64_t align_up(uint64_t addr, uint64_t align) { return (addr + align - 1) & ~(align - 1); }

static uint64_t mmio_next = MMIO_BASE;

extern "C" uint64_t vmm_reserve_mmio_virtual_range(uint64_t size) {
    size = align_up(size, PAGE_SIZE);

    uint64_t addr = mmio_next;
    mmio_next += size;

    return addr;
}

namespace vmm {
    void init() {
        uint64_t cr3 = get_cr3();
        kprintf("CPOS_VMM: CR3=%x\n", cr3);

        uint64_t* pml4 = get_pml4();
        uint64_t* pdpt = phys_to_virt(pml4[0] & ~0xFFFULL);

        // identity-map 0..4GiB using 2MiB huge pages (supervisor-only)
        for (uint64_t gib = 0; gib < 4; gib++) {
            uint64_t pd_phys = pmm::alloc_frame();
            if (!pd_phys) {
                kputs("CPOS_VMM: OOM while expanding identity map!");
                return;
            }
            uint64_t* pd = phys_to_virt(pd_phys);
            for (uint64_t i = 0; i < 512; i++) {
                uint64_t phys = (gib << 30) | (i << 21);
                pd[i] = phys | PAGE_PRESENT | PAGE_RW | PAGE_HUGE; 
            }
            pdpt[gib] = pd_phys | PAGE_PRESENT | PAGE_RW;
        }

        // Flush the TLB with updated identity map
        asm volatile("mov %0, %%cr3" :: "r"(cr3) : "memory");
    }

    static uint64_t* ensure_table(uint64_t* parent, uint64_t index, bool user, bool& created) {
        uint64_t entry = parent[index];
        created = false;

        if (entry & PAGE_PRESENT) {
            if (user && !(entry & PAGE_USER)) {
                parent[index] = entry | PAGE_USER;
            }
            uint64_t phys = entry & ~0xFFFULL;
            return phys_to_virt(phys);
        }

        uint64_t frame = pmm::alloc_frame();
        if (frame == 0) return nullptr;

        memset(phys_to_virt(frame), 0, PAGE_SIZE);

        uint64_t pflags = PAGE_PRESENT | PAGE_RW | (user ? PAGE_USER : 0);
        parent[index] = frame | pflags;
        created = true;

        return phys_to_virt(frame);
    }

    bool map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
        if ((virt & 0xFFF) != 0 || (phys & 0xFFF) != 0) {
            kprintf("CPOS_VMM: map_page requires page-aligned addresses!\n");
            return false;
        }

        uint64_t* pml4 = get_pml4();
        bool user = (flags & PAGE_USER) != 0;

        bool created = false;
        uint64_t* pdpt = ensure_table(pml4, pml4_index(virt), user, created);
        if (!pdpt) return false;

        uint64_t* pd = ensure_table(pdpt, pdpt_index(virt), user, created);
        if (!pd) return false;

        uint64_t* pt = ensure_table(pd, pd_index(virt), user, created);
        if (!pt) return false;

        uint64_t idx = pt_index(virt);
        if (pt[idx] & PAGE_PRESENT) {
            kprintf("CPOS_VMM: map_page: virtual address %x is already mapped!\n", virt);
            return false;
        }

        uint64_t entry_flags = flags | PAGE_PRESENT;
        pt[idx] = (phys & ~0xFFFULL) | (entry_flags & 0xFFFULL);

        invlpg(virt);
        return true;
    }

    void unmap_page(uint64_t virt) {
        uint64_t* pml4 = get_pml4();

        uint64_t l4 = pml4_index(virt);
        uint64_t l3 = pdpt_index(virt);
        uint64_t l2 = pd_index(virt);
        uint64_t l1 = pt_index(virt);

        if (!(pml4[l4] & PAGE_PRESENT)) return;
        uint64_t* pdpt = phys_to_virt(pml4[l4] & ~0xFFFULL);

        if (!(pdpt[l3] & PAGE_PRESENT)) return;
        uint64_t* pd = phys_to_virt(pdpt[l3] & ~0xFFFULL);

        if (!(pd[l2] & PAGE_PRESENT)) return;
        uint64_t* pt = phys_to_virt(pd[l2] & ~0xFFFULL);

        if (!(pt[l1] & PAGE_PRESENT)) return;

        pt[l1] = 0; // clear entry
        invlpg(virt);
    }

    uint64_t translate(uint64_t virt) {
        uint64_t* pml4 = get_pml4();

        uint64_t l4 = pml4_index(virt);
        uint64_t l3 = pdpt_index(virt);
        uint64_t l2 = pd_index(virt);
        uint64_t l1 = pt_index(virt);

        if (!(pml4[l4] & PAGE_PRESENT)) return 0;
        uint64_t* pdpt = phys_to_virt(pml4[l4] & ~0xFFFULL);

        if (!(pdpt[l3] & PAGE_PRESENT)) return 0;
        uint64_t* pd = phys_to_virt(pdpt[l3] & ~0xFFFULL);

        if (!(pd[l2] & PAGE_PRESENT)) return 0;

        // handle huge pages in PD (2MiB)
        if (pd[l2] & PAGE_HUGE) {
            uint64_t base = pd[l2] & ~((1ull << 21) - 1); // clear low 21 bits
            uint64_t offset = virt & ((1ull << 21) - 1);
            return base + offset;
        }

        uint64_t* pt = phys_to_virt(pd[l2] & ~0xFFFULL);
        if (!(pt[l1] & PAGE_PRESENT)) return 0;

        uint64_t base = pt[l1] & ~0xFFFULL;
        uint64_t offset = virt & 0xFFF;
        return base + offset;
    }

    uint64_t map_mmio(uint64_t phys, size_t size) {
        if ((phys & 0xFFF) != 0 || (size % PAGE_SIZE) != 0 || size == 0) {
            kprintf("CPOS_VMM: map_mmio requires page-aligned phys and page-multiple size!\n");
            return 0;
        }

        // Reserve a contiguous virtual address range for the MMIO region.
        uint64_t virt_start = vmm_reserve_mmio_virtual_range(size);
        if (virt_start == 0) {
            kprintf("CPOS_VMM: map_mmio failed to reserve virtual address space.\n");
            return 0;
        }

        uint64_t virt_current = virt_start;
        uint64_t phys_current = phys;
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

    void unmap_mmio(uint64_t virt, size_t size) {
        if ((virt & 0xFFF) != 0 || (size % PAGE_SIZE) != 0 || size == 0) {
             kprintf("CPOS_VMM: unmap_mmio requires page-aligned virt and page-multiple size!\n");
             return;
        }

        for (size_t i = 0; i < size / PAGE_SIZE; ++i) {
            unmap_page(virt + i * PAGE_SIZE);
        }

        return (void)0;
    }

    uint64_t create_address_space() {
        uint64_t new_pml4_phys = pmm::alloc_frame();
        if (!new_pml4_phys) return 0;

        uint64_t* new_pml4 = phys_to_virt(new_pml4_phys);
        uint64_t* cur_pml4 = get_pml4();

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

    void destroy_address_space(uint64_t pml4_phys) {
        pml4_phys &= ~0xFFFULL;
        if (!pml4_phys) return;

        if ((get_cr3() & ~0xFFFULL) == pml4_phys) {
            kputs("CPOS_VMM: refused to destroy active CR3!");
            return;
        }

        uint64_t* pml4 = phys_to_virt(pml4_phys);

        // Only walk user-private PML4 slots [1..255].
        // Slot 0 (identity map) and slots 256..511 (kernel/heap/MMIO) are shared.
        for (int l4 = 1; l4 < 256; l4++) {
            if (!(pml4[l4] & PAGE_PRESENT)) continue;
            bool free_leaf_frames = (l4 != 3 && l4 != 4);
            uint64_t pdpt_phys = pml4[l4] & ~0xFFFULL;
            uint64_t* pdpt = phys_to_virt(pdpt_phys);

            for (int l3 = 0; l3 < 512; l3++) {
                if (!(pdpt[l3] & PAGE_PRESENT) || (pdpt[l3] & PAGE_HUGE)) continue;
                uint64_t pd_phys = pdpt[l3] & ~0xFFFULL;
                uint64_t* pd = phys_to_virt(pd_phys);

                for (int l2 = 0; l2 < 512; l2++) {
                    if (!(pd[l2] & PAGE_PRESENT) || (pd[l2] & PAGE_HUGE)) continue;
                    uint64_t pt_phys = pd[l2] & ~0xFFFULL;
                    uint64_t* pt = phys_to_virt(pt_phys);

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

    bool map_page_in(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags) {
        if ((virt & 0xFFF) != 0 || (phys & 0xFFF) != 0) return false;

        uint64_t* pml4 = phys_to_virt(pml4_phys & ~0xFFFULL);
        bool user = (flags & PAGE_USER) != 0;
        bool created = false;

        uint64_t* pdpt = ensure_table(pml4, pml4_index(virt), user, created);
        if (!pdpt) return false;

        uint64_t* pd = ensure_table(pdpt, pdpt_index(virt), user, created);
        if (!pd) return false;

        uint64_t* pt = ensure_table(pd, pd_index(virt), user, created);
        if (!pt) return false;

        uint64_t idx = pt_index(virt);
        pt[idx] = (phys & ~0xFFFULL) | ((flags | PAGE_PRESENT) & 0xFFFULL);

        if ((get_cr3() & ~0xFFFULL) == (pml4_phys & ~0xFFFULL)) {
            invlpg(virt);
        }
        return true;
    }
}