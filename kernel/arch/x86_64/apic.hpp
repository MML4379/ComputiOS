#pragma once
#include <stdint.h>
#include <stddef.h>

namespace apic {
    constexpr uint8_t SW_YIELD_VEC = 77;
    constexpr uint8_t IPI_RESCHED_VEC = 78;
    constexpr uint8_t IPI_TLB_SHOOTDOWN_VEC = 79;

    bool init(uint32_t timer_hz = 100);
    void init_ap();
    bool enabled();
    uint32_t lapic_id();
    void eoi();
    void on_timer_tick();
    uint64_t uptime_ms();
    void route_irq(uint8_t irq, uint8_t vector, bool masked = false);
    void route_gsi(uint32_t gsi, uint8_t vector, uint16_t flags, bool masked = false);

    void send_init_ipi(uint32_t target_lapic_id);
    void send_sipi(uint32_t target_lapic_id, uint8_t vector_page);
    void send_ipi(uint32_t target_lapic_id, uint8_t vector);
    void broadcast_ipi(uint8_t vector);
}