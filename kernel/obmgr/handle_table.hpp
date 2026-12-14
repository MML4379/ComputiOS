#pragma once

#include <obmgr/object.hpp>

namespace obmgr {
    using Handle = uint32_t;
    constexpr Handle INVALID_HANDLE = 0;

    enum HandleFlags : uint32_t {
        HANDLE_FLAG_NONE = 0,
        HANDLE_FLAG_INHERIT = 1u << 0, // Inherited by child processes on spawn
        HANDLE_FLAG_PROTECT_CLOSE = 1u << 1, // Rejects userspace SYS_OB_CLOSE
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

        // Resets fields for a fresh process PCB (safe even if PCB is already zero-initialized)
        void init();

        // Allocates a 1-based handle for obj, taking a handle reference (ob_add_handle_ref).
        // Returns INVALID_HANDLE on failure.
        Handle alloc(ObjectHeader* obj, uint32_t rights = OB_RIGHT_ALL, uint32_t flags = HANDLE_FLAG_NONE);

        // Resolves a handle, validating required_rights and optional expected_tag.
        // Increments ref_count (ob_ref) before returning; caller MUST call ob_deref() when done.
        ObjectHeader* get(
            Handle h,
            uint32_t required_rights = OB_RIGHT_NONE,
            ObjectTag expected_tag = ObjectTag::Unknown
        ) const;

        // Typed convenience wrapper around get(). Caller MUST call ob_deref() on non-null result.
        template <typename T>
        T* get_as(Handle h, ObjectTag expected_tag, uint32_t required_rights = OB_RIGHT_NONE) const {
            return static_cast<T*>(get(h, required_rights, expected_tag));
        }

        // Duplicates a handle into dst_table (may be the same table).
        // Requires OB_RIGHT_DUP on the source handle; granted rights are intersected (no escalation).
        Handle duplicate(Handle src_handle, HandleTable& dst_table, uint32_t desired_rights = OB_RIGHT_ALL) const;

        // Closes a single handle and releases its handle reference.
        // Set force = true for kernel teardown to bypass HANDLE_FLAG_PROTECT_CLOSE.
        bool close(Handle h, bool force = false);

        // Closes every open handle and frees table storage (call on process exit).
        void close_all();

        uint32_t active_count() const { return count; }

    private:
        bool grow();
    };
}