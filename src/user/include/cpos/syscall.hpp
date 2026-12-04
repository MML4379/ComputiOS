#pragma once
#include <stdint.h>

namespace cpos::sys {
    constexpr uint64_t SYS_WRITE = 1;
    constexpr uint64_t SYS_EXIT = 2;

    inline int64_t write(uint64_t fd, const void* buf, uint64_t len) {
        int64_t ret;
        asm volatile(
            "syscall"
            : "=a"(ret)
            : "a"(SYS_WRITE), "D"(fd), "S"(buf), "d"(len)
            : "rcx", "r11", "memory"
        );
        return ret;
    }

    [[noreturn]] inline void exit(int64_t status = 0) {
        asm volatile(
            "syscall"
            :
            : "a"(SYS_EXIT), "D"(status)
            : "rcx", "r11", "memory"
        );
        for (;;) {}
    }
}