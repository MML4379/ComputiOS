#include <obmgr/object.hpp>

namespace obmgr {
    namespace {
        void copy_name(char dst[64], const char* src) {
            if (!src) {
                dst[0] = '\0';
                return;
            }
            size_t i = 0;
            for (; i < 63 && src[i]; i++) {
                dst[i] = src[i];
            }
            dst[i] = '\0';
        }
    }

    void ob_init_header(ObjectHeader* obj, const ObjectType* type, const char* name, uint32_t flags) {
        if (!obj) return;
        obj->type = type;
        obj->ref_count = 1;
        obj->handle_count = 0;
        obj->flags = flags;
        obj->parent = nullptr;
        obj->wait = { WaitType::None, false, nullptr, nullptr };
        copy_name(obj->name, name);
    }

    void ob_ref(ObjectHeader* obj) {
        if (!obj) return;
        __atomic_add_fetch(&obj->ref_count, 1ULL, __ATOMIC_RELAXED);
    }

    void ob_deref(ObjectHeader* obj) {
        if (!obj) return;
        uint64_t remaining = __atomic_sub_fetch(&obj->ref_count, 1ULL, __ATOMIC_ACQ_REL);
        if (remaining == 0) {
            if (obj->type && obj->type->on_delete) {
                obj->type->on_delete(obj);
            }
            if ((obj->flags & OB_FLAG_STATIC) == 0) {
                operator delete(obj);
            }
        }
    }

    void ob_add_handle_ref(ObjectHeader* obj) {
        if (!obj) return;
        ob_ref(obj);
        __atomic_add_fetch(&obj->handle_count, 1u, __ATOMIC_RELAXED);
    }

    void ob_release_handle_ref(ObjectHeader* obj) {
        if (!obj) return;
        uint32_t remaining_handles = __atomic_sub_fetch(&obj->handle_count, 1u, __ATOMIC_ACQ_REL);
        if (remaining_handles == 0 && obj->type && obj->type->on_close) {
            obj->type->on_close(obj);
        }
        ob_deref(obj);
    }
}