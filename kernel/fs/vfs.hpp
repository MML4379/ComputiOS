#pragma once
#include <stdint.h>
#include <stddef.h>

namespace vfs {
    static constexpr uint32_t TYPE_FILE = 1;
    static constexpr uint32_t TYPE_DIR = 2;
    static constexpr uint32_t INVALID_DISK_ID = 0xFFFFFFFFu;

    struct FileInfo {
        uint64_t size;
        uint32_t flags; // TYPE_FILE or TYPE_DIR
    };

    struct DirEntry {
        char name[248];
        uint64_t size;
        uint32_t type; // TYPE_FILE or TYPE_DIR
    };

    struct FsStats {
        uint64_t block_size;
        uint64_t total_blocks;
        uint64_t used_blocks;
        uint64_t free_blocks;
        uint64_t inode_count;
    };

    struct MountInfo {
        char prefix[16];
        uint32_t disk_id;
    };

    struct FsOps {
        bool (*stat)(void* ctx, const char* rel_path, FileInfo* out);
        bool (*read_file)(void* ctx, const char* rel_path, void* buf, size_t max_bytes, size_t* out_read);
        bool (*write_file)(void* ctx, const char* rel_path, const void* buf, size_t bytes);
        bool (*mkdir)(void* ctx, const char* rel_path);
        bool (*list_dir)(void* ctx, const char* rel_path, DirEntry* out, size_t max_entries, size_t* out_count);
        bool (*unlink)(void* ctx, const char* rel_path);
        bool (*statfs)(void* ctx, FsStats* out);
        void (*unmount)(void* ctx);
    };

    void init();
    bool mount(const char* prefix, FsOps ops, void* ctx, uint32_t disk_id = INVALID_DISK_ID, uint64_t disk_gen = 0);
    bool unmount(const char* prefix);
    bool unmount_disk(uint32_t disk_id, uint64_t disk_gen = 0);
    bool bind_mount_disk(const char* prefix, uint32_t disk_id, uint64_t disk_gen);

    bool is_mounted(const char* prefix);
    size_t list_mounts(MountInfo* out, size_t max_entries);

    bool automount_disk(uint32_t disk_id);
    void automount_all();
    void poll_hotplug();

    bool stat(const char* path, FileInfo* out);
    bool read_file(const char* path, void* buf, size_t max_bytes, size_t* out_read = nullptr);
    bool write_file(const char* path, const void* buf, size_t bytes);
    bool mkdir(const char* path);
    bool list_dir(const char* path, DirEntry* out, size_t max_entries, size_t* out_count);
    bool unlink(const char* path);
    bool statfs(const char* path, FsStats* out);
}