#pragma once
#include <kernel/arch/x86_64/idt.hpp>
#include <stdint.h>
#include <stddef.h>
#include <kernel/obmgr/handle_table.hpp>
#include <kernel/obmgr/process.hpp>

namespace scheduler {
    static constexpr int MAX_FDS = 16;
    static constexpr uint32_t CAP_DRIVER = 1u << 0;

    enum class State : uint8_t {
        UNUSED = 0,
        INIT,
        READY,
        RUNNING,
        SWITCHING,
        BLOCKED,
        DEAD,
        REAPING
    };

    struct FileDescriptor {
        bool used;
        uint32_t flags;
        uint64_t offset;
        char path[128];
    };

    struct ProcStatInfo {
        uint32_t pid;
        uint32_t parent_pid;
        uint32_t thread_count;
        uint32_t caps;
        uint32_t handle_count;
        uint8_t state;
        uint8_t _pad[3];
        uint64_t cpu_ticks;
        uint64_t mem_bytes;
        char name[32];
    };

    struct Process {
        uint32_t pid;
        uint32_t parent_pid;
        uint32_t caps;
        int64_t exit_code;
        State state;
        bool exiting;
        uint32_t live_threads;
        uint32_t thread_count;
        uint64_t cpu_ticks;
        char name[32];
        uint64_t cr3;
        uint64_t mmap_next;
        uint64_t shm_next;
        uint64_t thread_stack_next;
        obmgr::ProcessObject* ob_proc;
        FileDescriptor fds[MAX_FDS];
        obmgr::HandleTable handles;
    };

    struct alignas(16) Thread {
        uint32_t tid;
        uint32_t pid;
        Process* proc;
        obmgr::ThreadObject* ob_thread;
        State state;
        bool is_idle;
        int32_t running_cpu;
        int32_t wait_result;
        uint64_t wake_deadline_ms;
        int64_t exit_code;
        uint64_t kernel_stack_base;
        uint64_t kernel_stack_top;
        uint64_t saved_rsp;
        uint64_t user_stack_base;
        alignas(16) uint8_t fx_area[512];
    };

    void init();
    void init_ap();
    int create_user_process(const void* code, size_t code_size);
    uint64_t schedule(InterruptFrame* frame);
    int spawn_address_space(uint64_t cr3, uint64_t entry_rip, uint64_t user_rsp, const char* name = nullptr);

    int create_thread(uint64_t entry_rip, uint64_t arg0, uint64_t arg1, uint64_t user_rsp = 0);
    void exit_current_thread(int64_t status = 0);
    int join_thread(int tid, int64_t* out_status = nullptr);

    void block_current(uint64_t deadline_ms);
    void clear_current_deadline();
    bool wake_thread(Thread* t);
    bool has_timed_waiters();
    bool wake_expired_waiters(uint64_t now_ms);
    void yield_cpu_now();
    void kick_idle_cpu();

    Process* current();
    Thread* current_thread();
    uint32_t current_tid();

    int list_processes(ProcStatInfo* out, uint32_t max_procs);
    int kill_process(int pid, int64_t status = -9);

    void exit_current(int64_t status = 0);
    int wait_pid(int pid, int64_t* out_status);
    void reap();
    void set_caps(int pid, uint32_t caps);
}

extern "C" void scheduler_post_switch();