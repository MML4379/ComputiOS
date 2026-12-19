#include "apic.hpp"
#include "acpi.hpp"
#include "cpu_local.hpp"
#include "io.hpp"
#include <libk/kprint.hpp>
#include <mm/vmm.hpp>

namespace {
    constexpr uint64_t LAPIC_VIRT = 0xFFFF800020000000ULL;
    constexpr uint64_t IOAPIC_VIRT = 0xFFFF800020001000ULL;

    constexpr uint64_t PAGE_PWT = 1ULL << 3;
    constexpr uint64_t PAGE_PCD = 1ULL << 4;

    constexpr uint32_t MSR_APIC_BASE = 0x1B;

    constexpr uint32_t LAPIC_ID = 0x020;
    constexpr uint32_t LAPIC_TPR = 0x080;
    constexpr uint32_t LAPIC_EOI = 0x0B0;
    constexpr uint32_t LAPIC_SVR = 0x0F0;
    constexpr uint32_t LAPIC_ICR_LOW = 0x300;
    constexpr uint32_t LAPIC_ICR_HIGH = 0x310;
    constexpr uint32_t LAPIC_LVT_TIMER = 0x320;
    constexpr uint32_t LAPIC_TMR_INIT = 0x380;
    constexpr uint32_t LAPIC_TMR_CURR = 0x390;
    constexpr uint32_t LAPIC_TMR_DIV = 0x3E0;

    volatile uint32_t* g_lapic = nullptr;
    volatile uint32_t* g_ioapic = nullptr;
    uint64_t g_lapic_phys = 0xFEE00000ULL;
    uint32_t g_ioapic_gsi_base = 0;
    uint32_t g_ioapic_max_redir = 0;
    uint8_t g_bsp_lapic_id = 0;
    bool g_enabled = false;

    uint64_t g_timer_ticks = 0;
    uint32_t g_timer_hz = 100;
    uint32_t g_timer_init_count = 0;

    inline uint64_t rdmsr(uint32_t msr) {
        uint32_t lo, hi;
        asm volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
        return ((uint64_t)hi << 32) | lo;
    }

    inline void wrmsr(uint32_t msr, uint64_t val) {
        asm volatile("wrmsr" :: "c"(msr), "a"((uint32_t)val), "d"((uint32_t)(val >> 32)));
    }

    inline uint64_t irq_save() {
        uint64_t rflags;
        asm volatile("pushfq; pop %0; cli" : "=r"(rflags) :: "memory");
        return rflags;
    }

    inline void irq_restore(uint64_t rflags) {
        if (rflags & (1ULL << 9)) {
            asm volatile("sti" ::: "memory");
        }
    }

    inline uint32_t lapic_read(uint32_t reg) {
        return g_lapic[reg >> 2];
    }

    inline void lapic_write(uint32_t reg, uint32_t val) {
        g_lapic[reg >> 2] = val;
        (void)g_lapic[LAPIC_ID >> 2];
    }

    inline void lapic_wait_icr() {
        while ((lapic_read(LAPIC_ICR_LOW) & (1u << 12)) != 0) {
            asm volatile("pause");
        }
    }

    inline uint32_t ioapic_read(uint8_t reg) {
        g_ioapic[0] = reg;
        return g_ioapic[4];
    }

    inline void ioapic_write(uint8_t reg, uint32_t val) {
        g_ioapic[0] = reg;
        g_ioapic[4] = val;
    }

    void disable_legacy_pic() {
        outb(0xA1, 0xFF);
        outb(0x21, 0xFF);
    }

    uint32_t calibrate_lapic_timer(uint32_t hz) {
        lapic_write(LAPIC_TMR_DIV, 0x3);
        lapic_write(LAPIC_LVT_TIMER, (1u << 16));

        constexpr uint16_t PIT_10MS = 11932;
        uint8_t port61 = inb(0x61);
        outb(0x61, (uint8_t)(port61 & 0xFC));
        outb(0x61, (uint8_t)((port61 & 0xFC) | 0x01));
        outb(0x43, 0xB0);
        outb(0x42, (uint8_t)(PIT_10MS & 0xFF));
        outb(0x42, (uint8_t)(PIT_10MS >> 8));

        lapic_write(LAPIC_TMR_INIT, 0xFFFFFFFFu);

        while ((inb(0x61) & 0x20) == 0) {
            asm volatile("pause");
        }

        uint32_t elapsed = 0xFFFFFFFFu - lapic_read(LAPIC_TMR_CURR);
        lapic_write(LAPIC_TMR_INIT, 0);

        uint64_t ticks = ((uint64_t)elapsed * 100ULL) / (hz ? hz : 100u);
        return ticks ? (uint32_t)ticks : 100000u;
    }
}

namespace apic {
    bool init(uint32_t timer_hz) {
        acpi::init();
        const auto& m = acpi::madt();

        g_lapic_phys = m.lapic_phys & ~0xFFFULL;
        uint64_t mmio_flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | PAGE_PWT | PAGE_PCD;
        vmm::map_page(LAPIC_VIRT, g_lapic_phys, mmio_flags);
        vmm::map_page(IOAPIC_VIRT, m.ioapic_phys & ~0xFFFULL, mmio_flags);

        g_lapic = reinterpret_cast<volatile uint32_t*>(LAPIC_VIRT);
        g_ioapic = reinterpret_cast<volatile uint32_t*>(IOAPIC_VIRT);
        g_ioapic_gsi_base = m.ioapic_gsi_base;
        g_ioapic_max_redir = ((ioapic_read(0x01) >> 16) & 0xFF) + 1;

        disable_legacy_pic();

        uint64_t apic_base = rdmsr(MSR_APIC_BASE);
        apic_base = g_lapic_phys | (apic_base & 0x100ULL) | (1ULL << 11);
        wrmsr(MSR_APIC_BASE, apic_base);

        lapic_write(LAPIC_TPR, 0);
        lapic_write(LAPIC_SVR, 0x100u | 0xFFu);
        g_bsp_lapic_id = (uint8_t)(lapic_read(LAPIC_ID) >> 24);
        cpu_set_bsp_lapic_id(g_bsp_lapic_id);

        for (uint32_t i = 0; i < g_ioapic_max_redir; i++) {
            ioapic_write((uint8_t)(0x10 + i * 2), 1u << 16);
            ioapic_write((uint8_t)(0x10 + i * 2 + 1), 0);
        }

        route_irq(1, 33, false);
        route_irq(12, 44, false);

        g_timer_hz = timer_hz ? timer_hz : 100u;
        uint32_t init_count = calibrate_lapic_timer(g_timer_hz);
        g_timer_init_count = init_count;
        __atomic_store_n(&g_timer_ticks, 0ULL, __ATOMIC_RELAXED);

        lapic_write(LAPIC_TMR_DIV, 0x3);
        lapic_write(LAPIC_LVT_TIMER, 32u | (1u << 17));
        lapic_write(LAPIC_TMR_INIT, init_count);

        g_enabled = true;
        kprintf("APIC: enabled (BSP id=%d, IOAPIC entries=%d, timer=%dHz count=%d)\n",
                g_bsp_lapic_id, g_ioapic_max_redir, g_timer_hz, init_count);
        return true;
    }

    void init_ap() {
        if (!g_lapic || !g_enabled) return;

        uint64_t apic_base = rdmsr(MSR_APIC_BASE);
        apic_base = g_lapic_phys | (apic_base & 0x100ULL) | (1ULL << 11);
        wrmsr(MSR_APIC_BASE, apic_base);

        lapic_write(LAPIC_TPR, 0);
        lapic_write(LAPIC_SVR, 0x100u | 0xFFu);

        lapic_write(LAPIC_TMR_DIV, 0x3);
        lapic_write(LAPIC_LVT_TIMER, 32u | (1u << 17));
        lapic_write(LAPIC_TMR_INIT, g_timer_init_count);
    }

    bool enabled() {
        return g_enabled;
    }

    uint32_t lapic_id() {
        if (!g_lapic) return 0;
        return lapic_read(LAPIC_ID) >> 24;
    }

    void eoi() {
        if (g_lapic) lapic_write(LAPIC_EOI, 0);
    }

    void on_timer_tick() {
        __atomic_add_fetch(&g_timer_ticks, 1ULL, __ATOMIC_RELAXED);
    }

    uint64_t uptime_ms() {
        if (!g_enabled || g_timer_hz == 0) return 0;
        uint64_t ticks = __atomic_load_n(&g_timer_ticks, __ATOMIC_RELAXED);
        return (ticks * 1000ULL) / g_timer_hz;
    }

    void route_gsi(uint32_t gsi, uint8_t vector, uint16_t flags, bool masked) {
        if (!g_ioapic || gsi < g_ioapic_gsi_base) return;
        uint32_t idx = gsi - g_ioapic_gsi_base;
        if (idx >= g_ioapic_max_redir) return;

        uint32_t low = vector;
        if ((flags & 0x03) == 0x03) low |= (1u << 13);
        if (((flags >> 2) & 0x03) == 0x03) low |= (1u << 15);
        if (masked) low |= (1u << 16);

        uint32_t high = (uint32_t)g_bsp_lapic_id << 24;
        ioapic_write((uint8_t)(0x10 + idx * 2 + 1), high);
        ioapic_write((uint8_t)(0x10 + idx * 2), low);
    }

    void route_irq(uint8_t irq, uint8_t vector, bool masked) {
        uint32_t gsi = irq;
        uint16_t flags = 0;
        if (irq < 16 && acpi::madt().iso[irq].valid) {
            gsi = acpi::madt().iso[irq].gsi;
            flags = acpi::madt().iso[irq].flags;
        }
        route_gsi(gsi, vector, flags, masked);
    }

    void send_init_ipi(uint32_t target_lapic_id) {
        if (!g_lapic) return;
        uint64_t rflags = irq_save();
        lapic_wait_icr();
        lapic_write(LAPIC_ICR_HIGH, (target_lapic_id & 0xFFu) << 24);
        // Delivery mode INIT (5 << 8), Level Assert (1 << 14), Edge (0 << 15)
        lapic_write(LAPIC_ICR_LOW, (5u << 8) | (1u << 14));
        lapic_wait_icr();
        irq_restore(rflags);
    }

    void send_sipi(uint32_t target_lapic_id, uint8_t vector_page) {
        if (!g_lapic) return;
        uint64_t rflags = irq_save();
        lapic_wait_icr();
        lapic_write(LAPIC_ICR_HIGH, (target_lapic_id & 0xFFu) << 24);
        // Delivery mode SIPI (6 << 8) | vector_page
        lapic_write(LAPIC_ICR_LOW, (6u << 8) | (uint32_t)vector_page);
        lapic_wait_icr();
        irq_restore(rflags);
    }

    void send_ipi(uint32_t target_lapic_id, uint8_t vector) {
        if (!g_lapic) return;
        uint64_t rflags = irq_save();
        lapic_wait_icr();
        lapic_write(LAPIC_ICR_HIGH, (target_lapic_id & 0xFFu) << 24);
        lapic_write(LAPIC_ICR_LOW, (uint32_t)vector);
        lapic_wait_icr();
        irq_restore(rflags);
    }

    void broadcast_ipi(uint8_t vector) {
        if (!g_lapic) return;
        uint64_t rflags = irq_save();
        lapic_wait_icr();
        lapic_write(LAPIC_ICR_HIGH, 0);
        // Shorthand 11b (all excluding self)
        lapic_write(LAPIC_ICR_LOW, (3u << 18) | (uint32_t)vector);
        lapic_wait_icr();
        irq_restore(rflags);
    }
}