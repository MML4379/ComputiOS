#include "scheduler.hpp"
#include <kernel/arch/x86_64/tss.hpp>
#include <kernel/mm/vmm.hpp>
#include <kernel/mm/memory_manager.hpp>
#include <kernel/mm/heap.hpp>
#include <kernel/libk/memory.hpp>
#include <kernel/libk/kprint.hpp>

extern "C" uint64 g_current_kstack = 0;
extern "C" uint8 kernel_stack_top[];

namespace scheduler {
    static constexpr int MAX_PROCS  = 32;
    static constexpr size_t KSTACK_SIZE = 16384; // 16 KiB per-task kernel stack
    static constexpr uint64 USER_CODE = 0x0000008000000000ull; // pml4[1]
    static constexpr uint64 USER_STACK = 0x0000008000010000ull;

    static Process g_procs[MAX_PROCS];
    static int g_current = 0;
    static bool g_ready = false;

    static inline uint64 read_cr3() {
        uint64 cr3;
        asm volatile("mov %%cr3, %0" : "=r"(cr3));
        return cr3;
    }

    static inline void write_cr3(uint64 cr3) {
        asm volatile("mov %0, %%cr3" :: "r"(cr3) : "memory");
    }

    static_assert(sizeof(InterruptFrame) == 176, "InterruptFrame size mismatch");
    static_assert(__builtin_offsetof(InterruptFrame, rip) == 136, "rip offset mismatch");
    void init() {
        // Make sure this is never 0 even if a syscall runs before the context switch
        g_current_kstack = (uint64)kernel_stack_top;

        for (int i = 0; i < MAX_PROCS; i++) {
            g_procs[i] = {};
            g_procs[i].state = State::UNUSED;
        }

        // PID 0 = the running kernel_main thread
        g_procs[0].pid = 0;
        g_procs[0].state = State::RUNNING;
        g_procs[0].cr3 = read_cr3();
        g_current = 0;
        g_ready = true;
    }

    int create_user_process(const void* code, size_t code_size) {
        if (!code || code_size == 0 || code_size > 4096) return -1;

        int slot = -1;
        for (int i = 1; i < MAX_PROCS; i++) {
            if (g_procs[i].state == State::UNUSED || g_procs[i].state == State::DEAD) {
                slot = i;
                break;
            }
        }
        if (slot < 0) return -1;

        uint64 cr3 = vmm::create_address_space();
        if (!cr3) return -1;

        uint64 code_phys = pmm::alloc_frame();
        uint64 stack_phys = pmm::alloc_frame();
        if (!code_phys || !stack_phys) return -1;

        memset((void*)code_phys,  0, 4096);
        memset((void*)stack_phys, 0, 4096);
        memcpy((void*)code_phys, code, code_size);

        uint64 uflags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
        if (!vmm::map_page_in(cr3, USER_CODE,  code_phys,  uflags)) return -1;
        if (!vmm::map_page_in(cr3, USER_STACK, stack_phys, uflags)) return -1;

        uint8* kstack = (uint8*)kmalloc(KSTACK_SIZE);
        if (!kstack) return -1;

        uint64 ktop = ((uint64)(kstack + KSTACK_SIZE)) & ~0xFull;

        // Build an initial InterruptFrame at the top of the task's kernel stack.
        InterruptFrame* f = (InterruptFrame*)(ktop - sizeof(InterruptFrame));
        memset(f, 0, sizeof(InterruptFrame));
        f->rip = USER_CODE;
        f->cs = 0x23;
        f->rflags = 0x202; 
        f->rsp = USER_STACK + 4096;
        f->ss = 0x1B;

        Process& p = g_procs[slot];
        p.pid = (uint32)slot;
        p.state = State::READY;
        p.cr3 = cr3;
        p.kernel_stack_base = (uint64)kstack;
        p.kernel_stack_top = ktop;
        p.saved_rsp = (uint64)f;

        return slot;
    }

    uint64 schedule(InterruptFrame* frame) {
        if (!g_ready) return (uint64)frame;

        // Save current task's InterruptFrame pointer
        Process& cur = g_procs[g_current];
        cur.saved_rsp = (uint64)frame;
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
            uint64 old_cr3 = cur.cr3;
            g_current = next;

            if (np.kernel_stack_top != 0) {
                tss_set_rsp0(np.kernel_stack_top);
                g_current_kstack = np.kernel_stack_top;
            }
            if (np.cr3 != old_cr3) {
                write_cr3(np.cr3);
            }
        }

        return np.saved_rsp;
    }

    void exit_current() {
        if (g_current == 0) return;
        g_procs[g_current].state = State::DEAD;
        // Re-enable interrupts and wait for next IRQ 0 to switch away
        asm volatile("sti; hlt");
        for (;;) asm volatile("hlt");
    }
}