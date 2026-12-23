#include "interrupt.hpp"
#include "pic.hpp"
#include "apic.hpp"
#include "cpu_local.hpp"
#include <drivers/input/ps2.hpp>
#include <libk/kprint.hpp>
#include <libk/spinlock.hpp>
#include <panic.hpp>
#include <mm/mm.hpp>
#include <mm/vmm.hpp>
#include <mm/memory_manager.hpp>
#include <obmgr/wait.hpp>
#include <proc/scheduler.hpp>
#include <ipc/sys_udm.hpp>

namespace {
    constexpr uint8_t MSI_VEC_BASE = 64;
    constexpr uint8_t MSI_VEC_COUNT = 13; // vectors 64..76
    constexpr uint32_t MAX_POLL_HOOKS = 8;

    struct VectorSlot {
        IrqVectorHandler fn;
        void* ctx;
    };

    Spinlock g_vec_lock;
    VectorSlot g_msi_slots[MSI_VEC_COUNT] = {};
    VectorSlot g_poll_hooks[MAX_POLL_HOOKS] = {};
    uint32_t g_poll_hook_count = 0;
    uint32_t g_poll_divider = 0;
}

uint8_t irq_alloc_msi_vector(IrqVectorHandler handler, void* ctx) {
    if (!handler) return 0;
    ScopedIrqLock guard(g_vec_lock);
    for (uint8_t i = 0; i < MSI_VEC_COUNT; i++) {
        if (!g_msi_slots[i].fn) {
            g_msi_slots[i].fn = handler;
            g_msi_slots[i].ctx = ctx;
            return (uint8_t)(MSI_VEC_BASE + i);
        }
    }
    return 0;
}

void irq_register_poll_hook(IrqVectorHandler handler, void* ctx) {
    if (!handler) return;
    ScopedIrqLock guard(g_vec_lock);
    if (g_poll_hook_count < MAX_POLL_HOOKS) {
        g_poll_hooks[g_poll_hook_count++] = { handler, ctx };
    }
}

extern "C" void exception_dispatch(InterruptFrame* frame) {
    bool from_user = (frame->cs & 3) == 3;

    if (frame->vector == 14) {
        auto info = decode_pf(frame->error);
        uint64_t cr2;
        asm volatile("mov %%cr2, %0" : "=r"(cr2));

        if (!from_user) {
            if (info.reserved) {
                panic_stop(stop::MM_PF_RESERVED_BIT, "Page fault: reserved bit violation", cr2, frame->error, frame->rip, frame->rsp);
            }
            if (info.present) {
                panic_stop(stop::MM_PF_PROTECTION, "Page fault: protection violation", cr2, frame->error, frame->rip, frame->rsp);
            }
            if (!info.present && cr2 >= KERNEL_HEAP_START && cr2 < KERNEL_HEAP_END) {
                uint64_t page = cr2 & ~0xFFFULL;
                uint64_t phys = (uint64_t)pmm::alloc_frame();
                if (!phys) {
                    panic_stop(stop::MM_OUT_OF_MEMORY, "Out of physical memory in #PF handler", cr2, frame->error, frame->rip, frame->rsp);
                }
                vmm::map_page(page, phys, vmm::PAGE_PRESENT | vmm::PAGE_RW);
                return;
            }
            panic_stop(stop::CPU_PAGE_FAULT, "Unhandled page fault", cr2, frame->error, frame->rip, frame->rsp);
        }

        auto* p = scheduler::current();
        kprintf("CPU %u: user #PF PID=%u TID=%u cr2=%x err=%x rip=%x rsp=%x\n",
                current_cpu_id(), p ? p->pid : 0, scheduler::current_tid(),
                cr2, frame->error, frame->rip, frame->rsp);
        scheduler::exit_current(-1);
        return;
    }

    if (from_user) {
        auto* p = scheduler::current();
        kprintf("CPU %u: user exception vec=%u PID=%u TID=%u err=%x rip=%x rsp=%x\n",
                current_cpu_id(), (uint32_t)frame->vector, p ? p->pid : 0,
                scheduler::current_tid(), frame->error, frame->rip, frame->rsp);
        scheduler::exit_current(-1);
        return;
    }

    uint32_t code = stop::CPU_UNHANDLED_EXCEPTION;
    if (frame->vector < 32) {
        code = stop::make(stop::CAT_CPU, (uint16_t)frame->vector);
    }
    panic_stop(code, "Unhandled CPU exception", frame->vector, frame->error, frame->rip, frame->rsp);
}

extern "C" uint64_t irq_dispatch(InterruptFrame* f) {
    if (f->vector == apic::SW_YIELD_VEC) {
        return scheduler::schedule(f);
    }

    if (f->vector == apic::IPI_TLB_SHOOTDOWN_VEC) {
        vmm::on_tlb_shootdown_ipi();
        if (apic::enabled()) apic::eoi();
        return (uint64_t)f;
    }

    if (f->vector == apic::IPI_RESCHED_VEC) {
        if (apic::enabled()) apic::eoi();
        return scheduler::schedule(f);
    }

    if (f->vector >= MSI_VEC_BASE && f->vector < MSI_VEC_BASE + MSI_VEC_COUNT) {
        uint8_t idx = (uint8_t)(f->vector - MSI_VEC_BASE);
        IrqVectorHandler fn = g_msi_slots[idx].fn;
        void* ctx = g_msi_slots[idx].ctx;
        if (fn) fn(ctx);
        if (apic::enabled()) apic::eoi();
        return (uint64_t)f;
    }

    uint8_t irq = (uint8_t)(f->vector - 32);

    if (irq == 0) {
        if (current_cpu_id() == 0) {
            apic::on_timer_tick();
            if (++g_poll_divider >= 2) {
                g_poll_divider = 0;
                uint32_t n = g_poll_hook_count;
                for (uint32_t i = 0; i < n; i++) {
                    if (g_poll_hooks[i].fn) g_poll_hooks[i].fn(g_poll_hooks[i].ctx);
                }
            }
        }
    } else if (irq == 1 || irq == 12) {
        ps2::on_irq(irq);
    } else {
        udm::on_irq(irq);
    }

    if (apic::enabled()) {
        apic::eoi();
    } else if (irq < 16) {
        pic_send_eoi(irq);
    }

    if (irq == 0) {
        if (current_cpu_id() == 0 && apic::enabled()) {
            obmgr::ob_check_wait_timeouts(apic::uptime_ms());
        }
        return scheduler::schedule(f);
    }

    return (uint64_t)f;
}