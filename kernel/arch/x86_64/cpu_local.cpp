#include "cpu_local.hpp"
#include "msr.hpp"
#include <kernel/libk/memory.hpp>

extern "C" uint8_t kernel_stack_top[];
extern "C" void gdt_flush(uint64_t);

namespace {
    CpuLocal g_cpus[MAX_CPUS];
    uint32_t g_cpu_count = 1;

    void set_gdt_entry(GDTEntry* gdt, int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
        gdt[i] = {
            (uint16_t)(limit & 0xFFFF),
            (uint16_t)(base & 0xFFFF),
            (uint8_t)((base >> 16) & 0xFF),
            access,
            (uint8_t)(((limit >> 16) & 0x0F) | (gran & 0xF0)),
            (uint8_t)((base >> 24) & 0xFF)
        };
    }

    void setup_cpu_tables(CpuLocal* cpu, uint64_t kstack_top) {
        memset(&cpu->tss, 0, sizeof(TSS));
        cpu->tss.rsp0 = kstack_top;
        cpu->tss.ist1 = ((uint64_t)(cpu->ist1_stack + sizeof(cpu->ist1_stack))) & ~0xFull;
        cpu->tss.io_map = sizeof(TSS);

        set_gdt_entry(cpu->gdt, 0, 0, 0, 0, 0);
        set_gdt_entry(cpu->gdt, 1, 0, 0, 0x9A, 0x20); // 0x08: kernel code (64-bit)
        set_gdt_entry(cpu->gdt, 2, 0, 0, 0x92, 0x00); // 0x10: kernel data
        set_gdt_entry(cpu->gdt, 3, 0, 0, 0xF2, 0x00); // 0x18: user data (Ring 3)
        set_gdt_entry(cpu->gdt, 4, 0, 0, 0xFA, 0x20); // 0x20: user code (Ring 3, 64-bit)

        uint64_t tss_base = (uint64_t)&cpu->tss;
        uint32_t tss_limit = sizeof(TSS) - 1;
        set_gdt_entry(cpu->gdt, 5, (uint32_t)(tss_base & 0xFFFFFFFF), tss_limit, 0x89, 0x00);

        auto* tss_high = reinterpret_cast<TSSHighEntry*>(&cpu->gdt[6]);
        tss_high->base_upper = (uint32_t)(tss_base >> 32);
        tss_high->reserved = 0;

        cpu->gdt_ptr.limit = sizeof(cpu->gdt) - 1;
        cpu->gdt_ptr.base = (uint64_t)&cpu->gdt[0];

        gdt_flush((uint64_t)&cpu->gdt_ptr);
        tss_flush();

        // Write GS MSRs after gdt_flush because loading a null GS selector clears MSR_GS_BASE
        wrmsr(MSR_GS_BASE, (uint64_t)cpu);
        wrmsr(MSR_KERNEL_GS_BASE, 0);
    }
}

void cpu_init_bsp() {
    memset(g_cpus, 0, sizeof(g_cpus));
    CpuLocal* bsp = &g_cpus[0];
    uint64_t ktop = ((uint64_t)kernel_stack_top) & ~0xFull;

    bsp->self = bsp;
    bsp->cpu_id = 0;
    bsp->lapic_id = 0;
    bsp->online = true;
    bsp->kernel_stack_top = ktop;
    g_cpu_count = 1;

    setup_cpu_tables(bsp, ktop);
}

void cpu_init_ap(uint32_t id, uint32_t lapic_id, uint64_t initial_kstack_top) {
    if (id >= MAX_CPUS) return;
    CpuLocal* ap = &g_cpus[id];
    uint64_t ktop = initial_kstack_top & ~0xFull;

    ap->self = ap;
    ap->cpu_id = id;
    ap->lapic_id = lapic_id;
    ap->kernel_stack_top = ktop;

    setup_cpu_tables(ap, ktop);
    __atomic_store_n(&ap->online, true, __ATOMIC_RELEASE);
}

int cpu_register_slot(uint32_t lapic_id) {
    if (lapic_id == g_cpus[0].lapic_id) return 0;
    for (uint32_t i = 1; i < g_cpu_count; i++) {
        if (g_cpus[i].lapic_id == lapic_id) return (int)i;
    }
    if (g_cpu_count >= MAX_CPUS) return -1;
    uint32_t id = g_cpu_count++;
    g_cpus[id].self = &g_cpus[id];
    g_cpus[id].cpu_id = id;
    g_cpus[id].lapic_id = lapic_id;
    return (int)id;
}

void cpu_set_bsp_lapic_id(uint32_t lapic_id) {
    g_cpus[0].lapic_id = lapic_id;
}

uint32_t cpu_count() {
    return g_cpu_count;
}

CpuLocal* cpu_by_id(uint32_t id) {
    if (id >= g_cpu_count) return nullptr;
    return &g_cpus[id];
}