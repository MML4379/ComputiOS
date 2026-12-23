#include "memory_manager.hpp"
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <libk/spinlock.hpp>

static const uint64_t PMM_MANAGED_BASE = 16ull * 1024 * 1024;
static const uint64_t FRAME_SIZE = 4096;
// Keep all managed frames strictly below 4 GiB so every frame is safe for 32-bit and 64-bit DMA
static const uint64_t PMM_MAX_FRAMES = (4ull * 1024 * 1024 * 1024 - PMM_MANAGED_BASE) / FRAME_SIZE;

static Spinlock g_pmm_lock;
static uint8_t pmm_bitmap[(PMM_MAX_FRAMES + 7) / 8];
static uint64_t pmm_frames = 0;
static uint64_t pmm_free = 0;
static uint64_t pmm_total_mem = 0;
static uint64_t pmm_next_hint = 0;

static inline void bitmap_set(uint64_t frame) {
    pmm_bitmap[frame / 8] |= (1u << (frame % 8));
}

static inline void bitmap_clear(uint64_t frame) {
    pmm_bitmap[frame / 8] &= ~(1u << (frame % 8));
}

static inline bool bitmap_test(uint64_t frame) {
    return (pmm_bitmap[frame / 8] & (1u << (frame % 8))) != 0;
}

static inline uint64_t frame_to_phys(uint64_t frame_index) {
    return PMM_MANAGED_BASE + frame_index * FRAME_SIZE;
}

static inline uint64_t phys_to_frame(uint64_t phys) {
    return (phys - PMM_MANAGED_BASE) / FRAME_SIZE;
}

static E820Entry* get_e820_entries(uint32_t& count) {
    uint32_t* count_ptr = (uint32_t*)0x00090000;
    count = *count_ptr;
    return (E820Entry*)0x00090010;
}

namespace pmm {
    void init() {
        ScopedIrqLock guard(g_pmm_lock);

        memset(pmm_bitmap, 0xFF, sizeof(pmm_bitmap));
        pmm_frames = 0;
        pmm_free = 0;
        pmm_total_mem = 0;
        pmm_next_hint = 0;

        uint32_t e820_count = 0;
        E820Entry* e820_entries = get_e820_entries(e820_count);

        kprintf("CPOS_PMM: E820 entries = %u\n", e820_count);

        for (uint32_t i = 0; i < e820_count; ++i) {
            const E820Entry& e = e820_entries[i];
            kprintf("  E820[%u]: base=%x length=%x type=%u\n",
                    i, e.base, e.length, e.type);
        }

        uint64_t max_usable_end = 0;
        for (uint32_t i = 0; i < e820_count; ++i) {
            const E820Entry& e = e820_entries[i];
            if (e.type != 1 || e.length == 0) continue;

            uint64_t region_end = e.base + e.length;
            if (region_end > max_usable_end) {
                max_usable_end = region_end;
            }
            pmm_total_mem += e.length;
        }

        if (max_usable_end <= PMM_MANAGED_BASE) {
            kprintf("CPOS_PMM: ERROR! Could not load Physical Memory Map!\n");
            return;
        }

        uint64_t managed_bytes = max_usable_end - PMM_MANAGED_BASE;
        uint64_t frames_needed = managed_bytes / FRAME_SIZE;
        if (frames_needed > PMM_MAX_FRAMES) {
            frames_needed = PMM_MAX_FRAMES;
        }
        pmm_frames = frames_needed;

        for (uint32_t i = 0; i < e820_count; ++i) {
            const E820Entry& e = e820_entries[i];
            if (e.type != 1 || e.length == 0) continue;

            uint64_t region_start = (e.base + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1);
            uint64_t region_end = (e.base + e.length) & ~(FRAME_SIZE - 1);

            if (region_end <= PMM_MANAGED_BASE) continue;
            if (region_start < PMM_MANAGED_BASE) region_start = PMM_MANAGED_BASE;
            if (region_start >= region_end) continue;

            uint64_t first_frame = (region_start - PMM_MANAGED_BASE) / FRAME_SIZE;
            uint64_t last_frame = (region_end - PMM_MANAGED_BASE) / FRAME_SIZE;

            if (first_frame >= pmm_frames) continue;
            if (last_frame > pmm_frames) last_frame = pmm_frames;

            for (uint64_t f = first_frame; f < last_frame; ++f) {
                if (bitmap_test(f)) {
                    bitmap_clear(f);
                    ++pmm_free;
                }
            }
        }

        kprintf("CPOS_PMM: managed frames=%u free=%u (~%u MiB)\n",
                pmm_frames, pmm_free, (pmm_free * FRAME_SIZE) / (1024 * 1024));
    }

    uint64_t alloc_frame() {
        ScopedIrqLock guard(g_pmm_lock);
        if (pmm_free == 0 || pmm_frames == 0) return 0;

        for (uint64_t n = 0; n < pmm_frames; ++n) {
            uint64_t f = pmm_next_hint + n;
            if (f >= pmm_frames) f -= pmm_frames;

            if (!bitmap_test(f)) {
                bitmap_set(f);
                --pmm_free;
                pmm_next_hint = (f + 1 < pmm_frames) ? (f + 1) : 0;
                return frame_to_phys(f);
            }
        }
        return 0;
    }

    void free_frame(uint64_t addr) {
        if (addr < PMM_MANAGED_BASE) return;
        if ((addr % FRAME_SIZE) != 0) return;

        ScopedIrqLock guard(g_pmm_lock);
        uint64_t f = phys_to_frame(addr);
        if (f >= pmm_frames) return;

        if (bitmap_test(f)) {
            bitmap_clear(f);
            ++pmm_free;
            if (f < pmm_next_hint) {
                pmm_next_hint = f;
            }
        }
    }

    uint64_t total_memory() { return pmm_total_mem; }
    uint64_t total_frames() { return pmm_frames; }
    uint64_t free_frames() { return __atomic_load_n(&pmm_free, __ATOMIC_RELAXED); }
}