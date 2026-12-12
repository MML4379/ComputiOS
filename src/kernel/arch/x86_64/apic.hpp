#pragma once
#include <libk/types.hpp>

namespace apic {
    bool init(uint32 timer_hz = 100);
    bool enabled();
    void eoi();
    void route_irq(uint8 irq, uint8 vector, bool masked = false);
    void route_gsi(uint32 gsi, uint8 vector, uint16 flags, bool masked = false);
}