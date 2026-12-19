#include <stdint.h>
#include <stddef.h>
#include <kernel/proc/elf.hpp>
#include <kernel/proc/scheduler.hpp>

namespace {
    constexpr uint64_t USER_ADDR_LIMIT = 0x0000800000000000ULL;

    bool copy_user_path(uint64_t uaddr, char* dst, size_t max_len) {
        if (uaddr == 0 || uaddr >= USER_ADDR_LIMIT || max_len < 2) return false;
        const char* src = reinterpret_cast<const char*>(uaddr);
        for (size_t i = 0; i < max_len - 1; i++) {
            if (uaddr + i >= USER_ADDR_LIMIT) return false;
            dst[i] = src[i];
            if (src[i] == '\0') return i > 0;
        }
        return false;
    }
}

extern "C" int64_t sys_spawn(uint64_t path_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    char path[128] = {};
    if (!copy_user_path(path_ptr, path, sizeof(path))) return -1;
    return elf::spawn(path);
}

extern "C" int64_t sys_wait(uint64_t pid, uint64_t status_ptr, uint64_t, uint64_t, uint64_t) {
    int64_t status = 0;
    int ret = scheduler::wait_pid((int)pid, &status);
    if (ret < 0) return -1;

    if (status_ptr != 0) {
        if (status_ptr >= USER_ADDR_LIMIT || status_ptr + sizeof(int64_t) > USER_ADDR_LIMIT) {
            return -1;
        }
        *reinterpret_cast<int64_t*>(status_ptr) = status;
    }

    return ret;
}

extern "C" int64_t sys_thread_create(uint64_t entry_rip, uint64_t arg0, uint64_t arg1, uint64_t user_rsp, uint64_t) {
    if (entry_rip == 0 || entry_rip >= USER_ADDR_LIMIT) return -1;
    if (user_rsp != 0 && (user_rsp < 0x1000 || user_rsp >= USER_ADDR_LIMIT)) return -1;
    return scheduler::create_thread(entry_rip, arg0, arg1, user_rsp);
}

extern "C" int64_t sys_thread_exit(uint64_t status, uint64_t, uint64_t, uint64_t, uint64_t) {
    scheduler::exit_current_thread((int64_t)status);
    return 0;
}

extern "C" int64_t sys_gettid(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    return (int64_t)scheduler::current_tid();
}

extern "C" int64_t sys_thread_join(uint64_t tid, uint64_t status_ptr, uint64_t, uint64_t, uint64_t) {
    int64_t status = 0;
    int ret = scheduler::join_thread((int)tid, &status);
    if (ret < 0) return -1;

    if (status_ptr != 0) {
        if (status_ptr >= USER_ADDR_LIMIT || status_ptr + sizeof(int64_t) > USER_ADDR_LIMIT) {
            return -1;
        }
        *reinterpret_cast<int64_t*>(status_ptr) = status;
    }

    return ret;
}