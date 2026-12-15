#pragma once
#include <stdint.h>
#include <stddef.h>

namespace acpi {
    struct IsoEntry {
        bool valid;
        uint32_t gsi;
        uint16_t flags; // bits 0-1: polarity, bits 2-3: trigger mode
    };

    struct MadtInfo {
        bool found;
        uint64_t lapic_phys;
        uint64_t ioapic_phys;
        uint32_t ioapic_gsi_base;
        IsoEntry iso[16]; // overrides for legacy ISA IRQs 0..15
    };

    bool init();
    const MadtInfo& madt();
}