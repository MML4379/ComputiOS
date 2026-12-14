#pragma once

#include <libk/types.hpp>

using syscall_fn = int64(*)(uint64, uint64, uint64, uint64, uint64);

enum SYSCALL_NUMBER : uint64 {
    SYS_WRITE = 1,
    SYS_EXIT = 2,
    SYS_OPEN = 3,
    SYS_READ = 4,
    SYS_CLOSE = 5,
    SYS_SPAWN = 6,
    SYS_WAIT = 7,
    SYS_MKDIR = 8,
    SYS_READDIR = 9,
    SYS_UNLINK = 10,
    SYS_MMAP = 11,
    SYS_MUNMAP = 12,
    SYS_FB_INFO = 13,
    SYS_FB_MAP = 14,
    SYS_INPUT_POLL = 15,
    SYS_GET_TIME = 16,
    SYS_POWER = 17,
    SYS_SHM_CREATE = 18,
    SYS_SHM_MAP = 19,
    SYS_IPC_SEND = 20,
    SYS_IPC_RECV = 21,
    SYS_GETPID = 22,
    SYS_YIELD = 23,
    SYS_SYSINFO = 24,
    SYS_PCI_FIND = 25,
    SYS_PCI_CFG = 26,
    SYS_PORT_IO = 27,
    SYS_MAP_MMIO = 28,
    SYS_ALLOC_DMA = 29,
    SYS_IRQ_CTL = 30,
    SYS_SERVICE_REG = 31,
    SYS_SERVICE_FIND = 32,
    SYS_STATFS = 33,
    SYS_SET_TIME = 34,
    SYS_FB_SET_MODE = 35,
    SYS_OB_OPEN = 36,
    SYS_OB_CLOSE = 37,
    SYS_OB_READ = 38,
    SYS_OB_WRITE = 39,
    SYS_OB_IOCTL = 40,
    SYS_OB_LIST = 41,
    SYS_OB_STAT = 42,
    SYS_MAX
};

constexpr uint32 TYPE_FILE = 1;
constexpr uint32 TYPE_DIR = 2;

constexpr uint32 INPUT_NONE = 0;
constexpr uint32 INPUT_KEY = 1;
constexpr uint32 INPUT_MOUSE = 2;

constexpr uint32 KEY_LWIN = 0x15B;
constexpr uint32 KEY_RWIN = 0x15C;

constexpr uint32 PROT_READ = 1u << 0;
constexpr uint32 PROT_WRITE = 1u << 1;

struct DirEntry {
    char name[248];
    uint64 size;
    uint32 type;
};

struct FbInfo {
    uint32 width;
    uint32 height;
    uint32 pitch;
    uint32 bpp;
};

struct InputEvent {
    uint32 type;
    uint32 code;
    int32 dx;
    int32 dy;
    uint32 buttons;
};

struct RtcTime {
    uint16 year;
    uint8 month;
    uint8 day;
    uint8 hour;
    uint8 minute;
    uint8 second;
};

inline int64 fb_info(FbInfo* out) {
    int64 ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_FB_INFO), "D"(out) : "rcx", "r11", "memory");
    return ret;
}

inline uint32* fb_map() {
    int64 ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_FB_MAP) : "rcx", "r11", "memory");
    return (ret > 0) ? reinterpret_cast<uint32*>(ret) : nullptr;
}

inline int64 input_poll(InputEvent* out) {
    int64 ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_INPUT_POLL), "D"(out) : "rcx", "r11", "memory");
    return ret;
}

inline int64 get_time(RtcTime* out) {
    int64 ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_GET_TIME), "D"(out) : "rcx", "r11", "memory");
    return ret;
}

inline int64 power(uint64 cmd) {
    int64 ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_POWER), "D"(cmd) : "rcx", "r11", "memory");
    return ret;
}

inline int64 spawn(const char* path) {
    int64 ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_SPAWN), "D"(path)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline int64 wait(int64 pid, int64* status = nullptr) {
    int64 ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_WAIT), "D"(pid), "S"(status)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline int64 mkdir(const char* path) {
    int64 ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_MKDIR), "D"(path)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline int64 readdir(const char* path, DirEntry* out, uint64 max_entries) {
    int64 ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_READDIR), "D"(path), "S"(out), "d"(max_entries)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline int64 unlink(const char* path) {
    int64 ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_UNLINK), "D"(path)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline void* mmap(uint64 size, uint32 prot = PROT_READ | PROT_WRITE) {
    int64 ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_MMAP), "D"(size), "S"((uint64)prot)
        : "rcx", "r11", "memory"
    );
    return (ret > 0) ? reinterpret_cast<void*>(ret) : nullptr;
}

inline int64 munmap(void* addr, uint64 size) {
    int64 ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_MUNMAP), "D"(addr), "S"(size)
        : "rcx", "r11", "memory"
    );
    return ret;
}

extern "C" int64 syscall_dispatch(uint64 num, uint64 a, uint64 b, uint64 c, uint64 d, uint64 e);