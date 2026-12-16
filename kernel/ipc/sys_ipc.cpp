#include "sys_ipc.hpp"
#include <libk/memory.hpp>
#include <mm/heap.hpp>
#include <mm/memory_manager.hpp>
#include <mm/vmm.hpp>
#include <proc/scheduler.hpp>
#include <obmgr/object.hpp>
#include <obmgr/namespace.hpp>

namespace {
    constexpr uint64_t PAGE_SIZE = 4096;
    constexpr uint64_t SHM_BASE = 0x0000020000000000ULL; // pml4[4]
    constexpr uint64_t USER_ADDR_LIMIT = 0x0000800000000000ULL;
    constexpr uint64_t MAX_SHM_BYTES = 16ULL * 1024 * 1024;   // 16 MiB cap per surface
    constexpr int MAX_SHM_OBJECTS = 64;
    constexpr int MAX_PROCS = 32;
    constexpr int INBOX_CAP = 32;

    struct IpcMessage {
        uint32_t sender_pid;
        uint32_t type;
        uint64_t a0;
        uint64_t a1;
        uint64_t a2;
        uint64_t a3;
        char text[32];
    };

    struct ShmObject {
        bool used;
        uint32_t page_count;
        uint32_t mapped_mask; // bitmask of PIDs holding this SHM
        uint64_t* frames;
    };

    struct Inbox {
        IpcMessage msgs[INBOX_CAP];
        uint32_t head;
        uint32_t tail;
        volatile uint32_t count;
    };

    struct SysInfo {
        uint64_t total_ram;
    };

    ShmObject g_shms[MAX_SHM_OBJECTS] = {};
    Inbox g_inboxes[MAX_PROCS] = {};
    uint32_t g_compositor_pid = 0;

    bool is_user_range(uint64_t addr, size_t len) {
        if (addr == 0 || addr >= USER_ADDR_LIMIT) return false;
        if (addr + len < addr || addr + len > USER_ADDR_LIMIT) return false;
        return true;
    }

    uint64_t align_up(uint64_t val, uint64_t align) {
        return (val + align - 1) & ~(align - 1);
    }

    struct SectionObNode : obmgr::ObjectHeader {
        uint32_t shm_id;
        uint32_t page_count;
        uint64_t byte_size;
        char ob_name[24];
    };

    struct PortObNode : obmgr::ObjectHeader {
        uint32_t owner_pid;
        char ob_name[32];
    };

    const obmgr::ObjectType g_section_ob_type = {
        "Section",
        obmgr::ObjectTag::Section,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
    };

    const obmgr::ObjectType g_port_ob_type = {
        "Port",
        obmgr::ObjectTag::Port,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
    };

    void format_shm_name(char* out, size_t cap, uint32_t id) {
        // Produces e.g. "shm_1"
        const char* prefix = "shm_";
        size_t pos = 0;
        for (size_t i = 0; prefix[i] && pos + 1 < cap; ++i) out[pos++] = prefix[i];

        char digits[12];
        int dlen = 0;
        if (id == 0) {
            digits[dlen++] = '0';
        } else {
            while (id > 0 && dlen < 11) {
                digits[dlen++] = static_cast<char>('0' + (id % 10));
                id /= 10;
            }
        }
        for (int i = dlen - 1; i >= 0 && pos + 1 < cap; --i) out[pos++] = digits[i];
        out[pos] = '\0';
    }

    void publish_section_ob(uint32_t id, uint32_t pages, uint64_t bytes) {
        if (!obmgr::ob_root_dir()) return;

        auto* node = new SectionObNode();
        if (!node) return;

        format_shm_name(node->ob_name, sizeof(node->ob_name), id);
        obmgr::ob_init_header(node, &g_section_ob_type, node->ob_name, obmgr::OB_FLAG_NONE);
        node->shm_id     = id;
        node->page_count = pages;
        node->byte_size  = bytes;

        char path[48] = "\\Sections\\";
        size_t p = 10;
        for (size_t i = 0; node->ob_name[i] && p + 1 < sizeof(path); ++i) path[p++] = node->ob_name[i];
        path[p] = '\0';

        if (!obmgr::ob_insert(path, node)) {
            obmgr::ob_deref(node);
            return;
        }
        obmgr::ob_deref(node); // Namespace owns initial ref
    }

    void remove_section_ob(uint32_t id) {
        if (!obmgr::ob_root_dir()) return;

        char name[24];
        format_shm_name(name, sizeof(name), id);

        char path[48] = "\\Sections\\";
        size_t p = 10;
        for (size_t i = 0; name[i] && p + 1 < sizeof(path); ++i) path[p++] = name[i];
        path[p] = '\0';

        obmgr::ob_remove(path);
    }

    void publish_port_ob(const char* port_name, uint32_t owner_pid) {
        if (!obmgr::ob_root_dir() || !port_name || !port_name[0]) return;

        auto* node = new PortObNode();
        if (!node) return;

        size_t i = 0;
        for (; port_name[i] && i + 1 < sizeof(node->ob_name); ++i) node->ob_name[i] = port_name[i];
        node->ob_name[i] = '\0';

        obmgr::ob_init_header(node, &g_port_ob_type, node->ob_name, obmgr::OB_FLAG_NONE);
        node->owner_pid = owner_pid;

        char path[64] = "\\Ports\\";
        size_t p = 7;
        for (size_t j = 0; node->ob_name[j] && p + 1 < sizeof(path); ++j) path[p++] = node->ob_name[j];
        path[p] = '\0';

        if (!obmgr::ob_insert(path, node)) {
            obmgr::ob_deref(node);
            return;
        }
        obmgr::ob_deref(node);
    }

    void remove_port_ob(const char* port_name) {
        if (!obmgr::ob_root_dir() || !port_name || !port_name[0]) return;

        char path[64] = "\\Ports\\";
        size_t p = 7;
        for (size_t j = 0; port_name[j] && p + 1 < sizeof(path); ++j) path[p++] = port_name[j];
        path[p] = '\0';

        obmgr::ob_remove(path);
    }
}

namespace ipc {
    void set_compositor_pid(uint32_t pid) {
        g_compositor_pid = pid;
        if (pid != 0) {
            publish_port_ob("compositor", pid);
        } else {
            remove_port_ob("compositor");
        }
    }

    void on_process_exit(uint32_t pid) {
        if (pid == 0 || pid >= MAX_PROCS) return;

        g_inboxes[pid] = {};
        if (g_compositor_pid == pid) {
            g_compositor_pid = 0;
            remove_port_ob("compositor");
        }

        uint32_t bit = 1u << pid;
        for (int i = 0; i < MAX_SHM_OBJECTS; i++) {
            if (!g_shms[i].used || !(g_shms[i].mapped_mask & bit)) continue;
            g_shms[i].mapped_mask &= ~bit;
            if (g_shms[i].mapped_mask == 0) {
                remove_section_ob((uint32_t)i);
                for (uint32_t p = 0; p < g_shms[i].page_count; p++) {
                    pmm::free_frame(g_shms[i].frames[p]);
                }
                kfree(g_shms[i].frames);
                g_shms[i] = {};
            }
        }
    }

    void register_port(const char* name, uint32_t owner_pid) {
        if (!name || !name[0]) return;
        remove_port_ob(name);
        publish_port_ob(name, owner_pid);
    }

    void unregister_port(const char* name) {
        if (!name || !name[0]) return;
        remove_port_ob(name);
    }
}

extern "C" int64_t sys_shm_create(uint64_t size, uint64_t, uint64_t, uint64_t, uint64_t) {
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

    uint64_t aligned = align_up(size, PAGE_SIZE);
    uint32_t pages = (uint32_t)(aligned / PAGE_SIZE);

    auto* frames = (uint64_t*)kmalloc(pages * sizeof(uint64_t));
    if (!frames) return -1;

    for (uint32_t i = 0; i < pages; i++) {
        uint64_t phys = pmm::alloc_frame();
        if (!phys) {
            for (uint32_t j = 0; j < i; j++) pmm::free_frame(frames[j]);
            kfree(frames);
            return -1;
        }
        memset(reinterpret_cast<void*>(phys), 0, PAGE_SIZE);
        frames[i] = phys;
    }

    g_shms[slot].used = true;
    g_shms[slot].page_count = pages;
    g_shms[slot].mapped_mask = (1u << proc->pid);
    g_shms[slot].frames = frames;
    publish_section_ob((uint32_t)slot, pages, aligned);
    return slot;
}

extern "C" int64_t sys_shm_map(uint64_t shm_id, uint64_t, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || shm_id == 0 || shm_id >= MAX_SHM_OBJECTS) return -1;

    ShmObject& shm = g_shms[shm_id];
    if (!shm.used) return -1;

    if (proc->shm_next < SHM_BASE) proc->shm_next = SHM_BASE;
    uint64_t base = proc->shm_next;
    uint64_t bytes = (uint64_t)shm.page_count * PAGE_SIZE;
    if (base + bytes < base || base + bytes >= USER_ADDR_LIMIT) return -1;

    uint64_t flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
    for (uint32_t i = 0; i < shm.page_count; i++) {
        if (!vmm::map_page(base + (uint64_t)i * PAGE_SIZE, shm.frames[i], flags)) {
            for (uint32_t j = 0; j < i; j++) vmm::unmap_page(base + (uint64_t)j * PAGE_SIZE);
            return -1;
        }
    }

    proc->shm_next = base + bytes;
    shm.mapped_mask |= (1u << proc->pid);
    return (int64_t)base;
}

extern "C" int64_t sys_ipc_send(uint64_t dst_pid, uint64_t msg_ptr, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || !is_user_range(msg_ptr, sizeof(IpcMessage))) return -1;

    uint32_t target = (dst_pid == 0) ? g_compositor_pid : (uint32_t)dst_pid;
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

extern "C" void ipc_kernel_send(uint32_t dst_pid, uint32_t type, uint64_t a0) {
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

extern "C" int64_t sys_sysinfo(uint64_t out_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (!out_ptr) return -1;
    auto* out = reinterpret_cast<SysInfo*>(out_ptr);
    out->total_ram = pmm::total_memory();
    return 0;
}

extern "C" int64_t sys_ipc_recv(uint64_t out_ptr, uint64_t blocking, uint64_t, uint64_t, uint64_t) {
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

extern "C" int64_t sys_yield(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    asm volatile("sti; hlt; cli" ::: "memory");
    return 0;
}

extern "C" int64_t sys_getpid(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    return proc ? (int64_t)proc->pid : -1;
}