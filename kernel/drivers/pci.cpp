#include "pci.hpp"
#include <stdint.h>
#include <stddef.h>
#include <kernel/arch/x86_64/serial.hpp>
#include <kernel/arch/x86_64/io.hpp>
#include <kernel/drivers/kdm.hpp>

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

void pci_scrub_device(uint8_t bus, uint8_t device, uint8_t function) {
    // Clear Bus Master Enable (bit 2) and set Interrupt Disable (bit 10)
    // Leaves Memory/IO decode bits intact so a fallback display driver won't lose its LFB
    uint16_t cmd = pci_config_read16(bus, device, function, 0x04);
    cmd &= ~(uint16_t)(1u << 2);
    cmd |=  (uint16_t)(1u << 10);
    pci_config_write16(bus, device, function, 0x04, cmd);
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
                uint8_t irq_pin  = pci_config_read8((uint8_t)bus, dev, func, 0x3D);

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
                    kd.u.pci.bar[i] = (uint64_t)pci_config_read32((uint8_t)bus, dev, func, (uint8_t)(0x10 + i * 4));
                }

                kdm::kdm_register_device(kd);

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
                serial_write_str("\n");
            }
        }
    }

    serial_write_str("PCI: Scan done.\n");
}