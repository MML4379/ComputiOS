#include <obmgr/namespace.hpp>

namespace obmgr {
    namespace {
        DirectoryObject* g_root = nullptr;

        bool is_sep(char c) {
            return c == '\\' || c == '/';
        }

        bool str_eq(const char* a, const char* b) {
            if (!a || !b) return false;
            size_t i = 0;
            while (a[i] && b[i]) {
                if (a[i] != b[i]) return false;
                i++;
            }
            return a[i] == b[i];
        }

        void copy_segment(char dst[64], const char* src, size_t len) {
            if (len > 63) len = 63;
            for (size_t i = 0; i < len; i++) dst[i] = src[i];
            dst[len] = '\0';
        }

        void dir_on_delete(ObjectHeader* obj) {
            auto* dir = static_cast<DirectoryObject*>(obj);
            DirEntry* cur = dir->head;
            while (cur) {
                DirEntry* next = cur->next;
                if (cur->obj) {
                    cur->obj->parent = nullptr;
                    ob_deref(cur->obj);
                }
                delete cur;
                cur = next;
            }
            dir->head = nullptr;
            dir->entry_count = 0;
        }

        const ObjectType g_dir_type = {
            "Directory",
            ObjectTag::Directory,
            nullptr,
            dir_on_delete,
            nullptr,
            nullptr,
            nullptr,
        };

        ObjectHeader* find_child(DirectoryObject* dir, const char* name) {
            if (!dir || !name) return nullptr;
            for (DirEntry* cur = dir->head; cur; cur = cur->next) {
                if (cur->obj && str_eq(cur->obj->name, name)) {
                    return cur->obj;
                }
            }
            return nullptr;
        }

        // Walks path up to the parent directory and extracts the final segment into out_leaf.
        // Returns nullptr if any intermediate directory does not exist or is not a DirectoryObject.
        DirectoryObject* resolve_parent(const char* path, char out_leaf[64]) {
            if (!g_root || !path || !is_sep(path[0])) return nullptr;

            const char* p = path;
            while (is_sep(*p)) p++;
            if (*p == '\0') return nullptr; // Path is root itself, no leaf

            DirectoryObject* cur = g_root;
            while (*p) {
                const char* start = p;
                while (*p && !is_sep(*p)) p++;
                size_t len = (size_t)(p - start);

                while (is_sep(*p)) p++;

                if (*p == '\0') {
                    if (len == 0 || len > 63) return nullptr;
                    copy_segment(out_leaf, start, len);
                    return cur;
                }

                char seg[64];
                if (len == 0 || len > 63) return nullptr;
                copy_segment(seg, start, len);

                ObjectHeader* next_obj = find_child(cur, seg);
                cur = ob_cast<DirectoryObject>(next_obj, ObjectTag::Directory);
                if (!cur) return nullptr;
            }
            return nullptr;
        }

        bool attach_child(DirectoryObject* parent, const char* leaf_name, ObjectHeader* obj) {
            if (!parent || !leaf_name || !leaf_name[0] || !obj) return false;
            if (find_child(parent, leaf_name) != nullptr) return false; // Duplicate name

            auto* ent = new DirEntry();
            if (!ent) return false;

            size_t i = 0;
            for (; i < 63 && leaf_name[i]; i++) obj->name[i] = leaf_name[i];
            obj->name[i] = '\0';

            ob_ref(obj);
            obj->parent = parent;
            ent->obj = obj;
            ent->next = parent->head;
            parent->head = ent;
            parent->entry_count++;
            return true;
        }
    }

    void ob_init_namespace() {
        if (g_root) return;

        g_root = new DirectoryObject();
        if (!g_root) return;

        ob_init_header(g_root, &g_dir_type, "\\", OB_FLAG_PERMANENT);
        g_root->head = nullptr;
        g_root->entry_count = 0;

        const char* defaults[4] = {
            "\\Devices",
            "\\Ports",
            "\\Sections",
            "\\Processes",
        };
        for (int i = 0; i < 4; i++) {
            DirectoryObject* d = ob_create_dir(defaults[i], OB_FLAG_PERMANENT);
            if (d) ob_deref(d); // Namespace holds the permanent reference
        }
    }

    DirectoryObject* ob_root_dir() {
        return g_root;
    }

    DirectoryObject* ob_create_dir(const char* path, uint32_t flags) {
        char leaf[64];
        DirectoryObject* parent = resolve_parent(path, leaf);
        if (!parent) return nullptr;

        auto* dir = new DirectoryObject();
        if (!dir) return nullptr;

        ob_init_header(dir, &g_dir_type, leaf, flags);
        dir->head = nullptr;
        dir->entry_count = 0;

        if (!attach_child(parent, leaf, dir)) {
            ob_deref(dir);
            return nullptr;
        }
        return dir; // Caller owns initial ref_count (1); namespace holds another (2)
    }

    bool ob_insert(const char* path, ObjectHeader* obj) {
        if (!obj) return false;
        char leaf[64];
        DirectoryObject* parent = resolve_parent(path, leaf);
        if (!parent) return false;
        return attach_child(parent, leaf, obj);
    }

    ObjectHeader* ob_lookup(const char* path) {
        if (!g_root || !path || !is_sep(path[0])) return nullptr;

        const char* p = path;
        while (is_sep(*p)) p++;
        if (*p == '\0') {
            ob_ref(g_root);
            return g_root;
        }

        char leaf[64];
        DirectoryObject* parent = resolve_parent(path, leaf);
        if (!parent) return nullptr;

        ObjectHeader* found = find_child(parent, leaf);
        if (found) ob_ref(found);
        return found;
    }

    bool ob_remove(const char* path) {
        char leaf[64];
        DirectoryObject* parent = resolve_parent(path, leaf);
        if (!parent) return false;

        DirEntry* prev = nullptr;
        for (DirEntry* cur = parent->head; cur; prev = cur, cur = cur->next) {
            if (cur->obj && str_eq(cur->obj->name, leaf)) {
                if (prev) prev->next = cur->next;
                else parent->head = cur->next;

                parent->entry_count--;
                ObjectHeader* obj = cur->obj;
                delete cur;

                obj->parent = nullptr;
                ob_deref(obj);
                return true;
            }
        }
        return false;
    }

    uint32_t ob_list_dir(DirectoryObject* dir, char out_names[][64], uint32_t max_entries) {
        if (!dir || !out_names || max_entries == 0) return 0;
        uint32_t count = 0;
        for (DirEntry* cur = dir->head; cur && count < max_entries; cur = cur->next) {
            if (!cur->obj) continue;
            size_t i = 0;
            for (; i < 63 && cur->obj->name[i]; i++) out_names[count][i] = cur->obj->name[i];
            out_names[count][i] = '\0';
            count++;
        }
        return count;
    }
}