#pragma once
#include <stdint.h>
#include <stddef.h>

namespace elf {
    int spawn_from_memory(const void* data, size_t size);
    int spawn(const char* vfs_path);
}