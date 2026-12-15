#include "gdt.hpp"
#include "tss.hpp"
#include <kernel/libk/kprint.hpp>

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

static GDTEntry gdt[7];
static GDTPtr gdt_ptr;

extern "C" void gdt_flush(uint64_t);

static void set_entry(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[i] = {
        (uint16_t)(limit & 0xFFFF),
        (uint16_t)(base & 0xFFFF),
        (uint8_t)((base >> 16) & 0xFF),
        access,
        (uint8_t)(((limit >> 16) & 0x0F) | (gran & 0xF0)),
        (uint8_t)((base >> 24) & 0xFF)
    };
}

void gdt_init() {
    tss_init();

    set_entry(0, 0, 0, 0, 0);

    set_entry(1, 0, 0, 0x9A, 0x20); // 0x08: kernel code (64-bit)
    set_entry(2, 0, 0, 0x92, 0x00); // 0x10: kernel data

    set_entry(3, 0, 0, 0xF2, 0x00); // 0x18: user data (Ring 3)
    set_entry(4, 0, 0, 0xFA, 0x20); // 0x20: user code (Ring 3, 64-bit)

    uint64_t base  = (uint64_t)&tss;
    uint32_t limit = sizeof(TSS) - 1;

    // 0x28: 64-bit Available TSS
    set_entry(5, (uint32_t)(base & 0xFFFFFFFF), limit, 0x89, 0x00);

    TSSHighEntry* tss_high = reinterpret_cast<TSSHighEntry*>(&gdt[6]);
    tss_high->base_upper = (uint32_t)(base >> 32);
    tss_high->reserved   = 0;

    gdt_ptr.limit = sizeof(gdt) - 1;
    gdt_ptr.base  = (uint64_t)&gdt;

    gdt_flush((uint64_t)&gdt_ptr);
    tss_flush();

    kputs("CPOSKRNL: GDT & TSS loaded");
}