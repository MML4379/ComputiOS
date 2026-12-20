#include <obmgr/wait.hpp>
#include <obmgr/namespace.hpp>
#include <arch/x86_64/apic.hpp>
#include <libk/spinlock.hpp>
#include <proc/scheduler.hpp>

namespace obmgr {
    namespace {
        Spinlock g_wait_lock;

        const ObjectType g_event_type = {
            "Event",
            ObjectTag::Event,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
        };

        void link_block_locked(ObjectHeader* obj, WaitBlock* wb) {
            wb->obj = obj;
            wb->prev = obj->wait.tail;
            wb->next = nullptr;
            wb->linked = true;
            if (obj->wait.tail) {
                obj->wait.tail->next = wb;
            } else {
                obj->wait.head = wb;
            }
            obj->wait.tail = wb;
        }

        void unlink_block_locked(WaitBlock* wb) {
            if (!wb || !wb->linked || !wb->obj) return;
            DispatcherHeader& dh = wb->obj->wait;
            if (wb->prev) wb->prev->next = wb->next;
            else dh.head = wb->next;
            if (wb->next) wb->next->prev = wb->prev;
            else dh.tail = wb->prev;
            wb->prev = nullptr;
            wb->next = nullptr;
            wb->linked = false;
        }
    }

    void ob_init_waitable(ObjectHeader* obj, WaitType type, bool initial_signaled) {
        if (!obj) return;
        obj->wait.type = type;
        obj->wait.signaled = initial_signaled;
        obj->wait.head = nullptr;
        obj->wait.tail = nullptr;
    }

    void ob_init_event(EventObject* ev, const char* name, bool manual_reset, bool initial_signaled, uint32_t flags) {
        if (!ev) return;
        ob_init_header(ev, &g_event_type, name, flags);
        ob_init_waitable(ev, manual_reset ? WaitType::ManualReset : WaitType::AutoReset, initial_signaled);
    }

    EventObject* ob_create_event(const char* name, bool manual_reset, bool initial_signaled) {
        auto* ev = new EventObject();
        if (!ev) return nullptr;

        ob_init_event(ev, name, manual_reset, initial_signaled, OB_FLAG_NONE);

        if (name && name[0]) {
            char path[96];
            size_t p = 0;
            if (name[0] == '\\' || name[0] == '/') {
                for (size_t i = 0; name[i] && p + 1 < sizeof(path); i++) path[p++] = name[i];
            } else {
                const char* prefix = "\\Events\\";
                for (size_t i = 0; prefix[i] && p + 1 < sizeof(path); i++) path[p++] = prefix[i];
                for (size_t i = 0; name[i] && p + 1 < sizeof(path); i++) path[p++] = name[i];
            }
            path[p] = '\0';

            if (!ob_insert(path, ev)) {
                ob_deref(ev);
                return nullptr;
            }
        }
        return ev;
    }

    void ob_signal(ObjectHeader* obj) {
        if (!obj) return;
        bool woke = false;
        {
            ScopedIrqLock guard(g_wait_lock);
            if (obj->wait.type == WaitType::None) return;

            if (obj->wait.type == WaitType::AutoReset) {
                bool handed_off = false;
                WaitBlock* cur = obj->wait.head;
                while (cur) {
                    WaitBlock* next = cur->next;
                    unlink_block_locked(cur);
                    if (cur->thread && cur->thread->wait_result == -1) {
                        cur->thread->wait_result = cur->index;
                        if (scheduler::wake_thread(cur->thread)) woke = true;
                        handed_off = true;
                        break;
                    }
                    cur = next;
                }
                obj->wait.signaled = !handed_off;
            } else {
                obj->wait.signaled = true;
                WaitBlock* cur = obj->wait.head;
                while (cur) {
                    WaitBlock* next = cur->next;
                    unlink_block_locked(cur);
                    if (cur->thread && cur->thread->wait_result == -1) {
                        cur->thread->wait_result = cur->index;
                        if (scheduler::wake_thread(cur->thread)) woke = true;
                    }
                    cur = next;
                }
            }
        }

        if (woke) {
            scheduler::kick_idle_cpu();
        }
    }

    void ob_reset(ObjectHeader* obj) {
        if (!obj) return;
        ScopedIrqLock guard(g_wait_lock);
        if (obj->wait.type == WaitType::None) return;
        obj->wait.signaled = false;
    }

    int64_t wait_one(ObjectHeader* obj, uint64_t timeout_ms) {
        if (!obj) return WAIT_ERROR;
        ObjectHeader* arr[1] = { obj };
        return wait_any(arr, 1, timeout_ms);
    }

    int64_t wait_any(ObjectHeader** objs, uint32_t count, uint64_t timeout_ms) {
        if (!objs || count == 0 || count > MAX_WAIT_OBJECTS) return WAIT_ERROR;

        scheduler::Thread* cur = scheduler::current_thread();
        if (!cur) return WAIT_ERROR;

        if (cur->proc && cur->proc->exiting) {
            scheduler::exit_current_thread(cur->proc->exit_code);
        }

        for (uint32_t i = 0; i < count; i++) {
            if (!objs[i] || objs[i]->wait.type == WaitType::None) return WAIT_ERROR;
        }

        WaitBlock blocks[MAX_WAIT_OBJECTS];

        uint64_t rflags = g_wait_lock.lock_irqsave();

        for (uint32_t i = 0; i < count; i++) {
            if (objs[i]->wait.signaled) {
                if (objs[i]->wait.type == WaitType::AutoReset) {
                    objs[i]->wait.signaled = false;
                }
                g_wait_lock.unlock_irqrestore(rflags);
                return static_cast<int64_t>(i);
            }
        }

        if (timeout_ms == 0) {
            g_wait_lock.unlock_irqrestore(rflags);
            return WAIT_TIMEOUT;
        }

        uint64_t deadline = 0;
        if (timeout_ms != WAIT_INFINITE) {
            if (!apic::enabled()) {
                g_wait_lock.unlock_irqrestore(rflags);
                return WAIT_TIMEOUT;
            }
            deadline = apic::uptime_ms() + timeout_ms;
            if (deadline == 0) deadline = 1;
        }

        cur->wait_result = -1;
        for (uint32_t i = 0; i < count; i++) {
            blocks[i].prev = nullptr;
            blocks[i].next = nullptr;
            blocks[i].thread = cur;
            blocks[i].obj = objs[i];
            blocks[i].index = static_cast<int32_t>(i);
            blocks[i].linked = false;
            link_block_locked(objs[i], &blocks[i]);
        }

        scheduler::block_current(deadline);
        g_wait_lock.unlock();

        // Yield with IF still cleared so a concurrent wakeup cannot be lost before schedule()
        scheduler::yield_cpu_now();

        g_wait_lock.lock();
        for (uint32_t i = 0; i < count; i++) {
            unlink_block_locked(&blocks[i]);
        }
        int32_t result = cur->wait_result;
        scheduler::clear_current_deadline();
        g_wait_lock.unlock_irqrestore(rflags);

        if (cur->proc && cur->proc->exiting) {
            scheduler::exit_current_thread(cur->proc->exit_code);
        }

        return static_cast<int64_t>(result);
    }

    void ob_check_wait_timeouts(uint64_t now_ms) {
        if (!scheduler::has_timed_waiters()) return;

        bool woke = false;
        {
            ScopedIrqLock guard(g_wait_lock);
            woke = scheduler::wake_expired_waiters(now_ms);
        }

        if (woke) {
            scheduler::kick_idle_cpu();
        }
    }
}