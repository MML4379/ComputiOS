#pragma once

#include <stdint.h>
#include <stddef.h>

using syscall_fn = int64_t(*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

enum SYSCALL_NUMBER : uint64_t {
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
    SYS_LSEEK = 43,
    SYS_STAT = 44,
    SYS_UPTIME_MS = 45,
    SYS_THREAD_CREATE = 46,
    SYS_THREAD_EXIT = 47,
    SYS_GETTID = 48,
    SYS_THREAD_JOIN = 49,
    SYS_WAIT_ONE = 50,
    SYS_WAIT_ANY = 51,
    SYS_EVENT_CREATE = 52,
    SYS_EVENT_SET = 53,
    SYS_EVENT_RESET = 54,
    SYS_IPC_PORT_CREATE = 55,
    SYS_IPC_PORT_SEND = 56,
    SYS_IPC_PORT_RECV = 57,
    SYS_IPC_INBOX_HANDLE = 58,
    SYS_CPU_STATS = 59,
    SYS_PROC_LIST = 60,
    SYS_KILL = 61,
    SYS_MEM_STATS = 62,
    SYS_CLIPBOARD_SET = 63,
    SYS_CLIPBOARD_GET = 64,
    SYS_SHM_UNMAP = 65,
    SYS_MAX
};

constexpr uint32_t TYPE_FILE = 1;
constexpr uint32_t TYPE_DIR = 2;

constexpr uint32_t INPUT_NONE = 0;
constexpr uint32_t INPUT_KEY = 1;
constexpr uint32_t INPUT_MOUSE = 2;

constexpr uint32_t KEY_LWIN = 0x15B;
constexpr uint32_t KEY_RWIN = 0x15C;

constexpr uint32_t PROT_READ = 1u << 0;
constexpr uint32_t PROT_WRITE = 1u << 1;

struct DirEntry {
    char name[248];
    uint64_t size;
    uint32_t type;
};

struct FbInfo {
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t bpp;
};

struct InputEvent {
    uint32_t type;
    uint32_t code;
    int32_t dx;
    int32_t dy;
    uint32_t buttons;
};

struct RtcTime {
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
};

inline int64_t fb_info(FbInfo* out) {
    int64_t ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_FB_INFO), "D"(out) : "rcx", "r11", "memory");
    return ret;
}

inline uint32_t* fb_map() {
    int64_t ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_FB_MAP) : "rcx", "r11", "memory");
    return (ret > 0) ? reinterpret_cast<uint32_t*>(ret) : nullptr;
}

inline int64_t input_poll(InputEvent* out) {
    int64_t ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_INPUT_POLL), "D"(out) : "rcx", "r11", "memory");
    return ret;
}

inline int64_t get_time(RtcTime* out) {
    int64_t ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_GET_TIME), "D"(out) : "rcx", "r11", "memory");
    return ret;
}

inline int64_t power(uint64_t cmd) {
    int64_t ret;
    asm volatile("syscall" : "=a"(ret) : "a"(SYS_POWER), "D"(cmd) : "rcx", "r11", "memory");
    return ret;
}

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

inline int64_t mkdir(const char* path) {
    int64_t ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_MKDIR), "D"(path)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline int64_t readdir(const char* path, DirEntry* out, uint64_t max_entries) {
    int64_t ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_READDIR), "D"(path), "S"(out), "d"(max_entries)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline int64_t unlink(const char* path) {
    int64_t ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_UNLINK), "D"(path)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline void* mmap(uint64_t size, uint32_t prot = PROT_READ | PROT_WRITE) {
    int64_t ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_MMAP), "D"(size), "S"((uint64_t)prot)
        : "rcx", "r11", "memory"
    );
    return (ret > 0) ? reinterpret_cast<void*>(ret) : nullptr;
}

inline int64_t munmap(void* addr, uint64_t size) {
    int64_t ret;
    asm volatile(
        "syscall"
        : "=a"(ret)
        : "a"(SYS_MUNMAP), "D"(addr), "S"(size)
        : "rcx", "r11", "memory"
    );
    return ret;
}

extern "C" int64_t syscall_dispatch(uint64_t num, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e);