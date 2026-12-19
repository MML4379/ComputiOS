#include <stdint.h>
#include <stddef.h>
#include <obmgr/object.hpp>
#include <obmgr/namespace.hpp>
#include <obmgr/process.hpp>
#include <obmgr/wait.hpp>
#include <proc/scheduler.hpp>

namespace {
    constexpr uint64_t USER_ADDR_LIMIT = 0x0000800000000000ULL;

    struct ObDirEntry {
        char name[64];
        uint16_t tag;
        uint16_t _pad;
        uint32_t ref_count;
        uint32_t handle_count;
    };

    struct ObInfo {
        char name[64];
        char type_name[32];
        uint16_t tag;
        uint16_t _pad;
        uint32_t flags;
        uint32_t ref_count;
        uint32_t handle_count;
    };

    bool is_user_range(uint64_t addr, size_t len) {
        if (addr == 0 || addr >= USER_ADDR_LIMIT) return false;
        if (len > USER_ADDR_LIMIT - addr) return false;
        return true;
    }

    bool copy_user_str(char* dst, size_t dst_cap, uint64_t user_ptr) {
        if (!dst || dst_cap == 0 || !is_user_range(user_ptr, 1)) return false;
        const char* src = reinterpret_cast<const char*>(user_ptr);
        for (size_t i = 0; i < dst_cap; i++) {
            if (!is_user_range(user_ptr + i, 1)) return false;
            dst[i] = src[i];
            if (src[i] == '\0') return true;
        }
        dst[dst_cap - 1] = '\0';
        return false;
    }

    void copy_cstr(char* dst, size_t dst_cap, const char* src) {
        if (!dst || dst_cap == 0) return;
        if (!src) {
            dst[0] = '\0';
            return;
        }
        size_t i = 0;
        for (; i + 1 < dst_cap && src[i]; i++) {
            dst[i] = src[i];
        }
        dst[i] = '\0';
    }

    void format_display_name(char* dst, size_t dst_cap, const obmgr::ObjectHeader* obj) {
        if (!obj) {
            if (dst && dst_cap > 0) dst[0] = '\0';
            return;
        }

        copy_cstr(dst, dst_cap, obj->name);

        if (obj->type && obj->type->tag == obmgr::ObjectTag::Process) {
            const auto* proc_obj = static_cast<const obmgr::ProcessObject*>(obj);
            if (proc_obj->image_name[0] != '\0') {
                size_t pos = 0;
                while (pos < dst_cap && dst[pos] != '\0') {
                    pos++;
                }
                const char* prefix = " (";
                for (size_t i = 0; prefix[i] && pos + 1 < dst_cap; i++) {
                    dst[pos++] = prefix[i];
                }
                for (size_t i = 0; proc_obj->image_name[i] && pos + 2 < dst_cap; i++) {
                    dst[pos++] = proc_obj->image_name[i];
                }
                if (pos + 1 < dst_cap) {
                    dst[pos++] = ')';
                }
                dst[pos] = '\0';
            }
        }
    }
}

extern "C" int64_t sys_ob_open(uint64_t path_ptr, uint64_t rights, uint64_t, uint64_t, uint64_t) {
    char kpath[256];
    if (!copy_user_str(kpath, sizeof(kpath), path_ptr)) return -1;

    scheduler::Process* proc = scheduler::current();
    if (!proc) return -1;

    obmgr::ObjectHeader* obj = obmgr::ob_lookup(kpath);
    if (!obj) return -1;

    uint32_t granted = (rights == 0) ? obmgr::OB_RIGHT_READ : static_cast<uint32_t>(rights);
    obmgr::Handle h = proc->handles.alloc(obj, granted);

    obmgr::ob_deref(obj);
    return (h == obmgr::INVALID_HANDLE) ? -1 : static_cast<int64_t>(h);
}

extern "C" int64_t sys_ob_close(uint64_t handle, uint64_t, uint64_t, uint64_t, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc) return -1;
    return proc->handles.close(static_cast<obmgr::Handle>(handle)) ? 0 : -1;
}

extern "C" int64_t sys_ob_read(uint64_t handle, uint64_t buf_ptr, uint64_t len, uint64_t offset, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc) return -1;
    if (len > 0 && !is_user_range(buf_ptr, static_cast<size_t>(len))) return -1;

    obmgr::ObjectHeader* obj = proc->handles.get(
        static_cast<obmgr::Handle>(handle),
        obmgr::OB_RIGHT_READ
    );
    if (!obj) return -1;

    int64_t ret = -1;
    if (obj->type && obj->type->on_read) {
        ret = obj->type->on_read(obj, reinterpret_cast<void*>(buf_ptr), static_cast<size_t>(len), offset);
    }

    obmgr::ob_deref(obj);
    return ret;
}

extern "C" int64_t sys_ob_write(uint64_t handle, uint64_t buf_ptr, uint64_t len, uint64_t offset, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc) return -1;
    if (len > 0 && !is_user_range(buf_ptr, static_cast<size_t>(len))) return -1;

    obmgr::ObjectHeader* obj = proc->handles.get(
        static_cast<obmgr::Handle>(handle),
        obmgr::OB_RIGHT_WRITE
    );
    if (!obj) return -1;

    int64_t ret = -1;
    if (obj->type && obj->type->on_write) {
        ret = obj->type->on_write(obj, reinterpret_cast<const void*>(buf_ptr), static_cast<size_t>(len), offset);
    }

    obmgr::ob_deref(obj);
    return ret;
}

extern "C" int64_t sys_ob_ioctl(uint64_t handle, uint64_t req, uint64_t arg, uint64_t, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc) return -1;

    obmgr::ObjectHeader* obj = proc->handles.get(
        static_cast<obmgr::Handle>(handle),
        obmgr::OB_RIGHT_IOCTL
    );
    if (!obj) return -1;

    int64_t ret = -1;
    if (obj->type && obj->type->on_ioctl) {
        ret = obj->type->on_ioctl(obj, req, arg);
    }

    obmgr::ob_deref(obj);
    return ret;
}

extern "C" int64_t sys_ob_list(uint64_t handle, uint64_t out_ptr, uint64_t max_entries, uint64_t, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc || max_entries == 0) return -1;
    if (max_entries > 256) max_entries = 256;

    size_t total_bytes = static_cast<size_t>(max_entries) * sizeof(ObDirEntry);
    if (!is_user_range(out_ptr, total_bytes)) return -1;

    auto* dir = proc->handles.get_as<obmgr::DirectoryObject>(
        static_cast<obmgr::Handle>(handle),
        obmgr::ObjectTag::Directory,
        obmgr::OB_RIGHT_READ
    );
    if (!dir) return -1;

    auto* out = reinterpret_cast<ObDirEntry*>(out_ptr);
    uint64_t count = 0;
    for (obmgr::DirEntry* cur = dir->head; cur && count < max_entries; cur = cur->next) {
        if (!cur->obj) continue;
        ObDirEntry& dst = out[count];
        format_display_name(dst.name, sizeof(dst.name), cur->obj);
        dst.tag = cur->obj->type ? static_cast<uint16_t>(cur->obj->type->tag) : 0;
        dst._pad = 0;
        dst.ref_count = __atomic_load_n(&cur->obj->ref_count, __ATOMIC_RELAXED);
        dst.handle_count = __atomic_load_n(&cur->obj->handle_count, __ATOMIC_RELAXED);
        count++;
    }

    obmgr::ob_deref(dir);
    return static_cast<int64_t>(count);
}

extern "C" int64_t sys_ob_stat(uint64_t handle, uint64_t out_ptr, uint64_t, uint64_t, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc || !is_user_range(out_ptr, sizeof(ObInfo))) return -1;

    obmgr::ObjectHeader* obj = proc->handles.get(
        static_cast<obmgr::Handle>(handle),
        obmgr::OB_RIGHT_NONE
    );
    if (!obj) return -1;

    auto* out = reinterpret_cast<ObInfo*>(out_ptr);
    format_display_name(out->name, sizeof(out->name), obj);
    copy_cstr(out->type_name, sizeof(out->type_name), (obj->type && obj->type->name) ? obj->type->name : "Unknown");
    out->tag = obj->type ? static_cast<uint16_t>(obj->type->tag) : 0;
    out->_pad = 0;
    out->flags = obj->flags;
    out->ref_count = __atomic_load_n(&obj->ref_count, __ATOMIC_RELAXED);
    out->handle_count = __atomic_load_n(&obj->handle_count, __ATOMIC_RELAXED);

    obmgr::ob_deref(obj);
    return 0;
}

extern "C" int64_t sys_wait_one(uint64_t handle, uint64_t timeout_ms, uint64_t, uint64_t, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc) return obmgr::WAIT_ERROR;

    obmgr::ObjectHeader* obj = proc->handles.get(
        static_cast<obmgr::Handle>(handle),
        obmgr::OB_RIGHT_NONE
    );
    if (!obj) return obmgr::WAIT_ERROR;

    int64_t res = obmgr::wait_one(obj, timeout_ms);
    obmgr::ob_deref(obj);
    return res;
}

extern "C" int64_t sys_wait_any(uint64_t handles_ptr, uint64_t count, uint64_t timeout_ms, uint64_t, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc || count == 0 || count > obmgr::MAX_WAIT_OBJECTS) return obmgr::WAIT_ERROR;

    size_t bytes = static_cast<size_t>(count) * sizeof(uint32_t);
    if (!is_user_range(handles_ptr, bytes)) return obmgr::WAIT_ERROR;

    uint32_t handles[obmgr::MAX_WAIT_OBJECTS];
    const auto* user_handles = reinterpret_cast<const uint32_t*>(handles_ptr);
    for (uint64_t i = 0; i < count; i++) {
        handles[i] = user_handles[i];
    }

    obmgr::ObjectHeader* objs[obmgr::MAX_WAIT_OBJECTS];
    for (uint64_t i = 0; i < count; i++) {
        objs[i] = proc->handles.get(handles[i], obmgr::OB_RIGHT_NONE);
        if (!objs[i] || objs[i]->wait.type == obmgr::WaitType::None) {
            if (objs[i]) obmgr::ob_deref(objs[i]);
            for (uint64_t j = 0; j < i; j++) obmgr::ob_deref(objs[j]);
            return obmgr::WAIT_ERROR;
        }
    }

    int64_t res = obmgr::wait_any(objs, static_cast<uint32_t>(count), timeout_ms);
    for (uint64_t i = 0; i < count; i++) {
        obmgr::ob_deref(objs[i]);
    }
    return res;
}

extern "C" int64_t sys_event_create(uint64_t name_ptr, uint64_t manual_reset, uint64_t initial_state, uint64_t, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc) return -1;

    char name[64] = {};
    if (name_ptr != 0) {
        if (!copy_user_str(name, sizeof(name), name_ptr)) return -1;
    }

    obmgr::EventObject* ev = obmgr::ob_create_event(
        name[0] ? name : nullptr,
        manual_reset != 0,
        initial_state != 0
    );
    if (!ev) return -1;

    obmgr::Handle h = proc->handles.alloc(ev, obmgr::OB_RIGHT_ALL);
    obmgr::ob_deref(ev);
    return (h == obmgr::INVALID_HANDLE) ? -1 : static_cast<int64_t>(h);
}

extern "C" int64_t sys_event_set(uint64_t handle, uint64_t, uint64_t, uint64_t, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc) return -1;

    auto* ev = proc->handles.get_as<obmgr::EventObject>(
        static_cast<obmgr::Handle>(handle),
        obmgr::ObjectTag::Event,
        obmgr::OB_RIGHT_WRITE
    );
    if (!ev) return -1;

    obmgr::ob_signal(ev);
    obmgr::ob_deref(ev);
    return 0;
}

extern "C" int64_t sys_event_reset(uint64_t handle, uint64_t, uint64_t, uint64_t, uint64_t) {
    scheduler::Process* proc = scheduler::current();
    if (!proc) return -1;

    auto* ev = proc->handles.get_as<obmgr::EventObject>(
        static_cast<obmgr::Handle>(handle),
        obmgr::ObjectTag::Event,
        obmgr::OB_RIGHT_WRITE
    );
    if (!ev) return -1;

    obmgr::ob_reset(ev);
    obmgr::ob_deref(ev);
    return 0;
}