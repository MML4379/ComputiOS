#pragma once
#include <stdint.h>
#include <stddef.h>

constexpr uint8_t PCI_CAP_MSI = 0x05;
constexpr uint8_t PCI_CAP_PCIE = 0x10;
constexpr uint8_t PCI_CAP_MSIX = 0x11;

struct PciBar {
    uint64_t base;
    uint64_t size;
    bool is_io;
    bool is_64bit;
    bool prefetchable;
};

void pci_init();

uint32_t pci_config_read32(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset);
void pci_config_write32(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset, uint32_t value);
uint16_t pci_config_read16(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset);
void pci_config_write16(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset, uint16_t value);
uint8_t pci_config_read8(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset);
void pci_config_write8(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset, uint8_t value);

bool pci_read_bar(uint8_t bus, uint8_t device, uint8_t function, uint8_t bar_index, PciBar* out);
void pci_enable_bus_master(uint8_t bus, uint8_t device, uint8_t function);
void pci_set_intx_disable(uint8_t bus, uint8_t device, uint8_t function, bool disable);

uint8_t pci_find_capability(uint8_t bus, uint8_t device, uint8_t function, uint8_t cap_id);
bool pci_enable_msi(uint8_t bus, uint8_t device, uint8_t function, uint8_t vector, uint8_t dest_lapic_id = 0);
bool pci_enable_msix(uint8_t bus, uint8_t device, uint8_t function, uint8_t vector, uint8_t dest_lapic_id = 0, uint16_t entry_idx = 0);
bool pci_enable_msi_or_msix(uint8_t bus, uint8_t device, uint8_t function, uint8_t vector, uint8_t dest_lapic_id = 0);

// Disarms Bus Master DMA and INTx interrupts before falling back to another driver
void pci_scrub_device(uint8_t bus, uint8_t device, uint8_t function);