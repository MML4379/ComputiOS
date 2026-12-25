#include "kdrv_loader.hpp"
#include <arch/x86_64/apic.hpp>
#include <arch/x86_64/interrupt.hpp>
#include <drivers/input/ps2.hpp>
#include <drivers/kdm.hpp>
#include <drivers/pci.hpp>
#include <drivers/storage/block.hpp>
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <libk/spinlock.hpp>
#include <mm/heap.hpp>
#include <mm/memory_manager.hpp>
#include <mm/vmm.hpp>

namespace kdrv {
    namespace {
        constexpr uint64_t KDRV_VIRT_BASE = 0xFFFF'8050'0000'0000ULL;
        constexpr uint64_t KDRV_VIRT_LIMIT = 0xFFFF'8070'0000'0000ULL;
        constexpr uint64_t PAGE_SIZE = 4096;
        constexpr uint32_t MAX_LOADED_MODS = 64;
        constexpr uint32_t MAX_LOOP_HOOKS = 16;

        constexpr uint32_t PT_LOAD = 1;
        constexpr uint32_t PT_DYNAMIC = 2;
        constexpr int64_t DT_NULL = 0;
        constexpr int64_t DT_RELA = 7;
        constexpr int64_t DT_RELASZ = 8;
        constexpr int64_t DT_RELAENT = 9;
        constexpr uint32_t R_X86_64_NONE = 0;
        constexpr uint32_t R_X86_64_RELATIVE = 8;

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

        struct Elf64Phdr {
            uint32_t p_type;
            uint32_t p_flags;
            uint64_t p_offset;
            uint64_t p_vaddr;
            uint64_t p_paddr;
            uint64_t p_filesz;
            uint64_t p_memsz;
            uint64_t p_align;
        } __attribute__((packed));

        struct Elf64Dyn {
            int64_t d_tag;
            uint64_t d_val;
        } __attribute__((packed));

        struct Elf64Rela {
            uint64_t r_offset;
            uint64_t r_info;
            int64_t r_addend;
        } __attribute__((packed));

        struct LoadedModule {
            char name[32];
            uint64_t base_va;
            uint64_t size_bytes;
        };

        struct LoopHook {
            kapi::IrqCallback fn;
            void* ctx;
        };

        Spinlock g_loader_lock;
        uint64_t g_next_va = KDRV_VIRT_BASE;
        LoadedModule g_mods[MAX_LOADED_MODS];
        uint32_t g_mod_count = 0;

        LoopHook g_loop_hooks[MAX_LOOP_HOOKS];
        uint32_t g_loop_hook_count = 0;
        kapi::KernelApi g_api{};

        bool str_eq(const char* a, const char* b) {
            if (!a || !b) return false;
            while (*a && *b) {
                if (*a != *b) return false;
                ++a;
                ++b;
            }
            return *a == *b;
        }

        uint32_t calc_crc32(const uint8_t* data, size_t len) {
            uint32_t crc = 0xFFFFFFFFu;
            for (size_t i = 0; i < len; ++i) {
                crc ^= data[i];
                for (int b = 0; b < 8; ++b) {
                    crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
                }
            }
            return ~crc;
        }

        void unmap_and_free_pages(uint64_t base_va, uint64_t page_count) {
            for (uint64_t i = 0; i < page_count; ++i) {
                uint64_t va = base_va + i * PAGE_SIZE;
                uint64_t phys = vmm::translate(va);
                if (phys) {
                    vmm::unmap_page(va);
                    pmm::free_frame(phys & ~0xFFFULL);
                }
            }
        }
    }

    void init() {
        g_next_va = KDRV_VIRT_BASE;
        g_mod_count = 0;
        g_loop_hook_count = 0;
        memset(g_mods, 0, sizeof(g_mods));
        memset(g_loop_hooks, 0, sizeof(g_loop_hooks));

        g_api = {};
        g_api.abi_version = kapi::KDRV_ABI_VERSION;
        g_api.kputs = kputs;
        g_api.kprintf = kprintf;
        g_api.kmalloc = kmalloc;
        g_api.kfree = kfree;
        g_api.pmm_alloc_frame = pmm::alloc_frame;
        g_api.pmm_free_frame = pmm::free_frame;
        g_api.vmm_map_mmio = vmm::map_mmio;
        g_api.vmm_unmap_mmio = vmm::unmap_mmio;
        g_api.pci_read32 = pci_config_read32;
        g_api.pci_write32 = pci_config_write32;
        g_api.pci_read16 = pci_config_read16;
        g_api.pci_write16 = pci_config_write16;
        g_api.pci_read8 = pci_config_read8;
        g_api.pci_write8 = pci_config_write8;
        g_api.pci_read_bar = pci_read_bar;
        g_api.pci_enable_bus_master = pci_enable_bus_master;
        g_api.pci_set_intx_disable = pci_set_intx_disable;
        g_api.pci_enable_msi_or_msix = pci_enable_msi_or_msix;
        g_api.apic_lapic_id = apic::lapic_id;
        g_api.apic_uptime_ms = apic::uptime_ms;
        g_api.irq_alloc_msi_vector = irq_alloc_msi_vector;
        g_api.irq_register_poll_hook = irq_register_poll_hook;
        g_api.register_loop_hook = register_loop_hook;
        g_api.kdm_register_driver = kdm::kdm_register_driver;
        g_api.kdm_publish_devnode = kdm::kdm_publish_devnode;
        g_api.blk_register_disk = blk::register_disk;
        g_api.blk_unregister_disk = blk::unregister_disk;
        g_api.input_inject_kb_scancode = ps2::inject_kb_scancode;
        g_api.input_inject_kb_ext_scancode = ps2::inject_kb_ext_scancode;
        g_api.input_inject_mouse_packet = ps2::inject_mouse_packet;
    }

    const kapi::KernelApi* api() {
        return &g_api;
    }

    bool is_loaded(const char* name) {
        if (!name || !name[0]) return false;
        ScopedIrqLock guard(g_loader_lock);
        for (uint32_t i = 0; i < g_mod_count; ++i) {
            if (str_eq(g_mods[i].name, name)) return true;
        }
        return false;
    }

    void register_loop_hook(kapi::IrqCallback fn, void* ctx) {
        if (!fn) return;
        ScopedIrqLock guard(g_loader_lock);
        if (g_loop_hook_count < MAX_LOOP_HOOKS) {
            g_loop_hooks[g_loop_hook_count++] = { fn, ctx };
        }
    }

    void poll_loop_hooks() {
        uint32_t count = __atomic_load_n(&g_loop_hook_count, __ATOMIC_ACQUIRE);
        for (uint32_t i = 0; i < count; ++i) {
            if (g_loop_hooks[i].fn) {
                g_loop_hooks[i].fn(g_loop_hooks[i].ctx);
            }
        }
    }

    bool load_image(const void* data, size_t size, const char* label) {
        if (!data || size < sizeof(kapi::CposDrvHeader) + sizeof(Elf64Ehdr)) {
            kprintf("KDRV: image '%s' too small\n", label ? label : "(mem)");
            return false;
        }

        const auto* bytes = static_cast<const uint8_t*>(data);
        kapi::CposDrvHeader hdr{};
        memcpy(&hdr, bytes, sizeof(hdr));

        const char expected[8] = {'C','P','D','R','V','0','0','1'};
        for (int i = 0; i < 8; ++i) {
            if (hdr.magic[i] != expected[i]) {
                kprintf("KDRV: '%s' invalid magic (not a ComputiOS .drv)\n", label ? label : "(mem)");
                return false;
            }
        }
        if (hdr.abi_version != kapi::KDRV_ABI_VERSION) {
            kprintf("KDRV: '%s' ABI mismatch (got %u, want %u)\n",
                    label ? label : "(mem)", hdr.abi_version, kapi::KDRV_ABI_VERSION);
            return false;
        }
        if (hdr.payload_size == 0 || sizeof(hdr) + hdr.payload_size > size) {
            kprintf("KDRV: '%s' truncated payload\n", label ? label : "(mem)");
            return false;
        }

        hdr.name[sizeof(hdr.name) - 1] = '\0';
        const char* mod_name = hdr.name[0] ? hdr.name : (label ? label : "unnamed");
        if (is_loaded(mod_name)) {
            return true;
        }

        const uint8_t* elf = bytes + sizeof(hdr);
        uint32_t actual_crc = calc_crc32(elf, hdr.payload_size);
        if (actual_crc != hdr.payload_crc32) {
            kprintf("KDRV: '%s' CRC32 mismatch\n", mod_name);
            return false;
        }

        Elf64Ehdr ehdr{};
        memcpy(&ehdr, elf, sizeof(ehdr));
        if (ehdr.e_ident[0] != 0x7F || ehdr.e_ident[1] != 'E' ||
            ehdr.e_ident[2] != 'L' || ehdr.e_ident[3] != 'F' ||
            ehdr.e_ident[4] != 2 || ehdr.e_ident[5] != 1 ||
            ehdr.e_type != 3 || ehdr.e_machine != 62) {
            kprintf("KDRV: '%s' invalid ELF64 shared image\n", mod_name);
            return false;
        }
        if (ehdr.e_phnum == 0 || ehdr.e_phentsize < sizeof(Elf64Phdr)) return false;
        if (ehdr.e_phoff + (uint64_t)ehdr.e_phnum * ehdr.e_phentsize > hdr.payload_size) return false;

        uint64_t min_vaddr = ~0ULL;
        uint64_t max_vaddr = 0;
        bool has_dyn = false;
        uint64_t dyn_vaddr = 0;

        for (uint16_t i = 0; i < ehdr.e_phnum; ++i) {
            Elf64Phdr ph{};
            memcpy(&ph, elf + ehdr.e_phoff + (uint64_t)i * ehdr.e_phentsize, sizeof(ph));
            if (ph.p_type == PT_LOAD && ph.p_memsz > 0) {
                if (ph.p_filesz > ph.p_memsz || ph.p_offset + ph.p_filesz > hdr.payload_size) return false;
                if (ph.p_vaddr < min_vaddr) min_vaddr = ph.p_vaddr;
                if (ph.p_vaddr + ph.p_memsz > max_vaddr) max_vaddr = ph.p_vaddr + ph.p_memsz;
            } else if (ph.p_type == PT_DYNAMIC) {
                has_dyn = true;
                dyn_vaddr = ph.p_vaddr;
            }
        }

        if (min_vaddr >= max_vaddr) {
            kprintf("KDRV: '%s' has no PT_LOAD segments\n", mod_name);
            return false;
        }

        uint64_t aligned_min = min_vaddr & ~0xFFFULL;
        uint64_t aligned_max = (max_vaddr + 0xFFFULL) & ~0xFFFULL;
        uint64_t span_bytes = aligned_max - aligned_min;
        uint64_t page_count = span_bytes / PAGE_SIZE;

        uint64_t base_va = 0;
        {
            ScopedIrqLock guard(g_loader_lock);
            if (g_mod_count >= MAX_LOADED_MODS) return false;
            if (g_next_va + span_bytes + PAGE_SIZE > KDRV_VIRT_LIMIT) return false;
            base_va = g_next_va;
            g_next_va += span_bytes + PAGE_SIZE; // 4 KiB guard page
        }

        for (uint64_t i = 0; i < page_count; ++i) {
            uint64_t phys = pmm::alloc_frame();
            if (!phys) {
                unmap_and_free_pages(base_va, i);
                return false;
            }
            memset(reinterpret_cast<void*>(phys), 0, PAGE_SIZE);
            if (!vmm::map_page(base_va + i * PAGE_SIZE, phys, vmm::PAGE_PRESENT | vmm::PAGE_RW)) {
                pmm::free_frame(phys);
                unmap_and_free_pages(base_va, i);
                return false;
            }
        }

        uint64_t load_bias = base_va - aligned_min;

        for (uint16_t i = 0; i < ehdr.e_phnum; ++i) {
            Elf64Phdr ph{};
            memcpy(&ph, elf + ehdr.e_phoff + (uint64_t)i * ehdr.e_phentsize, sizeof(ph));
            if (ph.p_type == PT_LOAD && ph.p_filesz > 0) {
                memcpy(reinterpret_cast<void*>(load_bias + ph.p_vaddr), elf + ph.p_offset, ph.p_filesz);
            }
        }

        if (has_dyn) {
            uint64_t rela_va = 0;
            uint64_t rela_sz = 0;
            uint64_t rela_ent = sizeof(Elf64Rela);

            auto* dyn = reinterpret_cast<const Elf64Dyn*>(load_bias + dyn_vaddr);
            for (int k = 0; k < 256 && dyn[k].d_tag != DT_NULL; ++k) {
                if (dyn[k].d_tag == DT_RELA) rela_va = dyn[k].d_val;
                else if (dyn[k].d_tag == DT_RELASZ) rela_sz = dyn[k].d_val;
                else if (dyn[k].d_tag == DT_RELAENT && dyn[k].d_val >= sizeof(Elf64Rela)) rela_ent = dyn[k].d_val;
            }

            if (rela_va != 0 && rela_sz > 0) {
                uint64_t count = rela_sz / rela_ent;
                for (uint64_t i = 0; i < count; ++i) {
                    const auto* r = reinterpret_cast<const Elf64Rela*>(load_bias + rela_va + i * rela_ent);
                    uint32_t rtype = (uint32_t)(r->r_info & 0xFFFFFFFFu);
                    if (rtype == R_X86_64_NONE) continue;
                    if (rtype != R_X86_64_RELATIVE) {
                        kprintf("KDRV: '%s' unsupported relocation type %u\n", mod_name, rtype);
                        unmap_and_free_pages(base_va, page_count);
                        return false;
                    }
                    *reinterpret_cast<uint64_t*>(load_bias + r->r_offset) = load_bias + (uint64_t)r->r_addend;
                }
            }
        }

        auto entry = reinterpret_cast<kapi::DrvEntryFn>(load_bias + ehdr.e_entry);
        if (!entry(&g_api)) {
            kprintf("KDRV: '%s' drv_entry returned false\n", mod_name);
            unmap_and_free_pages(base_va, page_count);
            return false;
        }

        {
            ScopedIrqLock guard(g_loader_lock);
            LoadedModule& m = g_mods[g_mod_count++];
            memset(&m, 0, sizeof(m));
            for (size_t i = 0; i < sizeof(m.name) - 1 && mod_name[i]; ++i) {
                m.name[i] = mod_name[i];
            }
            m.base_va = base_va;
            m.size_bytes = span_bytes;
        }

        kprintf("KDRV: loaded '%s' at %x (%u KiB)\n", mod_name, base_va, (uint32_t)(span_bytes / 1024));
        return true;
    }

    uint32_t load_pack(uint64_t pack_phys, uint64_t pack_size) {
        if (!pack_phys || pack_size < sizeof(kapi::BootDrvPackHeader)) return 0;

        const auto* base = reinterpret_cast<const uint8_t*>(pack_phys);
        kapi::BootDrvPackHeader hdr{};
        memcpy(&hdr, base, sizeof(hdr));
        if (hdr.magic != kapi::BOOTDRV_PACK_MAGIC || hdr.version != kapi::BOOTDRV_PACK_VERSION) {
            kputs("KDRV: invalid BOOTDRV.PAK header");
            return 0;
        }

        uint64_t table_bytes = (uint64_t)hdr.count * sizeof(kapi::BootDrvPackEntry);
        if (sizeof(hdr) + table_bytes > pack_size) return 0;

        uint32_t loaded = 0;
        const auto* entries = reinterpret_cast<const kapi::BootDrvPackEntry*>(base + sizeof(hdr));
        for (uint32_t i = 0; i < hdr.count; ++i) {
            kapi::BootDrvPackEntry ent{};
            memcpy(&ent, &entries[i], sizeof(ent));
            ent.name[sizeof(ent.name) - 1] = '\0';
            if ((uint64_t)ent.offset + ent.size > pack_size) continue;
            if (load_image(base + ent.offset, ent.size, ent.name)) {
                loaded++;
            }
        }
        return loaded;
    }
}