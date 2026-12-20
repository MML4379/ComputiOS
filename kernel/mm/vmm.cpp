#include "vmm.hpp"
#include "memory_manager.hpp"
#include <arch/x86_64/apic.hpp>
#include <arch/x86_64/cpu_local.hpp>
#include <kernel/libk/memory.hpp>
#include <kernel/libk/kprint.hpp>
#include <kernel/libk/spinlock.hpp>

static const uint64_t PAGE_SIZE = 4096;

static inline uint64_t pml4_index(uint64_t addr) { return (addr >> 39) & 0x1FF; }
static inline uint64_t pdpt_index(uint64_t addr) { return (addr >> 30) & 0x1FF; }
static inline uint64_t pd_index(uint64_t addr) { return (addr >> 21) & 0x1FF; }
static inline uint64_t pt_index(uint64_t addr) { return (addr >> 12) & 0x1FF; }

static inline uint64_t* phys_to_virt(uint64_t phys) { return (uint64_t*)phys; }

constexpr uint64_t MMIO_BASE = 0xFFFF'8000'0000'0000;
constexpr uint64_t MMIO_SIZE = 0x0000'1000'0000'0000;
constexpr uint64_t TLB_RING_SIZE = 16;

static Spinlock g_vmm_lock;
static Spinlock g_tlb_lock;
static uint64_t mmio_next = MMIO_BASE;
static uint64_t g_kernel_cr3 = 0;

static uint64_t g_tlb_gen = 0;
static uint64_t g_tlb_ring[TLB_RING_SIZE] = {};

static inline uint64_t get_cr3() {
    uint64_t cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

static inline void reload_cr3() {
    uint64_t cr3 = get_cr3();
    __asm__ __volatile__("mov %0, %%cr3" :: "r"(cr3) : "memory");
}

static inline void invlpg(uint64_t addr) {
    __asm__ __volatile__("invlpg (%0)" :: "r"(addr) : "memory");
}

static uint64_t* get_pml4() {
    uint64_t cr3 = get_cr3();
    uint64_t phys = cr3 & ~0xFFFULL;
    return phys_to_virt(phys);
}

static inline uint64_t align_up(uint64_t addr, uint64_t align) {
    return (addr + align - 1) & ~(align - 1);
}

static uint64_t reserve_mmio_range_locked(uint64_t size) {
    size = align_up(size, PAGE_SIZE);
    if (mmio_next + size > MMIO_BASE + MMIO_SIZE) return 0;
    uint64_t addr = mmio_next;
    mmio_next += size;
    return addr;
}

static void service_tlb_shootdown_local() {
    CpuLocal* cpu = cpu_local();
    uint64_t target = __atomic_load_n(&g_tlb_gen, __ATOMIC_ACQUIRE);
    uint64_t local = __atomic_load_n(&cpu->tlb_gen, __ATOMIC_RELAXED);
    if (local >= target) return;

    if (target - local > TLB_RING_SIZE) {
        reload_cr3();
    } else {
        bool full = false;
        for (uint64_t g = local + 1; g <= target; g++) {
            uint64_t addr = __atomic_load_n(&g_tlb_ring[g & (TLB_RING_SIZE - 1)], __ATOMIC_RELAXED);
            if (addr == 0) {
                full = true;
                break;
            }
            invlpg(addr);
        }
        if (full) reload_cr3();
    }

    __atomic_store_n(&cpu->tlb_gen, target, __ATOMIC_RELEASE);
}

static void broadcast_tlb_shootdown(uint64_t virt) {
    if (!apic::enabled() || cpu_count() <= 1) return;

    // Acquire g_tlb_lock while servicing any pending shootdowns so IF=0 callers never deadlock
    while (!g_tlb_lock.try_lock()) {
        service_tlb_shootdown_local();
        asm volatile("pause");
    }

    uint64_t next_gen = __atomic_load_n(&g_tlb_gen, __ATOMIC_RELAXED) + 1;
    __atomic_store_n(&g_tlb_ring[next_gen & (TLB_RING_SIZE - 1)], virt, __ATOMIC_RELAXED);
    __atomic_store_n(&g_tlb_gen, next_gen, __ATOMIC_RELEASE);
    __atomic_store_n(&cpu_local()->tlb_gen, next_gen, __ATOMIC_RELEASE);

    apic::broadcast_ipi(apic::IPI_TLB_SHOOTDOWN_VEC);
    g_tlb_lock.unlock();

    uint32_t total = cpu_count();
    uint32_t me = current_cpu_id();
    for (uint32_t spin = 0; spin < 200000; spin++) {
        service_tlb_shootdown_local();
        bool all_done = true;
        for (uint32_t i = 0; i < total; i++) {
            if (i == me) continue;
            CpuLocal* c = cpu_by_id(i);
            if (c && __atomic_load_n(&c->online, __ATOMIC_ACQUIRE)) {
                if (__atomic_load_n(&c->tlb_gen, __ATOMIC_ACQUIRE) < next_gen) {
                    all_done = false;
                    break;
                }
            }
        }
        if (all_done) break;
        asm volatile("pause");
    }
}

extern "C" uint64_t vmm_reserve_mmio_virtual_range(uint64_t size) {
    ScopedIrqLock guard(g_vmm_lock);
    return reserve_mmio_range_locked(size);
}

namespace vmm {
    void init() {
        uint64_t cr3 = get_cr3();
        g_kernel_cr3 = cr3 & ~0xFFFULL;
        kprintf("CPOS_VMM: CR3=%x\n", cr3);

        uint64_t* pml4 = get_pml4();
        uint64_t* pdpt = phys_to_virt(pml4[0] & ~0xFFFULL);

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

        asm volatile("mov %0, %%cr3" :: "r"(cr3) : "memory");
    }

    uint64_t kernel_cr3() {
        return g_kernel_cr3;
    }

    void init_ap_tlb() {
        uint64_t cur = __atomic_load_n(&g_tlb_gen, __ATOMIC_ACQUIRE);
        __atomic_store_n(&cpu_local()->tlb_gen, cur, __ATOMIC_RELEASE);
    }

    void on_tlb_shootdown_ipi() {
        service_tlb_shootdown_local();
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

    static bool map_page_locked(uint64_t virt, uint64_t phys, uint64_t flags) {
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

    static bool unmap_page_locked(uint64_t virt) {
        uint64_t* pml4 = get_pml4();

        uint64_t l4 = pml4_index(virt);
        uint64_t l3 = pdpt_index(virt);
        uint64_t l2 = pd_index(virt);
        uint64_t l1 = pt_index(virt);

        if (!(pml4[l4] & PAGE_PRESENT)) return false;
        uint64_t* pdpt = phys_to_virt(pml4[l4] & ~0xFFFULL);

        if (!(pdpt[l3] & PAGE_PRESENT)) return false;
        uint64_t* pd = phys_to_virt(pdpt[l3] & ~0xFFFULL);

        if (!(pd[l2] & PAGE_PRESENT)) return false;
        uint64_t* pt = phys_to_virt(pd[l2] & ~0xFFFULL);

        if (!(pt[l1] & PAGE_PRESENT)) return false;

        pt[l1] = 0;
        invlpg(virt);
        return true;
    }

    bool map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
        ScopedIrqLock guard(g_vmm_lock);
        return map_page_locked(virt, phys, flags);
    }

    void unmap_page(uint64_t virt) {
        bool unmapped = false;
        {
            ScopedIrqLock guard(g_vmm_lock);
            unmapped = unmap_page_locked(virt);
        }
        if (unmapped) {
            broadcast_tlb_shootdown(virt & ~0xFFFULL);
        }
    }

    uint64_t translate(uint64_t virt) {
        ScopedIrqLock guard(g_vmm_lock);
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

        if (pd[l2] & PAGE_HUGE) {
            uint64_t base = pd[l2] & ~((1ull << 21) - 1);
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

        ScopedIrqLock guard(g_vmm_lock);
        uint64_t virt_start = reserve_mmio_range_locked(size);
        if (virt_start == 0) {
            kprintf("CPOS_VMM: map_mmio failed to reserve virtual address space.\n");
            return 0;
        }

        uint64_t virt_current = virt_start;
        uint64_t phys_current = phys;
        for (size_t i = 0; i < size / PAGE_SIZE; ++i) {
            if (!map_page_locked(virt_current, phys_current, MMIO_PAGE_FLAGS)) {
                kprintf("CPOS_VMM: map_mmio failed to map page at virt=%x, phys=%x\n",
                        virt_current, phys_current);
                return 0;
            }
            virt_current += PAGE_SIZE;
            phys_current += PAGE_SIZE;
        }

        return virt_start;
    }

    void unmap_mmio(uint64_t virt, size_t size) {
        if ((virt & 0xFFF) != 0 || (size % PAGE_SIZE) != 0 || size == 0) {
            kprintf("CPOS_VMM: unmap_mmio requires page-aligned virt and page-multiple size!\n");
            return;
        }

        bool any = false;
        {
            ScopedIrqLock guard(g_vmm_lock);
            for (size_t i = 0; i < size / PAGE_SIZE; ++i) {
                if (unmap_page_locked(virt + i * PAGE_SIZE)) any = true;
            }
        }
        if (any) {
            broadcast_tlb_shootdown(0);
        }
    }

    uint64_t create_address_space() {
        ScopedIrqLock guard(g_vmm_lock);
        uint64_t new_pml4_phys = pmm::alloc_frame();
        if (!new_pml4_phys) return 0;

        uint64_t* new_pml4 = phys_to_virt(new_pml4_phys);
        uint64_t* cur_pml4 = get_pml4();

        bool created = false;
        if (!ensure_table(cur_pml4, 256, false, created)) {
            pmm::free_frame(new_pml4_phys);
            return 0;
        }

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

        ScopedIrqLock guard(g_vmm_lock);
        if ((get_cr3() & ~0xFFFULL) == pml4_phys) {
            kputs("CPOS_VMM: refused to destroy active CR3!");
            return;
        }

        uint64_t* pml4 = phys_to_virt(pml4_phys);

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

    uint64_t count_process_ram(uint64_t pml4_phys, uint64_t* out_private_bytes) {
        pml4_phys &= ~0xFFFULL;
        if (!pml4_phys) {
            if (out_private_bytes) *out_private_bytes = 0;
            return 0;
        }

        ScopedIrqLock guard(g_vmm_lock);
        uint64_t* pml4 = phys_to_virt(pml4_phys);
        uint64_t total_bytes = 0;
        uint64_t private_bytes = 0;

        for (int l4 = 1; l4 < 256; l4++) {
            if (l4 == 3) continue; // Skip framebuffer / device MMIO mappings
            if (!(pml4[l4] & PAGE_PRESENT)) continue;
            bool is_private = (l4 != 4); // l4 == 4 is SHM_BASE (shared surfaces)

            uint64_t* pdpt = phys_to_virt(pml4[l4] & ~0xFFFULL);
            for (int l3 = 0; l3 < 512; l3++) {
                if (!(pdpt[l3] & PAGE_PRESENT)) continue;
                if (pdpt[l3] & PAGE_HUGE) {
                    total_bytes += (1ULL << 30);
                    if (is_private) private_bytes += (1ULL << 30);
                    continue;
                }

                uint64_t* pd = phys_to_virt(pdpt[l3] & ~0xFFFULL);
                for (int l2 = 0; l2 < 512; l2++) {
                    if (!(pd[l2] & PAGE_PRESENT)) continue;
                    if (pd[l2] & PAGE_HUGE) {
                        total_bytes += (1ULL << 21);
                        if (is_private) private_bytes += (1ULL << 21);
                        continue;
                    }

                    uint64_t* pt = phys_to_virt(pd[l2] & ~0xFFFULL);
                    uint64_t pt_pages = 0;
                    for (int l1 = 0; l1 < 512; l1++) {
                        if (pt[l1] & PAGE_PRESENT) pt_pages++;
                    }
                    uint64_t bytes = pt_pages * PAGE_SIZE;
                    total_bytes += bytes;
                    if (is_private) private_bytes += bytes;
                }
            }
        }

        if (out_private_bytes) *out_private_bytes = private_bytes;
        return total_bytes;
    }

    bool map_page_in(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags) {
        if ((virt & 0xFFF) != 0 || (phys & 0xFFF) != 0) return false;

        ScopedIrqLock guard(g_vmm_lock);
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