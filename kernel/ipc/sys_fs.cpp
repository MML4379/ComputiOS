#include <stdint.h>
#include <stddef.h>
#include <kernel/libk/kprint.hpp>
#include <kernel/libk/memory.hpp>
#include <kernel/fs/vfs.hpp>
#include <kernel/mm/heap.hpp>
#include <kernel/proc/scheduler.hpp>

namespace {
    constexpr uint64_t USER_ADDR_LIMIT = 0x0000800000000000ULL;

    constexpr uint32_t O_READ   = 1u << 0;
    constexpr uint32_t O_WRITE  = 1u << 1;
    constexpr uint32_t O_CREATE = 1u << 2;
    constexpr uint32_t O_TRUNC  = 1u << 3;

    bool is_user_range(uint64_t addr, size_t len) {
        if (len == 0) return true;
        if (addr == 0 || addr >= USER_ADDR_LIMIT) return false;
        if (addr + len < addr || addr + len > USER_ADDR_LIMIT) return false;
        return true;
    }

    bool copy_user_path(uint64_t uaddr, char* dst, size_t max_len) {
        if (uaddr == 0 || uaddr >= USER_ADDR_LIMIT || max_len < 2) return false;
        const char* src = reinterpret_cast<const char*>(uaddr);
        for (size_t i = 0; i < max_len - 1; i++) {
            if (uaddr + i >= USER_ADDR_LIMIT) return false;
            dst[i] = src[i];
            if (src[i] == '\0') return i > 0;
        }
        return false; // path too long or missing null terminator
    }
}

extern "C" int64_t sys_open(uint64_t path_ptr, uint64_t flags, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc) return -1;

    char path[128] = {};
    if (!copy_user_path(path_ptr, path, sizeof(path))) return -1;

    // Reserve FDs 0, 1, 2 for stdin/stdout/stderr
    int fd = -1;
    for (int i = 3; i < scheduler::MAX_FDS; i++) {
        if (!proc->fds[i].used) {
            fd = i;
            break;
        }
    }
    if (fd < 0) return -1;

    vfs::FileInfo info{};
    bool exists = vfs::stat(path, &info);

    if (!exists) {
        if ((flags & O_CREATE) && (flags & O_WRITE)) {
            if (!vfs::write_file(path, nullptr, 0)) return -1;
        } else {
            return -1;
        }
    } else if ((flags & O_TRUNC) && (flags & O_WRITE)) {
        if (!vfs::write_file(path, nullptr, 0)) return -1;
    }

    auto& f = proc->fds[fd];
    f.used = true;
    f.flags = (uint32_t)flags;
    f.offset = 0;
    memcpy(f.path, path, sizeof(path));

    return fd;
}

extern "C" int64_t sys_read(uint64_t fd, uint64_t buf_ptr, uint64_t len, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || fd < 3 || fd >= scheduler::MAX_FDS) return -1;

    auto& f = proc->fds[fd];
    if (!f.used || !(f.flags & O_READ)) return -1;
    if (!is_user_range(buf_ptr, len)) return -1;
    if (len == 0) return 0;

    vfs::FileInfo info{};
    if (!vfs::stat(f.path, &info)) return -1;
    if (f.offset >= info.size) return 0; // EOF

    size_t avail = (size_t)(info.size - f.offset);
    size_t to_read = (len < avail) ? (size_t)len : avail;
    size_t need = (size_t)f.offset + to_read;

    uint8_t* tmp = (uint8_t*)kmalloc(need);
    if (!tmp) return -1;

    size_t got = 0;
    bool ok = vfs::read_file(f.path, tmp, need, &got);
    if (!ok || got < f.offset) {
        kfree(tmp);
        return -1;
    }

    size_t actual = got - (size_t)f.offset;
    if (actual > to_read) actual = to_read;

    memcpy(reinterpret_cast<void*>(buf_ptr), tmp + f.offset, actual);
    kfree(tmp);

    f.offset += actual;
    return (int64_t)actual;
}

extern "C" int64_t sys_write(uint64_t fd, uint64_t buf_ptr, uint64_t len, uint64_t, uint64_t) {
    if (!is_user_range(buf_ptr, len)) return -1;

    // stdout / stderr -> COM1
    if (fd == 1 || fd == 2) {
        const char* str = reinterpret_cast<const char*>(buf_ptr);
        for (uint64_t i = 0; i < len; i++) {
            kputc(str[i]);
        }
        return (int64_t)len;
    }

    auto* proc = scheduler::current();
    if (!proc || fd < 3 || fd >= scheduler::MAX_FDS) return -1;

    auto& f = proc->fds[fd];
    if (!f.used || !(f.flags & O_WRITE)) return -1;
    if (len == 0) return 0;

    vfs::FileInfo info{};
    size_t old_size = vfs::stat(f.path, &info) ? (size_t)info.size : 0;
    size_t end_pos  = (size_t)f.offset + (size_t)len;
    size_t new_size = (end_pos > old_size) ? end_pos : old_size;

    uint8_t* tmp = (uint8_t*)kmalloc(new_size);
    if (!tmp) return -1;
    memset(tmp, 0, new_size);

    if (old_size > 0) {
        if (!vfs::read_file(f.path, tmp, old_size, nullptr)) {
            kfree(tmp);
            return -1;
        }
    }

    memcpy(tmp + f.offset, reinterpret_cast<const void*>(buf_ptr), (size_t)len);
    bool ok = vfs::write_file(f.path, tmp, new_size);
    kfree(tmp);

    if (!ok) return -1;

    f.offset += len;
    return (int64_t)len;
}

extern "C" int64_t sys_close(uint64_t fd, uint64_t, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || fd < 3 || fd >= scheduler::MAX_FDS) return -1;
    if (!proc->fds[fd].used) return -1;

    proc->fds[fd] = {};
    return 0;
}

extern "C" int64_t sys_mkdir(uint64_t path_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    char path[256] = {};
    if (!copy_user_path(path_ptr, path, sizeof(path))) return -1;
    return vfs::mkdir(path) ? 0 : -1;
}

extern "C" int64_t sys_readdir(uint64_t path_ptr, uint64_t out_ptr, uint64_t max_entries, uint64_t, uint64_t) {
    char path[256] = {};
    if (!copy_user_path(path_ptr, path, sizeof(path))) return -1;
    if (max_entries == 0) return 0;
    if (max_entries > 256) max_entries = 256;

    size_t byte_len = (size_t)max_entries * sizeof(vfs::DirEntry);
    if (!is_user_range(out_ptr, byte_len)) return -1;

    auto* kbuf = (vfs::DirEntry*)kmalloc(byte_len);
    if (!kbuf) return -1;

    size_t count = 0;
    bool ok = vfs::list_dir(path, kbuf, (size_t)max_entries, &count);
    if (ok && count > 0) {
        memcpy(reinterpret_cast<void*>(out_ptr), kbuf, count * sizeof(vfs::DirEntry));
    }

    kfree(kbuf);
    return ok ? (int64_t)count : -1;
}

extern "C" int64_t sys_unlink(uint64_t path_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    char path[256] = {};
    if (!copy_user_path(path_ptr, path, sizeof(path))) return -1;
    return vfs::unlink(path) ? 0 : -1;
}

extern "C" int64_t sys_statfs(uint64_t path_ptr, uint64_t out_ptr, uint64_t, uint64_t, uint64_t) {
    char path[256] = {};
    if (!copy_user_path(path_ptr, path, sizeof(path))) return -1;
    if (!is_user_range(out_ptr, sizeof(vfs::FsStats))) return -1;

    vfs::FsStats st{};
    if (!vfs::statfs(path, &st)) return -1;

    memcpy(reinterpret_cast<void*>(out_ptr), &st, sizeof(vfs::FsStats));
    return 0;
}

extern "C" int64_t sys_lseek(uint64_t fd, uint64_t offset_u, uint64_t whence, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || fd < 3 || fd >= scheduler::MAX_FDS) return -1;

    auto& f = proc->fds[fd];
    if (!f.used) return -1;

    int64_t off = static_cast<int64_t>(offset_u);
    int64_t base = 0;

    if (whence == 0) { // SEEK_SET
        base = 0;
    } else if (whence == 1) { // SEEK_CUR
        base = static_cast<int64_t>(f.offset);
    } else if (whence == 2) { // SEEK_END
        vfs::FileInfo info{};
        if (!vfs::stat(f.path, &info)) return -1;
        base = static_cast<int64_t>(info.size);
    } else {
        return -1;
    }

    int64_t next = base + off;
    if (next < 0) return -1;

    f.offset = static_cast<uint64_t>(next);
    return next;
}

extern "C" int64_t sys_stat(uint64_t path_ptr, uint64_t out_ptr, uint64_t, uint64_t, uint64_t) {
    char path[256] = {};
    if (!copy_user_path(path_ptr, path, sizeof(path))) return -1;
    if (!is_user_range(out_ptr, sizeof(vfs::FileInfo))) return -1;

    vfs::FileInfo info{};
    if (!vfs::stat(path, &info)) return -1;

    memcpy(reinterpret_cast<void*>(out_ptr), &info, sizeof(vfs::FileInfo));
    return 0;
}