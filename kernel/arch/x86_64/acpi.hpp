#pragma once
#include <stdint.h>
#include <stddef.h>

namespace acpi {
    constexpr uint32_t MAX_MADT_CPUS = 32;

    struct IsoEntry {
        bool valid;
        uint32_t gsi;
        uint16_t flags;
    };

    struct MadtInfo {
        bool found;
        uint64_t lapic_phys;
        uint64_t ioapic_phys;
        uint32_t ioapic_gsi_base;
        uint32_t cpu_count;
        uint8_t lapic_ids[MAX_MADT_CPUS];
        IsoEntry iso[16];
    };

    void set_rsdp_hint(uint64_t phys);
    bool init(uint64_t rsdp_hint = 0);
    const MadtInfo& madt();
}