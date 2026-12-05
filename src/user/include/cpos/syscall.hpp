#pragma once
#include <stdint.h>

namespace cpos::sys {
    constexpr uint64_t SYS_WRITE = 1;
    constexpr uint64_t SYS_EXIT  = 2;
    constexpr uint64_t SYS_OPEN  = 3;
    constexpr uint64_t SYS_READ  = 4;
    constexpr uint64_t SYS_CLOSE = 5;

    constexpr uint32_t O_READ   = 1u << 0;
    constexpr uint32_t O_WRITE  = 1u << 1;
    constexpr uint32_t O_CREATE = 1u << 2;
    constexpr uint32_t O_TRUNC  = 1u << 3;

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

    inline int64_t open(const char* path, uint32_t flags) {
        int64_t ret;
        asm volatile(
            "syscall"
            : "=a"(ret)
            : "a"(SYS_OPEN), "D"(path), "S"((uint64_t)flags)
            : "rcx", "r11", "memory"
        );
        return ret;
    }

    inline int64_t read(uint64_t fd, void* buf, uint64_t len) {
        int64_t ret;
        asm volatile(
            "syscall"
            : "=a"(ret)
            : "a"(SYS_READ), "D"(fd), "S"(buf), "d"(len)
            : "rcx", "r11", "memory"
        );
        return ret;
    }

    inline int64_t close(uint64_t fd) {
        int64_t ret;
        asm volatile(
            "syscall"
            : "=a"(ret)
            : "a"(SYS_CLOSE), "D"(fd)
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