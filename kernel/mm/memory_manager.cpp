#include "memory_manager.hpp"
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <libk/spinlock.hpp>

static const uint64_t PMM_MANAGED_BASE = 16ull * 1024 * 1024;
static const uint64_t PMM_MAX_PHYS = 64ull * 1024 * 1024 * 1024;
static const uint64_t FRAME_SIZE = 4096;
static const uint64_t PMM_MAX_FRAMES = (PMM_MAX_PHYS - PMM_MANAGED_BASE) / FRAME_SIZE;

static Spinlock g_pmm_lock;
static uint8_t* pmm_bitmap = nullptr;
static uint64_t pmm_frames = 0;
static uint64_t pmm_usable_frames = 0;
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

static bool ranges_overlap(uint64_t a0, uint64_t a1, uint64_t b0, uint64_t b1) {
    return (b1 > b0) && (a0 < b1) && (b0 < a1);
}

static uint64_t find_bitmap_phys(const E820Entry* entries, uint32_t count, uint64_t bytes, uint64_t max_addr,
                                 uint64_t r1_start, uint64_t r1_end, uint64_t r2_start, uint64_t r2_end) {
    for (uint32_t i = 0; i < count; ++i) {
        const E820Entry& e = entries[i];
        if (e.type != 1 || e.length == 0) continue;

        uint64_t start = (e.base + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1);
        uint64_t end = (e.base + e.length) & ~(FRAME_SIZE - 1);
        if (start < PMM_MANAGED_BASE) start = PMM_MANAGED_BASE;
        if (end > max_addr) end = max_addr;

        while (start + bytes <= end) {
            uint64_t cand_end = start + bytes;
            if (ranges_overlap(start, cand_end, r1_start, r1_end)) {
                start = (r1_end + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1);
                continue;
            }
            if (ranges_overlap(start, cand_end, r2_start, r2_end)) {
                start = (r2_end + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1);
                continue;
            }
            return start;
        }
    }
    return 0;
}

static void mark_range_used_unlocked(uint64_t rs, uint64_t re) {
    if (!pmm_bitmap || re <= rs || re <= PMM_MANAGED_BASE) return;
    if (rs < PMM_MANAGED_BASE) rs = PMM_MANAGED_BASE;
    uint64_t f0 = (rs - PMM_MANAGED_BASE) / FRAME_SIZE;
    uint64_t f1 = (re - PMM_MANAGED_BASE) / FRAME_SIZE;
    if (f0 >= pmm_frames) return;
    if (f1 > pmm_frames) f1 = pmm_frames;
    for (uint64_t f = f0; f < f1; ++f) {
        if (!bitmap_test(f)) {
            bitmap_set(f);
            if (pmm_free > 0) --pmm_free;
        }
    }
}

namespace pmm {
    void init(uint64_t rsv1_phys, uint64_t rsv1_size, uint64_t rsv2_phys, uint64_t rsv2_size) {
        ScopedIrqLock guard(g_pmm_lock);

        pmm_bitmap = nullptr;
        pmm_frames = 0;
        pmm_usable_frames = 0;
        pmm_free = 0;
        pmm_total_mem = 0;
        pmm_next_hint = 0;

        uint64_t r1_s = rsv1_size ? (rsv1_phys & ~(FRAME_SIZE - 1)) : 0;
        uint64_t r1_e = rsv1_size ? ((rsv1_phys + rsv1_size + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1)) : 0;
        uint64_t r2_s = rsv2_size ? (rsv2_phys & ~(FRAME_SIZE - 1)) : 0;
        uint64_t r2_e = rsv2_size ? ((rsv2_phys + rsv2_size + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1)) : 0;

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
            if (region_end > PMM_MAX_PHYS) region_end = PMM_MAX_PHYS;
            if (region_end > max_usable_end) {
                max_usable_end = region_end;
            }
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

        uint64_t bitmap_bytes = (frames_needed + 7) / 8;
        uint64_t bitmap_frames = (bitmap_bytes + FRAME_SIZE - 1) / FRAME_SIZE;
        uint64_t bitmap_alloc_bytes = bitmap_frames * FRAME_SIZE;

        uint64_t bitmap_phys = find_bitmap_phys(
            e820_entries, e820_count, bitmap_alloc_bytes, 32ull * 1024 * 1024,
            r1_s, r1_e, r2_s, r2_e
        );
        if (!bitmap_phys) {
            bitmap_phys = find_bitmap_phys(
                e820_entries, e820_count, bitmap_alloc_bytes, 4ull * 1024 * 1024 * 1024,
                r1_s, r1_e, r2_s, r2_e
            );
        }
        if (!bitmap_phys) {
            kprintf("CPOS_PMM: ERROR! Could not place PMM bitmap!\n");
            return;
        }

        pmm_bitmap = reinterpret_cast<uint8_t*>(bitmap_phys);
        pmm_frames = frames_needed;
        memset(pmm_bitmap, 0xFF, bitmap_alloc_bytes);

        for (uint32_t i = 0; i < e820_count; ++i) {
            const E820Entry& e = e820_entries[i];
            if (e.type != 1 || e.length == 0) continue;

            uint64_t region_start = (e.base + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1);
            uint64_t region_end = (e.base + e.length) & ~(FRAME_SIZE - 1);

            if (region_end <= PMM_MANAGED_BASE) continue;
            if (region_start < PMM_MANAGED_BASE) region_start = PMM_MANAGED_BASE;
            if (region_end > PMM_MAX_PHYS) region_end = PMM_MAX_PHYS;
            if (region_start >= region_end) continue;

            uint64_t first_frame = (region_start - PMM_MANAGED_BASE) / FRAME_SIZE;
            uint64_t last_frame = (region_end - PMM_MANAGED_BASE) / FRAME_SIZE;

            if (first_frame >= pmm_frames) continue;
            if (last_frame > pmm_frames) last_frame = pmm_frames;

            for (uint64_t f = first_frame; f < last_frame; ++f) {
                if (bitmap_test(f)) {
                    bitmap_clear(f);
                    ++pmm_usable_frames;
                    ++pmm_free;
                }
            }
        }

        mark_range_used_unlocked(bitmap_phys, bitmap_phys + bitmap_alloc_bytes);
        mark_range_used_unlocked(r1_s, r1_e);
        mark_range_used_unlocked(r2_s, r2_e);

        pmm_total_mem = pmm_usable_frames * FRAME_SIZE;
        kprintf("CPOS_PMM: usable frames=%u free=%u (~%u MiB) bitmap=%x\n",
                (uint32_t)pmm_usable_frames, (uint32_t)pmm_free,
                (uint32_t)((pmm_free * FRAME_SIZE) / (1024 * 1024)), bitmap_phys);
    }

    void reserve_range(uint64_t phys, uint64_t size) {
        if (!pmm_bitmap || size == 0) return;
        ScopedIrqLock guard(g_pmm_lock);
        uint64_t start = phys & ~(FRAME_SIZE - 1);
        uint64_t end = (phys + size + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1);
        mark_range_used_unlocked(start, end);
    }

    uint64_t alloc_frame() {
        ScopedIrqLock guard(g_pmm_lock);
        if (!pmm_bitmap || pmm_free == 0 || pmm_frames == 0) return 0;

        uint64_t n = 0;
        while (n < pmm_frames) {
            uint64_t f = pmm_next_hint + n;
            if (f >= pmm_frames) f -= pmm_frames;

            if ((f & 7) == 0 && (f + 8) <= pmm_frames && pmm_bitmap[f / 8] == 0xFF) {
                n += 8;
                continue;
            }

            if (!bitmap_test(f)) {
                bitmap_set(f);
                --pmm_free;
                pmm_next_hint = (f + 1 < pmm_frames) ? (f + 1) : 0;
                return frame_to_phys(f);
            }
            ++n;
        }
        return 0;
    }

    void free_frame(uint64_t addr) {
        if (!pmm_bitmap || addr < PMM_MANAGED_BASE) return;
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
    uint64_t total_frames() { return pmm_usable_frames; }
    uint64_t free_frames() { return __atomic_load_n(&pmm_free, __ATOMIC_RELAXED); }
}