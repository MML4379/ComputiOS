#include "sys_ipc.hpp"
#include <kernel/libk/memory.hpp>
#include <kernel/mm/heap.hpp>
#include <kernel/mm/memory_manager.hpp>
#include <kernel/mm/vmm.hpp>
#include <kernel/proc/scheduler.hpp>

namespace {
    constexpr uint64 PAGE_SIZE       = 4096;
    constexpr uint64 SHM_BASE        = 0x0000020000000000ULL; // pml4[4]
    constexpr uint64 USER_ADDR_LIMIT = 0x0000800000000000ULL;
    constexpr uint64 MAX_SHM_BYTES   = 16ULL * 1024 * 1024;   // 16 MiB cap per surface
    constexpr int MAX_SHM_OBJECTS = 64;
    constexpr int MAX_PROCS       = 32;
    constexpr int INBOX_CAP       = 32;

    struct IpcMessage {
        uint32 sender_pid;
        uint32 type;
        uint64 a0;
        uint64 a1;
        uint64 a2;
        uint64 a3;
        char text[32];
    };

    struct ShmObject {
        bool used;
        uint32 page_count;
        uint32 mapped_mask; // bitmask of PIDs holding this SHM
        uint64* frames;
    };

    struct Inbox {
        IpcMessage msgs[INBOX_CAP];
        uint32 head;
        uint32 tail;
        volatile uint32 count;
    };

    struct SysInfo {
        uint64 total_ram;
    };

    ShmObject g_shms[MAX_SHM_OBJECTS] = {};
    Inbox g_inboxes[MAX_PROCS] = {};
    uint32 g_compositor_pid = 0;

    bool is_user_range(uint64 addr, size_t len) {
        if (addr == 0 || addr >= USER_ADDR_LIMIT) return false;
        if (addr + len < addr || addr + len > USER_ADDR_LIMIT) return false;
        return true;
    }

    uint64 align_up(uint64 val, uint64 align) {
        return (val + align - 1) & ~(align - 1);
    }
}

namespace ipc {
    void set_compositor_pid(uint32 pid) {
        g_compositor_pid = pid;
    }

    void on_process_exit(uint32 pid) {
        if (pid == 0 || pid >= MAX_PROCS) return;

        g_inboxes[pid] = {};
        if (g_compositor_pid == pid) g_compositor_pid = 0;

        uint32 bit = 1u << pid;
        for (int i = 0; i < MAX_SHM_OBJECTS; i++) {
            if (!g_shms[i].used || !(g_shms[i].mapped_mask & bit)) continue;
            g_shms[i].mapped_mask &= ~bit;
            if (g_shms[i].mapped_mask == 0) {
                for (uint32 p = 0; p < g_shms[i].page_count; p++) {
                    pmm::free_frame(g_shms[i].frames[p]);
                }
                kfree(g_shms[i].frames);
                g_shms[i] = {};
            }
        }
    }
}

extern "C" int64 sys_shm_create(uint64 size, uint64, uint64, uint64, uint64) {
    auto* proc = scheduler::current();
    if (!proc || size == 0 || size > MAX_SHM_BYTES) return -1;

    int slot = -1;
    for (int i = 1; i < MAX_SHM_OBJECTS; i++) {
        if (!g_shms[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return -1;

    uint64 aligned = align_up(size, PAGE_SIZE);
    uint32 pages   = (uint32)(aligned / PAGE_SIZE);

    auto* frames = (uint64*)kmalloc(pages * sizeof(uint64));
    if (!frames) return -1;

    for (uint32 i = 0; i < pages; i++) {
        uint64 phys = pmm::alloc_frame();
        if (!phys) {
            for (uint32 j = 0; j < i; j++) pmm::free_frame(frames[j]);
            kfree(frames);
            return -1;
        }
        memset(reinterpret_cast<void*>(phys), 0, PAGE_SIZE);
        frames[i] = phys;
    }

    g_shms[slot].used        = true;
    g_shms[slot].page_count  = pages;
    g_shms[slot].mapped_mask = (1u << proc->pid);
    g_shms[slot].frames      = frames;
    return slot;
}

extern "C" int64 sys_shm_map(uint64 shm_id, uint64, uint64, uint64, uint64) {
    auto* proc = scheduler::current();
    if (!proc || shm_id == 0 || shm_id >= MAX_SHM_OBJECTS) return -1;

    ShmObject& shm = g_shms[shm_id];
    if (!shm.used) return -1;

    if (proc->shm_next < SHM_BASE) proc->shm_next = SHM_BASE;
    uint64 base  = proc->shm_next;
    uint64 bytes = (uint64)shm.page_count * PAGE_SIZE;
    if (base + bytes < base || base + bytes >= USER_ADDR_LIMIT) return -1;

    uint64 flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
    for (uint32 i = 0; i < shm.page_count; i++) {
        if (!vmm::map_page(base + (uint64)i * PAGE_SIZE, shm.frames[i], flags)) {
            for (uint32 j = 0; j < i; j++) vmm::unmap_page(base + (uint64)j * PAGE_SIZE);
            return -1;
        }
    }

    proc->shm_next   = base + bytes;
    shm.mapped_mask |= (1u << proc->pid);
    return (int64)base;
}

extern "C" int64 sys_ipc_send(uint64 dst_pid, uint64 msg_ptr, uint64, uint64, uint64) {
    auto* proc = scheduler::current();
    if (!proc || !is_user_range(msg_ptr, sizeof(IpcMessage))) return -1;

    uint32 target = (dst_pid == 0) ? g_compositor_pid : (uint32)dst_pid;
    if (target == 0 || target >= MAX_PROCS) return -1;

    Inbox& box = g_inboxes[target];
    if (box.count >= INBOX_CAP) return -1;

    IpcMessage msg{};
    memcpy(&msg, reinterpret_cast<const void*>(msg_ptr), sizeof(IpcMessage));
    msg.sender_pid = proc->pid;

    box.msgs[box.tail] = msg;
    box.tail = (box.tail + 1) % INBOX_CAP;
    box.count++;
    return 0;
}

extern "C" void ipc_kernel_send(uint32 dst_pid, uint32 type, uint64 a0) {
    if (dst_pid == 0 || dst_pid >= MAX_PROCS) return;

    Inbox& box = g_inboxes[dst_pid];
    if (box.count >= INBOX_CAP) return;

    IpcMessage msg{};
    msg.sender_pid = 0;
    msg.type = type;
    msg.a0 = a0;

    box.msgs[box.tail] = msg;
    box.tail = (box.tail + 1) % INBOX_CAP;
    box.count++;
}

extern "C" int64 sys_sysinfo(uint64 out_ptr, uint64, uint64, uint64, uint64) {
    if (!out_ptr) return -1;
    auto* out = reinterpret_cast<SysInfo*>(out_ptr);
    out->total_ram = pmm::total_memory();
    return 0;
}

extern "C" int64 sys_ipc_recv(uint64 out_ptr, uint64 blocking, uint64, uint64, uint64) {
    auto* proc = scheduler::current();
    if (!proc || proc->pid >= MAX_PROCS || !is_user_range(out_ptr, sizeof(IpcMessage))) return -1;

    Inbox& box = g_inboxes[proc->pid];
    while (box.count == 0) {
        if (!blocking) return 0;
        asm volatile("sti; hlt; cli" ::: "memory");
    }

    IpcMessage msg = box.msgs[box.head];
    box.head = (box.head + 1) % INBOX_CAP;
    box.count--;

    memcpy(reinterpret_cast<void*>(out_ptr), &msg, sizeof(IpcMessage));
    return 1;
}

extern "C" int64 sys_yield(uint64, uint64, uint64, uint64, uint64) {
    asm volatile("sti; hlt; cli" ::: "memory");
    return 0;
}

extern "C" int64 sys_getpid(uint64, uint64, uint64, uint64, uint64) {
    auto* proc = scheduler::current();
    return proc ? (int64)proc->pid : -1;
}