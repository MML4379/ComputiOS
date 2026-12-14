#include <obmgr/handle_table.hpp>

namespace obmgr {
    void HandleTable::init() {
        entries = nullptr;
        capacity = 0;
        count = 0;
    }

    bool HandleTable::grow() {
        uint32_t new_cap = (capacity == 0) ? INITIAL_CAPACITY : (capacity * 2);
        if (new_cap > MAX_CAPACITY) {
            if (capacity >= MAX_CAPACITY) return false;
            new_cap = MAX_CAPACITY;
        }

        auto* new_entries = static_cast<HandleEntry*>(operator new(sizeof(HandleEntry) * new_cap));
        if (!new_entries) return false;

        for (uint32_t i = 0; i < capacity; i++) {
            new_entries[i] = entries[i];
        }
        for (uint32_t i = capacity; i < new_cap; i++) {
            new_entries[i].obj = nullptr;
            new_entries[i].rights = OB_RIGHT_NONE;
            new_entries[i].flags = HANDLE_FLAG_NONE;
        }

        if (entries) {
            operator delete(entries);
        }

        entries = new_entries;
        capacity = new_cap;
        return true;
    }

    Handle HandleTable::alloc(ObjectHeader* obj, uint32_t rights, uint32_t flags) {
        if (!obj) return INVALID_HANDLE;

        if (count >= capacity) {
            if (!grow()) return INVALID_HANDLE;
        }

        for (uint32_t i = 0; i < capacity; i++) {
            if (entries[i].obj == nullptr) {
                ob_add_handle_ref(obj);
                entries[i].obj = obj;
                entries[i].rights = rights;
                entries[i].flags = flags;
                count++;
                return static_cast<Handle>(i + 1); // 1-based handles; 0 is INVALID_HANDLE
            }
        }

        return INVALID_HANDLE;
    }

    ObjectHeader* HandleTable::get(Handle h, uint32_t required_rights, ObjectTag expected_tag) const {
        if (h == INVALID_HANDLE || !entries) return nullptr;

        uint32_t idx = h - 1;
        if (idx >= capacity) return nullptr;

        const HandleEntry& ent = entries[idx];
        if (!ent.obj) return nullptr;
        if ((ent.rights & required_rights) != required_rights) return nullptr;
        if (expected_tag != ObjectTag::Unknown) {
            if (!ent.obj->type || ent.obj->type->tag != expected_tag) return nullptr;
        }

        ob_ref(ent.obj);
        return ent.obj;
    }

    Handle HandleTable::duplicate(Handle src_handle, HandleTable& dst_table, uint32_t desired_rights) const {
        if (src_handle == INVALID_HANDLE || !entries) return INVALID_HANDLE;

        uint32_t idx = src_handle - 1;
        if (idx >= capacity) return INVALID_HANDLE;

        const HandleEntry& ent = entries[idx];
        if (!ent.obj) return INVALID_HANDLE;
        if ((ent.rights & OB_RIGHT_DUP) == 0) return INVALID_HANDLE;

        // Snapshot fields before alloc() in case &dst_table == this and grow() reallocates entries
        ObjectHeader* obj = ent.obj;
        uint32_t granted_rights = ent.rights & desired_rights;
        uint32_t flags = ent.flags & ~HANDLE_FLAG_PROTECT_CLOSE;

        return dst_table.alloc(obj, granted_rights, flags);
    }

    bool HandleTable::close(Handle h, bool force) {
        if (h == INVALID_HANDLE || !entries) return false;

        uint32_t idx = h - 1;
        if (idx >= capacity) return false;

        HandleEntry& ent = entries[idx];
        if (!ent.obj) return false;
        if (!force && (ent.flags & HANDLE_FLAG_PROTECT_CLOSE)) return false;

        // Clear slot before releasing ref so re-entrant on_close hooks see consistent state
        ObjectHeader* obj = ent.obj;
        ent.obj = nullptr;
        ent.rights = OB_RIGHT_NONE;
        ent.flags = HANDLE_FLAG_NONE;
        count--;

        ob_release_handle_ref(obj);
        return true;
    }

    void HandleTable::close_all() {
        HandleEntry* old_entries = entries;
        uint32_t old_cap = capacity;

        entries = nullptr;
        capacity = 0;
        count = 0;

        if (!old_entries) return;

        for (uint32_t i = 0; i < old_cap; i++) {
            if (old_entries[i].obj) {
                ob_release_handle_ref(old_entries[i].obj);
            }
        }

        operator delete(old_entries);
    }
}