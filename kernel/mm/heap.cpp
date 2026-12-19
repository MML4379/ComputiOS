#include "heap.hpp"
#include "memory_manager.hpp"
#include "vmm.hpp"
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <libk/spinlock.hpp>

static constexpr uint64_t HEAP_START = 0xFFFF800000100000ULL;
static constexpr uint64_t HEAP_LIMIT = 0xFFFF800010000000ULL;
static constexpr uint64_t PAGE_SIZE = 4096;
static constexpr uint64_t ALIGNMENT = 16;

struct alignas(16) BlockHeader {
    size_t size;
    bool free;
    BlockHeader* next;
    BlockHeader* prev;
};

static_assert(sizeof(BlockHeader) % ALIGNMENT == 0, "BlockHeader must preserve 16-byte alignment");

static Spinlock g_heap_lock;
static BlockHeader* heap_head = nullptr;
static BlockHeader* heap_tail = nullptr;
static uint64_t heap_alloc_end = HEAP_START;
static uint64_t heap_mapped_end = HEAP_START;

static inline uint64_t align_up(uint64_t addr, uint64_t align) {
    return (addr + align - 1) & ~(align - 1);
}

static bool expand_heap(uint64_t needed_end) {
    needed_end = align_up(needed_end, PAGE_SIZE);
    if (needed_end > HEAP_LIMIT) {
        kprintf("CPOS_HEAP: reached heap limit!\n");
        return false;
    }

    while (heap_mapped_end < needed_end) {
        uint64_t phys_frame = pmm::alloc_frame();
        if (phys_frame == 0) {
            kprintf("CPOS_HEAP: out of physical memory!\n");
            return false;
        }

        bool ok = vmm::map_page(heap_mapped_end, phys_frame, vmm::PAGE_PRESENT | vmm::PAGE_RW);
        if (!ok) {
            pmm::free_frame(phys_frame);
            kprintf("CPOS_HEAP: failed to map heap page at %x\n", heap_mapped_end);
            return false;
        }

        heap_mapped_end += PAGE_SIZE;
    }

    return true;
}

void heap_init() {
    ScopedIrqLock guard(g_heap_lock);
    heap_head = nullptr;
    heap_tail = nullptr;
    heap_alloc_end = HEAP_START;
    heap_mapped_end = HEAP_START;
    kprintf("CPOS_HEAP: initialized, virtual [%x, %x]\n",
            HEAP_START, HEAP_LIMIT);
}

void* kmalloc(size_t size) {
    if (size == 0) return nullptr;

    ScopedIrqLock guard(g_heap_lock);
    size = align_up(size, ALIGNMENT);

    for (BlockHeader* curr = heap_head; curr; curr = curr->next) {
        if (curr->free && curr->size >= size) {
            if (curr->size >= size + sizeof(BlockHeader) + ALIGNMENT) {
                auto* split = (BlockHeader*)((uint64_t)curr + sizeof(BlockHeader) + size);
                split->size = curr->size - size - sizeof(BlockHeader);
                split->free = true;
                split->prev = curr;
                split->next = curr->next;

                if (curr->next) {
                    curr->next->prev = split;
                } else {
                    heap_tail = split;
                }

                curr->size = size;
                curr->next = split;
            }

            curr->free = false;
            return (void*)((uint64_t)curr + sizeof(BlockHeader));
        }
    }

    uint64_t block_addr = heap_alloc_end;
    uint64_t new_alloc_end = block_addr + sizeof(BlockHeader) + size;

    if (new_alloc_end > heap_mapped_end) {
        if (!expand_heap(new_alloc_end)) {
            return nullptr;
        }
    }

    heap_alloc_end = new_alloc_end;

    auto* new_block = (BlockHeader*)block_addr;
    new_block->size = size;
    new_block->free = false;
    new_block->next = nullptr;
    new_block->prev = heap_tail;

    if (!heap_head) {
        heap_head = new_block;
    } else {
        heap_tail->next = new_block;
    }
    heap_tail = new_block;

    return (void*)((uint64_t)new_block + sizeof(BlockHeader));
}

void kfree(void* ptr) {
    if (!ptr) return;

    ScopedIrqLock guard(g_heap_lock);
    auto* block = (BlockHeader*)((uint64_t)ptr - sizeof(BlockHeader));
    block->free = true;

    if (block->next && block->next->free) {
        BlockHeader* next = block->next;
        block->size += sizeof(BlockHeader) + next->size;
        block->next = next->next;
        if (next->next) {
            next->next->prev = block;
        } else {
            heap_tail = block;
        }
    }

    if (block->prev && block->prev->free) {
        BlockHeader* prev = block->prev;
        prev->size += sizeof(BlockHeader) + block->size;
        prev->next = block->next;
        if (block->next) {
            block->next->prev = prev;
        } else {
            heap_tail = prev;
        }
    }
}