#include "sys_udm.hpp"
#include <arch/x86_64/apic.hpp>
#include <proc/scheduler.hpp>
#include <mm/memory_manager.hpp>
#include <mm/vmm.hpp>
#include <libk/memory.hpp>
#include <libk/kprint.hpp>

// Implemented in sys_ipc.cpp (see Step 4 below)
extern "C" void ipc_kernel_send(uint32 dst_pid, uint32 type, uint64 a0);

namespace {
    constexpr uint64 PAGE_PWT = 1ULL << 3;
    constexpr uint64 PAGE_PCD = 1ULL << 4;

    constexpr int MAX_IRQ_LINES = 48;
    constexpr int MAX_SERVICES  = 16;

    uint32 g_irq_owner[MAX_IRQ_LINES] = {};

    struct ServiceEntry {
        bool   used;
        uint32 pid;
        char   name[32];
    };
    ServiceEntry g_services[MAX_SERVICES] = {};

    inline uint8 pio_inb(uint16 p) { uint8 v;  asm volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
    inline uint16 pio_inw(uint16 p) { uint16 v; asm volatile("inw %1, %0" : "=a"(v) : "Nd"(p)); return v; }
    inline uint32 pio_inl(uint16 p) { uint32 v; asm volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }
    inline void pio_outb(uint16 p, uint8 v)  { asm volatile("outb %0, %1" :: "a"(v), "Nd"(p)); }
    inline void pio_outw(uint16 p, uint16 v) { asm volatile("outw %0, %1" :: "a"(v), "Nd"(p)); }
    inline void pio_outl(uint16 p, uint32 v) { asm volatile("outl %0, %1" :: "a"(v), "Nd"(p)); }

    inline uint32 pci_addr(uint8 bus, uint8 dev, uint8 func, uint8 off) {
        return (1u << 31) | ((uint32)bus << 16) | ((uint32)dev << 11) |
               ((uint32)func << 8) | (off & 0xFCu);
    }

    uint32 pci_read32(uint8 bus, uint8 dev, uint8 func, uint8 off) {
        pio_outl(0xCF8, pci_addr(bus, dev, func, off));
        return pio_inl(0xCFC);
    }

    void pci_write32(uint8 bus, uint8 dev, uint8 func, uint8 off, uint32 val) {
        pio_outl(0xCF8, pci_addr(bus, dev, func, off));
        pio_outl(0xCFC, val);
    }

    scheduler::Process* require_driver() {
        auto* p = scheduler::current();
        if (!p || (p->caps & scheduler::CAP_DRIVER) == 0) return nullptr;
        return p;
    }

    bool str_eq(const char* a, const char* b) {
        int i = 0;
        for (; i < 31 && a[i] && b[i]; i++) {
            if (a[i] != b[i]) return false;
        }
        return a[i] == b[i];
    }

    void route_udm_irq(uint8 irq, bool masked) {
        uint8 vec = (uint8)(32 + irq);
        if (irq < 16) {
            apic::route_irq(irq, vec, masked);
        } else {
            // High PCI GSIs: active low, level triggered
            apic::route_gsi(irq, vec, 0x0F, masked);
        }
    }
}

namespace udm {
    void on_irq(uint8 irq) {
        if (irq >= MAX_IRQ_LINES) return;
        uint32 pid = g_irq_owner[irq];
        if (!pid) return;

        // Mask line until Ring 3 driver clears hardware status & calls sys_irq_ctl(irq, 1)
        route_udm_irq(irq, true);
        ipc_kernel_send(pid, MSG_IRQ, irq);
    }
}

// Syscall 25: find PCI device by (class<<8 | subclass) or (device<<16 | vendor)
extern "C" int64 sys_pci_find(uint64 class_sub, uint64 vendor_dev, uint64 index, uint64, uint64) {
    if (!require_driver()) return -1;

    uint64 match_idx = 0;
    for (uint32 bus = 0; bus < 256; bus++) {
        for (uint8 dev = 0; dev < 32; dev++) {
            uint32 id0 = pci_read32((uint8)bus, dev, 0, 0x00);
            if ((id0 & 0xFFFFu) == 0xFFFFu) continue;

            uint32 hdr = pci_read32((uint8)bus, dev, 0, 0x0C);
            uint8 max_func = ((hdr >> 16) & 0x80u) ? 8 : 1;

            for (uint8 func = 0; func < max_func; func++) {
                uint32 vd = pci_read32((uint8)bus, dev, func, 0x00);
                if ((vd & 0xFFFFu) == 0xFFFFu) continue;

                bool ok = false;
                if (vendor_dev != 0) {
                    ok = (vd == (uint32)vendor_dev);
                } else {
                    uint32 cc = pci_read32((uint8)bus, dev, func, 0x08);
                    uint16 cs = (uint16)((cc >> 16) & 0xFFFFu);
                    ok = (cs == (uint16)class_sub);
                }

                if (ok) {
                    if (match_idx == index) {
                        return (int64)(((uint64)bus << 16) | ((uint64)dev << 8) | func);
                    }
                    match_idx++;
                }
            }
        }
    }
    return -1;
}

// Syscall 26: read/write PCI config space (size = 1, 2, or 4)
extern "C" int64 sys_pci_cfg(uint64 bdf, uint64 offset, uint64 size, uint64 is_write, uint64 val) {
    if (!require_driver()) return -1;
    if (offset >= 256 || (size != 1 && size != 2 && size != 4)) return -1;

    uint8 bus  = (uint8)((bdf >> 16) & 0xFF);
    uint8 dev  = (uint8)((bdf >> 8) & 0x1F);
    uint8 func = (uint8)(bdf & 0x07);
    uint8 off  = (uint8)offset;
    uint32 shift = (off & 3u) * 8u;
    uint32 mask  = (size == 1) ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);

    uint32 cur = pci_read32(bus, dev, func, off & ~3u);
    if (!is_write) {
        return (int64)((cur >> shift) & mask);
    }

    uint32 updated = (cur & ~(mask << shift)) | (((uint32)val & mask) << shift);
    pci_write32(bus, dev, func, off & ~3u, updated);
    return 0;
}

// Syscall 27: gated x86 port I/O (width = 1, 2, or 4)
extern "C" int64 sys_port_io(uint64 port, uint64 width, uint64 is_write, uint64 val, uint64) {
    if (!require_driver()) return -1;
    if (port > 0xFFFF) return -1;
    uint16 p = (uint16)port;

    if (!is_write) {
        if (width == 1) return pio_inb(p);
        if (width == 2) return pio_inw(p);
        if (width == 4) return pio_inl(p);
        return -1;
    } else {
        if (width == 1) { 
            pio_outb(p, (uint8)val); 
            return 0;
        }
        if (width == 2) {
            pio_outw(p, (uint16)val);
            return 0;
        }
        if (width == 4) {
            pio_outl(p, (uint32)val);
            return 0;
        }
        return -1;
    }
}

// Syscall 28: map physical MMIO region uncached into driver address space
extern "C" int64 sys_map_mmio(uint64 phys, uint64 size, uint64, uint64, uint64) {
    auto* p = require_driver();
    if (!p || size == 0 || size > (16ULL * 1024 * 1024)) return -1;

    uint64 offset    = phys & 0xFFFULL;
    uint64 phys_base = phys & ~0xFFFULL;
    uint64 pages     = (offset + size + 0xFFFULL) >> 12;

    uint64 vbase = p->mmap_next;
    p->mmap_next += pages * 4096ULL;

    uint64 flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER | PAGE_PWT | PAGE_PCD;
    for (uint64 i = 0; i < pages; i++) {
        uint64 va = vbase + i * 4096ULL;
        if (!vmm::map_page_in(p->cr3, va, phys_base + i * 4096ULL, flags)) return -1;
        asm volatile("invlpg (%0)" :: "r"(va) : "memory");
    }
    return (int64)(vbase + offset);
}

// Syscall 29: allocate a 4 KiB DMA page, returning user vaddr and writing phys to *out_phys
extern "C" int64 sys_alloc_dma(uint64 pages, uint64 out_phys_ptr, uint64, uint64, uint64) {
    auto* p = require_driver();
    if (!p || pages != 1 || !out_phys_ptr) return -1;

    uint64 phys = pmm::alloc_frame();
    if (!phys) return -1;
    memset((void*)phys, 0, 4096);

    uint64 va = p->mmap_next;
    p->mmap_next += 4096ULL;

    uint64 flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER | PAGE_PWT | PAGE_PCD;
    if (!vmm::map_page_in(p->cr3, va, phys, flags)) return -1;
    asm volatile("invlpg (%0)" :: "r"(va) : "memory");

    *reinterpret_cast<uint64*>(out_phys_ptr) = phys;
    return (int64)va;
}

// Syscall 30: action 0 = register & unmask, 1 = ack/unmask, 2 = unregister & mask
extern "C" int64 sys_irq_ctl(uint64 irq, uint64 action, uint64, uint64, uint64) {
    auto* p = require_driver();
    if (!p || irq >= MAX_IRQ_LINES || irq == 0 || irq == 1 || irq == 12) return -1;

    if (action == 0) {
        if (g_irq_owner[irq] != 0 && g_irq_owner[irq] != p->pid) return -1;
        g_irq_owner[irq] = p->pid;
        route_udm_irq((uint8)irq, false);
        kprintf("UDM: IRQ %d routed to PID %d\n", (uint32)irq, p->pid);
        return 0;
    } else if (action == 1) {
        if (g_irq_owner[irq] != p->pid) return -1;
        route_udm_irq((uint8)irq, false);
        return 0;
    } else if (action == 2) {
        if (g_irq_owner[irq] != p->pid) return -1;
        route_udm_irq((uint8)irq, true);
        g_irq_owner[irq] = 0;
        return 0;
    }
    return -1;
}

// Syscall 31: register named UDM service (for example, "audio")
extern "C" int64 sys_service_reg(uint64 name_ptr, uint64, uint64, uint64, uint64) {
    auto* p = require_driver();
    if (!p || !name_ptr) return -1;
    const char* name = reinterpret_cast<const char*>(name_ptr);

    for (int i = 0; i < MAX_SERVICES; i++) {
        if (g_services[i].used && str_eq(g_services[i].name, name)) {
            g_services[i].pid = p->pid;
            return 0;
        }
    }
    for (int i = 0; i < MAX_SERVICES; i++) {
        if (!g_services[i].used) {
            g_services[i].used = true;
            g_services[i].pid  = p->pid;
            int j = 0;
            for (; j < 31 && name[j]; j++) g_services[i].name[j] = name[j];
            g_services[i].name[j] = '\0';
            kprintf("UDM: service '%s' registered (PID %d)\n", g_services[i].name, p->pid);
            return 0;
        }
    }
    return -1;
}

// Syscall 32: look up service PID by name (callable by any Ring 3 app)
extern "C" int64 sys_service_find(uint64 name_ptr, uint64, uint64, uint64, uint64) {
    if (!name_ptr) return -1;
    const char* name = reinterpret_cast<const char*>(name_ptr);
    for (int i = 0; i < MAX_SERVICES; i++) {
        if (g_services[i].used && str_eq(g_services[i].name, name)) {
            return (int64)g_services[i].pid;
        }
    }
    return -1;
}