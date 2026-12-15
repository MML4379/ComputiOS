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