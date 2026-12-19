#include <obmgr/handle_table.hpp>

namespace obmgr {
    void HandleTable::init() {
        entries = nullptr;
        capacity = 0;
        count = 0;
        lock.unlock();
    }

    bool HandleTable::grow_locked() {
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

    Handle HandleTable::alloc_locked(ObjectHeader* obj, uint32_t rights, uint32_t flags) {
        if (!obj) return INVALID_HANDLE;

        if (count >= capacity) {
            if (!grow_locked()) return INVALID_HANDLE;
        }

        for (uint32_t i = 0; i < capacity; i++) {
            if (entries[i].obj == nullptr) {
                ob_add_handle_ref(obj);
                entries[i].obj = obj;
                entries[i].rights = rights;
                entries[i].flags = flags;
                count++;
                return static_cast<Handle>(i + 1);
            }
        }

        return INVALID_HANDLE;
    }

    Handle HandleTable::alloc(ObjectHeader* obj, uint32_t rights, uint32_t flags) {
        ScopedIrqLock guard(lock);
        return alloc_locked(obj, rights, flags);
    }

    ObjectHeader* HandleTable::get(Handle h, uint32_t required_rights, ObjectTag expected_tag) const {
        if (h == INVALID_HANDLE) return nullptr;

        ScopedIrqLock guard(lock);
        if (!entries) return nullptr;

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
        if (src_handle == INVALID_HANDLE) return INVALID_HANDLE;

        if (&dst_table == this) {
            ScopedIrqLock guard(lock);
            if (!entries) return INVALID_HANDLE;

            uint32_t idx = src_handle - 1;
            if (idx >= capacity) return INVALID_HANDLE;

            const HandleEntry& ent = entries[idx];
            if (!ent.obj) return INVALID_HANDLE;
            if ((ent.rights & OB_RIGHT_DUP) == 0) return INVALID_HANDLE;

            ObjectHeader* obj = ent.obj;
            uint32_t granted_rights = ent.rights & desired_rights;
            uint32_t flags = ent.flags & ~HANDLE_FLAG_PROTECT_CLOSE;
            return dst_table.alloc_locked(obj, granted_rights, flags);
        }

        uint64_t rflags;
        bool self_first = reinterpret_cast<uintptr_t>(this) < reinterpret_cast<uintptr_t>(&dst_table);
        if (self_first) {
            rflags = lock.lock_irqsave();
            dst_table.lock.lock();
        } else {
            rflags = dst_table.lock.lock_irqsave();
            lock.lock();
        }

        Handle out = INVALID_HANDLE;
        if (entries) {
            uint32_t idx = src_handle - 1;
            if (idx < capacity) {
                const HandleEntry& ent = entries[idx];
                if (ent.obj && (ent.rights & OB_RIGHT_DUP) != 0) {
                    ObjectHeader* obj = ent.obj;
                    uint32_t granted_rights = ent.rights & desired_rights;
                    uint32_t flags = ent.flags & ~HANDLE_FLAG_PROTECT_CLOSE;
                    out = dst_table.alloc_locked(obj, granted_rights, flags);
                }
            }
        }

        if (self_first) {
            dst_table.lock.unlock();
            lock.unlock_irqrestore(rflags);
        } else {
            lock.unlock();
            dst_table.lock.unlock_irqrestore(rflags);
        }
        return out;
    }

    bool HandleTable::close(Handle h, bool force) {
        if (h == INVALID_HANDLE) return false;

        ObjectHeader* obj = nullptr;
        {
            ScopedIrqLock guard(lock);
            if (!entries) return false;

            uint32_t idx = h - 1;
            if (idx >= capacity) return false;

            HandleEntry& ent = entries[idx];
            if (!ent.obj) return false;
            if (!force && (ent.flags & HANDLE_FLAG_PROTECT_CLOSE)) return false;

            obj = ent.obj;
            ent.obj = nullptr;
            ent.rights = OB_RIGHT_NONE;
            ent.flags = HANDLE_FLAG_NONE;
            count--;
        }

        ob_release_handle_ref(obj);
        return true;
    }

    void HandleTable::close_all() {
        HandleEntry* old_entries = nullptr;
        uint32_t old_cap = 0;
        {
            ScopedIrqLock guard(lock);
            old_entries = entries;
            old_cap = capacity;
            entries = nullptr;
            capacity = 0;
            count = 0;
        }

        if (!old_entries) return;

        for (uint32_t i = 0; i < old_cap; i++) {
            if (old_entries[i].obj) {
                ob_release_handle_ref(old_entries[i].obj);
            }
        }

        operator delete(old_entries);
    }
}