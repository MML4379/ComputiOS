#pragma once

#include <stdint.h>
#include <stddef.h>

namespace obmgr {
    struct ObjectHeader;

    enum ObjectFlags : uint32_t {
        OB_FLAG_NONE = 0,
        OB_FLAG_PERMANENT = 1u << 0, // Stays alive in namespace with 0 handles
        OB_FLAG_STATIC = 1u << 1 // Static/global storage, never free/delete on ref_count == 0
    };

    enum AccessRights : uint32_t {
        OB_RIGHT_NONE = 0,
        OB_RIGHT_READ = 1u << 0,
        OB_RIGHT_WRITE = 1u << 1,
        OB_RIGHT_EXEC = 1u << 2,
        OB_RIGHT_IOCTL = 1u << 3,
        OB_RIGHT_DUP = 1u << 4,
        OB_RIGHT_ALL = 0xFFFFFFFFu
    };

    enum class ObjectTag : uint16_t {
        Unknown = 0,
        Directory = 1,
        Device = 2,
        Section = 3,
        Port = 4,
        Process = 5,
        File = 6
    };

    struct ObjectType {
        const char* name;
        ObjectTag tag;
        void (*on_close)(ObjectHeader* obj);
        void (*on_delete)(ObjectHeader* obj);
        int64_t (*on_read)(ObjectHeader* obj, void* buf, size_t len, uint64_t offset);
        int64_t (*on_write)(ObjectHeader* obj, const void* buf, size_t len, uint64_t offset);
        int64_t (*on_ioctl)(ObjectHeader* obj, uint64_t req, uint64_t arg);
    };

    // Intrusive Base Header - every managed kernel object inherits from ObjectHeader
    struct ObjectHeader {
        const ObjectType* type;
        uint64_t ref_count;
        uint32_t handle_count;
        uint32_t flags;
        char name[64];
        ObjectHeader* parent; // Owning DirectoryObject (nullptr if unnamed/unlinked)
    };

    // Initializes an intrusive object header with ref_count = 1, handle_count = 0
    void ob_init_header(ObjectHeader* obj, const ObjectType* type, const char* name = nullptr, uint32_t flags = OB_FLAG_NONE);

    // Pointer referencing counting (kernel-side references)
    void ob_ref(ObjectHeader* obj);
    void ob_deref(ObjectHeader* obj);

    // Handle reference counting (called by per-process handle table)
    void ob_add_handle_ref(ObjectHeader* obj);
    void ob_release_handle_ref(ObjectHeader* obj);

    // Convenience type cast helper with tag check
    template <typename T>
    T* ob_cast(ObjectHeader* obj, ObjectTag expected_tag) {
        if (!obj || !obj->type || obj->type->tag != expected_tag) return nullptr;
        return static_cast<T*>(obj);
    }
}