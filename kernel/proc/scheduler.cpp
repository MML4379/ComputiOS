#include "scheduler.hpp"
#include <arch/x86_64/tss.hpp>
#include <mm/vmm.hpp>
#include <mm/memory_manager.hpp>
#include <mm/heap.hpp>
#include <libk/memory.hpp>
#include <libk/kprint.hpp>
#include <ipc/sys_ipc.hpp>
#include <obmgr/process.hpp>
#include <ipc/sys_udm.hpp>

extern "C" uint64_t g_current_kstack = 0;
extern "C" uint8_t kernel_stack_top[];

namespace scheduler {
    static constexpr int MAX_PROCS = 32;
    static constexpr size_t KSTACK_SIZE = 16384; // 16 KiB per-task kernel stack
    static constexpr uint64_t USER_CODE = 0x0000008000000000ull; // pml4[1]
    static constexpr uint64_t USER_STACK = 0x0000008000010000ull;

    static Process g_procs[MAX_PROCS];
    static int g_current = 0;
    static bool g_ready = false;

    static_assert(sizeof(InterruptFrame) == 176, "InterruptFrame size mismatch");
    static_assert(__builtin_offsetof(InterruptFrame, rip) == 136, "rip offset mismatch");
    static_assert(alignof(Process) >= 16, "Process must be 16-byte aligned for FXSAVE");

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
        *reinterpret_cast<uint16_t*>(area + 0) = 0x037Fu; // default x87 FCW
        *reinterpret_cast<uint32_t*>(area + 24) = 0x1F80u; // default MXCSR
    }

    void init() {
        // Make sure this is never 0 even if a syscall runs before the context switch
        g_current_kstack = (uint64_t)kernel_stack_top;

        for (int i = 0; i < MAX_PROCS; i++) {
            g_procs[i] = {};
            g_procs[i].handles.init();
            g_procs[i].state = State::UNUSED;
        }

        // PID 0 = the running kernel_main thread
        g_procs[0].pid = 0;
        g_procs[0].state = State::RUNNING;
        g_procs[0].cr3 = read_cr3();
        init_fx_area(g_procs[0].fx_area);
        g_current = 0;
        g_ready = true;

        obmgr::ob_register_process(0, "cposkrnl", &g_procs[0], obmgr::OB_FLAG_PERMANENT);
    }

    int create_user_process(const void* code, size_t code_size) {
        if (!code || code_size == 0 || code_size > 4096) return -1;

        reap();

        int slot = -1;
        for (int i = 1; i < MAX_PROCS; i++) {
            if (g_procs[i].state == State::UNUSED) {
                slot = i;
                break;
            }
        }
        if (slot < 0) return -1;

        uint64_t cr3 = vmm::create_address_space();
        if (!cr3) return -1;

        uint64_t code_phys = pmm::alloc_frame();
        uint64_t stack_phys = pmm::alloc_frame();
        if (!code_phys || !stack_phys) return -1;

        memset((void*)code_phys, 0, 4096);
        memset((void*)stack_phys, 0, 4096);
        memcpy((void*)code_phys, code, code_size);

        uint64_t uflags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
        if (!vmm::map_page_in(cr3, USER_CODE, code_phys, uflags)) return -1;
        if (!vmm::map_page_in(cr3, USER_STACK, stack_phys, uflags)) return -1;

        uint8_t* kstack = (uint8_t*)kmalloc(KSTACK_SIZE);
        if (!kstack) return -1;

        uint64_t ktop = ((uint64_t)(kstack + KSTACK_SIZE)) & ~0xFull;

        // Build an initial InterruptFrame at the top of the task's kernel stack.
        InterruptFrame* f = (InterruptFrame*)(ktop - sizeof(InterruptFrame));
        memset(f, 0, sizeof(InterruptFrame));
        f->rip = USER_CODE;
        f->cs = 0x23;
        f->rflags = 0x202;
        f->rsp = USER_STACK + 4096;
        f->ss = 0x1B;

        Process& p = g_procs[slot];
        p = {};
        p.handles.init();
        init_fx_area(p.fx_area);
        p.pid = (uint32_t)slot;
        p.state = State::READY;
        p.cr3 = cr3;
        p.kernel_stack_base = (uint64_t)kstack;
        p.kernel_stack_top = ktop;
        p.saved_rsp = (uint64_t)f;
        p.mmap_next = 0x0000010000000000ULL; // pml4[2], isolated from ELF/stack in pml4[1]
        p.shm_next = 0x0000020000000000ULL; // pml4[4]

        obmgr::ob_register_process(p.pid, "user_raw", &p);
        return slot;
    }

    int spawn_address_space(uint64_t cr3, uint64_t entry_rip, uint64_t user_rsp, const char* name) {
        if (!cr3 || !entry_rip || !user_rsp) return -1;

        reap();

        int slot = -1;
        for (int i = 1; i < MAX_PROCS; i++) {
            if (g_procs[i].state == State::UNUSED) {
                slot = i;
                break;
            }
        }
        if (slot < 0) return -1;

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

        Process& p = g_procs[slot];
        p = {};
        p.handles.init();
        init_fx_area(p.fx_area);
        p.pid = (uint32_t)slot;
        p.parent_pid = g_procs[g_current].pid;
        p.state = State::READY;
        p.cr3 = cr3;
        p.kernel_stack_base = (uint64_t)kstack;
        p.kernel_stack_top = ktop;
        p.saved_rsp = (uint64_t)f;
        p.mmap_next = 0x0000010000000000ULL; // pml4[2], isolated from ELF/stack in pml4[1]
        p.shm_next = 0x0000020000000000ULL; // pml4[4]

        const char* base = name ? name : "user";
        for (const char* s = base; *s; ++s) {
            if (*s == '/' || *s == '\\') base = s + 1;
        }
        int ni = 0;
        for (; base[ni] && ni < 31; ++ni) p.name[ni] = base[ni];
        p.name[ni] = '\0';

        obmgr::ob_register_process(p.pid, p.name, &p);
        return slot;
    }

    uint64_t schedule(InterruptFrame* frame) {
        if (!g_ready) return (uint64_t)frame;

        // Save current task's InterruptFrame pointer
        Process& cur = g_procs[g_current];
        cur.saved_rsp = (uint64_t)frame;
        if (cur.state == State::RUNNING) {
            cur.state = State::READY;
        }

        // Round-robin search for next READY task
        int next = g_current;
        for (int i = 1; i <= MAX_PROCS; i++) {
            int idx = (g_current + i) % MAX_PROCS;
            if (g_procs[idx].state == State::READY) {
                next = idx;
                break;
            }
        }

        Process& np = g_procs[next];
        np.state = State::RUNNING;

        if (next != g_current) {
            fx_save(cur.fx_area);

            uint64_t old_cr3 = cur.cr3;
            g_current = next;

            if (np.kernel_stack_top != 0) {
                tss_set_rsp0(np.kernel_stack_top);
                g_current_kstack = np.kernel_stack_top;
            }
            if (np.cr3 != old_cr3) {
                write_cr3(np.cr3);
            }

            fx_restore(np.fx_area);
        }

        return np.saved_rsp;
    }

    static void cleanup_process(Process& p) {
        p.handles.close_all();
        obmgr::ob_unregister_process(p.pid);
        if (p.caps & CAP_DRIVER) {
            udm::on_process_exit(p.pid);
        }
        ipc::on_process_exit(p.pid);
        if (p.cr3) {
            vmm::destroy_address_space(p.cr3);
            p.cr3 = 0;
        }
        if (p.kernel_stack_base) {
            kfree((void*)p.kernel_stack_base);
            p.kernel_stack_base = 0;
            p.kernel_stack_top = 0;
        }
        for (int i = 0; i < MAX_FDS; i++) {
            p.fds[i] = {};
        }
    }

    void reap() {
        for (int i = 1; i < MAX_PROCS; i++) {
            if (i == g_current) continue;
            Process& p = g_procs[i];

            if (p.state == State::DEAD) {
                uint64_t before = pmm::free_frames();
                cleanup_process(p);
                uint64_t reclaimed = pmm::free_frames() - before;
                kprintf("SCHEDULER: reaped PID %u (exit=%d, freed %u frames)\n",
                        p.pid, (int)p.exit_code, (uint32_t)reclaimed);
                p = {};
                p.state = State::UNUSED;
            }
        }
    }

    void set_caps(int pid, uint32_t caps) {
        for (int i = 0; i < MAX_PROCS; i++) {
            if (g_procs[i].state != State::UNUSED && (int)g_procs[i].pid == pid) {
                g_procs[i].caps = caps;
                return;
            }
        }
    }

    Process* current() {
        return &g_procs[g_current];
    }

    void exit_current(int64_t status) {
        if (g_current == 0) return;

        Process& cur = g_procs[g_current];
        cur.exit_code = status;

        // Release all open handles immediately
        cur.handles.close_all();

        // Reparent any children of this process to PID 0
        for (int i = 1; i < MAX_PROCS; i++) {
            if (g_procs[i].state != State::UNUSED && g_procs[i].parent_pid == cur.pid) {
                g_procs[i].parent_pid = 0;
                if (g_procs[i].state == State::ZOMBIE) {
                    g_procs[i].state = State::DEAD;
                }
            }
        }

        // Keep as ZOMBIE only if a living user parent can wait() on it
        bool has_living_user_parent =
            (cur.parent_pid > 0 && cur.parent_pid < MAX_PROCS) &&
            (g_procs[cur.parent_pid].state == State::READY ||
             g_procs[cur.parent_pid].state == State::RUNNING);

        cur.state = has_living_user_parent ? State::ZOMBIE : State::DEAD;

        asm volatile("sti; hlt");
        for (;;) asm volatile("hlt");
    }

    int wait_pid(int pid, int64_t* out_status) {
        uint32_t me = g_procs[g_current].pid;
        if (pid <= 0 || pid >= MAX_PROCS) return -1;

        Process& child = g_procs[pid];
        if (child.state == State::UNUSED || child.parent_pid != me) {
            return -1;
        }

        // Yield via timer interrupts until child exits, then re-disable IRQs for sysret
        while (child.state != State::ZOMBIE && child.state != State::DEAD) {
            asm volatile("sti; hlt; cli");
        }

        int64_t code = child.exit_code;
        cleanup_process(child);
        child = {};
        child.state = State::UNUSED;

        if (out_status) *out_status = code;
        return pid;
    }
}