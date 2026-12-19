#include "vfs.hpp"
#include <libk/kprint.hpp>
#include <libk/spinlock.hpp>

namespace vfs {
    static constexpr int MAX_MOUNTS = 8;

    struct Mount {
        bool used;
        const char* prefix;
        FsOps ops;
        void* ctx;
    };

    static Spinlock g_vfs_lock;
    static Mount g_mounts[MAX_MOUNTS];

    static size_t match_prefix(const char* path, const char* prefix) {
        size_t i = 0;
        while (prefix[i] != '\0') {
            if (path[i] != prefix[i]) return 0;
            i++;
        }
        return i;
    }

    static Mount* resolve_locked(const char* path, const char** out_rel) {
        if (!path) return nullptr;
        for (int i = 0; i < MAX_MOUNTS; i++) {
            if (!g_mounts[i].used) continue;
            size_t len = match_prefix(path, g_mounts[i].prefix);
            if (len > 0) {
                *out_rel = path + len;
                return &g_mounts[i];
            }
        }
        return nullptr;
    }

    void init() {
        ScopedIrqLock guard(g_vfs_lock);
        for (int i = 0; i < MAX_MOUNTS; i++) {
            g_mounts[i] = {};
        }
    }

    bool mount(const char* prefix, FsOps ops, void* ctx) {
        if (!prefix) return false;
        ScopedIrqLock guard(g_vfs_lock);
        for (int i = 0; i < MAX_MOUNTS; i++) {
            if (!g_mounts[i].used) {
                g_mounts[i] = { true, prefix, ops, ctx };
                kprintf("VFS: mounted '%s'\n", prefix);
                return true;
            }
        }
        return false;
    }

    bool stat(const char* path, FileInfo* out) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.stat) return false;
        return m->ops.stat(m->ctx, rel, out);
    }

    bool read_file(const char* path, void* buf, size_t max_bytes, size_t* out_read) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.read_file) return false;
        return m->ops.read_file(m->ctx, rel, buf, max_bytes, out_read);
    }

    bool write_file(const char* path, const void* buf, size_t bytes) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.write_file) return false;
        return m->ops.write_file(m->ctx, rel, buf, bytes);
    }

    bool mkdir(const char* path) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.mkdir) return false;
        return m->ops.mkdir(m->ctx, rel);
    }

    bool list_dir(const char* path, DirEntry* out, size_t max_entries, size_t* out_count) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.list_dir) return false;
        return m->ops.list_dir(m->ctx, rel, out, max_entries, out_count);
    }

    bool unlink(const char* path) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.unlink) return false;
        return m->ops.unlink(m->ctx, rel);
    }

    bool statfs(const char* path, FsStats* out) {
        if (!path || !out) return false;
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        auto* m = resolve_locked(path, &rel);
        if (!m || !m->ops.statfs) return false;
        return m->ops.statfs(m->ctx, out);
    }
}