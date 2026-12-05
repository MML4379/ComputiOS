#pragma once

#include <libk/types.hpp>
#include <stdint.h>

using syscall_fn = int64(*)(uint64, uint64, uint64, uint64, uint64);

enum SYSCALL_NUMBER : uint64 {
    SYS_WRITE = 1,
    SYS_EXIT = 2,
    SYS_OPEN = 3,
    SYS_READ = 4,
    SYS_CLOSE = 5,
    SYS_SPAWN = 6,
    SYS_WAIT = 7,
    SYS_MAX
};

inline int64_t spawn(const char* path) {
    int64_t ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_SPAWN), "D"(path)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline int64_t wait(int64_t pid, int64_t* status = nullptr) {
    int64_t ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_WAIT), "D"(pid), "S"(status)
        : "rcx", "r11", "memory"
    );
    return ret;
}

extern "C" int64 syscall_dispatch(uint64 num, uint64 a, uint64 b, uint64 c, uint64 d, uint64 e);