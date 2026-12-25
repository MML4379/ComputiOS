#include "kdm.hpp"
#include <stdint.h>
#include <stddef.h>
#include <drivers/pci.hpp>
#include <obmgr/device.hpp>
#include <obmgr/namespace.hpp>
#include <libk/kprint.hpp>
#include <cpos_driver_abi.hpp>
#include <fs/vfs.hpp>
#include <mm/heap.hpp>
#include <libk/memory.hpp>
#include <proc/elf.hpp>
#include <drivers/kdrv_loader.hpp>

namespace kdm {
    static constexpr size_t KDM_MAX_DEVICES = 256;
    static constexpr size_t KDM_MAX_DRIVERS = 128;
    static constexpr size_t KDM_MAX_DEVNODES = 256;

    static Device g_devices[KDM_MAX_DEVICES];
    static Driver g_drivers[KDM_MAX_DRIVERS];
    static DevNode g_devnodes[KDM_MAX_DEVNODES];

    static size_t g_device_count = 0;
    static size_t g_driver_count = 0;
    static size_t g_devnode_count = 0;

    static bool streq(const char* a, const char* b) {
        if (!a || !b) return false;
        while (*a && *b) {
            if (*a != *b) return false;
            ++a;
            ++b;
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

    namespace {
        static_assert(static_cast<uint8_t>(BusType::PCI) == CPOS_BUS_PCI, "BusType::PCI mismatch");
        static_assert(static_cast<uint8_t>(BusType::ISA) == CPOS_BUS_ISA, "BusType::ISA mismatch");
        static_assert(static_cast<uint8_t>(BusType::PLATFORM) == CPOS_BUS_PLATFORM, "BusType::PLATFORM mismatch");

        struct Elf64Ehdr {
            uint8_t e_ident[16];
            uint16_t e_type;
            uint16_t e_machine;
            uint32_t e_version;
            uint64_t e_entry;
            uint64_t e_phoff;
            uint64_t e_shoff;
            uint32_t e_flags;
            uint16_t e_ehsize;
            uint16_t e_phentsize;
            uint16_t e_phnum;
            uint16_t e_shentsize;
            uint16_t e_shnum;
            uint16_t e_shstrndx;
        } __attribute__((packed));

        struct Elf64Shdr {
            uint32_t sh_name;
            uint32_t sh_type;
            uint64_t sh_flags;
            uint64_t sh_addr;
            uint64_t sh_offset;
            uint64_t sh_size;
            uint32_t sh_link;
            uint32_t sh_info;
            uint64_t sh_addralign;
            uint64_t sh_entsize;
        } __attribute__((packed));

        struct UdmCatalogEntry {
            char path[256];
            CposUdmHeader meta;
            int spawned_pid;
        };

        bool ends_with_elf(const char* name) {
            size_t len = 0;
            while (name[len]) ++len;
            if (len < 4) return false;
            return name[len - 4] == '.' && name[len - 3] == 'e' &&
                   name[len - 2] == 'l' && name[len - 1] == 'f';
        }

        bool ends_with_drv(const char* name) {
            size_t len = 0;
            while (name[len]) ++len;
            if (len < 4) return false;
            return name[len - 4] == '.' && name[len - 3] == 'd' &&
                   name[len - 2] == 'r' && name[len - 1] == 'v';
        }

        bool extract_udm_meta(const uint8_t* bytes, size_t size, CposUdmHeader* out) {
            if (!bytes || !out || size < sizeof(Elf64Ehdr)) return false;

            Elf64Ehdr ehdr{};
            memcpy(&ehdr, bytes, sizeof(ehdr));

            if (ehdr.e_ident[0] != 0x7F || ehdr.e_ident[1] != 'E' ||
                ehdr.e_ident[2] != 'L' || ehdr.e_ident[3] != 'F') return false;
            if (ehdr.e_ident[4] != 2 || ehdr.e_ident[5] != 1) return false;
            if (ehdr.e_shoff == 0 || ehdr.e_shnum == 0 || ehdr.e_shentsize < sizeof(Elf64Shdr)) return false;
            if (ehdr.e_shstrndx >= ehdr.e_shnum) return false;

            uint64_t sh_bytes = static_cast<uint64_t>(ehdr.e_shnum) * ehdr.e_shentsize;
            if (ehdr.e_shoff > size || sh_bytes > size - ehdr.e_shoff) return false;

            Elf64Shdr shstr{};
            memcpy(&shstr, bytes + ehdr.e_shoff + static_cast<uint64_t>(ehdr.e_shstrndx) * ehdr.e_shentsize, sizeof(shstr));
            if (shstr.sh_offset > size || shstr.sh_size > size - shstr.sh_offset) return false;

            const char* strtab = reinterpret_cast<const char*>(bytes + shstr.sh_offset);

            for (uint16_t i = 0; i < ehdr.e_shnum; ++i) {
                Elf64Shdr sh{};
                memcpy(&sh, bytes + ehdr.e_shoff + static_cast<uint64_t>(i) * ehdr.e_shentsize, sizeof(sh));
                if (sh.sh_name >= shstr.sh_size) continue;

                const char* target = ".cpos_drv";
                size_t max_len = static_cast<size_t>(shstr.sh_size - sh.sh_name);
                bool match = true;
                for (size_t k = 0; ; ++k) {
                    if (k >= max_len) {
                        match = false;
                        break;
                    }
                    if (strtab[sh.sh_name + k] != target[k]) {
                        match = false;
                        break;
                    }
                    if (target[k] == '\0') break;
                }
                if (!match) continue;

                if (sh.sh_size < sizeof(CposUdmHeader)) return false;
                if (sh.sh_offset > size || sh.sh_size > size - sh.sh_offset) return false;

                CposUdmHeader hdr{};
                memcpy(&hdr, bytes + sh.sh_offset, sizeof(hdr));
                if (hdr.magic != CPOS_UDM_MAGIC || hdr.abi_version != CPOS_UDM_ABI_VERSION) return false;
                if (hdr.rule_count == 0 || hdr.rule_count > CPOS_UDM_MAX_RULES) return false;

                hdr.name[sizeof(hdr.name) - 1] = '\0';
                for (uint16_t r = 0; r < hdr.rule_count; ++r) {
                    hdr.rules[r].device_name[sizeof(hdr.rules[r].device_name) - 1] = '\0';
                }

                *out = hdr;
                return true;
            }
            return false;
        }

        int32_t score_udm_entry(const CposUdmHeader& meta, const Device& dev) {
            int32_t best = 0;
            uint16_t count = meta.rule_count;
            if (count > CPOS_UDM_MAX_RULES) count = CPOS_UDM_MAX_RULES;

            for (uint16_t i = 0; i < count; ++i) {
                CposUdmRule ur{};
                memcpy(&ur, &meta.rules[i], sizeof(ur));

                MatchRule mr{};
                mr.bus = static_cast<BusType>(ur.bus);
                mr.vendor_id = ur.vendor_id;
                mr.device_id = ur.device_id;
                mr.subsys_vendor_id = ur.subsys_vendor_id;
                mr.subsys_id = ur.subsys_id;
                mr.class_code = ur.class_code;
                mr.subclass = ur.subclass;
                mr.prog_if = ur.prog_if;
                mr.device_name = ur.device_name[0] ? ur.device_name : nullptr;
                mr.priority = ur.priority;

                int32_t s = kdm_score_rule(mr, dev);
                if (s > best) best = s;
            }
            return best;
        }
    }

    void kdm_init() {
        g_device_count = 0;
        g_driver_count = 0;
        g_devnode_count = 0;

        for (size_t i = 0; i < KDM_MAX_DEVICES; ++i) g_devices[i] = Device{};
        for (size_t i = 0; i < KDM_MAX_DRIVERS; ++i) g_drivers[i] = Driver{};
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
        d.udm_pid = 0;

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
                    base = 800; // Tier 2: Exact Vendor + Device ID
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

    // Ranked Fallback Queue binding (Pass 1: kernel drivers)
    void kdm_bind_all() {
        struct Candidate {
            size_t driver_idx;
            int32_t score;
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

    // Pass 2: dynamic UDM driver discovery and binding from VFS
    void kdm_bind_udm_drivers(const char* dir_path) {
        if (!dir_path) return;

        constexpr size_t MAX_UDM_SCAN = 32;
        auto* dir_entries = static_cast<vfs::DirEntry*>(kmalloc(MAX_UDM_SCAN * sizeof(vfs::DirEntry)));
        auto* catalog = static_cast<UdmCatalogEntry*>(kmalloc(MAX_UDM_SCAN * sizeof(UdmCatalogEntry)));
        if (!dir_entries || !catalog) {
            if (dir_entries) kfree(dir_entries);
            if (catalog) kfree(catalog);
            return;
        }

        size_t dir_count = 0;
        if (!vfs::list_dir(dir_path, dir_entries, MAX_UDM_SCAN, &dir_count)) {
            kprintf("KDM: UDM Pass-2 could not list '%s'\n", dir_path);
            kfree(dir_entries);
            kfree(catalog);
            return;
        }

        // 1. Scan directory and parse .cpos_drv metadata from each ELF
        size_t cat_count = 0;
        for (size_t i = 0; i < dir_count && cat_count < MAX_UDM_SCAN; ++i) {
            if (dir_entries[i].type != vfs::TYPE_FILE) continue;
            if (!ends_with_elf(dir_entries[i].name)) continue;

            UdmCatalogEntry& ent = catalog[cat_count];
            memset(&ent, 0, sizeof(ent));
            ent.spawned_pid = -1;

            size_t p = 0;
            for (size_t k = 0; dir_path[k] && p + 2 < sizeof(ent.path); ++k) {
                ent.path[p++] = dir_path[k];
            }
            if (p > 0 && ent.path[p - 1] != '/') ent.path[p++] = '/';
            for (size_t k = 0; dir_entries[i].name[k] && p + 1 < sizeof(ent.path); ++k) {
                ent.path[p++] = dir_entries[i].name[k];
            }
            ent.path[p] = '\0';

            vfs::FileInfo info{};
            if (!vfs::stat(ent.path, &info) || info.size == 0) continue;

            auto* buf = static_cast<uint8_t*>(kmalloc(info.size));
            if (!buf) continue;

            size_t got = 0;
            bool ok = vfs::read_file(ent.path, buf, info.size, &got);
            bool has_meta = (ok && got == info.size) && extract_udm_meta(buf, got, &ent.meta);
            kfree(buf);

            if (has_meta) {
                kprintf("KDM: discovered UDM driver '%s' (%s, %u rules)\n",
                        ent.meta.name, ent.path, (uint32_t)ent.meta.rule_count);
                cat_count++;
            }
        }

        // 2. Match unbound devices against discovered UDM drivers using ranked queue
        struct Candidate {
            size_t cat_idx;
            int32_t score;
        };
        Candidate queue[MAX_UDM_SCAN];

        for (size_t di = 0; di < g_device_count; ++di) {
            Device* dev = &g_devices[di];
            if (dev->bound) continue;

            size_t cand_count = 0;
            for (size_t ci = 0; ci < cat_count; ++ci) {
                int32_t score = score_udm_entry(catalog[ci].meta, *dev);
                if (score > 0) {
                    queue[cand_count++] = Candidate{ci, score};
                }
            }
            if (cand_count == 0) continue;

            for (size_t i = 1; i < cand_count; ++i) {
                Candidate key = queue[i];
                size_t j = i;
                while (j > 0 && queue[j - 1].score < key.score) {
                    queue[j] = queue[j - 1];
                    --j;
                }
                queue[j] = key;
            }

            for (size_t i = 0; i < cand_count; ++i) {
                UdmCatalogEntry& drv = catalog[queue[i].cat_idx];
                int pid = drv.spawned_pid;
                if (pid < 0) {
                    pid = elf::spawn(drv.path);
                    if (pid >= 0) drv.spawned_pid = pid;
                }

                if (pid >= 0) {
                    dev->bound = true;
                    dev->state = DeviceState::BOUND;
                    dev->udm_pid = static_cast<uint32_t>(pid);
                    kprintf("KDM: Pass-2 bound '%s' to UDM '%s' (PID %d, score=%d)\n",
                            dev->name ? dev->name : "dev",
                            drv.meta.name[0] ? drv.meta.name : drv.path,
                            pid,
                            (int)queue[i].score);
                    break;
                }
            }
        }

        kfree(dir_entries);
        kfree(catalog);
    }

    void kdm_load_kernel_drivers(const char* dir_path) {
        if (!dir_path) return;

        constexpr size_t MAX_KDRV_SCAN = 32;
        auto* dir_entries = static_cast<vfs::DirEntry*>(kmalloc(MAX_KDRV_SCAN * sizeof(vfs::DirEntry)));
        if (!dir_entries) return;

        size_t dir_count = 0;
        if (!vfs::list_dir(dir_path, dir_entries, MAX_KDRV_SCAN, &dir_count)) {
            kprintf("KDM: could not list kernel drivers in '%s'\n", dir_path);
            kfree(dir_entries);
            return;
        }

        bool loaded_any = false;
        for (size_t i = 0; i < dir_count; ++i) {
            if (dir_entries[i].type != vfs::TYPE_FILE) continue;
            if (!ends_with_drv(dir_entries[i].name)) continue;

            char path[256];
            size_t p = 0;
            for (size_t k = 0; dir_path[k] && p + 2 < sizeof(path); ++k) {
                path[p++] = dir_path[k];
            }
            if (p > 0 && path[p - 1] != '/') path[p++] = '/';
            for (size_t k = 0; dir_entries[i].name[k] && p + 1 < sizeof(path); ++k) {
                path[p++] = dir_entries[i].name[k];
            }
            path[p] = '\0';

            vfs::FileInfo info{};
            if (!vfs::stat(path, &info) || info.size == 0) continue;

            auto* buf = static_cast<uint8_t*>(kmalloc(info.size));
            if (!buf) continue;

            size_t got = 0;
            bool ok = vfs::read_file(path, buf, info.size, &got);
            if (ok && got == info.size) {
                if (kdrv::load_image(buf, got, dir_entries[i].name)) {
                    loaded_any = true;
                }
            }
            kfree(buf);
        }

        kfree(dir_entries);
        if (loaded_any) {
            kdm_bind_all();
        }
    }

    void kdm_on_udm_exit(uint32_t pid) {
        if (pid == 0) return;

        for (size_t i = 0; i < g_device_count; ++i) {
            Device& dev = g_devices[i];
            if (!dev.bound || dev.udm_pid != pid) continue;

            if (dev.bus == BusType::PCI) {
                pci_scrub_device(dev.u.pci.bus, dev.u.pci.slot, dev.u.pci.func);
            }

            dev.bound = false;
            dev.bound_driver = nullptr;
            dev.driver_data = nullptr;
            dev.udm_pid = 0;
            dev.state = DeviceState::UNBOUND;

            kprintf("KDM: unbound '%s' from exited UDM PID %u\n",
                    dev.name ? dev.name : "dev", pid);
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
}