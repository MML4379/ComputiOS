#include "ahci.hpp"
#include "ahci_register.hpp"

#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <libk/string.hpp>
#include <mm/vmm.hpp>
#include <mm/memory_manager.hpp>
#include <drivers/kdm.hpp>

namespace ahci {

    static constexpr uint32 SATA_SIG_ATA   = 0x00000101;
    static constexpr uint32 SATA_SIG_ATAPI = 0xEB140101;
    static constexpr uint32 SATA_SIG_PM    = 0x96690101;
    static constexpr uint32 SATA_SIG_SEMB  = 0xC33C0101;

    static constexpr uint32 HBA_PxCMD_ST   = 0x0001;
    static constexpr uint32 HBA_PxCMD_FRE  = 0x0010;
    static constexpr uint32 HBA_PxCMD_FR   = 0x4000;
    static constexpr uint32 HBA_PxCMD_CR   = 0x8000;
    static constexpr uint32 HBA_PxIS_TFES  = (1u << 30);

    static constexpr uint8  ATA_DEV_BUSY         = 0x80;
    static constexpr uint8  ATA_DEV_DRQ          = 0x08;
    static constexpr uint8  ATA_CMD_READ_DMA_EX  = 0x25;
    static constexpr uint8  ATA_CMD_WRITE_DMA_EX = 0x35;
    static constexpr uint8  FIS_TYPE_REG_H2D     = 0x27;

    struct HBAPort {
        uint32 clb;
        uint32 clbu;
        uint32 fb;
        uint32 fbu;
        uint32 is;
        uint32 ie;
        uint32 cmd;
        uint32 rsv0;
        uint32 tfd;
        uint32 sig;
        uint32 ssts;
        uint32 sctl;
        uint32 serr;
        uint32 sact;
        uint32 ci;
        uint32 sntf;
        uint32 fbs;
        uint32 rsv1[11];
        uint32 vendor[4];
    };

    struct HBARegs {
        uint32 cap;
        uint32 ghc;
        uint32 is;
        uint32 pi;
        uint32 vs;
        uint32 ccc_ctl;
        uint32 ccc_pts;
        uint32 em_loc;
        uint32 em_ctl;
        uint32 cap2;
        uint32 bohc;
        uint8  rsv[0xA0 - 0x2C];
        uint8  vendor[0x100 - 0xA0];
        HBAPort ports[32];
    };

    struct HBACmdHeader {
        uint8  cfl:5;
        uint8  a:1;
        uint8  w:1;
        uint8  p:1;
        uint8  r:1;
        uint8  b:1;
        uint8  c:1;
        uint8  rsv0:1;
        uint8  pmp:4;
        uint16 prdtl;
        volatile uint32 prdbc;
        uint32 ctba;
        uint32 ctbau;
        uint32 rsv1[4];
    } __attribute__((packed));

    struct HBAPrdtEntry {
        uint32 dba;
        uint32 dbau;
        uint32 rsv0;
        uint32 dbc:22;
        uint32 rsv1:9;
        uint32 i:1;
    } __attribute__((packed));

    struct HBACmdTable {
        uint8 cfis[64];
        uint8 acmd[16];
        uint8 rsv[48];
        HBAPrdtEntry prdt[1];
    } __attribute__((packed));

    struct FisRegH2D {
        uint8  fis_type;
        uint8  pmport:4;
        uint8  rsv0:3;
        uint8  c:1;
        uint8  command;
        uint8  featurel;
        uint8  lba0;
        uint8  lba1;
        uint8  lba2;
        uint8  device;
        uint8  lba3;
        uint8  lba4;
        uint8  lba5;
        uint8  featureh;
        uint8  countl;
        uint8  counth;
        uint8  icc;
        uint8  control;
        uint8  rsv1[4];
    } __attribute__((packed));

    struct AhciDisk {
        volatile HBARegs* hba;
        volatile HBAPort* port;
        uint32 port_no;
        uint64 clb_phys;
        uint64 fb_phys;
        uint64 ctba_phys;
        uint64 dma_buf_phys; // 4 KiB (8-sector) bounce buffer
    };

    static constexpr int MAX_DISKS = 8;
    static AhciDisk* g_disks[MAX_DISKS] = {};
    static int       g_disk_count = 0;

    static void stop_cmd(volatile HBAPort* port) {
        port->cmd &= ~HBA_PxCMD_ST;
        port->cmd &= ~HBA_PxCMD_FRE;
        while ((port->cmd & HBA_PxCMD_FR) || (port->cmd & HBA_PxCMD_CR)) {
            asm volatile("pause");
        }
    }

    static void start_cmd(volatile HBAPort* port) {
        while (port->cmd & HBA_PxCMD_CR) {
            asm volatile("pause");
        }
        port->cmd |= HBA_PxCMD_FRE;
        port->cmd |= HBA_PxCMD_ST;
    }

    static bool rebase_port(AhciDisk* disk) {
        stop_cmd(disk->port);

        disk->clb_phys     = pmm::alloc_frame();
        disk->fb_phys      = pmm::alloc_frame();
        disk->ctba_phys    = pmm::alloc_frame();
        disk->dma_buf_phys = pmm::alloc_frame();
        if (!disk->clb_phys || !disk->fb_phys || !disk->ctba_phys || !disk->dma_buf_phys) {
            return false;
        }

        memset((void*)disk->clb_phys,     0, 4096);
        memset((void*)disk->fb_phys,      0, 4096);
        memset((void*)disk->ctba_phys,    0, 4096);
        memset((void*)disk->dma_buf_phys, 0, 4096);

        disk->port->clb  = (uint32)(disk->clb_phys & 0xFFFFFFFF);
        disk->port->clbu = (uint32)(disk->clb_phys >> 32);
        disk->port->fb   = (uint32)(disk->fb_phys & 0xFFFFFFFF);
        disk->port->fbu  = (uint32)(disk->fb_phys >> 32);

        // Wire slot 0's command header to our command table
        auto* cmd_hdr = reinterpret_cast<HBACmdHeader*>(disk->clb_phys);
        cmd_hdr[0].ctba  = (uint32)(disk->ctba_phys & 0xFFFFFFFF);
        cmd_hdr[0].ctbau = (uint32)(disk->ctba_phys >> 32);

        disk->port->serr = 0xFFFFFFFF;
        disk->port->is   = 0xFFFFFFFF;

        start_cmd(disk->port);
        return true;
    }

    static bool do_io(AhciDisk* disk, uint64 lba, uint32 count, void* buf, bool write) {
        if (!disk || !buf || count == 0) return false;

        volatile HBAPort* port = disk->port;
        uint8* ptr = reinterpret_cast<uint8*>(buf);

        while (count > 0) {
            uint32 chunk = (count > 8) ? 8 : count; // max 4 KiB per bounce transfer
            uint32 bytes = chunk * 512;

            if (write) {
                memcpy((void*)disk->dma_buf_phys, ptr, bytes);
            }

            port->is = 0xFFFFFFFF;

            int spin = 0;
            while ((port->tfd & (ATA_DEV_BUSY | ATA_DEV_DRQ)) && spin < 1000000) {
                spin++;
                asm volatile("pause");
            }
            if (spin == 1000000) {
                kprintf("AHCI: port %u hung before command\n", disk->port_no);
                return false;
            }

            auto* cmd_hdr = reinterpret_cast<HBACmdHeader*>(disk->clb_phys);
            cmd_hdr[0].cfl   = sizeof(FisRegH2D) / sizeof(uint32);
            cmd_hdr[0].w     = write ? 1 : 0;
            cmd_hdr[0].prdtl = 1;
            cmd_hdr[0].prdbc = 0;

            auto* cmd_tbl = reinterpret_cast<HBACmdTable*>(disk->ctba_phys);
            memset(cmd_tbl, 0, sizeof(HBACmdTable));

            cmd_tbl->prdt[0].dba  = (uint32)(disk->dma_buf_phys & 0xFFFFFFFF);
            cmd_tbl->prdt[0].dbau = (uint32)(disk->dma_buf_phys >> 32);
            cmd_tbl->prdt[0].dbc  = bytes - 1;
            cmd_tbl->prdt[0].i    = 1;

            auto* fis = reinterpret_cast<FisRegH2D*>(&cmd_tbl->cfis);
            fis->fis_type = FIS_TYPE_REG_H2D;
            fis->c        = 1;
            fis->command  = write ? ATA_CMD_WRITE_DMA_EX : ATA_CMD_READ_DMA_EX;
            fis->device   = 1 << 6; // LBA mode

            fis->lba0 = (uint8)(lba & 0xFF);
            fis->lba1 = (uint8)((lba >> 8) & 0xFF);
            fis->lba2 = (uint8)((lba >> 16) & 0xFF);
            fis->lba3 = (uint8)((lba >> 24) & 0xFF);
            fis->lba4 = (uint8)((lba >> 32) & 0xFF);
            fis->lba5 = (uint8)((lba >> 40) & 0xFF);

            fis->countl = (uint8)(chunk & 0xFF);
            fis->counth = (uint8)((chunk >> 8) & 0xFF);

            // Issue command on slot 0
            port->ci = 1u;

            while (true) {
                if ((port->ci & 1u) == 0) break;
                if (port->is & HBA_PxIS_TFES) {
                    kprintf("AHCI: I/O error (is=%x tfd=%x serr=%x)\n",
                            port->is, port->tfd, port->serr);
                    return false;
                }
                asm volatile("pause");
            }

            if (port->is & HBA_PxIS_TFES) {
                kprintf("AHCI: task file error after completion\n");
                return false;
            }

            if (!write) {
                memcpy(ptr, (void*)disk->dma_buf_phys, bytes);
            }

            lba   += chunk;
            ptr   += bytes;
            count -= chunk;
        }

        return true;
    }

    bool read_sectors(uint32 disk_idx, uint64 lba, uint32 count, void* buf) {
        if (disk_idx >= (uint32)g_disk_count) return false;
        return do_io(g_disks[disk_idx], lba, count, buf, false);
    }

    bool write_sectors(uint32 disk_idx, uint64 lba, uint32 count, const void* buf) {
        if (disk_idx >= (uint32)g_disk_count) return false;
        return do_io(g_disks[disk_idx], lba, count, const_cast<void*>(buf), true);
    }

    static int ahci_read_devnode(void* ctx, void* buf, size_t bytes) {
        auto* disk = reinterpret_cast<AhciDisk*>(ctx);
        uint32 sectors = (uint32)((bytes + 511) / 512);
        return do_io(disk, 0, sectors, buf, false) ? (int)bytes : -1;
    }

    static int ahci_write_devnode(void* ctx, const void* buf, size_t bytes) {
        auto* disk = reinterpret_cast<AhciDisk*>(ctx);
        uint32 sectors = (uint32)((bytes + 511) / 512);
        return do_io(disk, 0, sectors, const_cast<void*>(buf), true) ? (int)bytes : -1;
    }

    static bool ahci_probe(kdm::Device* dev);

    static kdm::Driver ahci_driver = {
        .name   = "ahci",
        .bus    = kdm::BusType::PCI,
        .probe  = ahci_probe,
        .remove = nullptr,
        .match  = [](const kdm::Device* d) {
            return kdm::pci_match_class(d, 0x01, 0x06, 0x01);
        },
    };

    void register_driver() {
        kdm::kdm_register_driver(ahci_driver);
    }

    static bool ahci_probe(kdm::Device* dev) {
        kprintf("AHCI: probing PCI device\n");

        uint64 abar_phys = dev->u.pci.bar[5] & ~0xFull;
        if (!abar_phys) {
            kprintf("AHCI: BAR5 missing\n");
            return false;
        }

        auto hba = reinterpret_cast<volatile HBARegs*>(
            vmm::map_mmio(abar_phys, 8192)
        );
        if (!hba) {
            kprintf("AHCI: failed to map ABAR\n");
            return false;
        }

        hba->ghc |= (1u << 31);
        dev->driver_data = (void*)hba;

        uint32 pi = hba->pi;
        kprintf("AHCI: ports implemented mask = %x\n", pi);

        for (int i = 0; i < 32; i++) {
            if (!(pi & (1u << i))) continue;

            volatile HBAPort* port = &hba->ports[i];
            uint32 ssts = port->ssts;
            uint8 det = ssts & 0x0F;
            uint8 ipm = (ssts >> 8) & 0x0F;

            if (det != 3 || ipm != 1) continue;

            if (port->sig == SATA_SIG_ATA && g_disk_count < MAX_DISKS) {
                kprintf("AHCI: SATA (ATA) device on port %d\n", i);

                auto* disk = new AhciDisk{};
                disk->hba     = hba;
                disk->port    = port;
                disk->port_no = (uint32)i;

                if (!rebase_port(disk)) {
                    kprintf("AHCI: failed to rebase port %d\n", i);
                    continue;
                }

                g_disks[g_disk_count++] = disk;

                kdm::DevNode node{};
                node.name      = "disk0";
                node.ctx       = disk;
                node.ops.read  = ahci_read_devnode;
                node.ops.write = ahci_write_devnode;
                kdm::kdm_publish_devnode(node);
            }
        }

        return true;
    }

} // namespace ahci