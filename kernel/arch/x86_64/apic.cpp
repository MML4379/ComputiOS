#include "apic.hpp"
#include "acpi.hpp"
#include "io.hpp"
#include <libk/kprint.hpp>
#include <mm/vmm.hpp>

namespace {
    constexpr uint64_t LAPIC_VIRT = 0xFFFF800020000000ULL;
    constexpr uint64_t IOAPIC_VIRT = 0xFFFF800020001000ULL;

    constexpr uint64_t PAGE_PWT = 1ULL << 3;
    constexpr uint64_t PAGE_PCD = 1ULL << 4;

    constexpr uint32_t MSR_APIC_BASE = 0x1B;

    // Local APIC register offsets
    constexpr uint32_t LAPIC_ID = 0x020;
    constexpr uint32_t LAPIC_TPR = 0x080;
    constexpr uint32_t LAPIC_EOI = 0x0B0;
    constexpr uint32_t LAPIC_SVR = 0x0F0;
    constexpr uint32_t LAPIC_LVT_TIMER = 0x320;
    constexpr uint32_t LAPIC_TMR_INIT = 0x380;
    constexpr uint32_t LAPIC_TMR_CURR = 0x390;
    constexpr uint32_t LAPIC_TMR_DIV = 0x3E0;

    volatile uint32_t* g_lapic = nullptr;
    volatile uint32_t* g_ioapic = nullptr;
    uint32_t g_ioapic_gsi_base = 0;
    uint32_t g_ioapic_max_redir = 0;
    uint8_t g_bsp_lapic_id = 0;
    bool g_enabled = false;

    volatile uint64_t g_timer_ticks = 0;
    uint32_t g_timer_hz = 100;
    uint32_t g_timer_init_count = 0;
    uint64_t g_last_uptime_ms = 0;

    inline uint64_t rdmsr(uint32_t msr) {
        uint32_t lo, hi;
        asm volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
        return ((uint64_t)hi << 32) | lo;
    }

    inline void wrmsr(uint32_t msr, uint64_t val) {
        asm volatile("wrmsr" :: "c"(msr), "a"((uint32_t)val), "d"((uint32_t)(val >> 32)));
    }

    inline uint32_t lapic_read(uint32_t reg) {
        return g_lapic[reg >> 2];
    }

    inline void lapic_write(uint32_t reg, uint32_t val) {
        g_lapic[reg >> 2] = val;
        (void)g_lapic[LAPIC_ID >> 2]; // flush write buffer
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
        // Mask all IRQs on master & slave 8259 PICs
        outb(0xA1, 0xFF);
        outb(0x21, 0xFF);
    }

    uint32_t calibrate_lapic_timer(uint32_t hz) {
        // Divide by 16, mask timer during calibration
        lapic_write(LAPIC_TMR_DIV, 0x3);
        lapic_write(LAPIC_LVT_TIMER, (1u << 16));

        // Configure PIT Channel 2 for a 10 ms one-shot (1193182 / 100 = 11932)
        constexpr uint16_t PIT_10MS = 11932;
        uint8_t port61 = inb(0x61);
        outb(0x61, (uint8_t)((port61 & 0xFC) | 0x01)); // gate on, speaker off
        outb(0x43, 0xB0); // ch2, lobyte/hibyte, mode 0
        outb(0x42, (uint8_t)(PIT_10MS & 0xFF));
        outb(0x42, (uint8_t)(PIT_10MS >> 8));

        // Start LAPIC countdown from max
        lapic_write(LAPIC_TMR_INIT, 0xFFFFFFFFu);

        // Wait until PIT Channel 2 output (bit 5 of port 0x61) goes high
        while ((inb(0x61) & 0x20) == 0) {
            asm volatile("pause");
        }

        uint32_t elapsed = 0xFFFFFFFFu - lapic_read(LAPIC_TMR_CURR);
        lapic_write(LAPIC_TMR_INIT, 0);

        // elapsed = ticks in 10 ms (1/100 s)
        uint64_t ticks = ((uint64_t)elapsed * 100ULL) / (hz ? hz : 100u);
        return ticks ? (uint32_t)ticks : 100000u;
    }
}

namespace apic {
    bool init(uint32_t timer_hz) {
        acpi::init();
        const auto& m = acpi::madt();

        uint64_t mmio_flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | PAGE_PWT | PAGE_PCD;
        vmm::map_page(LAPIC_VIRT, m.lapic_phys & ~0xFFFULL, mmio_flags);
        vmm::map_page(IOAPIC_VIRT, m.ioapic_phys & ~0xFFFULL, mmio_flags);

        g_lapic = reinterpret_cast<volatile uint32_t*>(LAPIC_VIRT);
        g_ioapic = reinterpret_cast<volatile uint32_t*>(IOAPIC_VIRT);
        g_ioapic_gsi_base = m.ioapic_gsi_base;
        g_ioapic_max_redir = ((ioapic_read(0x01) >> 16) & 0xFF) + 1;

        // Disable 8259 PIC before enabling APIC
        disable_legacy_pic();

        // Hardware-enable Local APIC via IA32_APIC_BASE MSR
        uint64_t apic_base = rdmsr(MSR_APIC_BASE);
        apic_base = (m.lapic_phys & ~0xFFFULL) | (apic_base & 0x100ULL) | (1ULL << 11);
        wrmsr(MSR_APIC_BASE, apic_base);

        // Accept all priority classes & software-enable LAPIC (spurious vector 0xFF)
        lapic_write(LAPIC_TPR, 0);
        lapic_write(LAPIC_SVR, 0x100u | 0xFFu);
        g_bsp_lapic_id = (uint8_t)(lapic_read(LAPIC_ID) >> 24);

        // Mask every I/O APIC redirection entry first
        for (uint32_t i = 0; i < g_ioapic_max_redir; i++) {
            ioapic_write((uint8_t)(0x10 + i * 2), 1u << 16);
            ioapic_write((uint8_t)(0x10 + i * 2 + 1), 0);
        }

        // Route PS/2 Keyboard (IRQ 1 -> vec 33) and Mouse (IRQ 12 -> vec 44)
        route_irq(1, 33, false);
        route_irq(12, 44, false);

        // Calibrate and start periodic LAPIC timer on vector 32 (irq 0)
        g_timer_hz = timer_hz ? timer_hz : 100u;
        uint32_t init_count = calibrate_lapic_timer(g_timer_hz);
        g_timer_init_count = init_count;
        g_timer_ticks = 0;
        g_last_uptime_ms = 0;

        lapic_write(LAPIC_TMR_DIV, 0x3);
        lapic_write(LAPIC_LVT_TIMER, 32u | (1u << 17)); // vector 32, periodic
        lapic_write(LAPIC_TMR_INIT, init_count);

        g_enabled = true;
        kprintf("APIC: enabled (BSP id=%d, IOAPIC entries=%d, timer=%dHz count=%d)\n",
                g_bsp_lapic_id, g_ioapic_max_redir, g_timer_hz, init_count);
        return true;
    }

    bool enabled() {
        return g_enabled;
    }

    void eoi() {
        if (g_lapic) lapic_write(LAPIC_EOI, 0);
    }

    void on_timer_tick() {
        g_timer_ticks++;
    }

    uint64_t uptime_ms() {
        if (!g_enabled || g_timer_hz == 0 || g_timer_init_count == 0) return 0;

        // Re-read if a timer IRQ landed between reading ticks and current count
        uint64_t ticks1 = 0;
        uint64_t ticks2 = 0;
        uint32_t curr = 0;
        do {
            ticks1 = g_timer_ticks;
            curr = lapic_read(LAPIC_TMR_CURR);
            ticks2 = g_timer_ticks;
        } while (ticks1 != ticks2);

        uint64_t base_ms = (ticks1 * 1000ULL) / g_timer_hz;
        uint64_t rem_hz = (ticks1 * 1000ULL) % g_timer_hz;
        uint64_t elapsed = (curr <= g_timer_init_count) ? (g_timer_init_count - curr) : 0;
        uint64_t sub_ms = (rem_hz * g_timer_init_count + elapsed * 1000ULL) /
                          ((uint64_t)g_timer_hz * g_timer_init_count);

        uint64_t ms = base_ms + sub_ms;
        // Clamp against a pending rollover if the counter reloaded while IRQs were masked
        if (ms < g_last_uptime_ms) {
            ms = g_last_uptime_ms;
        } else {
            g_last_uptime_ms = ms;
        }
        return ms;
    }

    void route_gsi(uint32_t gsi, uint8_t vector, uint16_t flags, bool masked) {
        if (!g_ioapic || gsi < g_ioapic_gsi_base) return;
        uint32_t idx = gsi - g_ioapic_gsi_base;
        if (idx >= g_ioapic_max_redir) return;

        uint32_t low = vector;
        if ((flags & 0x03) == 0x03) low |= (1u << 13); // active low
        if (((flags >> 2) & 0x03) == 0x03) low |= (1u << 15); // level triggered
        if (masked) low |= (1u << 16);

        uint32_t high = (uint32_t)g_bsp_lapic_id << 24;
        ioapic_write((uint8_t)(0x10 + idx * 2 + 1), high);
        ioapic_write((uint8_t)(0x10 + idx * 2), low);
    }

    void route_irq(uint8_t irq, uint8_t vector, bool masked) {
        uint32_t gsi = irq;
        uint16_t flags = 0; // ISA default: active high, edge triggered
        if (irq < 16 && acpi::madt().iso[irq].valid) {
            gsi = acpi::madt().iso[irq].gsi;
            flags = acpi::madt().iso[irq].flags;
        }
        route_gsi(gsi, vector, flags, masked);
    }
}