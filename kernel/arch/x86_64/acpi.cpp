#include "acpi.hpp"
#include <libk/kprint.hpp>

namespace {
    struct RsdpV1 {
        char sig[8];
        uint8_t checksum;
        char oem_id[6];
        uint8_t revision;
        uint32_t rsdt_addr;
    } __attribute__((packed));

    struct RsdpV2 {
        RsdpV1 v1;
        uint32_t length;
        uint64_t xsdt_addr;
        uint8_t ext_checksum;
        uint8_t reserved[3];
    } __attribute__((packed));

    struct SdtHeader {
        char sig[4];
        uint32_t length;
        uint8_t revision;
        uint8_t checksum;
        char oem_id[6];
        char oem_table_id[8];
        uint32_t oem_rev;
        uint32_t creator_id;
        uint32_t creator_rev;
    } __attribute__((packed));

    struct MadtHeader {
        SdtHeader hdr;
        uint32_t lapic_addr;
        uint32_t flags;
    } __attribute__((packed));

    acpi::MadtInfo g_madt{};

    bool checksum_ok(const void* ptr, uint64_t len) {
        const auto* b = reinterpret_cast<const uint8_t*>(ptr);
        uint8_t sum = 0;
        for (uint64_t i = 0; i < len; i++) sum = (uint8_t)(sum + b[i]);
        return sum == 0;
    }

    bool sig_eq(const char* a, const char* b, uint64_t n) {
        for (uint64_t i = 0; i < n; i++) if (a[i] != b[i]) return false;
        return true;
    }

    const RsdpV2* scan_rsdp_range(uint64_t start, uint64_t end) {
        for (uint64_t addr = start; addr < end; addr += 16) {
            const auto* r = reinterpret_cast<const RsdpV2*>(addr);
            if (!sig_eq(r->v1.sig, "RSD PTR ", 8)) continue;
            if (!checksum_ok(&r->v1, sizeof(RsdpV1))) continue;
            if (r->v1.revision >= 2 && !checksum_ok(r, sizeof(RsdpV2))) continue;
            return r;
        }
        return nullptr;
    }

    const RsdpV2* find_rsdp() {
        uint16_t ebda_seg = *reinterpret_cast<const uint16_t*>(0x040EULL);
        uint64_t ebda_base = (uint64_t)ebda_seg << 4;
        if (ebda_base >= 0x80000 && ebda_base < 0xA0000) {
            if (auto* r = scan_rsdp_range(ebda_base, ebda_base + 1024)) return r;
        }
        return scan_rsdp_range(0x000E0000ULL, 0x00100000ULL);
    }

    const SdtHeader* find_table(const RsdpV2* rsdp, const char* sig) {
        bool use_xsdt = (rsdp->v1.revision >= 2 && rsdp->xsdt_addr != 0);
        uint64_t root_phys = use_xsdt ? rsdp->xsdt_addr : (uint64_t)rsdp->v1.rsdt_addr;
        const auto* root = reinterpret_cast<const SdtHeader*>(root_phys);
        if (!root || !checksum_ok(root, root->length)) return nullptr;

        uint64_t entry_size = use_xsdt ? 8 : 4;
        uint64_t count = (root->length - sizeof(SdtHeader)) / entry_size;
        const uint8_t* entries = reinterpret_cast<const uint8_t*>(root) + sizeof(SdtHeader);

        for (uint64_t i = 0; i < count; i++) {
            uint64_t phys = use_xsdt
                ? *reinterpret_cast<const uint64_t*>(entries + i * 8)
                : *reinterpret_cast<const uint32_t*>(entries + i * 4);
            const auto* tbl = reinterpret_cast<const SdtHeader*>(phys);
            if (tbl && sig_eq(tbl->sig, sig, 4) && checksum_ok(tbl, tbl->length)) {
                return tbl;
            }
        }
        return nullptr;
    }
}

namespace acpi {
    bool init() {
        g_madt = {};
        g_madt.lapic_phys = 0xFEE00000ULL;
        g_madt.ioapic_phys = 0xFEC00000ULL;

        const RsdpV2* rsdp = find_rsdp();
        if (!rsdp) {
            kputs("ACPI: RSDP not found, using default APIC addresses");
            return false;
        }

        const auto* madt_hdr = reinterpret_cast<const MadtHeader*>(find_table(rsdp, "APIC"));
        if (!madt_hdr) {
            kputs("ACPI: MADT not found, using default APIC addresses");
            return false;
        }

        g_madt.found = true;
        g_madt.lapic_phys = madt_hdr->lapic_addr;

        const uint8_t* ptr = reinterpret_cast<const uint8_t*>(madt_hdr) + sizeof(MadtHeader);
        const uint8_t* end = reinterpret_cast<const uint8_t*>(madt_hdr) + madt_hdr->hdr.length;

        while (ptr + 2 <= end) {
            uint8_t type = ptr[0];
            uint8_t len = ptr[1];
            if (len < 2 || ptr + len > end) break;

            if (type == 0 && len >= 8) {
                // Processor Local APIC
                uint8_t lapic_id = ptr[3];
                uint32_t flags = *reinterpret_cast<const uint32_t*>(ptr + 4);
                bool usable = ((flags & 1u) != 0) || ((flags & 2u) != 0);
                if (usable && g_madt.cpu_count < MAX_MADT_CPUS) {
                    bool dup = false;
                    for (uint32_t i = 0; i < g_madt.cpu_count; i++) {
                        if (g_madt.lapic_ids[i] == lapic_id) {
                            dup = true;
                            break;
                        }
                    }
                    if (!dup) {
                        g_madt.lapic_ids[g_madt.cpu_count++] = lapic_id;
                    }
                }
            } else if (type == 1 && len >= 12) {
                g_madt.ioapic_phys = *reinterpret_cast<const uint32_t*>(ptr + 4);
                g_madt.ioapic_gsi_base = *reinterpret_cast<const uint32_t*>(ptr + 8);
            } else if (type == 2 && len >= 10) {
                uint8_t src = ptr[3];
                uint32_t gsi = *reinterpret_cast<const uint32_t*>(ptr + 4);
                uint16_t flags = *reinterpret_cast<const uint16_t*>(ptr + 8);
                if (src < 16) {
                    g_madt.iso[src] = { true, gsi, flags };
                }
            } else if (type == 5 && len >= 12) {
                g_madt.lapic_phys = *reinterpret_cast<const uint64_t*>(ptr + 4);
            }

            ptr += len;
        }

        kprintf("ACPI: MADT ok (LAPIC=%x IOAPIC=%x gsi_base=%d cpus=%u)\n",
                g_madt.lapic_phys, g_madt.ioapic_phys, g_madt.ioapic_gsi_base, g_madt.cpu_count);
        return true;
    }

    const MadtInfo& madt() {
        return g_madt;
    }
}