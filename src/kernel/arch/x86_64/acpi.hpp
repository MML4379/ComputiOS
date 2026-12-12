#pragma once
#include <libk/types.hpp>

namespace acpi {
    struct IsoEntry {
        bool valid;
        uint32 gsi;
        uint16 flags; // bits 0-1: polarity, bits 2-3: trigger mode
    };

    struct MadtInfo {
        bool found;
        uint64 lapic_phys;
        uint64 ioapic_phys;
        uint32 ioapic_gsi_base;
        IsoEntry iso[16]; // overrides for legacy ISA IRQs 0..15
    };

    bool init();
    const MadtInfo& madt();
}