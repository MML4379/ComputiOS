#pragma once
#include <stdint.h>

namespace cpos::sys {
    constexpr uint64_t SYS_WRITE = 1;
    constexpr uint64_t SYS_EXIT = 2;
    constexpr uint64_t SYS_OPEN = 3;
    constexpr uint64_t SYS_READ = 4;
    constexpr uint64_t SYS_CLOSE = 5;
    constexpr uint64_t SYS_SPAWN = 6;
    constexpr uint64_t SYS_WAIT = 7;
    constexpr uint64_t SYS_MKDIR = 8;
    constexpr uint64_t SYS_READDIR = 9;
    constexpr uint64_t SYS_UNLINK = 10;
    constexpr uint64_t SYS_MMAP = 11;
    constexpr uint64_t SYS_MUNMAP = 12;
    constexpr uint64_t SYS_FB_INFO = 13;
    constexpr uint64_t SYS_FB_MAP = 14;
    constexpr uint64_t SYS_INPUT_POLL = 15;
    constexpr uint64_t SYS_GET_TIME = 16;
    constexpr uint64_t SYS_POWER = 17;
    constexpr uint64_t SYS_SHM_CREATE = 18;
    constexpr uint64_t SYS_SHM_MAP = 19;
    constexpr uint64_t SYS_IPC_SEND = 20;
    constexpr uint64_t SYS_IPC_RECV = 21;
    constexpr uint64_t SYS_GETPID = 22;
    constexpr uint64_t SYS_YIELD = 23;
    constexpr uint64_t SYS_SYSINFO = 24;
    constexpr uint64_t SYS_PCI_FIND = 25;
    constexpr uint64_t SYS_PCI_CFG = 26;
    constexpr uint64_t SYS_PORT_IO = 27;
    constexpr uint64_t SYS_MAP_MMIO = 28;
    constexpr uint64_t SYS_ALLOC_DMA = 29;
    constexpr uint64_t SYS_IRQ_CTL = 30;
    constexpr uint64_t SYS_SERVICE_REG = 31;
    constexpr uint64_t SYS_SERVICE_FIND = 32;
    constexpr uint64_t SYS_STATFS = 33;
    constexpr uint64_t SYS_SET_TIME = 34;
    constexpr uint64_t SYS_FB_SET_MODE = 35;
    constexpr uint64_t SYS_OB_OPEN = 36;
    constexpr uint64_t SYS_OB_CLOSE = 37;
    constexpr uint64_t SYS_OB_READ = 38;
    constexpr uint64_t SYS_OB_WRITE = 39;
    constexpr uint64_t SYS_OB_IOCTL = 40;
    constexpr uint64_t SYS_OB_LIST = 41;
    constexpr uint64_t SYS_OB_STAT = 42;
    constexpr uint64_t SYS_LSEEK = 43;
    constexpr uint64_t SYS_STAT = 44;
    constexpr uint64_t SYS_UPTIME_MS = 45;
    constexpr uint64_t SYS_THREAD_CREATE = 46;
    constexpr uint64_t SYS_THREAD_EXIT = 47;
    constexpr uint64_t SYS_GETTID = 48;
    constexpr uint64_t SYS_THREAD_JOIN = 49;
    constexpr uint64_t SYS_WAIT_ONE = 50;
    constexpr uint64_t SYS_WAIT_ANY = 51;
    constexpr uint64_t SYS_EVENT_CREATE = 52;
    constexpr uint64_t SYS_EVENT_SET = 53;
    constexpr uint64_t SYS_EVENT_RESET = 54;
    constexpr uint64_t SYS_IPC_PORT_CREATE = 55;
    constexpr uint64_t SYS_IPC_PORT_SEND = 56;
    constexpr uint64_t SYS_IPC_PORT_RECV = 57;
    constexpr uint64_t SYS_IPC_INBOX_HANDLE = 58;
    constexpr uint64_t SYS_CPU_STATS = 59;
    constexpr uint64_t SYS_PROC_LIST = 60;
    constexpr uint64_t SYS_KILL = 61;
    constexpr uint64_t SYS_MEM_STATS = 62;
    constexpr uint64_t SYS_CLIPBOARD_SET = 63;
    constexpr uint64_t SYS_CLIPBOARD_GET = 64;
    constexpr uint64_t SYS_SHM_UNMAP = 65;

    constexpr uint32_t PROC_CAP_DRIVER = 1u << 0;

    constexpr uint16_t OB_TAG_EVENT = 8;

    constexpr int64_t WAIT_ERROR = -1;
    constexpr int64_t WAIT_TIMEOUT = -2;
    constexpr uint64_t WAIT_INFINITE = 0xFFFFFFFFFFFFFFFFULL;

    constexpr uint32_t INPUT_NONE = 0;
    constexpr uint32_t INPUT_KEY = 1;
    constexpr uint32_t INPUT_MOUSE = 2;

    constexpr uint32_t KEY_LWIN = 0x15B;
    constexpr uint32_t KEY_RWIN = 0x15C;

    constexpr uint64_t POWER_SHUTDOWN = 1;
    constexpr uint64_t POWER_RESTART = 2;

    constexpr uint32_t OPEN_READ = 1u << 0;
    constexpr uint32_t OPEN_WRITE = 1u << 1;
    constexpr uint32_t OPEN_CREATE = 1u << 2;
    constexpr uint32_t OPEN_TRUNC = 1u << 3;

#pragma push_macro("O_TRUNC")
#undef O_TRUNC
    constexpr uint32_t O_READ = OPEN_READ;
    constexpr uint32_t O_WRITE = OPEN_WRITE;
    constexpr uint32_t O_CREATE = OPEN_CREATE;
    constexpr uint32_t O_TRUNC = OPEN_TRUNC;
#pragma pop_macro("O_TRUNC")

    constexpr uint32_t TYPE_FILE = 1;
    constexpr uint32_t TYPE_DIR = 2;

    constexpr uint32_t PROT_READ = 1u << 0;
    constexpr uint32_t PROT_WRITE = 1u << 1;

    constexpr uint32_t OB_RIGHT_READ = 1u << 0;
    constexpr uint32_t OB_RIGHT_WRITE = 1u << 1;
    constexpr uint32_t OB_RIGHT_EXEC = 1u << 2;
    constexpr uint32_t OB_RIGHT_IOCTL = 1u << 3;
    constexpr uint32_t OB_RIGHT_DUP = 1u << 4;
    constexpr uint32_t OB_RIGHT_ALL = 0xFFFFFFFFu;

    constexpr uint16_t OB_TAG_UNKNOWN = 0;
    constexpr uint16_t OB_TAG_DIRECTORY = 1;
    constexpr uint16_t OB_TAG_DEVICE = 2;
    constexpr uint16_t OB_TAG_SECTION = 3;
    constexpr uint16_t OB_TAG_PORT = 4;
    constexpr uint16_t OB_TAG_PROCESS = 5;
    constexpr uint16_t OB_TAG_FILE = 6;
    constexpr uint16_t OB_TAG_THREAD = 7;

    constexpr uint32_t IPC_COMPOSITOR = 0;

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

    struct SysInfo {
        uint64_t total_ram;
    };

    struct ObDirEntry {
        char name[64];
        uint16_t tag;
        uint16_t _pad;
        uint32_t ref_count;
        uint32_t handle_count;
    };

    struct ObInfo {
        char name[64];
        char type_name[32];
        uint16_t tag;
        uint16_t _pad;
        uint32_t flags;
        uint32_t ref_count;
        uint32_t handle_count;
    };

    enum : uint32_t {
        MSG_WIN_CREATE = 1,
        MSG_WIN_CREATED = 2,
        MSG_WIN_PRESENT = 3,
        MSG_WIN_CLOSE = 4,
        MSG_KEY_EVENT = 5,
        MSG_MOUSE_EVENT = 6,
        MSG_THEME_CHANGED = 7,
        MSG_WIN_RESIZE = 8,
        MSG_WIN_SURFACE = 9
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

    inline int64_t wait(int64_t pid, int64_t* out_status = nullptr) {
        int64_t ret;
        asm volatile(
            "syscall"
            : "=a"(ret)
            : "a"(SYS_WAIT), "D"(pid), "S"(out_status)
            : "rcx", "r11", "memory"
        );
        return ret;
    }

    struct IpcMessage {
        uint32_t sender_pid;
        uint32_t type;
        uint64_t a0;
        uint64_t a1;
        uint64_t a2;
        uint64_t a3;
        char text[32];
    };

    struct FsStats {
        uint64_t block_size;
        uint64_t total_blocks;
        uint64_t used_blocks;
        uint64_t free_blocks;
        uint64_t inode_count;
    };

    struct FileInfo {
        uint64_t size;
        uint32_t flags;
    };

    inline int64_t shm_create(uint64_t size) {
        int64_t ret;
        asm volatile("syscall" : "=a"(ret) : "a"(SYS_SHM_CREATE), "D"(size) : "rcx", "r11", "memory");
        return ret;
    }

    inline void* shm_map(int64_t shm_id) {
        int64_t ret;
        asm volatile("syscall" : "=a"(ret) : "a"(SYS_SHM_MAP), "D"(shm_id) : "rcx", "r11", "memory");
        return (ret > 0) ? reinterpret_cast<void*>(ret) : nullptr;
    }

    inline int64_t ipc_send(uint32_t dst_pid, const IpcMessage* msg) {
        int64_t ret;
        asm volatile("syscall" : "=a"(ret) : "a"(SYS_IPC_SEND), "D"((uint64_t)dst_pid), "S"(msg) : "rcx", "r11", "memory");
        return ret;
    }

    inline int64_t ipc_recv(IpcMessage* out, bool blocking = false) {
        int64_t ret;
        asm volatile("syscall" : "=a"(ret) : "a"(SYS_IPC_RECV), "D"(out), "S"(blocking ? 1ULL : 0ULL) : "rcx", "r11", "memory");
        return ret;
    }

    inline int64_t getpid() {
        int64_t ret;
        asm volatile("syscall" : "=a"(ret) : "a"(SYS_GETPID) : "rcx", "r11", "memory");
        return ret;
    }

    inline void yield() {
        asm volatile("syscall" :: "a"(SYS_YIELD) : "rcx", "r11", "memory");
    }

    inline int64_t sysinfo(SysInfo* out) {
        int64_t ret;
        asm volatile(
            "syscall"
            : "=a"(ret)
            : "a"(SYS_SYSINFO), "D"(out)
            : "rcx", "r11", "memory"
        );
        return ret;
    }

    inline int64_t syscall5(uint64_t n, uint64_t a0 = 0, uint64_t a1 = 0, uint64_t a2 = 0, uint64_t a3 = 0, uint64_t a4 = 0) {
        int64_t ret;
        asm volatile(
            "mov %[a3], %%r10\n\t"
            "mov %[a4], %%r8\n\t"
            "syscall"
            : "=a"(ret)
            : "a"(n), "D"(a0), "S"(a1), "d"(a2), [a3] "rm"(a3), [a4] "rm"(a4)
            : "rcx", "r8", "r10", "r11", "memory"
        );
        return ret;
    }

    inline int64_t syscall2(uint64_t n, uint64_t a0 = 0, uint64_t a1 = 0) {
        int64_t ret;
        asm volatile(
            "syscall"
            : "=a"(ret)
            : "a"(n), "D"(a0), "S"(a1)
            : "rcx", "r11", "memory"
        );
        return ret;
    }

    inline int64_t pci_find(uint16_t class_sub, uint32_t vendor_dev = 0, uint64_t idx = 0) {
        return syscall5(SYS_PCI_FIND, class_sub, vendor_dev, idx);
    }

    inline int64_t pci_cfg_read(uint64_t bdf, uint8_t off, uint8_t sz) {
        return syscall5(SYS_PCI_CFG, bdf, off, sz, 0, 0);
    }

    inline int64_t pci_cfg_write(uint64_t bdf, uint8_t off, uint8_t sz, uint32_t val) {
        return syscall5(SYS_PCI_CFG, bdf, off, sz, 1, val);
    }

    inline uint32_t port_in(uint16_t port, uint8_t width) {
        return (uint32_t)syscall5(SYS_PORT_IO, port, width, 0, 0);
    }

    inline void port_out(uint16_t port, uint8_t width, uint32_t val) {
        syscall5(SYS_PORT_IO, port, width, 1, val);
    }

    inline void* map_mmio(uint64_t phys, uint64_t size) {
        int64_t r = syscall5(SYS_MAP_MMIO, phys, size);
        return r < 0 ? nullptr : reinterpret_cast<void*>(r);
    }

    inline void* alloc_dma_page(uint64_t* out_phys) {
        int64_t r = syscall5(SYS_ALLOC_DMA, 1, reinterpret_cast<uint64_t>(out_phys));
        return r < 0 ? nullptr : reinterpret_cast<void*>(r);
    }

    inline int64_t irq_register(uint8_t irq) {
        return syscall5(SYS_IRQ_CTL, irq, 0);
    }

    inline int64_t irq_ack(uint8_t irq) {
        return syscall5(SYS_IRQ_CTL, irq, 1);
    }

    inline int64_t irq_unregister(uint8_t irq) {
        return syscall5(SYS_IRQ_CTL, irq, 2);
    }

    inline int64_t service_register(const char* name) {
        return syscall5(SYS_SERVICE_REG, reinterpret_cast<uint64_t>(name));
    }

    inline int64_t service_find(const char* name) {
        return syscall5(SYS_SERVICE_FIND, reinterpret_cast<uint64_t>(name));
    }

    inline int64_t statfs(const char* path, FsStats* out) {
        return syscall2(SYS_STATFS, reinterpret_cast<uint64_t>(path), reinterpret_cast<uint64_t>(out));
    }

    inline int64_t set_time(const RtcTime* t) {
        return syscall2(SYS_SET_TIME, reinterpret_cast<uint64_t>(t), 0);
    }

    inline int64_t fb_set_mode(uint32_t width, uint32_t height) {
        return syscall2(SYS_FB_SET_MODE, (uint64_t)width, (uint64_t)height);
    }

    inline int64_t ob_open(const char* path, uint32_t rights = OB_RIGHT_READ) {
        return syscall5(SYS_OB_OPEN, reinterpret_cast<uint64_t>(path), rights);
    }

    inline int64_t ob_close(uint32_t handle) {
        return syscall5(SYS_OB_CLOSE, handle);
    }

    inline int64_t ob_read(uint32_t handle, void* buf, uint64_t len, uint64_t offset = 0) {
        return syscall5(SYS_OB_READ, handle, reinterpret_cast<uint64_t>(buf), len, offset);
    }

    inline int64_t ob_write(uint32_t handle, const void* buf, uint64_t len, uint64_t offset = 0) {
        return syscall5(SYS_OB_WRITE, handle, reinterpret_cast<uint64_t>(buf), len, offset);
    }

    inline int64_t ob_ioctl(uint32_t handle, uint64_t req, uint64_t arg = 0) {
        return syscall5(SYS_OB_IOCTL, handle, req, arg);
    }

    inline int64_t ob_list(uint32_t dir_handle, ObDirEntry* out, uint64_t max_entries) {
        return syscall5(SYS_OB_LIST, dir_handle, reinterpret_cast<uint64_t>(out), max_entries);
    }

    inline int64_t ob_stat(uint32_t handle, ObInfo* out) {
        return syscall5(SYS_OB_STAT, handle, reinterpret_cast<uint64_t>(out));
    }

    inline int64_t lseek(uint64_t fd, int64_t offset, uint32_t whence) {
        return syscall5(SYS_LSEEK, fd, static_cast<uint64_t>(offset), whence);
    }

    inline int64_t stat(const char* path, FileInfo* out) {
        return syscall2(SYS_STAT, reinterpret_cast<uint64_t>(path), reinterpret_cast<uint64_t>(out));
    }

    inline uint64_t uptime_ms() {
        int64_t ret;
        asm volatile("syscall" : "=a"(ret) : "a"(SYS_UPTIME_MS) : "rcx", "r11", "memory");
        return (ret > 0) ? static_cast<uint64_t>(ret) : 0;
    }

    [[noreturn]] inline void thread_exit(int64_t status = 0) {
        asm volatile(
            "syscall"
            :
            : "a"(SYS_THREAD_EXIT), "D"(status)
            : "rcx", "r11", "memory"
        );
        for (;;) {}
    }

    [[noreturn]] inline void _thread_trampoline(uint64_t fn_addr, uint64_t arg) {
        auto fn = reinterpret_cast<void (*)(void*)>(fn_addr);
        fn(reinterpret_cast<void*>(arg));
        thread_exit(0);
    }

    inline int64_t thread_create(void (*entry)(void*), void* arg = nullptr) {
        if (!entry) return -1;
        return syscall5(
            SYS_THREAD_CREATE,
            reinterpret_cast<uint64_t>(&_thread_trampoline),
            reinterpret_cast<uint64_t>(entry),
            reinterpret_cast<uint64_t>(arg),
            0
        );
    }

    inline int64_t gettid() {
        int64_t ret;
        asm volatile("syscall" : "=a"(ret) : "a"(SYS_GETTID) : "rcx", "r11", "memory");
        return ret;
    }

    inline int64_t thread_join(int64_t tid, int64_t* out_status = nullptr) {
        return syscall2(SYS_THREAD_JOIN, static_cast<uint64_t>(tid), reinterpret_cast<uint64_t>(out_status));
    }

    inline int64_t wait_one(uint32_t handle, uint64_t timeout_ms = WAIT_INFINITE) {
        return syscall2(SYS_WAIT_ONE, handle, timeout_ms);
    }

    inline int64_t wait_any(const uint32_t* handles, uint32_t count, uint64_t timeout_ms = WAIT_INFINITE) {
        return syscall5(SYS_WAIT_ANY, reinterpret_cast<uint64_t>(handles), count, timeout_ms);
    }

    inline int64_t event_create(const char* name = nullptr, bool manual_reset = false, bool initial_state = false) {
        return syscall5(
            SYS_EVENT_CREATE,
            reinterpret_cast<uint64_t>(name),
            manual_reset ? 1ULL : 0ULL,
            initial_state ? 1ULL : 0ULL
        );
    }

    inline int64_t event_set(uint32_t handle) {
        return syscall2(SYS_EVENT_SET, handle, 0);
    }

    inline int64_t event_reset(uint32_t handle) {
        return syscall2(SYS_EVENT_RESET, handle, 0);
    }

    inline int64_t ipc_port_create(const char* name = nullptr) {
        return syscall2(SYS_IPC_PORT_CREATE, reinterpret_cast<uint64_t>(name), 0);
    }

    inline int64_t ipc_port_send(uint32_t handle, const IpcMessage* msg) {
        return syscall2(SYS_IPC_PORT_SEND, handle, reinterpret_cast<uint64_t>(msg));
    }

    inline int64_t ipc_port_recv(uint32_t handle, IpcMessage* out) {
        return syscall2(SYS_IPC_PORT_RECV, handle, reinterpret_cast<uint64_t>(out));
    }

    inline int64_t ipc_inbox_handle() {
        int64_t ret;
        asm volatile("syscall" : "=a"(ret) : "a"(SYS_IPC_INBOX_HANDLE) : "rcx", "r11", "memory");
        return ret;
    }

    struct CpuStat {
        uint32_t cpu_id;
        uint32_t lapic_id;
        uint32_t online;
        uint32_t _pad;
        uint64_t total_ticks;
        uint64_t idle_ticks;
    };

    struct ProcInfo {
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

    struct MemStats {
        uint64_t total_ram;
        uint64_t managed_frames;
        uint64_t free_frames;
        uint64_t frame_size;
    };

    inline int64_t cpu_stats(CpuStat* out, uint32_t max_cpus) {
        return syscall2(SYS_CPU_STATS, reinterpret_cast<uint64_t>(out), max_cpus);
    }

    inline int64_t proc_list(ProcInfo* out, uint32_t max_procs) {
        return syscall2(SYS_PROC_LIST, reinterpret_cast<uint64_t>(out), max_procs);
    }

    inline int64_t kill(uint32_t pid, int64_t status = -9) {
        return syscall2(SYS_KILL, pid, static_cast<uint64_t>(status));
    }

    inline int64_t mem_stats(MemStats* out) {
        return syscall2(SYS_MEM_STATS, reinterpret_cast<uint64_t>(out), 0);
    }

    inline int64_t clipboard_set(const char* data, uint64_t len) {
        return syscall2(SYS_CLIPBOARD_SET, reinterpret_cast<uint64_t>(data), len);
    }

    inline int64_t clipboard_get(char* out, uint64_t max_len) {
        return syscall2(SYS_CLIPBOARD_GET, reinterpret_cast<uint64_t>(out), max_len);
    }

    inline int64_t shm_unmap(int64_t shm_id, void* addr) {
        return syscall2(SYS_SHM_UNMAP, static_cast<uint64_t>(shm_id), reinterpret_cast<uint64_t>(addr));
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