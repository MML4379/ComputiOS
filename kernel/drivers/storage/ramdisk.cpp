#include "ramdisk.hpp"
#include "block.hpp"
#include <libk/kprint.hpp>
#include <libk/memory.hpp>

namespace ramdisk {
    struct RamDisk {
        uint8_t* base;
        uint64_t size_bytes;
        uint64_t sector_count;
    };

    static RamDisk g_ramdisk{};

    static bool ramdisk_read(void* ctx, uint64_t lba, uint32_t count, void* buf) {
        auto* rd = reinterpret_cast<RamDisk*>(ctx);
        if (!rd || !rd->base || !buf || count == 0) return false;
        if (lba + count > rd->sector_count) return false;
        memcpy(buf, rd->base + lba * 512ULL, (size_t)count * 512ULL);
        return true;
    }

    static bool ramdisk_write(void* ctx, uint64_t lba, uint32_t count, const void* buf) {
        auto* rd = reinterpret_cast<RamDisk*>(ctx);
        if (!rd || !rd->base || !buf || count == 0) return false;
        if (lba + count > rd->sector_count) return false;
        memcpy(rd->base + lba * 512ULL, buf, (size_t)count * 512ULL);
        return true;
    }

    int32_t init(uint64_t phys_base, uint64_t size_bytes) {
        if (!phys_base || size_bytes < 4096) return -1;
        g_ramdisk.base = reinterpret_cast<uint8_t*>(phys_base);
        g_ramdisk.size_bytes = size_bytes;
        g_ramdisk.sector_count = size_bytes / 512ULL;

        blk::Ops ops{ ramdisk_read, ramdisk_write };
        int32_t id = blk::register_disk("RamDisk0", blk::Kind::RAM, 512, g_ramdisk.sector_count, ops, &g_ramdisk);
        if (id >= 0) {
            kprintf("RAMDISK: online at %x (%u MiB, disk %d)\n",
                    phys_base, (uint32_t)(size_bytes / (1024 * 1024)), id);
        }
        return id;
    }
}