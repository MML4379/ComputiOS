#include "sys_ipc.hpp"
#include <libk/memory.hpp>
#include <libk/spinlock.hpp>
#include <mm/heap.hpp>
#include <mm/memory_manager.hpp>
#include <mm/vmm.hpp>
#include <proc/scheduler.hpp>
#include <obmgr/object.hpp>
#include <obmgr/namespace.hpp>
#include <obmgr/wait.hpp>

namespace {
    constexpr uint64_t PAGE_SIZE = 4096;
    constexpr uint64_t SHM_BASE = 0x0000020000000000ULL;
    constexpr uint64_t USER_ADDR_LIMIT = 0x0000800000000000ULL;
    constexpr uint64_t MAX_SHM_BYTES = 16ULL * 1024 * 1024;
    constexpr int MAX_SHM_OBJECTS = 64;
    constexpr int MAX_PROCS = 32;
    constexpr int INBOX_CAP = 32;
    constexpr int PORT_QUEUE_CAP = 64;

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
        uint32_t mapped_mask;
        uint64_t* frames;
    };

    struct Inbox {
        IpcMessage msgs[INBOX_CAP];
        uint32_t head;
        uint32_t tail;
        uint32_t count;
        bool event_init;
        obmgr::EventObject event;
    };

    struct SysInfo {
        uint64_t total_ram;
    };

    Spinlock g_shm_lock;
    Spinlock g_ipc_lock;
    ShmObject g_shms[MAX_SHM_OBJECTS] = {};
    Inbox g_inboxes[MAX_PROCS] = {};
    uint32_t g_compositor_pid = 0;
    constexpr size_t CLIPBOARD_CAP = 8192;
    Spinlock g_clip_lock;
    char g_clipboard[CLIPBOARD_CAP] = {};
    size_t g_clipboard_len = 0;

    bool is_user_range(uint64_t addr, size_t len) {
        if (addr == 0 || addr >= USER_ADDR_LIMIT) return false;
        if (len > USER_ADDR_LIMIT - addr) return false;
        return true;
    }

    bool copy_user_str(char* dst, size_t dst_cap, uint64_t user_ptr) {
        if (!dst || dst_cap == 0 || !is_user_range(user_ptr, 1)) return false;
        const char* src = reinterpret_cast<const char*>(user_ptr);
        for (size_t i = 0; i < dst_cap; i++) {
            if (!is_user_range(user_ptr + i, 1)) return false;
            dst[i] = src[i];
            if (src[i] == '\0') return true;
        }
        dst[dst_cap - 1] = '\0';
        return false;
    }

    uint64_t align_up(uint64_t val, uint64_t align) {
        return (val + align - 1) & ~(align - 1);
    }

    void ensure_inbox_event_locked(Inbox& box) {
        if (!box.event_init) {
            obmgr::ob_init_event(&box.event, "inbox", true, false, obmgr::OB_FLAG_STATIC);
            box.event_init = true;
        }
    }

    struct SectionObNode : obmgr::ObjectHeader {
        uint32_t shm_id;
        uint32_t page_count;
        uint64_t byte_size;
        char ob_name[24];
    };

    struct PortObject : obmgr::ObjectHeader {
        bool is_async;
        uint32_t owner_pid;
        Spinlock lock;
        IpcMessage* msgs;
        uint32_t head;
        uint32_t tail;
        uint32_t count;
        char ob_name[32];
    };

    void port_on_delete(obmgr::ObjectHeader* obj) {
        auto* port = static_cast<PortObject*>(obj);
        if (port->msgs) {
            kfree(port->msgs);
            port->msgs = nullptr;
        }
    }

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
        port_on_delete,
        nullptr,
        nullptr,
        nullptr,
    };

    void format_shm_name(char* out, size_t cap, uint32_t id) {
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
        node->shm_id = id;
        node->page_count = pages;
        node->byte_size = bytes;

        char path[48] = "\\Sections\\";
        size_t p = 10;
        for (size_t i = 0; node->ob_name[i] && p + 1 < sizeof(path); ++i) path[p++] = node->ob_name[i];
        path[p] = '\0';

        if (!obmgr::ob_insert(path, node)) {
            obmgr::ob_deref(node);
            return;
        }
        obmgr::ob_deref(node);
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

        auto* node = new PortObject();
        if (!node) return;

        size_t i = 0;
        for (; port_name[i] && i + 1 < sizeof(node->ob_name); ++i) node->ob_name[i] = port_name[i];
        node->ob_name[i] = '\0';

        obmgr::ob_init_header(node, &g_port_ob_type, node->ob_name, obmgr::OB_FLAG_NONE);
        node->is_async = false;
        node->owner_pid = owner_pid;
        node->msgs = nullptr;
        node->head = 0;
        node->tail = 0;
        node->count = 0;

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

    int64_t push_to_inbox(uint32_t target, const IpcMessage& msg) {
        if (target == 0 || target >= MAX_PROCS) return -1;
        ScopedIrqLock guard(g_ipc_lock);
        Inbox& box = g_inboxes[target];
        ensure_inbox_event_locked(box);
        if (box.count >= INBOX_CAP) return -1;

        box.msgs[box.tail] = msg;
        box.tail = (box.tail + 1) % INBOX_CAP;
        box.count++;
        obmgr::ob_signal(&box.event);
        return 0;
    }
}

namespace ipc {
    void set_compositor_pid(uint32_t pid) {
        {
            ScopedIrqLock guard(g_ipc_lock);
            g_compositor_pid = pid;
        }
        if (pid != 0) {
            publish_port_ob("compositor", pid);
        } else {
            remove_port_ob("compositor");
        }
    }

    void on_process_exit(uint32_t pid) {
        if (pid == 0 || pid >= MAX_PROCS) return;

        bool was_compositor = false;
        {
            ScopedIrqLock guard(g_ipc_lock);
            Inbox& box = g_inboxes[pid];
            ensure_inbox_event_locked(box);
            box.head = 0;
            box.tail = 0;
            box.count = 0;
            obmgr::ob_reset(&box.event);
            if (g_compositor_pid == pid) {
                g_compositor_pid = 0;
                was_compositor = true;
            }
        }
        if (was_compositor) {
            remove_port_ob("compositor");
        }

        uint32_t bit = 1u << pid;
        for (int i = 1; i < MAX_SHM_OBJECTS; i++) {
            uint64_t* frames_to_free = nullptr;
            uint32_t page_count = 0;
            {
                ScopedIrqLock guard(g_shm_lock);
                if (!g_shms[i].used || !(g_shms[i].mapped_mask & bit)) continue;
                g_shms[i].mapped_mask &= ~bit;
                if (g_shms[i].mapped_mask == 0) {
                    frames_to_free = g_shms[i].frames;
                    page_count = g_shms[i].page_count;
                    g_shms[i] = {};
                }
            }
            if (frames_to_free) {
                remove_section_ob((uint32_t)i);
                for (uint32_t p = 0; p < page_count; p++) {
                    pmm::free_frame(frames_to_free[p]);
                }
                kfree(frames_to_free);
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

    uint64_t total_shm_bytes() {
        ScopedIrqLock guard(g_shm_lock);
        uint64_t pages = 0;
        for (int i = 1; i < MAX_SHM_OBJECTS; i++) {
            if (g_shms[i].used) {
                pages += g_shms[i].page_count;
            }
        }
        return pages * PAGE_SIZE;
    }
}

extern "C" int64_t sys_shm_create(uint64_t size, uint64_t, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || size == 0 || size > MAX_SHM_BYTES) return -1;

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

    int slot = -1;
    {
        ScopedIrqLock guard(g_shm_lock);
        for (int i = 1; i < MAX_SHM_OBJECTS; i++) {
            if (!g_shms[i].used) {
                slot = i;
                g_shms[slot].used = true;
                g_shms[slot].page_count = pages;
                g_shms[slot].mapped_mask = (1u << proc->pid);
                g_shms[slot].frames = frames;
                break;
            }
        }
    }

    if (slot < 0) {
        for (uint32_t i = 0; i < pages; i++) pmm::free_frame(frames[i]);
        kfree(frames);
        return -1;
    }

    publish_section_ob((uint32_t)slot, pages, aligned);
    return slot;
}

extern "C" int64_t sys_shm_map(uint64_t shm_id, uint64_t, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || shm_id == 0 || shm_id >= MAX_SHM_OBJECTS) return -1;

    ScopedIrqLock guard(g_shm_lock);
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

    IpcMessage msg{};
    memcpy(&msg, reinterpret_cast<const void*>(msg_ptr), sizeof(IpcMessage));
    msg.sender_pid = proc->pid;

    uint32_t target = (dst_pid == 0) ? __atomic_load_n(&g_compositor_pid, __ATOMIC_RELAXED) : (uint32_t)dst_pid;
    return push_to_inbox(target, msg);
}

extern "C" void ipc_kernel_send(uint32_t dst_pid, uint32_t type, uint64_t a0) {
    IpcMessage msg{};
    msg.sender_pid = 0;
    msg.type = type;
    msg.a0 = a0;
    push_to_inbox(dst_pid, msg);
}

extern "C" int64_t sys_sysinfo(uint64_t out_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (!is_user_range(out_ptr, sizeof(SysInfo))) return -1;
    auto* out = reinterpret_cast<SysInfo*>(out_ptr);
    out->total_ram = pmm::total_memory();
    return 0;
}

extern "C" int64_t sys_ipc_recv(uint64_t out_ptr, uint64_t blocking, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || proc->pid >= MAX_PROCS || !is_user_range(out_ptr, sizeof(IpcMessage))) return -1;

    Inbox& box = g_inboxes[proc->pid];
    IpcMessage msg{};
    for (;;) {
        bool got = false;
        {
            ScopedIrqLock guard(g_ipc_lock);
            ensure_inbox_event_locked(box);
            if (box.count > 0) {
                msg = box.msgs[box.head];
                box.head = (box.head + 1) % INBOX_CAP;
                box.count--;
                if (box.count == 0) {
                    obmgr::ob_reset(&box.event);
                }
                got = true;
            }
        }
        if (got) break;
        if (!blocking) return 0;
        obmgr::wait_one(&box.event, obmgr::WAIT_INFINITE);
    }

    memcpy(reinterpret_cast<void*>(out_ptr), &msg, sizeof(IpcMessage));
    return 1;
}

extern "C" int64_t sys_ipc_inbox_handle(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || proc->pid == 0 || proc->pid >= MAX_PROCS) return -1;

    Inbox& box = g_inboxes[proc->pid];
    {
        ScopedIrqLock guard(g_ipc_lock);
        ensure_inbox_event_locked(box);
    }

    obmgr::Handle h = proc->handles.alloc(&box.event, obmgr::OB_RIGHT_READ);
    return (h == obmgr::INVALID_HANDLE) ? -1 : static_cast<int64_t>(h);
}

extern "C" int64_t sys_ipc_port_create(uint64_t name_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc) return -1;

    char name[32] = {};
    if (name_ptr != 0) {
        if (!copy_user_str(name, sizeof(name), name_ptr)) return -1;
    }

    auto* msgs = static_cast<IpcMessage*>(kmalloc(sizeof(IpcMessage) * PORT_QUEUE_CAP));
    if (!msgs) return -1;

    auto* port = new PortObject();
    if (!port) {
        kfree(msgs);
        return -1;
    }

    size_t i = 0;
    for (; name[i] && i + 1 < sizeof(port->ob_name); ++i) port->ob_name[i] = name[i];
    port->ob_name[i] = '\0';

    obmgr::ob_init_header(port, &g_port_ob_type, port->ob_name, obmgr::OB_FLAG_NONE);
    obmgr::ob_init_waitable(port, obmgr::WaitType::ManualReset, false);
    port->is_async = true;
    port->owner_pid = proc->pid;
    port->msgs = msgs;
    port->head = 0;
    port->tail = 0;
    port->count = 0;

    if (name[0] != '\0') {
        char path[64] = "\\Ports\\";
        size_t p = 7;
        for (size_t j = 0; name[j] && p + 1 < sizeof(path); ++j) path[p++] = name[j];
        path[p] = '\0';

        if (!obmgr::ob_insert(path, port)) {
            obmgr::ob_deref(port);
            return -1;
        }
    }

    obmgr::Handle h = proc->handles.alloc(port, obmgr::OB_RIGHT_ALL);
    obmgr::ob_deref(port);
    return (h == obmgr::INVALID_HANDLE) ? -1 : static_cast<int64_t>(h);
}

extern "C" int64_t sys_ipc_port_send(uint64_t handle, uint64_t msg_ptr, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || !is_user_range(msg_ptr, sizeof(IpcMessage))) return -1;

    auto* port = proc->handles.get_as<PortObject>(
        static_cast<obmgr::Handle>(handle),
        obmgr::ObjectTag::Port,
        obmgr::OB_RIGHT_WRITE
    );
    if (!port) return -1;

    IpcMessage msg{};
    memcpy(&msg, reinterpret_cast<const void*>(msg_ptr), sizeof(IpcMessage));
    msg.sender_pid = proc->pid;

    int64_t ret = -1;
    if (!port->is_async) {
        ret = push_to_inbox(port->owner_pid, msg);
    } else {
        ScopedIrqLock guard(port->lock);
        if (port->msgs && port->count < PORT_QUEUE_CAP) {
            port->msgs[port->tail] = msg;
            port->tail = (port->tail + 1) % PORT_QUEUE_CAP;
            port->count++;
            obmgr::ob_signal(port);
            ret = 0;
        }
    }

    obmgr::ob_deref(port);
    return ret;
}

extern "C" int64_t sys_ipc_port_recv(uint64_t handle, uint64_t out_ptr, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || !is_user_range(out_ptr, sizeof(IpcMessage))) return -1;

    auto* port = proc->handles.get_as<PortObject>(
        static_cast<obmgr::Handle>(handle),
        obmgr::ObjectTag::Port,
        obmgr::OB_RIGHT_READ
    );
    if (!port) return -1;

    int64_t ret = -1;
    IpcMessage msg{};
    if (port->is_async) {
        ScopedIrqLock guard(port->lock);
        if (port->msgs && port->count > 0) {
            msg = port->msgs[port->head];
            port->head = (port->head + 1) % PORT_QUEUE_CAP;
            port->count--;
            if (port->count == 0) {
                obmgr::ob_reset(port);
            }
            ret = 1;
        } else {
            ret = 0;
        }
    }

    obmgr::ob_deref(port);
    if (ret == 1) {
        memcpy(reinterpret_cast<void*>(out_ptr), &msg, sizeof(IpcMessage));
    }
    return ret;
}

extern "C" int64_t sys_yield(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    scheduler::yield_cpu_now();
    return 0;
}

extern "C" int64_t sys_getpid(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    return proc ? (int64_t)proc->pid : -1;
}

extern "C" int64_t sys_clipboard_set(uint64_t data_ptr, uint64_t len, uint64_t, uint64_t, uint64_t) {
    if (len == 0) {
        ScopedIrqLock guard(g_clip_lock);
        g_clipboard[0] = '\0';
        g_clipboard_len = 0;
        return 0;
    }

    if (len >= CLIPBOARD_CAP) len = CLIPBOARD_CAP - 1;
    if (!is_user_range(data_ptr, static_cast<size_t>(len))) return -1;

    char tmp[CLIPBOARD_CAP];
    memcpy(tmp, reinterpret_cast<const void*>(data_ptr), static_cast<size_t>(len));
    tmp[len] = '\0';

    ScopedIrqLock guard(g_clip_lock);
    memcpy(g_clipboard, tmp, static_cast<size_t>(len) + 1);
    g_clipboard_len = static_cast<size_t>(len);
    return static_cast<int64_t>(len);
}

extern "C" int64_t sys_clipboard_get(uint64_t out_ptr, uint64_t max_len, uint64_t, uint64_t, uint64_t) {
    if (out_ptr == 0) {
        ScopedIrqLock guard(g_clip_lock);
        return static_cast<int64_t>(g_clipboard_len);
    }
    if (max_len == 0 || !is_user_range(out_ptr, static_cast<size_t>(max_len))) return -1;

    char tmp[CLIPBOARD_CAP];
    size_t copy_len = 0;
    {
        ScopedIrqLock guard(g_clip_lock);
        copy_len = g_clipboard_len;
        if (copy_len >= static_cast<size_t>(max_len)) {
            copy_len = static_cast<size_t>(max_len) - 1;
        }
        if (copy_len > 0) {
            memcpy(tmp, g_clipboard, copy_len);
        }
    }

    tmp[copy_len] = '\0';
    memcpy(reinterpret_cast<void*>(out_ptr), tmp, copy_len + 1);
    return static_cast<int64_t>(copy_len);
}

extern "C" int64_t sys_shm_unmap(uint64_t shm_id, uint64_t vaddr, uint64_t, uint64_t, uint64_t) {
    auto* proc = scheduler::current();
    if (!proc || shm_id == 0 || shm_id >= MAX_SHM_OBJECTS) return -1;
    if (vaddr < SHM_BASE || (vaddr & 0xFFFULL) != 0) return -1;

    uint32_t bit = 1u << proc->pid;
    uint32_t page_count = 0;
    uint64_t first_phys = 0;

    {
        ScopedIrqLock guard(g_shm_lock);
        ShmObject& shm = g_shms[shm_id];
        if (!shm.used || !(shm.mapped_mask & bit) || shm.page_count == 0 || !shm.frames) {
            return -1;
        }
        page_count = shm.page_count;
        first_phys = shm.frames[0];
    }

    uint64_t bytes = static_cast<uint64_t>(page_count) * PAGE_SIZE;
    if (vaddr + bytes < vaddr || vaddr + bytes >= USER_ADDR_LIMIT) return -1;
    if (vmm::translate(vaddr) != first_phys) return -1;

    for (uint32_t i = 0; i < page_count; i++) {
        vmm::unmap_page(vaddr + static_cast<uint64_t>(i) * PAGE_SIZE);
    }

    uint64_t* frames_to_free = nullptr;
    uint32_t free_pages = 0;
    {
        ScopedIrqLock guard(g_shm_lock);
        ShmObject& shm = g_shms[shm_id];
        if (shm.used && (shm.mapped_mask & bit)) {
            shm.mapped_mask &= ~bit;
            if (shm.mapped_mask == 0) {
                frames_to_free = shm.frames;
                free_pages = shm.page_count;
                shm = {};
            }
        }
    }

    if (frames_to_free) {
        remove_section_ob(static_cast<uint32_t>(shm_id));
        for (uint32_t p = 0; p < free_pages; p++) {
            pmm::free_frame(frames_to_free[p]);
        }
        kfree(frames_to_free);
    }

    return 0;
}