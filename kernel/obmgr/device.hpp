#pragma once

#include <obmgr/object.hpp>

namespace obmgr {
    struct DeviceObject;

    enum class DeviceClass : uint16_t {
        Unknown = 0,
        Display = 1,
        Input = 2,
        Storage = 3,
        Serial = 4,
        Audio = 5,
    };

    struct DeviceOps {
        int64_t (*read)(DeviceObject* dev, void* buf, size_t len, uint64_t offset);
        int64_t (*write)(DeviceObject* dev, const void* buf, size_t len, uint64_t offset);
        int64_t (*ioctl)(DeviceObject* dev, uint64_t req, uint64_t arg);
        void (*on_close)(DeviceObject* dev);
        void (*on_delete)(DeviceObject* dev);
    };

    struct DeviceObject : ObjectHeader {
        DeviceClass dev_class;
        uint32_t unit_id;
        const DeviceOps* ops;
        void* driver_ctx;
    };

    // Registers a device under "\Devices\<name>" (or at an explicit absolute path).
    // The namespace owns the returned object's reference (ref_count = 1).
    DeviceObject* ob_register_device(
        const char* name,
        DeviceClass dev_class,
        uint32_t unit_id,
        const DeviceOps* ops,
        void* driver_ctx = nullptr,
        uint32_t flags = OB_FLAG_PERMANENT
    );

    // Formats "<prefix><unit_id>" (e.g. "Disk" + 0 -> "\Devices\Disk0") and registers it.
    DeviceObject* ob_register_device_unit(
        const char* prefix,
        DeviceClass dev_class,
        uint32_t unit_id,
        const DeviceOps* ops,
        void* driver_ctx = nullptr,
        uint32_t flags = OB_FLAG_PERMANENT
    );

    // Removes "\Devices\<name>" from the namespace and releases the namespace's reference.
    bool ob_unregister_device(const char* name);
}