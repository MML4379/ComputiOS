#pragma once
#include <stdint.h>
#include <stddef.h>

// Kernel Driver Model (KDM)
// Discovers hardware via bus enumerators, ranks matching drivers,
// binds using an ordered fallback queue, and publishes devices into obmgr (\Devices).

namespace kdm {
    constexpr uint16_t PCI_ANY_ID    = 0xFFFF;
    constexpr uint8_t  PCI_ANY_CLASS = 0xFF;

    enum class BusType : uint8_t {
        PCI,
        ISA,
        PLATFORM
    };

    enum class DeviceState : uint8_t {
        UNBOUND = 0,
        BOUND,
        NO_DRIVER
    };

    struct PciInfo {
        uint8_t  bus;
        uint8_t  slot;
        uint8_t  func;
        uint8_t  header_type;

        uint16_t vendor_id;
        uint16_t device_id;
        uint16_t subsys_vendor_id;
        uint16_t subsys_id;

        uint8_t  class_code;
        uint8_t  subclass;
        uint8_t  prog_if;
        uint8_t  revision;

        uint8_t  irq_line;
        uint8_t  irq_pin;

        uint64_t bar[6];
    };

    struct Driver;

    struct Device {
        BusType bus;
        DeviceState state;
        const char* name;
        void* driver_data;
        const Driver* bound_driver;
        bool bound;
        uint32_t probe_attempts;
        uint32_t udm_pid;

        union {
            PciInfo pci;
        } u;
    };

    // Declarative match rule (shared model for both kernel drivers and future UDM manifests)
    // Tier 1 (1000): vendor + device + subsys_vendor + subsys_id
    // Tier 2 ( 800): vendor + device
    // Tier 3 ( 400): class + subclass + prog_if
    // Tier 4 ( 200): class + subclass
    // ISA/Platform exact name match: 500
    struct MatchRule {
        BusType bus;
        uint16_t vendor_id; // PCI_ANY_ID = wildcard
        uint16_t device_id; // PCI_ANY_ID = wildcard
        uint16_t subsys_vendor_id; // PCI_ANY_ID = wildcard
        uint16_t subsys_id; // PCI_ANY_ID = wildcard
        uint8_t class_code; // PCI_ANY_CLASS = wildcard
        uint8_t subclass; // PCI_ANY_CLASS = wildcard
        uint8_t prog_if; // PCI_ANY_CLASS = wildcard
        const char* device_name; // Used for ISA/PLATFORM exact name match
        int32_t priority; // Tie-breaker within the same tier (0..50)
    };

    using ProbeFn = bool(*)(Device* dev);
    using RemoveFn = void(*)(Device* dev);
    using MatchFn = bool(*)(const Device* dev);

    struct Driver {
        const char* name;
        BusType bus;

        ProbeFn probe;
        RemoveFn remove;

        // Preferred: declarative rule table (automatically ranked)
        const MatchRule* rules;
        size_t rule_count;

        // Legacy fallback: custom boolean matcher (scored as generic tier 100)
        MatchFn match;
        int32_t priority;
    };

    struct FileOps {
        int (*open)(void* ctx);
        int (*close)(void* ctx);
        int64_t (*read)(void* ctx, void* buf, size_t n, uint64_t offset);
        int64_t (*write)(void* ctx, const void* buf, size_t n, uint64_t offset);
        int64_t (*ioctl)(void* ctx, uint64_t req, uint64_t arg);
    };

    enum class DevType : uint8_t {
        CHAR,
        BLOCK,
        NET,
        FB,
        INPUT,
        AUDIO,
        OTHER
    };

    struct DevNode {
        const char* name;
        DevType type;
        uint32_t unit_id;
        FileOps ops;
        void* ctx; // driver-owned object/instance
    };

    void kdm_init();

    // Devices (registered by bus enumerators like PCI scan or platform/ISA init)
    bool kdm_register_device(const Device& dev);
    size_t kdm_device_count();
    Device* kdm_device_at(size_t i);

    // Drivers (registered by kernel driver modules)
    bool kdm_register_driver(const Driver& drv);
    size_t kdm_driver_count();
    const Driver* kdm_driver_at(size_t i);

    // Scoring & Ranked Fallback Binding
    int32_t kdm_score_rule(const MatchRule& rule, const Device& dev);
    int32_t kdm_score_driver(const Driver& drv, const Device& dev);
    void kdm_bind_all();
    void kdm_load_kernel_drivers(const char* dir_path = "1:/cpos/system/drivers");
    void kdm_bind_udm_drivers(const char* dir_path = "1:/cpos/drivers");
    void kdm_on_udm_exit(uint32_t pid);

    // Dev nodes (published by drivers -> automatically registered into obmgr \Devices)
    bool kdm_publish_devnode(const DevNode& node);
    size_t kdm_devnode_count();
    const DevNode* kdm_devnode_at(const char* name);

    int kdm_open(const char* name);
    int kdm_close(const char* name);
    int64_t kdm_read(const char* name, void* buf, size_t n, uint64_t offset = 0);
    int64_t kdm_write(const char* name, const void* buf, size_t n, uint64_t offset = 0);
    int64_t kdm_ioctl(const char* name, uint64_t req, uint64_t arg);

    // Rule builder helpers
    inline MatchRule make_pci_vid_did(uint16_t vendor, uint16_t device, int32_t prio = 0) {
        return MatchRule{
            BusType::PCI, vendor, device, PCI_ANY_ID, PCI_ANY_ID,
            PCI_ANY_CLASS, PCI_ANY_CLASS, PCI_ANY_CLASS, nullptr, prio
        };
    }

    inline MatchRule make_pci_subsys(uint16_t vendor, uint16_t device, uint16_t sub_v, uint16_t sub_d, int32_t prio = 0) {
        return MatchRule{
            BusType::PCI, vendor, device, sub_v, sub_d,
            PCI_ANY_CLASS, PCI_ANY_CLASS, PCI_ANY_CLASS, nullptr, prio
        };
    }

    inline MatchRule make_pci_class(uint8_t cc, uint8_t sub, uint8_t prog_if = PCI_ANY_CLASS, int32_t prio = 0) {
        return MatchRule{
            BusType::PCI, PCI_ANY_ID, PCI_ANY_ID, PCI_ANY_ID, PCI_ANY_ID,
            cc, sub, prog_if, nullptr, prio
        };
    }

    inline MatchRule make_named_rule(BusType bus, const char* dev_name, int32_t prio = 0) {
        return MatchRule{
            bus, PCI_ANY_ID, PCI_ANY_ID, PCI_ANY_ID, PCI_ANY_ID,
            PCI_ANY_CLASS, PCI_ANY_CLASS, PCI_ANY_CLASS, dev_name, prio
        };
    }

    // Legacy PCI matching helpers
    bool pci_match_vid_did(const Device* dev, uint16_t vendor, uint16_t device);
    bool pci_match_class(const Device* dev, uint8_t class_code, uint8_t subclass, uint8_t prog_if);
} // namespace kdm