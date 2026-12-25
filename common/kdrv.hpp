#pragma once
#include <stdint.h>
#include <stddef.h>
#include <drivers/kdm.hpp>
#include <drivers/pci.hpp>
#include <drivers/storage/block.hpp>

namespace kapi {
    constexpr uint32_t KDRV_ABI_VERSION = 1;
    constexpr uint32_t BOOTDRV_PACK_MAGIC = 0x50445043u; // "CPDP"
    constexpr uint32_t BOOTDRV_PACK_VERSION = 1;

    constexpr uint32_t KDRV_FLAG_BOOT_START = 1u << 0;

    struct CposDrvHeader {
        char magic[8]; // "CPDRV001"
        uint32_t abi_version;
        uint32_t flags;
        uint32_t payload_size;
        uint32_t payload_crc32;
        char name[32];
        uint32_t reserved[2];
    } __attribute__((packed));

    static_assert(sizeof(CposDrvHeader) == 64, "CposDrvHeader must be 64 bytes");

    struct BootDrvPackHeader {
        uint32_t magic; // BOOTDRV_PACK_MAGIC
        uint32_t version; // BOOTDRV_PACK_VERSION
        uint32_t count;
        uint32_t reserved;
    } __attribute__((packed));

    struct BootDrvPackEntry {
        char name[32];
        uint32_t offset;
        uint32_t size;
    } __attribute__((packed));

    using IrqCallback = void(*)(void* ctx);

    struct KernelApi {
        uint32_t abi_version;
        uint32_t reserved;

        // Logging
        void (*kputs)(const char* s);
        void (*kprintf)(const char* fmt, ...);

        // Memory
        void* (*kmalloc)(size_t size);
        void (*kfree)(void* ptr);
        uint64_t (*pmm_alloc_frame)();
        void (*pmm_free_frame)(uint64_t phys);
        uint64_t (*vmm_map_mmio)(uint64_t phys, size_t size);
        void (*vmm_unmap_mmio)(uint64_t virt, size_t size);

        // PCI
        uint32_t (*pci_read32)(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off);
        void (*pci_write32)(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off, uint32_t val);
        uint16_t (*pci_read16)(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off);
        void (*pci_write16)(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off, uint16_t val);
        uint8_t (*pci_read8)(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off);
        void (*pci_write8)(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off, uint8_t val);
        bool (*pci_read_bar)(uint8_t bus, uint8_t dev, uint8_t func, uint8_t bar_index, PciBar* out);
        void (*pci_enable_bus_master)(uint8_t bus, uint8_t dev, uint8_t func);
        void (*pci_set_intx_disable)(uint8_t bus, uint8_t dev, uint8_t func, bool disable);
        bool (*pci_enable_msi_or_msix)(uint8_t bus, uint8_t dev, uint8_t func, uint8_t vector, uint8_t dest_lapic_id);

        // APIC / Interrupts / Kernel Loop Hooks
        uint32_t (*apic_lapic_id)();
        uint64_t (*apic_uptime_ms)();
        uint8_t (*irq_alloc_msi_vector)(IrqCallback handler, void* ctx);
        void (*irq_register_poll_hook)(IrqCallback handler, void* ctx);
        void (*register_loop_hook)(IrqCallback handler, void* ctx);

        // KDM
        bool (*kdm_register_driver)(const kdm::Driver& drv);
        bool (*kdm_publish_devnode)(const kdm::DevNode& node);

        // Block Layer
        int32_t (*blk_register_disk)(const char* name, blk::Kind kind, uint32_t sector_size, uint64_t sector_count, blk::Ops ops, void* ctx);
        void (*blk_unregister_disk)(uint32_t disk_id);

        // Input Injection
        void (*input_inject_kb_scancode)(uint8_t sc);
        void (*input_inject_kb_ext_scancode)(uint8_t sc);
        void (*input_inject_mouse_packet)(uint8_t b0, uint8_t b1, uint8_t b2);
    };

    using DrvEntryFn = bool(*)(const KernelApi* api);
}