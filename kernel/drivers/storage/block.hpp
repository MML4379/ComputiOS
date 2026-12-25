#pragma once
#include <stdint.h>
#include <stddef.h>

namespace blk {
    enum class Kind : uint8_t {
        AHCI = 0,
        USB = 1,
        NVME = 2,
        RAM = 3
    };

    struct Ops {
        bool (*read_sectors)(void* ctx, uint64_t lba, uint32_t count, void* buf);
        bool (*write_sectors)(void* ctx, uint64_t lba, uint32_t count, const void* buf);
    };

    struct DiskInfo {
        uint32_t id;
        Kind kind;
        uint32_t sector_size;
        uint64_t sector_count;
        char name[32];
    };

    struct HotplugEvent {
        uint32_t disk_id;
        uint64_t generation;
        bool added;
    };

    constexpr uint32_t MAX_DISKS = 16;

    void init();
    int32_t register_disk(const char* name, Kind kind, uint32_t sector_size, uint64_t sector_count, Ops ops, void* ctx);
    void unregister_disk(uint32_t disk_id);

    uint32_t disk_count();
    bool get_info(uint32_t disk_id, DiskInfo* out);
    uint64_t get_generation(uint32_t disk_id);

    bool pop_hotplug_event(HotplugEvent* out);
    void clear_hotplug_events();

    bool read_sectors(uint32_t disk_id, uint64_t lba, uint32_t count, void* buf);
    bool write_sectors(uint32_t disk_id, uint64_t lba, uint32_t count, const void* buf);
}