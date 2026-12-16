#pragma once
#include <kernel/arch/x86_64/idt.hpp>
#include <stdint.h>
#include <stddef.h>
#include <kernel/obmgr/handle_table.hpp>

namespace scheduler {
    static constexpr int MAX_FDS = 16;
    static constexpr uint32_t CAP_DRIVER = 1u << 0;

    enum class State : uint8_t {
        UNUSED = 0,
        READY,
        RUNNING,
        ZOMBIE,
        DEAD
    };

    struct FileDescriptor {
        bool used;
        uint32_t flags;
        uint64_t offset;
        char path[128];
    };

    struct Process {
        uint32_t pid;
        uint32_t parent_pid;
        uint32_t caps;
        int64_t exit_code;
        State state;
        char name[32];
        uint64_t cr3;
        uint64_t kernel_stack_base;
        uint64_t kernel_stack_top;
        uint64_t saved_rsp;
        uint64_t mmap_next;
        uint64_t shm_next;
        FileDescriptor fds[MAX_FDS];
        obmgr::HandleTable handles;
        alignas(16) uint8_t fx_area[512];
    };

    void init();
    int create_user_process(const void* code, size_t code_size);
    uint64_t schedule(InterruptFrame* frame);
    int spawn_address_space(uint64_t cr3, uint64_t entry_rip, uint64_t user_rsp, const char* name = nullptr);
    Process* current();
    void exit_current(int64_t status = 0);
    int wait_pid(int pid, int64_t* out_status);
    void reap();
    void set_caps(int pid, uint32_t caps);
}