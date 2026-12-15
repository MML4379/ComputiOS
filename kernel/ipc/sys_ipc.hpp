#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ipc {
    void set_compositor_pid(uint32_t pid);
    void on_process_exit(uint32_t pid);
}