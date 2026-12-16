#pragma once
#include <stdint.h>

constexpr uint32_t CPOS_UDM_MAGIC = 0x314D4455u; // "UDM1"
constexpr uint16_t CPOS_UDM_ABI_VERSION = 1;
constexpr uint16_t CPOS_UDM_MAX_RULES = 8;

constexpr uint8_t CPOS_BUS_PCI = 0;
constexpr uint8_t CPOS_BUS_ISA = 1;
constexpr uint8_t CPOS_BUS_PLATFORM = 2;

constexpr uint16_t CPOS_PCI_ANY_ID = 0xFFFFu;
constexpr uint8_t CPOS_PCI_ANY_CLASS = 0xFFu;

struct CposUdmRule {
    uint8_t bus; // CPOS_BUS_*
    uint8_t class_code; // CPOS_PCI_ANY_CLASS = wildcard
    uint8_t subclass; // CPOS_PCI_ANY_CLASS = wildcard
    uint8_t prog_if; // CPOS_PCI_ANY_CLASS = wildcard
    uint16_t vendor_id; // CPOS_PCI_ANY_ID = wildcard
    uint16_t device_id; // CPOS_PCI_ANY_ID = wildcard
    uint16_t subsys_vendor_id; // CPOS_PCI_ANY_ID = wildcard
    uint16_t subsys_id; // CPOS_PCI_ANY_ID = wildcard
    int32_t priority; // Tie-breaker within same tier (0..50)
    char device_name[32]; // Optional exact name for ISA/PLATFORM
} __attribute__((packed));

struct CposUdmHeader {
    uint32_t magic; // CPOS_UDM_MAGIC
    uint16_t abi_version; // CPOS_UDM_ABI_VERSION
    uint16_t rule_count; // 1..CPOS_UDM_MAX_RULES
    char name[32]; // Human-readable driver name (e.g. "ac97")
    CposUdmRule rules[CPOS_UDM_MAX_RULES];
} __attribute__((packed));

// Helper constructors for clean driver declarations
constexpr CposUdmRule cpos_udm_pci_vid_did(uint16_t vendor, uint16_t device, int32_t prio = 0) {
    return CposUdmRule{
        CPOS_BUS_PCI, CPOS_PCI_ANY_CLASS, CPOS_PCI_ANY_CLASS, CPOS_PCI_ANY_CLASS,
        vendor, device, CPOS_PCI_ANY_ID, CPOS_PCI_ANY_ID, prio, {}
    };
}

constexpr CposUdmRule cpos_udm_pci_subsys(uint16_t vendor, uint16_t device, uint16_t sub_v, uint16_t sub_d, int32_t prio = 0) {
    return CposUdmRule{
        CPOS_BUS_PCI, CPOS_PCI_ANY_CLASS, CPOS_PCI_ANY_CLASS, CPOS_PCI_ANY_CLASS,
        vendor, device, sub_v, sub_d, prio, {}
    };
}

constexpr CposUdmRule cpos_udm_pci_class(uint8_t cc, uint8_t sub, uint8_t prog_if = CPOS_PCI_ANY_CLASS, int32_t prio = 0) {
    return CposUdmRule{
        CPOS_BUS_PCI, cc, sub, prog_if,
        CPOS_PCI_ANY_ID, CPOS_PCI_ANY_ID, CPOS_PCI_ANY_ID, CPOS_PCI_ANY_ID, prio, {}
    };
}

#define CPOS_UDM_SECTION __attribute__((section(".cpos_drv"), used))