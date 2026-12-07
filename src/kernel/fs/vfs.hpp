#pragma once
#include <libk/types.hpp>

namespace vfs {
    static constexpr uint32 TYPE_FILE = 1;
    static constexpr uint32 TYPE_DIR  = 2;

    struct FileInfo {
        uint64 size;
        uint32 flags;// TYPE_FILE or TYPE_DIR
    };

    struct DirEntry {
        char name[248];
        uint64 size;
        uint32 type; // TYPE_FILE or TYPE_DIR
    };

    struct FsOps {
        bool (*stat)(void* ctx, const char* rel_path, FileInfo* out);
        bool (*read_file)(void* ctx, const char* rel_path, void* buf, size_t max_bytes, size_t* out_read);
        bool (*write_file)(void* ctx, const char* rel_path, const void* buf, size_t bytes);
        bool (*mkdir)(void* ctx, const char* rel_path);
        bool (*list_dir)(void* ctx, const char* rel_path, DirEntry* out, size_t max_entries, size_t* out_count);
        bool (*unlink)(void* ctx, const char* rel_path);
    };

    void init();
    bool mount(const char* prefix, FsOps ops, void* ctx);

    bool stat(const char* path, FileInfo* out);
    bool read_file(const char* path, void* buf, size_t max_bytes, size_t* out_read = nullptr);
    bool write_file(const char* path, const void* buf, size_t bytes);
    bool mkdir(const char* path);
    bool list_dir(const char* path, DirEntry* out, size_t max_entries, size_t* out_count);
    bool unlink(const char* path);
}