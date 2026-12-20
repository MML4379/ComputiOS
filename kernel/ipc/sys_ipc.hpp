#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ipc {
    void set_compositor_pid(uint32_t pid);
    void on_process_exit(uint32_t pid);
    void register_port(const char* name, uint32_t owner_pid);
    void unregister_port(const char* name);
    uint64_t total_shm_bytes();
}