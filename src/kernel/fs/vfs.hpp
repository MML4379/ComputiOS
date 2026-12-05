#pragma once
#include <libk/types.hpp>

namespace vfs {
    struct FileInfo {
        uint64 size;
        uint32 flags;
    };

    struct FsOps {
        bool (*stat)(void* ctx, const char* rel_path, FileInfo* out);
        bool (*read_file)(void* ctx, const char* rel_path, void* buf, size_t max_bytes, size_t* out_read);
        bool (*write_file)(void* ctx, const char* rel_path, const void* buf, size_t bytes);
    };

    void init();
    bool mount(const char* prefix, FsOps ops, void* ctx);

    bool stat(const char* path, FileInfo* out);
    bool read_file(const char* path, void* buf, size_t max_bytes, size_t* out_read = nullptr);
    bool write_file(const char* path, const void* buf, size_t bytes);
}