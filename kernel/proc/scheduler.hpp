#pragma once
#include <kernel/arch/x86_64/idt.hpp>
#include <kernel/libk/types.hpp>
#include <kernel/obmgr/handle_table.hpp>

namespace scheduler {
    static constexpr int MAX_FDS = 16;
    static constexpr uint32 CAP_DRIVER = 1u << 0;

    enum class State : uint8 {
        UNUSED = 0,
        READY,
        RUNNING,
        ZOMBIE,
        DEAD
    };

    struct FileDescriptor {
        bool used;
        uint32 flags;
        uint64 offset;
        char path[128];
    };

    struct Process {
        uint32 pid;
        uint32 parent_pid;
        uint32 caps;
        int64 exit_code;
        State state;
        uint64 cr3;
        uint64 kernel_stack_base;
        uint64 kernel_stack_top;
        uint64 saved_rsp;
        uint64 mmap_next;
        uint64 shm_next;
        FileDescriptor fds[MAX_FDS];
        obmgr::HandleTable handles;
        alignas(16) uint8 fx_area[512];
    };

    void init();
    int create_user_process(const void* code, size_t code_size);
    uint64 schedule(InterruptFrame* frame);
    int spawn_address_space(uint64 cr3, uint64 entry_rip, uint64 user_rsp);
    Process* current();
    void exit_current(int64 status = 0);
    int wait_pid(int pid, int64* out_status);
    void reap();
    void set_caps(int pid, uint32 caps);
}