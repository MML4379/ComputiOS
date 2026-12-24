#include "block.hpp"
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <libk/spinlock.hpp>

namespace blk {
    struct DiskSlot {
        bool used;
        DiskInfo info;
        Ops ops;
        void* ctx;
    };

    static Spinlock g_blk_lock;
    static DiskSlot g_disks[MAX_DISKS];
    static uint32_t g_disk_count = 0;

    static const char* kind_name(Kind k) {
        switch (k) {
            case Kind::AHCI: return "AHCI";
            case Kind::USB: return "USB";
            case Kind::NVME: return "NVMe";
            case Kind::RAM: return "RAM";
        }
        return "DISK";
    }

    void init() {
        ScopedIrqLock guard(g_blk_lock);
        memset(g_disks, 0, sizeof(g_disks));
        g_disk_count = 0;
    }

    int32_t register_disk(const char* name, Kind kind, uint32_t sector_size, uint64_t sector_count, Ops ops, void* ctx) {
        if (!ops.read_sectors || sector_size == 0) return -1;

        ScopedIrqLock guard(g_blk_lock);
        uint32_t id = MAX_DISKS;
        for (uint32_t i = 0; i < g_disk_count; i++) {
            if (!g_disks[i].used) {
                id = i;
                break;
            }
        }
        if (id == MAX_DISKS) {
            if (g_disk_count >= MAX_DISKS) return -1;
            id = g_disk_count++;
        }

        DiskSlot& s = g_disks[id];
        s.used = true;
        s.info.id = id;
        s.info.kind = kind;
        s.info.sector_size = sector_size;
        s.info.sector_count = sector_count;
        memset(s.info.name, 0, sizeof(s.info.name));
        if (name) {
            for (size_t i = 0; i < sizeof(s.info.name) - 1 && name[i]; i++) {
                s.info.name[i] = name[i];
            }
        }
        s.ops = ops;
        s.ctx = ctx;

        kprintf("BLK: registered disk %u (%s, %s, %u B/sec)\n",
                id, s.info.name[0] ? s.info.name : "disk", kind_name(kind), sector_size);
        return (int32_t)id;
    }

    void unregister_disk(uint32_t disk_id) {
        ScopedIrqLock guard(g_blk_lock);
        if (disk_id >= g_disk_count || !g_disks[disk_id].used) return;
        kprintf("BLK: unregistered disk %u (%s)\n",
                disk_id, g_disks[disk_id].info.name[0] ? g_disks[disk_id].info.name : "disk");
        g_disks[disk_id].used = false;
        g_disks[disk_id].ops = {};
        g_disks[disk_id].ctx = nullptr;
    }

    uint32_t disk_count() {
        ScopedIrqLock guard(g_blk_lock);
        return g_disk_count;
    }

    bool get_info(uint32_t disk_id, DiskInfo* out) {
        if (!out) return false;
        ScopedIrqLock guard(g_blk_lock);
        if (disk_id >= g_disk_count || !g_disks[disk_id].used) return false;
        *out = g_disks[disk_id].info;
        return true;
    }

    bool read_sectors(uint32_t disk_id, uint64_t lba, uint32_t count, void* buf) {
        Ops ops{};
        void* ctx = nullptr;
        {
            ScopedIrqLock guard(g_blk_lock);
            if (disk_id >= g_disk_count || !g_disks[disk_id].used) return false;
            ops = g_disks[disk_id].ops;
            ctx = g_disks[disk_id].ctx;
        }
        if (!ops.read_sectors) return false;
        return ops.read_sectors(ctx, lba, count, buf);
    }

    bool write_sectors(uint32_t disk_id, uint64_t lba, uint32_t count, const void* buf) {
        Ops ops{};
        void* ctx = nullptr;
        {
            ScopedIrqLock guard(g_blk_lock);
            if (disk_id >= g_disk_count || !g_disks[disk_id].used) return false;
            ops = g_disks[disk_id].ops;
            ctx = g_disks[disk_id].ctx;
        }
        if (!ops.write_sectors) return false;
        return ops.write_sectors(ctx, lba, count, buf);
    }
}