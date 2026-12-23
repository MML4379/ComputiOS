#include "pci.hpp"
#include <stdint.h>
#include <stddef.h>
#include <kernel/arch/x86_64/serial.hpp>
#include <kernel/arch/x86_64/io.hpp>
#include <kernel/drivers/kdm.hpp>
#include <kernel/mm/vmm.hpp>

static uint32_t pci_config_address(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset) {
    return (uint32_t)(
        (1u << 31) |
        ((uint32_t)bus << 16) |
        ((uint32_t)device << 11) |
        ((uint32_t)function << 8) |
        (offset & 0xFC)
    );
}

uint32_t pci_config_read32(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset) {
    outl(0xCF8, pci_config_address(bus, device, function, offset));
    return inl(0xCFC);
}

void pci_config_write32(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset, uint32_t value) {
    outl(0xCF8, pci_config_address(bus, device, function, offset));
    outl(0xCFC, value);
}

uint16_t pci_config_read16(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset) {
    uint32_t v = pci_config_read32(bus, device, function, offset);
    return (uint16_t)((v >> ((offset & 2) * 8)) & 0xFFFF);
}

void pci_config_write16(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset, uint16_t value) {
    uint32_t cur = pci_config_read32(bus, device, function, offset);
    uint32_t shift = (uint32_t)((offset & 2) * 8);
    cur &= ~(0xFFFFu << shift);
    cur |= ((uint32_t)value << shift);
    pci_config_write32(bus, device, function, offset, cur);
}

uint8_t pci_config_read8(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset) {
    uint32_t v = pci_config_read32(bus, device, function, offset);
    return (uint8_t)((v >> ((offset & 3) * 8)) & 0xFF);
}

void pci_config_write8(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset, uint8_t value) {
    uint32_t cur = pci_config_read32(bus, device, function, offset);
    uint32_t shift = (uint32_t)((offset & 3) * 8);
    cur &= ~(0xFFu << shift);
    cur |= ((uint32_t)value << shift);
    pci_config_write32(bus, device, function, offset, cur);
}

void pci_enable_bus_master(uint8_t bus, uint8_t device, uint8_t function) {
    uint16_t cmd = pci_config_read16(bus, device, function, 0x04);
    cmd |= (uint16_t)((1u << 1) | (1u << 2));
    pci_config_write16(bus, device, function, 0x04, cmd);
}

void pci_set_intx_disable(uint8_t bus, uint8_t device, uint8_t function, bool disable) {
    uint16_t cmd = pci_config_read16(bus, device, function, 0x04);
    if (disable) cmd |= (uint16_t)(1u << 10);
    else cmd &= ~(uint16_t)(1u << 10);
    pci_config_write16(bus, device, function, 0x04, cmd);
}

void pci_scrub_device(uint8_t bus, uint8_t device, uint8_t function) {
    uint16_t cmd = pci_config_read16(bus, device, function, 0x04);
    cmd &= ~(uint16_t)(1u << 2);
    cmd |= (uint16_t)(1u << 10);
    pci_config_write16(bus, device, function, 0x04, cmd);
}

bool pci_read_bar(uint8_t bus, uint8_t device, uint8_t function, uint8_t bar_index, PciBar* out) {
    if (!out) return false;
    *out = {};

    uint8_t header_type = pci_config_read8(bus, device, function, 0x0E) & 0x7F;
    uint8_t max_bars = (header_type == 0x00) ? 6 : (header_type == 0x01 ? 2 : 0);
    if (bar_index >= max_bars) return false;

    uint8_t off = (uint8_t)(0x10 + bar_index * 4);
    uint32_t raw_lo = pci_config_read32(bus, device, function, off);
    if (raw_lo == 0 || raw_lo == 0xFFFFFFFFu) return false;

    uint64_t rflags = 0;
    asm volatile("pushfq; pop %0; cli" : "=r"(rflags) :: "memory");

    uint16_t orig_cmd = pci_config_read16(bus, device, function, 0x04);
    pci_config_write16(bus, device, function, 0x04, (uint16_t)(orig_cmd & ~0x0003u));

    if (raw_lo & 1u) {
        out->is_io = true;
        out->base = (uint64_t)(raw_lo & ~0x3u);

        pci_config_write32(bus, device, function, off, 0xFFFFFFFFu);
        uint32_t mask_lo = pci_config_read32(bus, device, function, off);
        pci_config_write32(bus, device, function, off, raw_lo);

        uint16_t m16 = (uint16_t)(mask_lo & ~0x3u);
        out->size = m16 ? (uint64_t)(uint16_t)(~m16 + 1u) : 0;
    } else {
        uint8_t type = (uint8_t)((raw_lo >> 1) & 3u);
        out->is_io = false;
        out->prefetchable = (raw_lo & (1u << 3)) != 0;
        out->is_64bit = (type == 2 && (bar_index + 1) < max_bars);

        if (out->is_64bit) {
            uint32_t raw_hi = pci_config_read32(bus, device, function, (uint8_t)(off + 4));
            out->base = ((uint64_t)raw_hi << 32) | (uint64_t)(raw_lo & ~0xFu);

            pci_config_write32(bus, device, function, off, 0xFFFFFFFFu);
            pci_config_write32(bus, device, function, (uint8_t)(off + 4), 0xFFFFFFFFu);
            uint32_t mask_lo = pci_config_read32(bus, device, function, off);
            uint32_t mask_hi = pci_config_read32(bus, device, function, (uint8_t)(off + 4));
            pci_config_write32(bus, device, function, off, raw_lo);
            pci_config_write32(bus, device, function, (uint8_t)(off + 4), raw_hi);

            uint64_t mask = ((uint64_t)mask_hi << 32) | (uint64_t)(mask_lo & ~0xFu);
            out->size = mask ? ((~mask) + 1ULL) : 0;
        } else {
            out->base = (uint64_t)(raw_lo & ~0xFu);

            pci_config_write32(bus, device, function, off, 0xFFFFFFFFu);
            uint32_t mask_lo = pci_config_read32(bus, device, function, off);
            pci_config_write32(bus, device, function, off, raw_lo);

            uint32_t m32 = mask_lo & ~0xFu;
            out->size = m32 ? (uint64_t)(~m32 + 1u) : 0;
        }
    }

    pci_config_write16(bus, device, function, 0x04, orig_cmd);
    if (rflags & (1ULL << 9)) asm volatile("sti" ::: "memory");

    return out->base != 0 && out->size != 0;
}

uint8_t pci_find_capability(uint8_t bus, uint8_t device, uint8_t function, uint8_t cap_id) {
    uint16_t status = pci_config_read16(bus, device, function, 0x06);
    if ((status & (1u << 4)) == 0) return 0;

    uint8_t ptr = pci_config_read8(bus, device, function, 0x34) & 0xFC;
    for (int hop = 0; ptr >= 0x40 && hop < 48; ++hop) {
        uint8_t id = pci_config_read8(bus, device, function, ptr);
        if (id == cap_id) return ptr;
        uint8_t next = pci_config_read8(bus, device, function, (uint8_t)(ptr + 1)) & 0xFC;
        if (next == ptr) break;
        ptr = next;
    }
    return 0;
}

bool pci_enable_msi(uint8_t bus, uint8_t device, uint8_t function, uint8_t vector, uint8_t dest_lapic_id) {
    uint8_t cap = pci_find_capability(bus, device, function, PCI_CAP_MSI);
    if (!cap) return false;

    uint16_t ctrl = pci_config_read16(bus, device, function, (uint8_t)(cap + 2));
    bool is_64 = (ctrl & (1u << 7)) != 0;
    bool per_vec_mask = (ctrl & (1u << 8)) != 0;

    // Disable MSI while programming registers
    ctrl &= ~(uint16_t)1u;
    pci_config_write16(bus, device, function, (uint8_t)(cap + 2), ctrl);

    uint32_t msg_addr = 0xFEE00000u | ((uint32_t)dest_lapic_id << 12);
    uint16_t msg_data = (uint16_t)vector;

    pci_config_write32(bus, device, function, (uint8_t)(cap + 4), msg_addr);
    if (is_64) {
        pci_config_write32(bus, device, function, (uint8_t)(cap + 8), 0u);
        pci_config_write16(bus, device, function, (uint8_t)(cap + 12), msg_data);
        if (per_vec_mask) {
            pci_config_write32(bus, device, function, (uint8_t)(cap + 16), 0u);
        }
    } else {
        pci_config_write16(bus, device, function, (uint8_t)(cap + 8), msg_data);
        if (per_vec_mask) {
            pci_config_write32(bus, device, function, (uint8_t)(cap + 12), 0u);
        }
    }

    // Single vector (MME = 0) + MSI Enable (bit 0)
    ctrl &= ~(uint16_t)(0x7u << 4);
    ctrl |= 1u;
    pci_config_write16(bus, device, function, (uint8_t)(cap + 2), ctrl);
    pci_set_intx_disable(bus, device, function, true);
    return true;
}

bool pci_enable_msix(uint8_t bus, uint8_t device, uint8_t function, uint8_t vector, uint8_t dest_lapic_id, uint16_t entry_idx) {
    uint8_t cap = pci_find_capability(bus, device, function, PCI_CAP_MSIX);
    if (!cap) return false;

    uint16_t ctrl = pci_config_read16(bus, device, function, (uint8_t)(cap + 2));
    uint16_t table_size = (uint16_t)((ctrl & 0x07FFu) + 1u);
    if (entry_idx >= table_size) return false;

    uint32_t tbl_reg = pci_config_read32(bus, device, function, (uint8_t)(cap + 4));
    uint8_t bir = (uint8_t)(tbl_reg & 7u);
    uint32_t tbl_off = tbl_reg & ~7u;

    PciBar bar{};
    if (!pci_read_bar(bus, device, function, bir, &bar) || bar.is_io) return false;
    uint64_t entry_off = (uint64_t)tbl_off + (uint64_t)entry_idx * 16ULL;
    if (entry_off + 16ULL > bar.size) return false;

    // Ensure Memory Space decode is active before touching the MSI-X MMIO table
    uint16_t cmd = pci_config_read16(bus, device, function, 0x04);
    cmd |= (uint16_t)(1u << 1);
    pci_config_write16(bus, device, function, 0x04, cmd);

    // Mask function while updating table entry
    ctrl |= (uint16_t)((1u << 15) | (1u << 14));
    pci_config_write16(bus, device, function, (uint8_t)(cap + 2), ctrl);

    uint64_t virt = vmm::map_mmio(bar.base + entry_off, 16);
    if (!virt) return false;

    auto* ent = reinterpret_cast<volatile uint32_t*>(virt);
    ent[0] = 0xFEE00000u | ((uint32_t)dest_lapic_id << 12);
    ent[1] = 0u;
    ent[2] = (uint32_t)vector;
    ent[3] = 0u;

    vmm::unmap_mmio(virt, 16);

    // Unmask function, keep MSI-X enabled, disable legacy INTx
    ctrl &= ~(uint16_t)(1u << 14);
    ctrl |= (uint16_t)(1u << 15);
    pci_config_write16(bus, device, function, (uint8_t)(cap + 2), ctrl);
    pci_set_intx_disable(bus, device, function, true);
    return true;
}

bool pci_enable_msi_or_msix(uint8_t bus, uint8_t device, uint8_t function, uint8_t vector, uint8_t dest_lapic_id) {
    if (pci_enable_msi(bus, device, function, vector, dest_lapic_id)) return true;
    return pci_enable_msix(bus, device, function, vector, dest_lapic_id, 0);
}

void pci_init() {
    serial_write_str("PCI: Scanning buses...\n");

    for (uint16_t bus = 0; bus < 256; ++bus) {
        for (uint8_t dev = 0; dev < 32; ++dev) {
            uint32_t vd0 = pci_config_read32((uint8_t)bus, dev, 0, 0x00);
            if ((uint16_t)(vd0 & 0xFFFF) == 0xFFFF) continue;

            uint8_t hdr0 = pci_config_read8((uint8_t)bus, dev, 0, 0x0E);
            uint8_t max_func = (hdr0 & 0x80) ? 8 : 1;

            for (uint8_t func = 0; func < max_func; ++func) {
                uint32_t vendor_device = (func == 0)
                    ? vd0
                    : pci_config_read32((uint8_t)bus, dev, func, 0x00);

                uint16_t vendor = (uint16_t)(vendor_device & 0xFFFF);
                if (vendor == 0xFFFF) continue;

                uint16_t device_id = (uint16_t)((vendor_device >> 16) & 0xFFFF);

                uint32_t class_reg = pci_config_read32((uint8_t)bus, dev, func, 0x08);
                uint8_t revision = (uint8_t)(class_reg & 0xFF);
                uint8_t prog_if = (uint8_t)((class_reg >> 8) & 0xFF);
                uint8_t subclass = (uint8_t)((class_reg >> 16) & 0xFF);
                uint8_t class_code = (uint8_t)((class_reg >> 24) & 0xFF);

                uint8_t header_type = pci_config_read8((uint8_t)bus, dev, func, 0x0E) & 0x7F;
                uint16_t subsys_vendor = 0;
                uint16_t subsys_id = 0;
                if (header_type == 0x00) {
                    uint32_t sub = pci_config_read32((uint8_t)bus, dev, func, 0x2C);
                    subsys_vendor = (uint16_t)(sub & 0xFFFF);
                    subsys_id = (uint16_t)((sub >> 16) & 0xFFFF);
                }

                uint8_t irq_line = pci_config_read8((uint8_t)bus, dev, func, 0x3C);
                uint8_t irq_pin = pci_config_read8((uint8_t)bus, dev, func, 0x3D);

                kdm::Device kd{};
                kd.bus = kdm::BusType::PCI;
                kd.name = "pci-func";
                kd.driver_data = nullptr;
                kd.bound = false;
                kd.state = kdm::DeviceState::UNBOUND;

                kd.u.pci.bus = (uint8_t)bus;
                kd.u.pci.slot = dev;
                kd.u.pci.func = func;
                kd.u.pci.vendor_id = vendor;
                kd.u.pci.device_id = device_id;
                kd.u.pci.subsys_vendor_id = subsys_vendor;
                kd.u.pci.subsys_id = subsys_id;
                kd.u.pci.class_code = class_code;
                kd.u.pci.subclass = subclass;
                kd.u.pci.prog_if = prog_if;
                kd.u.pci.revision = revision;
                kd.u.pci.header_type = header_type;
                kd.u.pci.irq_line = irq_line;
                kd.u.pci.irq_pin = irq_pin;

                int bar_count = (header_type == 0x00) ? 6 : 2;
                for (int i = 0; i < bar_count; ++i) {
                    uint32_t lo = pci_config_read32((uint8_t)bus, dev, func, (uint8_t)(0x10 + i * 4));
                    bool is_64 = ((lo & 1u) == 0) && (((lo >> 1) & 3u) == 2u) && (i + 1 < bar_count);
                    if (is_64) {
                        uint32_t hi = pci_config_read32((uint8_t)bus, dev, func, (uint8_t)(0x10 + (i + 1) * 4));
                        kd.u.pci.bar[i] = ((uint64_t)hi << 32) | (uint64_t)lo;
                        kd.u.pci.bar[i + 1] = 0;
                        ++i;
                    } else {
                        kd.u.pci.bar[i] = (uint64_t)lo;
                    }
                }

                kdm::kdm_register_device(kd);

                uint8_t msi_cap = pci_find_capability((uint8_t)bus, dev, func, PCI_CAP_MSI);
                uint8_t msix_cap = pci_find_capability((uint8_t)bus, dev, func, PCI_CAP_MSIX);

                serial_write_str("PCI dev: bus=0x");
                serial_write_hex8((uint8_t)bus);
                serial_write_str(" dev=0x");
                serial_write_hex8(dev);
                serial_write_str(" func=0x");
                serial_write_hex8(func);
                serial_write_str(" vendor=0x");
                serial_write_hex16(vendor);
                serial_write_str(" device=0x");
                serial_write_hex16(device_id);
                serial_write_str(" class=");
                serial_write_hex8(class_code);
                serial_write_str(":");
                serial_write_hex8(subclass);
                serial_write_str(":");
                serial_write_hex8(prog_if);
                if (msi_cap) serial_write_str(" [MSI]");
                if (msix_cap) serial_write_str(" [MSI-X]");
                serial_write_str("\n");
            }
        }
    }

    serial_write_str("PCI: Scan done.\n");
}