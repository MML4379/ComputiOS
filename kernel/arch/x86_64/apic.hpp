#pragma once
#include <stdint.h>
#include <stddef.h>

namespace apic {
    bool init(uint32_t timer_hz = 100);
    bool enabled();
    void eoi();
    void on_timer_tick();
    uint64_t uptime_ms();
    void route_irq(uint8_t irq, uint8_t vector, bool masked = false);
    void route_gsi(uint32_t gsi, uint8_t vector, uint16_t flags, bool masked = false);
}