#include "gdt.hpp"
#include "tss.hpp"
#include <kernel/libk/kprint.hpp>

struct GDTEntry {
    uint16 limit_low;
    uint16 base_low;
    uint8 base_mid;
    uint8 access;
    uint8 gran;
    uint8 base_high;
} __attribute__((packed));

struct TSSHighEntry {
    uint32 base_upper;
    uint32 reserved;
} __attribute__((packed));

struct GDTPtr {
    uint16 limit;
    uint64 base;
} __attribute__((packed));

static GDTEntry gdt[7];
static GDTPtr gdt_ptr;

extern "C" void gdt_flush(uint64);

static void set_entry(int i, uint32 base, uint32 limit, uint8 access, uint8 gran) {
    gdt[i] = {
        (uint16)(limit & 0xFFFF),
        (uint16)(base & 0xFFFF),
        (uint8)((base >> 16) & 0xFF),
        access,
        (uint8)(((limit >> 16) & 0x0F) | (gran & 0xF0)),
        (uint8)((base >> 24) & 0xFF)
    };
}

void gdt_init() {
    tss_init();

    set_entry(0, 0, 0, 0, 0);

    set_entry(1, 0, 0, 0x9A, 0x20); // 0x08: kernel code (64-bit)
    set_entry(2, 0, 0, 0x92, 0x00); // 0x10: kernel data

    set_entry(3, 0, 0, 0xFA, 0x20); // 0x18: user code (note: swap 3 & 4 if using sysretq!)
    set_entry(4, 0, 0, 0xF2, 0x00); // 0x20: user data

    uint64 base  = (uint64)&tss;
    uint32 limit = sizeof(TSS) - 1;

    // 0x28: 64-bit Available TSS (16 bytes across entries 5 and 6)
    set_entry(5, (uint32)(base & 0xFFFFFFFF), limit, 0x89, 0x00);

    TSSHighEntry* tss_high = reinterpret_cast<TSSHighEntry*>(&gdt[6]);
    tss_high->base_upper = (uint32)(base >> 32);
    tss_high->reserved   = 0;

    gdt_ptr.limit = sizeof(gdt) - 1;
    gdt_ptr.base  = (uint64)&gdt;

    gdt_flush((uint64)&gdt_ptr);
    tss_flush();

    kputs("CPOSKRNL: GDT & TSS loaded");
}