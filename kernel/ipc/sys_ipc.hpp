#pragma once
#include <kernel/libk/types.hpp>

namespace ipc {
    void set_compositor_pid(uint32 pid);
    void on_process_exit(uint32 pid);
}