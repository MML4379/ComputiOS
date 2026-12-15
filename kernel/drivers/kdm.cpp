#include "kdm.hpp"
#include <kernel/drivers/pci.hpp>
#include <kernel/obmgr/device.hpp>
#include <kernel/obmgr/namespace.hpp>
#include <stdint.h>
#include <stddef.h>
#include <kernel/libk/kprint.hpp>

namespace kdm {
    static constexpr size_t KDM_MAX_DEVICES = 256;
    static constexpr size_t KDM_MAX_DRIVERS = 128;
    static constexpr size_t KDM_MAX_DEVNODES = 256;

    static Device  g_devices[KDM_MAX_DEVICES];
    static Driver  g_drivers[KDM_MAX_DRIVERS];
    static DevNode g_devnodes[KDM_MAX_DEVNODES];

    static size_t g_device_count  = 0;
    static size_t g_driver_count  = 0;
    static size_t g_devnode_count = 0;

    static bool streq(const char* a, const char* b) {
        if (!a || !b) return false;
        while (*a && *b) {
            if (*a != *b) return false;
            ++a; ++b;
        }
        return *a == *b;
    }

    static obmgr::DeviceClass to_ob_class(DevType t) {
        switch (t) {
            case DevType::FB: return obmgr::DeviceClass::Display;
            case DevType::INPUT: return obmgr::DeviceClass::Input;
            case DevType::BLOCK: return obmgr::DeviceClass::Storage;
            case DevType::CHAR: return obmgr::DeviceClass::Serial;
            case DevType::AUDIO: return obmgr::DeviceClass::Audio;
            default: return obmgr::DeviceClass::Unknown;
        }
    }

    // Bridge between obmgr::DeviceObject callbacks and KDM DevNode FileOps
    static int64_t bridge_read(obmgr::DeviceObject* dev, void* buf, size_t len, uint64_t offset) {
        auto* n = static_cast<DevNode*>(dev->driver_ctx);
        if (!n || !n->ops.read) return -1;
        return n->ops.read(n->ctx, buf, len, offset);
    }

    static int64_t bridge_write(obmgr::DeviceObject* dev, const void* buf, size_t len, uint64_t offset) {
        auto* n = static_cast<DevNode*>(dev->driver_ctx);
        if (!n || !n->ops.write) return -1;
        return n->ops.write(n->ctx, buf, len, offset);
    }

    static int64_t bridge_ioctl(obmgr::DeviceObject* dev, uint64_t req, uint64_t arg) {
        auto* n = static_cast<DevNode*>(dev->driver_ctx);
        if (!n || !n->ops.ioctl) return -1;
        return n->ops.ioctl(n->ctx, req, arg);
    }

    static void bridge_close(obmgr::DeviceObject* dev) {
        auto* n = static_cast<DevNode*>(dev->driver_ctx);
        if (n && n->ops.close) {
            n->ops.close(n->ctx);
        }
    }

    static const obmgr::DeviceOps g_kdm_ob_ops = {
        bridge_read,
        bridge_write,
        bridge_ioctl,
        bridge_close,
        nullptr,
    };

    void kdm_init() {
        g_device_count  = 0;
        g_driver_count  = 0;
        g_devnode_count = 0;

        for (size_t i = 0; i < KDM_MAX_DEVICES; ++i)  g_devices[i] = Device{};
        for (size_t i = 0; i < KDM_MAX_DRIVERS; ++i)  g_drivers[i] = Driver{};
        for (size_t i = 0; i < KDM_MAX_DEVNODES; ++i) g_devnodes[i] = DevNode{};

        kprintf("KDM: initialized\n");
    }

    // Device registry
    bool kdm_register_device(const Device& dev) {
        if (g_device_count >= KDM_MAX_DEVICES) {
            kprintf("KDM: device registry full\n");
            return false;
        }

        Device d = dev;
        d.driver_data = nullptr;
        d.bound_driver = nullptr;
        d.bound = false;
        d.state = DeviceState::UNBOUND;
        d.probe_attempts = 0;

        g_devices[g_device_count++] = d;
        return true;
    }

    size_t kdm_device_count() {
        return g_device_count;
    }

    Device* kdm_device_at(size_t i) {
        return (i < g_device_count) ? &g_devices[i] : nullptr;
    }

    // Driver registry
    bool kdm_register_driver(const Driver& drv) {
        if (g_driver_count >= KDM_MAX_DRIVERS) {
            kprintf("KDM: driver registry full\n");
            return false;
        }
        if (!drv.probe) {
            kprintf("KDM: refusing to register driver with null probe (%s)\n",
                    drv.name ? drv.name : "(unnamed)");
            return false;
        }

        g_drivers[g_driver_count++] = drv;
        return true;
    }

    size_t kdm_driver_count() { 
        return g_driver_count;
    }

    const Driver* kdm_driver_at(size_t i) {
        return (i < g_driver_count) ? &g_drivers[i] : nullptr;
    }

    // Specificity scoring (Windows PnP tiering)
    int32_t kdm_score_rule(const MatchRule& r, const Device& dev) {
        if (r.bus != dev.bus) return 0;

        if (dev.bus == BusType::PCI) {
            const PciInfo& p = dev.u.pci;

            if (r.vendor_id != PCI_ANY_ID && r.vendor_id != p.vendor_id) return 0;
            if (r.device_id != PCI_ANY_ID && r.device_id != p.device_id) return 0;
            if (r.subsys_vendor_id != PCI_ANY_ID && r.subsys_vendor_id != p.subsys_vendor_id) return 0;
            if (r.subsys_id != PCI_ANY_ID && r.subsys_id != p.subsys_id) return 0;
            if (r.class_code != PCI_ANY_CLASS && r.class_code != p.class_code) return 0;
            if (r.subclass != PCI_ANY_CLASS && r.subclass != p.subclass) return 0;
            if (r.prog_if != PCI_ANY_CLASS && r.prog_if != p.prog_if) return 0;

            int32_t base = 0;
            if (r.vendor_id != PCI_ANY_ID && r.device_id != PCI_ANY_ID) {
                if (r.subsys_vendor_id != PCI_ANY_ID && r.subsys_id != PCI_ANY_ID) {
                    base = 1000; // Tier 1: Exact OEM subsystem match
                } else {
                    base = 800;  // Tier 2: Exact Vendor + Device ID
                }
            } else if (r.class_code != PCI_ANY_CLASS && r.subclass != PCI_ANY_CLASS) {
                base = (r.prog_if != PCI_ANY_CLASS) ? 400 : 200; // Tier 3 vs Tier 4
            } else if (r.class_code != PCI_ANY_CLASS) {
                base = 100;
            } else {
                return 0; // All-wildcard rule rejected
            }

            return base + r.priority;
        }

        // ISA / PLATFORM exact device name match
        if (r.device_name && dev.name && streq(r.device_name, dev.name)) {
            return 500 + r.priority;
        }
        return 0;
    }

    int32_t kdm_score_driver(const Driver& drv, const Device& dev) {
        if (drv.bus != dev.bus) return 0;

        int32_t best = 0;
        if (drv.rules && drv.rule_count > 0) {
            for (size_t i = 0; i < drv.rule_count; ++i) {
                int32_t s = kdm_score_rule(drv.rules[i], dev);
                if (s > best) best = s;
            }
            return best;
        }

        // Legacy MatchFn fallback
        if (drv.match) {
            return drv.match(&dev) ? (100 + drv.priority) : 0;
        }
        return 0;
    }

    // Ranked Fallback Queue binding
    void kdm_bind_all() {
        struct Candidate {
            size_t driver_idx;
            int32_t  score;
        };

        Candidate queue[KDM_MAX_DRIVERS];

        for (size_t di = 0; di < g_device_count; ++di) {
            Device* dev = &g_devices[di];
            if (dev->bound) continue;

            // 1. Score all matching drivers
            size_t cand_count = 0;
            for (size_t ri = 0; ri < g_driver_count; ++ri) {
                int32_t score = kdm_score_driver(g_drivers[ri], *dev);
                if (score > 0) {
                    queue[cand_count++] = Candidate{ri, score};
                }
            }

            // 2. Insertion sort descending by score (stable: earlier registration wins exact ties)
            for (size_t i = 1; i < cand_count; ++i) {
                Candidate key = queue[i];
                size_t j = i;
                while (j > 0 && queue[j - 1].score < key.score) {
                    queue[j] = queue[j - 1];
                    --j;
                }
                queue[j] = key;
            }

            // 3. Walk candidates from best to worst with automatic scrub on decline/failure
            for (size_t ci = 0; ci < cand_count; ++ci) {
                Driver& drv = g_drivers[queue[ci].driver_idx];
                dev->probe_attempts++;
                dev->driver_data = nullptr;

                if (drv.probe(dev)) {
                    dev->bound = true;
                    dev->bound_driver = &drv;
                    dev->state = DeviceState::BOUND;
                    kprintf("KDM: bound '%s' to '%s' (score=%d)\n",
                            dev->name ? dev->name : "dev",
                            drv.name ? drv.name : "(unnamed)",
                            (int)queue[ci].score);
                    break;
                }

                kprintf("KDM: driver '%s' (score=%d) declined '%s', trying next candidate\n",
                        drv.name ? drv.name : "(unnamed)",
                        (int)queue[ci].score,
                        dev->name ? dev->name : "dev");

                // Scrub hardware state before attempting fallback driver
                dev->driver_data = nullptr;
                if (dev->bus == BusType::PCI) {
                    pci_scrub_device(dev->u.pci.bus, dev->u.pci.slot, dev->u.pci.func);
                }
            }

            if (!dev->bound) {
                dev->state = DeviceState::NO_DRIVER;
            }
        }
    }

    // DevNode registry + automatic obmgr \Devices publication
    bool kdm_publish_devnode(const DevNode& node) {
        if (!node.name) return false;
        if (g_devnode_count >= KDM_MAX_DEVNODES) {
            kprintf("KDM: devnode registry full\n");
            return false;
        }

        for (size_t i = 0; i < g_devnode_count; ++i) {
            if (streq(g_devnodes[i].name, node.name)) {
                kprintf("KDM: devnode '%s' already exists\n", node.name);
                return false;
            }
        }

        size_t idx = g_devnode_count++;
        g_devnodes[idx] = node;

        // If obmgr namespace is already online, mirror straight into \Devices\<name>
        if (obmgr::ob_root_dir() != nullptr) {
            obmgr::ob_register_device(
                g_devnodes[idx].name,
                to_ob_class(g_devnodes[idx].type),
                g_devnodes[idx].unit_id,
                &g_kdm_ob_ops,
                &g_devnodes[idx]
            );
        }

        kprintf("KDM: published devnode '%s'\n", node.name);
        return true;
    }

    size_t kdm_devnode_count() { 
        return g_devnode_count;
    }

    static DevNode* kdm_find_devnode(const char* name) {
        if (!name) return nullptr;
        for (size_t i = 0; i < g_devnode_count; ++i) {
            if (streq(g_devnodes[i].name, name)) return &g_devnodes[i];
        }
        return nullptr;
    }

    const DevNode* kdm_devnode_at(const char* name) {
        return kdm_find_devnode(name);
    }

    int kdm_open(const char* name) {
        DevNode* n = kdm_find_devnode(name);
        if (!n || !n->ops.open) return -1;
        return n->ops.open(n->ctx);
    }

    int kdm_close(const char* name) {
        DevNode* n = kdm_find_devnode(name);
        if (!n || !n->ops.close) return -1;
        return n->ops.close(n->ctx);
    }

    int64_t kdm_read(const char* name, void* buf, size_t nbytes, uint64_t offset) {
        DevNode* n = kdm_find_devnode(name);
        if (!n || !n->ops.read) return -1;
        return n->ops.read(n->ctx, buf, nbytes, offset);
    }

    int64_t kdm_write(const char* name, const void* buf, size_t nbytes, uint64_t offset) {
        DevNode* n = kdm_find_devnode(name);
        if (!n || !n->ops.write) return -1;
        return n->ops.write(n->ctx, buf, nbytes, offset);
    }

    int64_t kdm_ioctl(const char* name, uint64_t req, uint64_t arg) {
        DevNode* n = kdm_find_devnode(name);
        if (!n || !n->ops.ioctl) return -1;
        return n->ops.ioctl(n->ctx, req, arg);
    }

    bool pci_match_vid_did(const Device* dev, uint16_t vendor, uint16_t device) {
        if (!dev || dev->bus != BusType::PCI) return false;
        return dev->u.pci.vendor_id == vendor && dev->u.pci.device_id == device;
    }

    bool pci_match_class(const Device* dev, uint8_t class_code, uint8_t subclass, uint8_t prog_if) {
        if (!dev || dev->bus != BusType::PCI) return false;
        const PciInfo& p = dev->u.pci;
        if (p.class_code != class_code || p.subclass != subclass) return false;
        if (prog_if != 0xFF && p.prog_if != prog_if) return false;
        return true;
    }
} // namespace kdm