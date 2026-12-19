#pragma once
#include <stdint.h>
#include <stddef.h>
#include "tss.hpp"

namespace scheduler {
    struct Thread;
}

struct GDTEntry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t base_mid;
    uint8_t access;
    uint8_t gran;
    uint8_t base_high;
} __attribute__((packed));

struct TSSHighEntry {
    uint32_t base_upper;
    uint32_t reserved;
} __attribute__((packed));

struct GDTPtr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

constexpr uint32_t MAX_CPUS = 32;

struct alignas(64) CpuLocal {
    uint64_t user_rsp_scratch; // [gs:0]
    uint64_t kernel_stack_top; // [gs:8]
    CpuLocal* self; // [gs:16]
    uint32_t cpu_id; // [gs:24]
    uint32_t lapic_id;
    bool online;

    scheduler::Thread* current_thread;
    scheduler::Thread* idle_thread;
    scheduler::Thread* prev_thread;

    uint64_t total_ticks;
    uint64_t idle_ticks;
    uint64_t tlb_gen;

    GDTEntry gdt[7];
    GDTPtr gdt_ptr;
    TSS tss;

    alignas(16) uint8_t ist1_stack[8192];
};

static_assert(__builtin_offsetof(CpuLocal, user_rsp_scratch) == 0, "CpuLocal gs:0 offset mismatch");
static_assert(__builtin_offsetof(CpuLocal, kernel_stack_top) == 8, "CpuLocal gs:8 offset mismatch");
static_assert(__builtin_offsetof(CpuLocal, self) == 16, "CpuLocal gs:16 offset mismatch");
static_assert(__builtin_offsetof(CpuLocal, cpu_id) == 24, "CpuLocal gs:24 offset mismatch");

void cpu_init_bsp();
void cpu_init_ap(uint32_t id, uint32_t lapic_id, uint64_t initial_kstack_top);
int cpu_register_slot(uint32_t lapic_id);
void cpu_set_bsp_lapic_id(uint32_t lapic_id);
uint32_t cpu_count();
CpuLocal* cpu_by_id(uint32_t id);

inline CpuLocal* cpu_local() {
    CpuLocal* ptr;
    asm volatile("mov %%gs:16, %0" : "=r"(ptr));
    return ptr;
}

inline uint32_t current_cpu_id() {
    uint32_t id;
    asm volatile("mov %%gs:24, %0" : "=r"(id));
    return id;
}