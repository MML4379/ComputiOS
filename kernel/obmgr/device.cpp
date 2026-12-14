#include <obmgr/device.hpp>
#include <obmgr/namespace.hpp>

namespace obmgr {
    namespace {
        void dev_on_close(ObjectHeader* obj) {
            auto* dev = static_cast<DeviceObject*>(obj);
            if (dev->ops && dev->ops->on_close) {
                dev->ops->on_close(dev);
            }
        }

        void dev_on_delete(ObjectHeader* obj) {
            auto* dev = static_cast<DeviceObject*>(obj);
            if (dev->ops && dev->ops->on_delete) {
                dev->ops->on_delete(dev);
            }
        }

        int64_t dev_on_read(ObjectHeader* obj, void* buf, size_t len, uint64_t offset) {
            auto* dev = static_cast<DeviceObject*>(obj);
            if (!dev->ops || !dev->ops->read) return -1;
            return dev->ops->read(dev, buf, len, offset);
        }

        int64_t dev_on_write(ObjectHeader* obj, const void* buf, size_t len, uint64_t offset) {
            auto* dev = static_cast<DeviceObject*>(obj);
            if (!dev->ops || !dev->ops->write) return -1;
            return dev->ops->write(dev, buf, len, offset);
        }

        int64_t dev_on_ioctl(ObjectHeader* obj, uint64_t req, uint64_t arg) {
            auto* dev = static_cast<DeviceObject*>(obj);
            if (!dev->ops || !dev->ops->ioctl) return -1;
            return dev->ops->ioctl(dev, req, arg);
        }

        const ObjectType g_device_type = {
            "Device",
            ObjectTag::Device,
            dev_on_close,
            dev_on_delete,
            dev_on_read,
            dev_on_write,
            dev_on_ioctl,
        };

        bool build_device_path(char out[128], const char* name) {
            if (!name || !name[0]) return false;

            size_t pos = 0;
            if (name[0] != '\\' && name[0] != '/') {
                const char* base = "\\Devices\\";
                for (size_t i = 0; base[i] && pos < 127; i++) {
                    out[pos++] = base[i];
                }
            }
            for (size_t i = 0; name[i] && pos < 127; i++) {
                out[pos++] = name[i];
            }
            out[pos] = '\0';
            return pos > 0;
        }

        void format_unit_name(char out[64], const char* prefix, uint32_t unit_id) {
            size_t pos = 0;
            if (prefix) {
                for (size_t i = 0; prefix[i] && pos < 52; i++) {
                    out[pos++] = prefix[i];
                }
            }

            char digits[12];
            int dlen = 0;
            if (unit_id == 0) {
                digits[dlen++] = '0';
            } else {
                while (unit_id > 0 && dlen < 11) {
                    digits[dlen++] = static_cast<char>('0' + (unit_id % 10));
                    unit_id /= 10;
                }
            }
            for (int i = dlen - 1; i >= 0 && pos < 63; i--) {
                out[pos++] = digits[i];
            }
            out[pos] = '\0';
        }
    }

    DeviceObject* ob_register_device(
        const char* name,
        DeviceClass dev_class,
        uint32_t unit_id,
        const DeviceOps* ops,
        void* driver_ctx,
        uint32_t flags
    ) {
        char path[128];
        if (!build_device_path(path, name)) return nullptr;

        auto* dev = new DeviceObject();
        if (!dev) return nullptr;

        ob_init_header(dev, &g_device_type, name, flags);
        dev->dev_class = dev_class;
        dev->unit_id = unit_id;
        dev->ops = ops;
        dev->driver_ctx = driver_ctx;

        if (!ob_insert(path, dev)) {
            ob_deref(dev);
            return nullptr;
        }

        // Namespace now holds the permanent reference (ref_count drops from 2 to 1)
        ob_deref(dev);
        return dev;
    }

    DeviceObject* ob_register_device_unit(
        const char* prefix,
        DeviceClass dev_class,
        uint32_t unit_id,
        const DeviceOps* ops,
        void* driver_ctx,
        uint32_t flags
    ) {
        char name[64];
        format_unit_name(name, prefix, unit_id);
        return ob_register_device(name, dev_class, unit_id, ops, driver_ctx, flags);
    }

    bool ob_unregister_device(const char* name) {
        char path[128];
        if (!build_device_path(path, name)) return false;
        return ob_remove(path);
    }
}