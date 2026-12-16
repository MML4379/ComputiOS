#include "interrupt.hpp"
#include "pic.hpp"
#include "apic.hpp"
#include <drivers/input/ps2.hpp>
#include <libk/kprint.hpp>
#include <panic.hpp>
#include <mm/mm.hpp>
#include <mm/vmm.hpp>
#include <mm/memory_manager.hpp>
#include <proc/scheduler.hpp>
#include <ipc/sys_udm.hpp>

extern "C" void exception_dispatch(InterruptFrame* frame) {
    if (frame->vector == 14) {
        auto info = decode_pf(frame->error);
        uint64_t cr2;
        asm volatile("mov %%cr2, %0" : "=r"(cr2));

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

    uint32_t code = stop::CPU_UNHANDLED_EXCEPTION;
    if (frame->vector < 32) {
        code = stop::make(stop::CAT_CPU, (uint16_t)frame->vector);
    }
    panic_stop(code, "Unhandled CPU exception", frame->vector, frame->error, frame->rip, frame->rsp);
}

extern "C" uint64_t irq_dispatch(InterruptFrame* f) {
    uint8_t irq = f->vector - 32;

    if (irq == 0) {
        apic::on_timer_tick();
    } else if (irq == 1 || irq == 12) {
        ps2::on_irq(irq);
    } else {
        udm::on_irq(irq);
    }

    // send EOI before switching tasks so the timer keeps firing
    if (apic::enabled()) {
        apic::eoi();
    } else if (irq < 16) {
        pic_send_eoi(irq);
    }

    if (irq == 0) {
        return scheduler::schedule(f);
    }

    return (uint64_t)f;
}