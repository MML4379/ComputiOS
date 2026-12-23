#include "ahci.hpp"
#include "ahci_register.hpp"

#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <libk/spinlock.hpp>
#include <libk/string.hpp>
#include <mm/vmm.hpp>
#include <mm/memory_manager.hpp>
#include <drivers/kdm.hpp>
#include <drivers/storage/block.hpp>
#include <drivers/pci.hpp>

namespace ahci {
    static constexpr uint32_t SATA_SIG_ATA = 0x00000101;
    static constexpr uint32_t SATA_SIG_ATAPI = 0xEB140101;
    static constexpr uint32_t SATA_SIG_PM = 0x96690101;
    static constexpr uint32_t SATA_SIG_SEMB = 0xC33C0101;

    static constexpr uint32_t HBA_PxCMD_ST = 0x0001;
    static constexpr uint32_t HBA_PxCMD_FRE = 0x0010;
    static constexpr uint32_t HBA_PxCMD_FR = 0x4000;
    static constexpr uint32_t HBA_PxCMD_CR = 0x8000;
    static constexpr uint32_t HBA_PxIS_TFES = (1u << 30);

    static constexpr uint8_t ATA_DEV_BUSY = 0x80;
    static constexpr uint8_t ATA_DEV_DRQ = 0x08;
    static constexpr uint8_t ATA_CMD_READ_DMA_EX = 0x25;
    static constexpr uint8_t ATA_CMD_WRITE_DMA_EX = 0x35;
    static constexpr uint8_t FIS_TYPE_REG_H2D = 0x27;

    struct HBAPort {
        uint32_t clb;
        uint32_t clbu;
        uint32_t fb;
        uint32_t fbu;
        uint32_t is;
        uint32_t ie;
        uint32_t cmd;
        uint32_t rsv0;
        uint32_t tfd;
        uint32_t sig;
        uint32_t ssts;
        uint32_t sctl;
        uint32_t serr;
        uint32_t sact;
        uint32_t ci;
        uint32_t sntf;
        uint32_t fbs;
        uint32_t rsv1[11];
        uint32_t vendor[4];
    };

    struct HBARegs {
        uint32_t cap;
        uint32_t ghc;
        uint32_t is;
        uint32_t pi;
        uint32_t vs;
        uint32_t ccc_ctl;
        uint32_t ccc_pts;
        uint32_t em_loc;
        uint32_t em_ctl;
        uint32_t cap2;
        uint32_t bohc;
        uint8_t rsv[0xA0 - 0x2C];
        uint8_t vendor[0x100 - 0xA0];
        HBAPort ports[32];
    };

    struct HBACmdHeader {
        uint8_t cfl:5;
        uint8_t a:1;
        uint8_t w:1;
        uint8_t p:1;
        uint8_t r:1;
        uint8_t b:1;
        uint8_t c:1;
        uint8_t rsv0:1;
        uint8_t pmp:4;
        uint16_t prdtl;
        volatile uint32_t prdbc;
        uint32_t ctba;
        uint32_t ctbau;
        uint32_t rsv1[4];
    } __attribute__((packed));

    struct HBAPrdtEntry {
        uint32_t dba;
        uint32_t dbau;
        uint32_t rsv0;
        uint32_t dbc:22;
        uint32_t rsv1:9;
        uint32_t i:1;
    } __attribute__((packed));

    struct HBACmdTable {
        uint8_t cfis[64];
        uint8_t acmd[16];
        uint8_t rsv[48];
        HBAPrdtEntry prdt[1];
    } __attribute__((packed));

    struct FisRegH2D {
        uint8_t fis_type;
        uint8_t pmport:4;
        uint8_t rsv0:3;
        uint8_t c:1;
        uint8_t command;
        uint8_t featurel;
        uint8_t lba0;
        uint8_t lba1;
        uint8_t lba2;
        uint8_t device;
        uint8_t lba3;
        uint8_t lba4;
        uint8_t lba5;
        uint8_t featureh;
        uint8_t countl;
        uint8_t counth;
        uint8_t icc;
        uint8_t control;
        uint8_t rsv1[4];
    } __attribute__((packed));

    struct AhciDisk {
        Spinlock lock;
        volatile HBARegs* hba;
        volatile HBAPort* port;
        uint32_t port_no;
        uint64_t clb_phys;
        uint64_t fb_phys;
        uint64_t ctba_phys;
        uint64_t dma_buf_phys;
    };

    static constexpr int MAX_DISKS = 8;
    static AhciDisk* g_disks[MAX_DISKS] = {};
    static int g_disk_count = 0;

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

        disk->clb_phys = pmm::alloc_frame();
        disk->fb_phys = pmm::alloc_frame();
        disk->ctba_phys = pmm::alloc_frame();
        disk->dma_buf_phys = pmm::alloc_frame();
        if (!disk->clb_phys || !disk->fb_phys || !disk->ctba_phys || !disk->dma_buf_phys) {
            return false;
        }

        memset((void*)disk->clb_phys, 0, 4096);
        memset((void*)disk->fb_phys, 0, 4096);
        memset((void*)disk->ctba_phys, 0, 4096);
        memset((void*)disk->dma_buf_phys, 0, 4096);

        disk->port->clb = (uint32_t)(disk->clb_phys & 0xFFFFFFFF);
        disk->port->clbu = (uint32_t)(disk->clb_phys >> 32);
        disk->port->fb = (uint32_t)(disk->fb_phys & 0xFFFFFFFF);
        disk->port->fbu = (uint32_t)(disk->fb_phys >> 32);

        auto* cmd_hdr = reinterpret_cast<HBACmdHeader*>(disk->clb_phys);
        cmd_hdr[0].ctba = (uint32_t)(disk->ctba_phys & 0xFFFFFFFF);
        cmd_hdr[0].ctbau = (uint32_t)(disk->ctba_phys >> 32);

        disk->port->serr = 0xFFFFFFFF;
        disk->port->is = 0xFFFFFFFF;

        start_cmd(disk->port);
        return true;
    }

    static bool do_io(AhciDisk* disk, uint64_t lba, uint32_t count, void* buf, bool write) {
        if (!disk || !buf || count == 0) return false;

        ScopedIrqLock guard(disk->lock);
        volatile HBAPort* port = disk->port;
        uint8_t* ptr = reinterpret_cast<uint8_t*>(buf);

        while (count > 0) {
            uint32_t chunk = (count > 8) ? 8 : count;
            uint32_t bytes = chunk * 512;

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
            cmd_hdr[0].cfl = sizeof(FisRegH2D) / sizeof(uint32_t);
            cmd_hdr[0].w = write ? 1 : 0;
            cmd_hdr[0].prdtl = 1;
            cmd_hdr[0].prdbc = 0;

            auto* cmd_tbl = reinterpret_cast<HBACmdTable*>(disk->ctba_phys);
            memset(cmd_tbl, 0, sizeof(HBACmdTable));

            cmd_tbl->prdt[0].dba = (uint32_t)(disk->dma_buf_phys & 0xFFFFFFFF);
            cmd_tbl->prdt[0].dbau = (uint32_t)(disk->dma_buf_phys >> 32);
            cmd_tbl->prdt[0].dbc = bytes - 1;
            cmd_tbl->prdt[0].i = 1;

            auto* fis = reinterpret_cast<FisRegH2D*>(&cmd_tbl->cfis);
            fis->fis_type = FIS_TYPE_REG_H2D;
            fis->c = 1;
            fis->command = write ? ATA_CMD_WRITE_DMA_EX : ATA_CMD_READ_DMA_EX;
            fis->device = 1 << 6;

            fis->lba0 = (uint8_t)(lba & 0xFF);
            fis->lba1 = (uint8_t)((lba >> 8) & 0xFF);
            fis->lba2 = (uint8_t)((lba >> 16) & 0xFF);
            fis->lba3 = (uint8_t)((lba >> 24) & 0xFF);
            fis->lba4 = (uint8_t)((lba >> 32) & 0xFF);
            fis->lba5 = (uint8_t)((lba >> 40) & 0xFF);

            fis->countl = (uint8_t)(chunk & 0xFF);
            fis->counth = (uint8_t)((chunk >> 8) & 0xFF);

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

            lba += chunk;
            ptr += bytes;
            count -= chunk;
        }

        return true;
    }

    bool read_sectors(uint32_t disk_idx, uint64_t lba, uint32_t count, void* buf) {
        if (disk_idx >= (uint32_t)g_disk_count) return false;
        return do_io(g_disks[disk_idx], lba, count, buf, false);
    }

    bool write_sectors(uint32_t disk_idx, uint64_t lba, uint32_t count, const void* buf) {
        if (disk_idx >= (uint32_t)g_disk_count) return false;
        return do_io(g_disks[disk_idx], lba, count, const_cast<void*>(buf), true);
    }

    static bool ahci_blk_read(void* ctx, uint64_t lba, uint32_t count, void* buf) {
        return do_io(reinterpret_cast<AhciDisk*>(ctx), lba, count, buf, false);
    }

    static bool ahci_blk_write(void* ctx, uint64_t lba, uint32_t count, const void* buf) {
        return do_io(reinterpret_cast<AhciDisk*>(ctx), lba, count, const_cast<void*>(buf), true);
    }

    static int64_t ahci_read_devnode(void* ctx, void* buf, size_t bytes, uint64_t offset) {
        auto* disk = reinterpret_cast<AhciDisk*>(ctx);
        if (!disk || !buf || bytes == 0) return 0;
        if ((offset & 511u) != 0 || (bytes & 511u) != 0) return -1;

        uint64_t lba = offset / 512u;
        uint32_t sectors = (uint32_t)(bytes / 512u);
        return do_io(disk, lba, sectors, buf, false) ? (int64_t)bytes : -1;
    }

    static int64_t ahci_write_devnode(void* ctx, const void* buf, size_t bytes, uint64_t offset) {
        auto* disk = reinterpret_cast<AhciDisk*>(ctx);
        if (!disk || !buf || bytes == 0) return 0;
        if ((offset & 511u) != 0 || (bytes & 511u) != 0) return -1;

        uint64_t lba = offset / 512u;
        uint32_t sectors = (uint32_t)(bytes / 512u);
        return do_io(disk, lba, sectors, const_cast<void*>(buf), true) ? (int64_t)bytes : -1;
    }

    static const kdm::MatchRule g_ahci_rules[] = {
        kdm::make_pci_class(0x01, 0x06, 0x01, 10),
    };

    static bool ahci_probe(kdm::Device* dev);

    static kdm::Driver ahci_driver = {
        .name = "ahci",
        .bus = kdm::BusType::PCI,
        .probe = ahci_probe,
        .remove = nullptr,
        .rules = g_ahci_rules,
        .rule_count = 1,
        .match = nullptr,
        .priority = 0,
    };

    void register_driver() {
        kdm::kdm_register_driver(ahci_driver);
    }

    static bool ahci_probe(kdm::Device* dev) {
        kprintf("AHCI: probing PCI device (%x:%x:%x)\n",
                dev->u.pci.bus, dev->u.pci.slot, dev->u.pci.func);

        uint64_t abar_phys = dev->u.pci.bar[5] & ~0xFull;
        if (!abar_phys) {
            kprintf("AHCI: BAR5 missing\n");
            return false;
        }

        pci_enable_bus_master(dev->u.pci.bus, dev->u.pci.slot, dev->u.pci.func);

        auto hba = reinterpret_cast<volatile HBARegs*>(
            vmm::map_mmio(abar_phys, 8192)
        );
        if (!hba) {
            kprintf("AHCI: failed to map ABAR\n");
            return false;
        }

        hba->ghc |= (1u << 31);
        dev->driver_data = (void*)hba;

        uint32_t pi = hba->pi;
        kprintf("AHCI: ports implemented mask = %x\n", pi);

        static char g_disk_names[MAX_DISKS][16] = {};

        for (int i = 0; i < 32; i++) {
            if (!(pi & (1u << i))) continue;

            volatile HBAPort* port = &hba->ports[i];
            uint32_t ssts = port->ssts;
            uint8_t det = ssts & 0x0F;
            uint8_t ipm = (ssts >> 8) & 0x0F;

            if (det != 3 || ipm != 1) continue;

            if (port->sig == SATA_SIG_ATA && g_disk_count < MAX_DISKS) {
                kprintf("AHCI: SATA (ATA) device on port %d\n", i);

                auto* disk = new AhciDisk{};
                disk->hba = hba;
                disk->port = port;
                disk->port_no = (uint32_t)i;

                if (!rebase_port(disk)) {
                    kprintf("AHCI: failed to rebase port %d\n", i);
                    delete disk;
                    continue;
                }

                uint32_t disk_unit = (uint32_t)g_disk_count;
                g_disks[g_disk_count++] = disk;

                char* dname = g_disk_names[disk_unit];
                dname[0] = 'D'; dname[1] = 'i'; dname[2] = 's'; dname[3] = 'k';
                if (disk_unit < 10) {
                    dname[4] = (char)('0' + disk_unit);
                    dname[5] = '\0';
                } else {
                    dname[4] = (char)('0' + (disk_unit / 10));
                    dname[5] = (char)('0' + (disk_unit % 10));
                    dname[6] = '\0';
                }

                kdm::DevNode node{};
                node.name = dname;
                node.type = kdm::DevType::BLOCK;
                node.unit_id = disk_unit;
                node.ctx = disk;
                node.ops.read = ahci_read_devnode;
                node.ops.write = ahci_write_devnode;
                kdm::kdm_publish_devnode(node);
                blk::Ops bops{ ahci_blk_read, ahci_blk_write };
                blk::register_disk(dname, blk::Kind::AHCI, 512, 0, bops, disk);
            }
        }

        return true;
    }
}