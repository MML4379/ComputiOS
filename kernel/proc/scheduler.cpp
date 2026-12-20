#include "scheduler.hpp"
#include <arch/x86_64/tss.hpp>
#include <arch/x86_64/apic.hpp>
#include <arch/x86_64/cpu_local.hpp>
#include <mm/vmm.hpp>
#include <mm/memory_manager.hpp>
#include <mm/heap.hpp>
#include <libk/memory.hpp>
#include <libk/kprint.hpp>
#include <libk/spinlock.hpp>
#include <ipc/sys_ipc.hpp>
#include <obmgr/process.hpp>
#include <obmgr/wait.hpp>
#include <ipc/sys_udm.hpp>

extern "C" uint8_t kernel_stack_top[];

namespace scheduler {
    static constexpr int MAX_PROCS = 32;
    static constexpr int MAX_THREADS = 128;
    static constexpr size_t KSTACK_SIZE = 16384;
    static constexpr uint64_t USER_CODE = 0x0000008000000000ull;
    static constexpr uint64_t USER_STACK = 0x0000008000010000ull;
    static constexpr uint64_t MMAP_BASE = 0x0000010000000000ull;
    static constexpr uint64_t SHM_BASE = 0x0000020000000000ull;
    static constexpr uint64_t THREAD_STACK_BASE = 0x0000028000000000ull;
    static constexpr uint64_t THREAD_STACK_STRIDE = 131072ull;
    static constexpr size_t THREAD_STACK_PAGES = 16;

    struct ExitRecord {
        bool valid;
        uint32_t owner_id;
        int64_t exit_code;
    };

    static Spinlock g_sched_lock;
    static Process g_procs[MAX_PROCS];
    static Thread g_threads[MAX_THREADS];
    static ExitRecord g_proc_exited[MAX_PROCS];
    static uint32_t g_proc_waiter[MAX_PROCS];
    static ExitRecord g_thread_exited[MAX_THREADS];
    static uint32_t g_thread_waiter[MAX_THREADS];
    static uint32_t g_timed_waiter_count = 0;
    static int g_next_proc_slot = 1;
    static int g_next_thread_slot = 1;
    static int g_rr_cursor = 0;
    static bool g_ready = false;

    static_assert(sizeof(InterruptFrame) == 176, "InterruptFrame size mismatch");
    static_assert(__builtin_offsetof(InterruptFrame, rip) == 136, "rip offset mismatch");
    static_assert(alignof(Thread) >= 16, "Thread must be 16-byte aligned for FXSAVE");

    static inline uint64_t read_cr3() {
        uint64_t cr3;
        asm volatile("mov %%cr3, %0" : "=r"(cr3));
        return cr3;
    }

    static inline void write_cr3(uint64_t cr3) {
        asm volatile("mov %0, %%cr3" :: "r"(cr3) : "memory");
    }

    static inline void fx_save(uint8_t area[512]) {
        asm volatile("fxsave64 %0" : "=m"(*area) :: "memory");
    }

    static inline void fx_restore(const uint8_t area[512]) {
        asm volatile("fxrstor64 %0" :: "m"(*area) : "memory");
    }

    static void init_fx_area(uint8_t area[512]) {
        memset(area, 0, 512);
        *reinterpret_cast<uint16_t*>(area + 0) = 0x037Fu;
        *reinterpret_cast<uint32_t*>(area + 24) = 0x1F80u;
    }

    static void reset_process(Process& p) {
        p.pid = 0;
        p.parent_pid = 0;
        p.caps = 0;
        p.exit_code = 0;
        p.state = State::UNUSED;
        p.exiting = false;
        p.live_threads = 0;
        p.thread_count = 0;
        p.cpu_ticks = 0;
        memset(p.name, 0, sizeof(p.name));
        p.cr3 = 0;
        p.mmap_next = 0;
        p.shm_next = 0;
        p.thread_stack_next = 0;
        p.ob_proc = nullptr;
        memset(p.fds, 0, sizeof(p.fds));
        p.handles.init();
    }

    static void reset_thread(Thread& t) {
        t.tid = 0;
        t.pid = 0;
        t.proc = nullptr;
        t.ob_thread = nullptr;
        t.state = State::UNUSED;
        t.is_idle = false;
        t.running_cpu = -1;
        t.wait_result = -1;
        t.wake_deadline_ms = 0;
        t.exit_code = 0;
        t.kernel_stack_base = 0;
        t.kernel_stack_top = 0;
        t.saved_rsp = 0;
        t.user_stack_base = 0;
        init_fx_area(t.fx_area);
    }

    static int alloc_proc_slot_locked() {
        for (int n = 0; n < MAX_PROCS - 1; n++) {
            int idx = g_next_proc_slot;
            g_next_proc_slot = (g_next_proc_slot + 1 >= MAX_PROCS) ? 1 : (g_next_proc_slot + 1);
            if (g_procs[idx].state == State::UNUSED && g_proc_waiter[idx] == 0) {
                g_proc_exited[idx] = {};
                return idx;
            }
        }
        return -1;
    }

    static int alloc_thread_slot_locked() {
        for (int n = 0; n < MAX_THREADS - 1; n++) {
            int idx = g_next_thread_slot;
            g_next_thread_slot = (g_next_thread_slot + 1 >= MAX_THREADS) ? 1 : (g_next_thread_slot + 1);
            if (g_threads[idx].state == State::UNUSED && g_thread_waiter[idx] == 0) {
                g_thread_exited[idx] = {};
                return idx;
            }
        }
        return -1;
    }

    static void copy_image_name(char dst[32], const char* name) {
        const char* base = name ? name : "user";
        for (const char* s = base; *s; ++s) {
            if (*s == '/' || *s == '\\') base = s + 1;
        }
        int ni = 0;
        for (; base[ni] && ni < 31; ++ni) dst[ni] = base[ni];
        dst[ni] = '\0';
    }

    void init() {
        for (int i = 0; i < MAX_PROCS; i++) {
            reset_process(g_procs[i]);
            g_proc_exited[i] = {};
            g_proc_waiter[i] = 0;
        }
        for (int i = 0; i < MAX_THREADS; i++) {
            reset_thread(g_threads[i]);
            g_thread_exited[i] = {};
            g_thread_waiter[i] = 0;
        }

        CpuLocal* bsp = cpu_local();

        Process& kproc = g_procs[0];
        kproc.pid = 0;
        kproc.state = State::RUNNING;
        kproc.cr3 = read_cr3();
        kproc.live_threads = 1;
        kproc.thread_count = 1;
        copy_image_name(kproc.name, "cposkrnl");

        Thread& kt = g_threads[0];
        kt.tid = 0;
        kt.pid = 0;
        kt.proc = &kproc;
        kt.state = State::RUNNING;
        kt.is_idle = true;
        kt.running_cpu = 0;
        kt.kernel_stack_top = bsp->kernel_stack_top;

        bsp->current_thread = &kt;
        bsp->idle_thread = &kt;
        bsp->prev_thread = nullptr;

        g_timed_waiter_count = 0;
        g_next_proc_slot = 1;
        g_next_thread_slot = 1;
        g_rr_cursor = 0;
        g_ready = true;

        kproc.ob_proc = obmgr::ob_register_process(0, "cposkrnl", &kproc, obmgr::OB_FLAG_PERMANENT);
        if (kproc.ob_proc) obmgr::ob_ref(kproc.ob_proc);
        kt.ob_thread = obmgr::ob_register_thread(0, 0, &kt, obmgr::OB_FLAG_PERMANENT);
        if (kt.ob_thread) obmgr::ob_ref(kt.ob_thread);
    }

    void init_ap() {
        CpuLocal* cpu = cpu_local();
        int tid = -1;
        {
            ScopedIrqLock guard(g_sched_lock);
            tid = alloc_thread_slot_locked();
            if (tid < 0) return;

            Thread& idle = g_threads[tid];
            reset_thread(idle);
            idle.tid = (uint32_t)tid;
            idle.pid = 0;
            idle.proc = &g_procs[0];
            idle.state = State::RUNNING;
            idle.is_idle = true;
            idle.running_cpu = (int32_t)cpu->cpu_id;
            idle.kernel_stack_top = cpu->kernel_stack_top;

            g_procs[0].live_threads++;
            g_procs[0].thread_count++;

            cpu->current_thread = &idle;
            cpu->idle_thread = &idle;
            cpu->prev_thread = nullptr;
        }

        obmgr::ThreadObject* to = obmgr::ob_register_thread((uint32_t)tid, 0, &g_threads[tid], obmgr::OB_FLAG_PERMANENT);
        if (to) {
            obmgr::ob_ref(to);
            g_threads[tid].ob_thread = to;
        }
    }

    int create_user_process(const void* code, size_t code_size) {
        if (!code || code_size == 0 || code_size > 4096) return -1;

        uint64_t cr3 = vmm::create_address_space();
        if (!cr3) return -1;

        uint64_t code_phys = pmm::alloc_frame();
        uint64_t stack_phys = pmm::alloc_frame();
        if (!code_phys || !stack_phys) {
            if (code_phys) pmm::free_frame(code_phys);
            if (stack_phys) pmm::free_frame(stack_phys);
            vmm::destroy_address_space(cr3);
            return -1;
        }

        memset((void*)code_phys, 0, 4096);
        memset((void*)stack_phys, 0, 4096);
        memcpy((void*)code_phys, code, code_size);

        uint64_t uflags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
        if (!vmm::map_page_in(cr3, USER_CODE, code_phys, uflags) ||
            !vmm::map_page_in(cr3, USER_STACK, stack_phys, uflags)) {
            vmm::destroy_address_space(cr3);
            return -1;
        }

        int pid = spawn_address_space(cr3, USER_CODE, USER_STACK + 4096, "user_raw");
        if (pid < 0) {
            vmm::destroy_address_space(cr3);
        }
        return pid;
    }

    int spawn_address_space(uint64_t cr3, uint64_t entry_rip, uint64_t user_rsp, const char* name) {
        if (!cr3 || !entry_rip || !user_rsp) return -1;

        reap();

        uint8_t* kstack = (uint8_t*)kmalloc(KSTACK_SIZE);
        if (!kstack) return -1;

        uint64_t ktop = ((uint64_t)(kstack + KSTACK_SIZE)) & ~0xFull;
        InterruptFrame* f = (InterruptFrame*)(ktop - sizeof(InterruptFrame));
        memset(f, 0, sizeof(InterruptFrame));
        f->rip = entry_rip;
        f->cs = 0x23;
        f->rflags = 0x202;
        f->rsp = user_rsp;
        f->ss = 0x1B;

        int pslot = -1;
        int tslot = -1;
        {
            ScopedIrqLock guard(g_sched_lock);
            pslot = alloc_proc_slot_locked();
            if (pslot >= 0) {
                tslot = alloc_thread_slot_locked();
            }
            if (pslot < 0 || tslot < 0) {
                kfree(kstack);
                return -1;
            }

            Process* parent = current();
            Process& p = g_procs[pslot];
            reset_process(p);
            p.pid = (uint32_t)pslot;
            p.parent_pid = parent ? parent->pid : 0;
            p.state = State::RUNNING;
            p.live_threads = 1;
            p.thread_count = 1;
            p.cr3 = cr3;
            p.mmap_next = MMAP_BASE;
            p.shm_next = SHM_BASE;
            p.thread_stack_next = THREAD_STACK_BASE;
            copy_image_name(p.name, name);

            Thread& t = g_threads[tslot];
            reset_thread(t);
            t.tid = (uint32_t)tslot;
            t.pid = p.pid;
            t.proc = &p;
            t.state = State::INIT;
            t.kernel_stack_base = (uint64_t)kstack;
            t.kernel_stack_top = ktop;
            t.saved_rsp = (uint64_t)f;
        }

        obmgr::ProcessObject* po = obmgr::ob_register_process(g_procs[pslot].pid, g_procs[pslot].name, &g_procs[pslot]);
        if (po) obmgr::ob_ref(po);
        obmgr::ThreadObject* to = obmgr::ob_register_thread(g_threads[tslot].tid, g_procs[pslot].pid, &g_threads[tslot]);
        if (to) obmgr::ob_ref(to);

        {
            ScopedIrqLock guard(g_sched_lock);
            g_procs[pslot].ob_proc = po;
            g_threads[tslot].ob_thread = to;
            if (g_threads[tslot].state == State::INIT) {
                g_threads[tslot].state = State::READY;
            }
        }

        kick_idle_cpu();
        return pslot;
    }

    int create_thread(uint64_t entry_rip, uint64_t arg0, uint64_t arg1, uint64_t user_rsp) {
        if (!entry_rip) return -1;

        Process* proc = current();
        if (!proc || proc->pid == 0 || proc->exiting) return -1;

        reap();

        uint64_t stack_base = 0;
        uint64_t final_user_rsp = 0;
        uint64_t cr3 = proc->cr3;

        if (user_rsp == 0) {
            {
                ScopedIrqLock guard(g_sched_lock);
                if (proc->exiting) return -1;
                if (proc->thread_stack_next < THREAD_STACK_BASE) {
                    proc->thread_stack_next = THREAD_STACK_BASE;
                }
                stack_base = proc->thread_stack_next;
                proc->thread_stack_next += THREAD_STACK_STRIDE;
            }

            uint64_t map_base = stack_base + 4096;
            uint64_t uflags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
            for (size_t i = 0; i < THREAD_STACK_PAGES; i++) {
                uint64_t phys = pmm::alloc_frame();
                if (!phys) return -1;
                memset((void*)phys, 0, 4096);
                if (!vmm::map_page_in(cr3, map_base + i * 4096, phys, uflags)) {
                    pmm::free_frame(phys);
                    return -1;
                }
            }
            final_user_rsp = map_base + (THREAD_STACK_PAGES * 4096) - 8;
        } else {
            final_user_rsp = (user_rsp & ~0xFull) - 8;
        }

        uint8_t* kstack = (uint8_t*)kmalloc(KSTACK_SIZE);
        if (!kstack) return -1;

        uint64_t ktop = ((uint64_t)(kstack + KSTACK_SIZE)) & ~0xFull;
        InterruptFrame* f = (InterruptFrame*)(ktop - sizeof(InterruptFrame));
        memset(f, 0, sizeof(InterruptFrame));
        f->rdi = arg0;
        f->rsi = arg1;
        f->rip = entry_rip;
        f->cs = 0x23;
        f->rflags = 0x202;
        f->rsp = final_user_rsp;
        f->ss = 0x1B;

        int tslot = -1;
        {
            ScopedIrqLock guard(g_sched_lock);
            if (proc->exiting || proc->state != State::RUNNING) {
                kfree(kstack);
                return -1;
            }

            tslot = alloc_thread_slot_locked();
            if (tslot < 0) {
                kfree(kstack);
                return -1;
            }

            Thread& t = g_threads[tslot];
            reset_thread(t);
            t.tid = (uint32_t)tslot;
            t.pid = proc->pid;
            t.proc = proc;
            t.state = State::INIT;
            t.kernel_stack_base = (uint64_t)kstack;
            t.kernel_stack_top = ktop;
            t.saved_rsp = (uint64_t)f;
            t.user_stack_base = stack_base;

            proc->live_threads++;
            proc->thread_count++;
        }

        obmgr::ThreadObject* to = obmgr::ob_register_thread((uint32_t)tslot, proc->pid, &g_threads[tslot]);
        if (to) obmgr::ob_ref(to);

        {
            ScopedIrqLock guard(g_sched_lock);
            g_threads[tslot].ob_thread = to;
            if (g_threads[tslot].state == State::INIT) {
                g_threads[tslot].state = State::READY;
            }
        }

        kick_idle_cpu();
        return tslot;
    }

    void block_current(uint64_t deadline_ms) {
        ScopedIrqLock guard(g_sched_lock);
        Thread* cur = cpu_local()->current_thread;
        if (!cur || cur->is_idle) return;
        cur->state = State::BLOCKED;
        if (cur->wake_deadline_ms == 0 && deadline_ms != 0) {
            __atomic_add_fetch(&g_timed_waiter_count, 1u, __ATOMIC_RELAXED);
        } else if (cur->wake_deadline_ms != 0 && deadline_ms == 0) {
            __atomic_sub_fetch(&g_timed_waiter_count, 1u, __ATOMIC_RELAXED);
        }
        cur->wake_deadline_ms = deadline_ms;
    }

    void clear_current_deadline() {
        ScopedIrqLock guard(g_sched_lock);
        Thread* cur = cpu_local()->current_thread;
        if (cur && cur->wake_deadline_ms != 0) {
            cur->wake_deadline_ms = 0;
            __atomic_sub_fetch(&g_timed_waiter_count, 1u, __ATOMIC_RELAXED);
        }
    }

    bool wake_thread(Thread* t) {
        if (!t) return false;
        ScopedIrqLock guard(g_sched_lock);
        if (t->wake_deadline_ms != 0) {
            t->wake_deadline_ms = 0;
            __atomic_sub_fetch(&g_timed_waiter_count, 1u, __ATOMIC_RELAXED);
        }
        if (t->state == State::BLOCKED) {
            t->state = State::READY;
            return true;
        }
        return false;
    }

    bool has_timed_waiters() {
        return __atomic_load_n(&g_timed_waiter_count, __ATOMIC_RELAXED) != 0;
    }

    bool wake_expired_waiters(uint64_t now_ms) {
        bool woke = false;
        ScopedIrqLock guard(g_sched_lock);
        for (int i = 1; i < MAX_THREADS; i++) {
            Thread& t = g_threads[i];
            if (t.state == State::BLOCKED && t.wake_deadline_ms != 0 && now_ms >= t.wake_deadline_ms) {
                t.wake_deadline_ms = 0;
                __atomic_sub_fetch(&g_timed_waiter_count, 1u, __ATOMIC_RELAXED);
                if (t.wait_result == -1) {
                    t.wait_result = static_cast<int32_t>(obmgr::WAIT_TIMEOUT);
                }
                t.state = State::READY;
                woke = true;
            }
        }
        return woke;
    }

    void yield_cpu_now() {
        asm volatile("int $77" ::: "memory");
    }

    void kick_idle_cpu() {
        if (!apic::enabled()) return;
        uint32_t total = cpu_count();
        if (total <= 1) return;
        uint32_t me = current_cpu_id();
        for (uint32_t i = 0; i < total; i++) {
            if (i == me) continue;
            CpuLocal* c = cpu_by_id(i);
            if (!c || !__atomic_load_n(&c->online, __ATOMIC_ACQUIRE)) continue;
            Thread* ct = __atomic_load_n(&c->current_thread, __ATOMIC_RELAXED);
            if (ct && ct->is_idle) {
                apic::send_ipi(c->lapic_id, apic::IPI_RESCHED_VEC);
                return;
            }
        }
    }

    uint64_t schedule(InterruptFrame* frame) {
        if (!g_ready) return (uint64_t)frame;

        ScopedIrqLock guard(g_sched_lock);
        CpuLocal* cpu = cpu_local();
        Thread* cur = cpu->current_thread;
        if (!cur) return (uint64_t)frame;

        if (frame->vector == 32) {
            cpu->total_ticks++;
            if (cur->is_idle) {
                cpu->idle_ticks++;
            } else if (cur->proc) {
                __atomic_add_fetch(&cur->proc->cpu_ticks, 1ULL, __ATOMIC_RELAXED);
            }
        }

        cur->saved_rsp = (uint64_t)frame;

        // If a concurrent wake_thread() already promoted cur from BLOCKED -> READY
        // before int $77 entered schedule(), resume cur immediately with zero lost wakeup.
        if (!cur->is_idle && cur->state == State::READY) {
            cur->state = State::RUNNING;
            return (uint64_t)frame;
        }

        Thread* next = nullptr;
        for (int i = 1; i <= MAX_THREADS; i++) {
            int idx = (g_rr_cursor + i) % MAX_THREADS;
            Thread& cand = g_threads[idx];
            if (!cand.is_idle && cand.state == State::READY && cand.running_cpu < 0) {
                next = &cand;
                g_rr_cursor = idx;
                break;
            }
        }

        if (!next) {
            if (!cur->is_idle && cur->state == State::RUNNING) {
                return (uint64_t)frame;
            }
            next = cpu->idle_thread;
        }

        if (next == cur) {
            return (uint64_t)frame;
        }

        if (cur->state == State::RUNNING && !cur->is_idle) {
            cur->state = State::SWITCHING;
        }
        if (!cur->is_idle) {
            cpu->prev_thread = cur;
        } else {
            cpu->prev_thread = nullptr;
        }

        fx_save(cur->fx_area);

        uint64_t old_cr3 = cur->proc ? cur->proc->cr3 : read_cr3();
        uint64_t new_cr3 = next->proc ? next->proc->cr3 : old_cr3;

        next->state = State::RUNNING;
        next->running_cpu = (int32_t)cpu->cpu_id;
        cpu->current_thread = next;

        if (next->kernel_stack_top != 0) {
            tss_set_rsp0(next->kernel_stack_top);
        }
        if (new_cr3 != old_cr3) {
            write_cr3(new_cr3);
        }

        fx_restore(next->fx_area);
        return next->saved_rsp;
    }

    static void cleanup_process(Process& p) {
        p.handles.close_all();
        obmgr::ob_unregister_process(p.pid);
        if (p.ob_proc) {
            obmgr::ob_deref(p.ob_proc);
            p.ob_proc = nullptr;
        }
        if (p.caps & CAP_DRIVER) {
            udm::on_process_exit(p.pid);
        }
        ipc::on_process_exit(p.pid);
        if (p.cr3) {
            vmm::destroy_address_space(p.cr3);
            p.cr3 = 0;
        }
        for (int i = 0; i < MAX_FDS; i++) {
            p.fds[i] = {};
        }
    }

    void reap() {
        for (;;) {
            uint32_t dead_tid = 0;
            uint64_t dead_kstack = 0;
            obmgr::ThreadObject* dead_ob = nullptr;
            bool found = false;

            {
                ScopedIrqLock guard(g_sched_lock);
                for (int i = 1; i < MAX_THREADS; i++) {
                    Thread& t = g_threads[i];
                    if (t.state == State::DEAD && t.running_cpu < 0) {
                        dead_tid = t.tid;
                        dead_kstack = t.kernel_stack_base;
                        dead_ob = t.ob_thread;
                        if (t.proc && t.proc->thread_count > 0) {
                            t.proc->thread_count--;
                        }
                        reset_thread(t);
                        found = true;
                        break;
                    }
                }
            }

            if (!found) break;

            obmgr::ob_unregister_thread(dead_tid);
            if (dead_ob) obmgr::ob_deref(dead_ob);
            if (dead_kstack) kfree((void*)dead_kstack);
        }

        for (;;) {
            int proc_idx = -1;
            uint32_t pid = 0;
            int64_t exit_code = 0;
            char name_copy[32] = {};

            {
                ScopedIrqLock guard(g_sched_lock);
                for (int i = 1; i < MAX_PROCS; i++) {
                    Process& p = g_procs[i];
                    if (p.state == State::DEAD && p.thread_count == 0) {
                        p.state = State::REAPING;
                        proc_idx = i;
                        pid = p.pid;
                        exit_code = p.exit_code;
                        memcpy(name_copy, p.name, sizeof(name_copy));
                        name_copy[31] = '\0';

                        for (int t = 1; t < MAX_THREADS; t++) {
                            if (g_thread_exited[t].valid && g_thread_exited[t].owner_id == pid && g_thread_waiter[t] == 0) {
                                g_thread_exited[t] = {};
                            }
                        }
                        break;
                    }
                }
            }

            if (proc_idx < 0) break;

            uint64_t before = pmm::free_frames();
            cleanup_process(g_procs[proc_idx]);
            uint64_t reclaimed = pmm::free_frames() - before;

            kprintf("SCHEDULER: reaped PID %u (%s, exit=%d, freed %u frames)\n",
                    pid, name_copy[0] ? name_copy : "unknown",
                    (int)exit_code, (uint32_t)reclaimed);

            {
                ScopedIrqLock guard(g_sched_lock);
                reset_process(g_procs[proc_idx]);
            }
        }
    }

    void set_caps(int pid, uint32_t caps) {
        ScopedIrqLock guard(g_sched_lock);
        if (pid >= 0 && pid < MAX_PROCS && g_procs[pid].state != State::UNUSED) {
            g_procs[pid].caps = caps;
        }
    }

    Thread* current_thread() {
        if (!g_ready) return nullptr;
        return cpu_local()->current_thread;
    }

    Process* current() {
        Thread* t = current_thread();
        return t ? t->proc : nullptr;
    }

    uint32_t current_tid() {
        Thread* t = current_thread();
        return t ? t->tid : 0;
    }

    int list_processes(ProcStatInfo* out, uint32_t max_procs) {
        if (!out || max_procs == 0) return -1;

        ScopedIrqLock guard(g_sched_lock);
        uint32_t n = 0;
        int kernel_slot = -1;
        uint64_t user_private_sum = 0;

        for (int i = 0; i < MAX_PROCS && n < max_procs; i++) {
            const Process& p = g_procs[i];
            if (p.state == State::UNUSED || p.state == State::DEAD || p.state == State::REAPING) continue;

            ProcStatInfo& dst = out[n];
            dst.pid = p.pid;
            dst.parent_pid = p.parent_pid;
            dst.thread_count = p.live_threads;
            dst.caps = p.caps;
            dst.handle_count = __atomic_load_n(&p.handles.count, __ATOMIC_RELAXED);
            dst.state = static_cast<uint8_t>(p.state);
            dst._pad[0] = 0;
            dst._pad[1] = 0;
            dst._pad[2] = 0;
            dst.cpu_ticks = __atomic_load_n(&p.cpu_ticks, __ATOMIC_RELAXED);

            if (p.pid == 0) {
                dst.mem_bytes = 0;
                kernel_slot = static_cast<int>(n);
            } else {
                uint64_t priv = 0;
                dst.mem_bytes = vmm::count_process_ram(p.cr3, &priv);
                user_private_sum += priv;
            }

            memcpy(dst.name, p.name, sizeof(dst.name));
            dst.name[31] = '\0';
            n++;
        }

        if (kernel_slot >= 0) {
            uint64_t total_f = pmm::total_frames();
            uint64_t free_f = pmm::free_frames();
            uint64_t alloc_bytes = (total_f > free_f) ? ((total_f - free_f) * 4096ULL) : 0;
            uint64_t user_unique = user_private_sum + ipc::total_shm_bytes();
            out[kernel_slot].mem_bytes = (alloc_bytes > user_unique) ? (alloc_bytes - user_unique) : 0;
        }

        return static_cast<int>(n);
    }

    int kill_process(int pid, int64_t status) {
        if (pid <= 0 || pid >= MAX_PROCS) return -1;

        Process* cur_proc = current();
        if (cur_proc && cur_proc->pid == static_cast<uint32_t>(pid)) {
            exit_current(status);
            return 0;
        }

        obmgr::ProcessObject* proc_to_signal = nullptr;
        obmgr::ThreadObject* threads_to_signal[MAX_THREADS];
        int sig_count = 0;
        bool woke_blocked = false;
        bool need_ipi = false;

        {
            ScopedIrqLock guard(g_sched_lock);
            Process& proc = g_procs[pid];
            if (proc.state == State::UNUSED || proc.state == State::DEAD || proc.state == State::REAPING) {
                return -1;
            }

            if (!proc.exiting) {
                proc.exiting = true;
                proc.exit_code = status;

                g_proc_exited[proc.pid].valid = true;
                g_proc_exited[proc.pid].owner_id = proc.parent_pid;
                g_proc_exited[proc.pid].exit_code = status;

                for (int i = 1; i < MAX_PROCS; i++) {
                    if (g_procs[i].state != State::UNUSED && g_procs[i].parent_pid == proc.pid) {
                        g_procs[i].parent_pid = 0;
                    }
                }
            }

            uint32_t remaining = 0;
            for (int i = 1; i < MAX_THREADS; i++) {
                Thread& t = g_threads[i];
                if (t.state == State::UNUSED || t.pid != proc.pid || t.state == State::DEAD) continue;

                if (t.state == State::BLOCKED) {
                    if (t.wake_deadline_ms != 0) {
                        t.wake_deadline_ms = 0;
                        __atomic_sub_fetch(&g_timed_waiter_count, 1u, __ATOMIC_RELAXED);
                    }
                    t.state = State::READY;
                    woke_blocked = true;
                    remaining++;
                } else {
                    if (t.running_cpu >= 0) need_ipi = true;
                    t.exit_code = status;
                    t.state = State::DEAD;
                    g_thread_exited[i].valid = true;
                    g_thread_exited[i].owner_id = proc.pid;
                    g_thread_exited[i].exit_code = status;
                    if (t.ob_thread && sig_count < MAX_THREADS) {
                        obmgr::ob_ref(t.ob_thread);
                        threads_to_signal[sig_count++] = t.ob_thread;
                    }
                }
            }

            proc.live_threads = remaining;
            if (remaining == 0) {
                proc.state = State::DEAD;
                if (proc.ob_proc) {
                    obmgr::ob_ref(proc.ob_proc);
                    proc_to_signal = proc.ob_proc;
                }
            }
        }

        for (int i = 0; i < sig_count; i++) {
            obmgr::ob_signal(threads_to_signal[i]);
            obmgr::ob_deref(threads_to_signal[i]);
        }
        if (proc_to_signal) {
            obmgr::ob_signal(proc_to_signal);
            obmgr::ob_deref(proc_to_signal);
        }
        if (need_ipi && apic::enabled()) {
            apic::broadcast_ipi(apic::IPI_RESCHED_VEC);
        } else if (woke_blocked) {
            kick_idle_cpu();
        }

        reap();
        return 0;
    }

    void exit_current(int64_t status) {
        Thread* cur = current_thread();
        if (!cur || !cur->proc || cur->proc->pid == 0) return;

        Process& proc = *cur->proc;
        obmgr::ProcessObject* proc_to_signal = nullptr;
        obmgr::ThreadObject* threads_to_signal[MAX_THREADS];
        int sig_count = 0;
        bool woke_blocked = false;

        {
            ScopedIrqLock guard(g_sched_lock);
            if (!proc.exiting) {
                proc.exiting = true;
                proc.exit_code = status;

                g_proc_exited[proc.pid].valid = true;
                g_proc_exited[proc.pid].owner_id = proc.parent_pid;
                g_proc_exited[proc.pid].exit_code = status;

                for (int i = 1; i < MAX_PROCS; i++) {
                    if (g_procs[i].state != State::UNUSED && g_procs[i].parent_pid == proc.pid) {
                        g_procs[i].parent_pid = 0;
                    }
                }
            }

            uint32_t remaining = 0;
            for (int i = 1; i < MAX_THREADS; i++) {
                Thread& t = g_threads[i];
                if (t.state == State::UNUSED || t.pid != proc.pid || t.state == State::DEAD) continue;

                if (&t != cur && t.state == State::BLOCKED) {
                    // Wake blocked sibling so it unlinks its WaitBlocks and exits cleanly
                    if (t.wake_deadline_ms != 0) {
                        t.wake_deadline_ms = 0;
                        __atomic_sub_fetch(&g_timed_waiter_count, 1u, __ATOMIC_RELAXED);
                    }
                    t.state = State::READY;
                    woke_blocked = true;
                    remaining++;
                } else {
                    t.exit_code = status;
                    t.state = State::DEAD;
                    g_thread_exited[i].valid = true;
                    g_thread_exited[i].owner_id = proc.pid;
                    g_thread_exited[i].exit_code = status;
                    if (t.ob_thread && sig_count < MAX_THREADS) {
                        obmgr::ob_ref(t.ob_thread);
                        threads_to_signal[sig_count++] = t.ob_thread;
                    }
                }
            }

            proc.live_threads = remaining;
            if (remaining == 0) {
                proc.state = State::DEAD;
                if (proc.ob_proc) {
                    obmgr::ob_ref(proc.ob_proc);
                    proc_to_signal = proc.ob_proc;
                }
            }
        }

        for (int i = 0; i < sig_count; i++) {
            obmgr::ob_signal(threads_to_signal[i]);
            obmgr::ob_deref(threads_to_signal[i]);
        }
        if (proc_to_signal) {
            obmgr::ob_signal(proc_to_signal);
            obmgr::ob_deref(proc_to_signal);
        }
        if (woke_blocked) {
            kick_idle_cpu();
        }

        asm volatile("cli" ::: "memory");
        for (;;) {
            yield_cpu_now();
        }
    }

    void exit_current_thread(int64_t status) {
        Thread* cur = current_thread();
        if (!cur || !cur->proc || cur->proc->pid == 0) return;

        Process& proc = *cur->proc;
        obmgr::ThreadObject* thread_to_signal = nullptr;
        obmgr::ProcessObject* proc_to_signal = nullptr;

        {
            ScopedIrqLock guard(g_sched_lock);
            cur->exit_code = status;
            cur->state = State::DEAD;

            g_thread_exited[cur->tid].valid = true;
            g_thread_exited[cur->tid].owner_id = proc.pid;
            g_thread_exited[cur->tid].exit_code = status;

            if (cur->ob_thread) {
                obmgr::ob_ref(cur->ob_thread);
                thread_to_signal = cur->ob_thread;
            }

            if (proc.live_threads > 0) {
                proc.live_threads--;
            }
            if (proc.live_threads == 0) {
                if (!proc.exiting) {
                    proc.exiting = true;
                    proc.exit_code = status;
                    g_proc_exited[proc.pid].valid = true;
                    g_proc_exited[proc.pid].owner_id = proc.parent_pid;
                    g_proc_exited[proc.pid].exit_code = status;

                    for (int i = 1; i < MAX_PROCS; i++) {
                        if (g_procs[i].state != State::UNUSED && g_procs[i].parent_pid == proc.pid) {
                            g_procs[i].parent_pid = 0;
                        }
                    }
                }
                proc.state = State::DEAD;
                if (proc.ob_proc) {
                    obmgr::ob_ref(proc.ob_proc);
                    proc_to_signal = proc.ob_proc;
                }
            }
        }

        if (thread_to_signal) {
            obmgr::ob_signal(thread_to_signal);
            obmgr::ob_deref(thread_to_signal);
        }
        if (proc_to_signal) {
            obmgr::ob_signal(proc_to_signal);
            obmgr::ob_deref(proc_to_signal);
        }

        asm volatile("cli" ::: "memory");
        for (;;) {
            yield_cpu_now();
        }
    }

    int wait_pid(int pid, int64_t* out_status) {
        Process* cur_proc = current();
        if (!cur_proc || pid <= 0 || pid >= MAX_PROCS) return -1;
        uint32_t me = cur_proc->pid;

        obmgr::ProcessObject* wait_obj = nullptr;
        {
            ScopedIrqLock guard(g_sched_lock);
            Process& child = g_procs[pid];
            bool is_living_child =
                (child.state != State::UNUSED && child.state != State::DEAD && child.state != State::REAPING) &&
                (child.parent_pid == me);
            bool is_exited_child =
                g_proc_exited[pid].valid && (g_proc_exited[pid].owner_id == me);

            if (!is_living_child && !is_exited_child) {
                return -1;
            }
            g_proc_waiter[pid] = me;
            if (!g_proc_exited[pid].valid && child.ob_proc) {
                wait_obj = child.ob_proc;
                obmgr::ob_ref(wait_obj);
            }
        }

        if (wait_obj) {
            obmgr::wait_one(wait_obj, obmgr::WAIT_INFINITE);
            obmgr::ob_deref(wait_obj);
        }

        int64_t code = 0;
        for (;;) {
            bool done = false;
            {
                ScopedIrqLock guard(g_sched_lock);
                if (g_proc_exited[pid].valid) {
                    code = g_proc_exited[pid].exit_code;
                    g_proc_exited[pid].valid = false;
                    g_proc_waiter[pid] = 0;
                    done = true;
                }
            }
            if (done) break;
            yield_cpu_now();
        }

        reap();
        if (out_status) *out_status = code;
        return pid;
    }

    int join_thread(int tid, int64_t* out_status) {
        Thread* cur = current_thread();
        if (!cur || !cur->proc || tid <= 0 || tid >= MAX_THREADS) return -1;
        if ((uint32_t)tid == cur->tid) return -1;

        uint32_t my_pid = cur->proc->pid;
        obmgr::ThreadObject* wait_obj = nullptr;
        {
            ScopedIrqLock guard(g_sched_lock);
            Thread& target = g_threads[tid];
            bool is_living_sibling =
                (target.state != State::UNUSED && target.state != State::DEAD) &&
                (target.pid == my_pid);
            bool is_exited_sibling =
                g_thread_exited[tid].valid && (g_thread_exited[tid].owner_id == my_pid);

            if (!is_living_sibling && !is_exited_sibling) {
                return -1;
            }
            if (g_thread_waiter[tid] != 0) {
                return -1;
            }
            g_thread_waiter[tid] = cur->tid;
            if (!g_thread_exited[tid].valid && target.ob_thread) {
                wait_obj = target.ob_thread;
                obmgr::ob_ref(wait_obj);
            }
        }

        if (wait_obj) {
            obmgr::wait_one(wait_obj, obmgr::WAIT_INFINITE);
            obmgr::ob_deref(wait_obj);
        }

        int64_t code = 0;
        for (;;) {
            bool done = false;
            {
                ScopedIrqLock guard(g_sched_lock);
                if (g_thread_exited[tid].valid) {
                    code = g_thread_exited[tid].exit_code;
                    g_thread_exited[tid].valid = false;
                    g_thread_waiter[tid] = 0;
                    done = true;
                }
            }
            if (done) break;
            yield_cpu_now();
        }

        reap();
        if (out_status) *out_status = code;
        return tid;
    }

    void post_switch_release() {
        if (!g_ready) return;
        CpuLocal* cpu = cpu_local();
        Thread* prev = cpu->prev_thread;
        if (!prev) return;

        bool kick = false;
        {
            ScopedIrqLock guard(g_sched_lock);
            cpu->prev_thread = nullptr;
            prev->running_cpu = -1;
            if (prev->state == State::SWITCHING) {
                prev->state = State::READY;
            } else if (prev->state == State::READY) {
                kick = true;
            }
        }
        if (kick) {
            kick_idle_cpu();
        }
    }
}

extern "C" void scheduler_post_switch() {
    scheduler::post_switch_release();
}