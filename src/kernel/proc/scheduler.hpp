#pragma once
#include <kernel/arch/x86_64/idt.hpp>
#include <kernel/libk/types.hpp>

namespace scheduler {
    enum class State : uint8 {
        UNUSED = 0,
        READY,
        RUNNING,
        DEAD
    };

    struct Process {
        uint32 pid;
        State  state;
        uint64 cr3;
        uint64 kernel_stack_base;
        uint64 kernel_stack_top;
        uint64 saved_rsp;
    };

    void init();
    int create_user_process(const void* code, size_t code_size);
    uint64 schedule(InterruptFrame* frame);
    void exit_current();
}