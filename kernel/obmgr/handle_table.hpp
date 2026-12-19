#pragma once

#include <obmgr/object.hpp>
#include <libk/spinlock.hpp>

namespace obmgr {
    using Handle = uint32_t;
    constexpr Handle INVALID_HANDLE = 0;

    enum HandleFlags : uint32_t {
        HANDLE_FLAG_NONE = 0,
        HANDLE_FLAG_INHERIT = 1u << 0,
        HANDLE_FLAG_PROTECT_CLOSE = 1u << 1,
    };

    struct HandleEntry {
        ObjectHeader* obj;
        uint32_t rights;
        uint32_t flags;
    };

    struct HandleTable {
        static constexpr uint32_t INITIAL_CAPACITY = 32;
        static constexpr uint32_t MAX_CAPACITY = 1024;

        HandleEntry* entries;
        uint32_t capacity;
        uint32_t count;
        mutable Spinlock lock;

        void init();

        Handle alloc(ObjectHeader* obj, uint32_t rights = OB_RIGHT_ALL, uint32_t flags = HANDLE_FLAG_NONE);

        ObjectHeader* get(
            Handle h,
            uint32_t required_rights = OB_RIGHT_NONE,
            ObjectTag expected_tag = ObjectTag::Unknown
        ) const;

        template <typename T>
        T* get_as(Handle h, ObjectTag expected_tag, uint32_t required_rights = OB_RIGHT_NONE) const {
            return static_cast<T*>(get(h, required_rights, expected_tag));
        }

        Handle duplicate(Handle src_handle, HandleTable& dst_table, uint32_t desired_rights = OB_RIGHT_ALL) const;

        bool close(Handle h, bool force = false);

        void close_all();

        uint32_t active_count() const {
            ScopedIrqLock guard(lock);
            return count;
        }

    private:
        bool grow_locked();
        Handle alloc_locked(ObjectHeader* obj, uint32_t rights, uint32_t flags);
    };
}