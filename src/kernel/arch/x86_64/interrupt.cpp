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
        uint64 cr2;
        asm volatile("mov %%cr2, %0" : "=r"(cr2));
        if (info.reserved) panic("#PF: reserved bit violation");
        if (info.present) panic("#PF: protection violation");
        if (!info.present &&
            cr2 >= KERNEL_HEAP_START &&
            cr2 < KERNEL_HEAP_END) {
                uint64 page = cr2 & ~0xFFF;

                uint64 phys = (uint64)pmm::alloc_frame();
                if (!phys) panic("Out of memory in PF handler!");

                vmm::map_page(page, phys, vmm::PAGE_PRESENT | vmm::PAGE_RW);

                return;
            }

        kputs("PAGE FAULT");
        kprintf("  addr: %x", cr2);
        kprintf("  err : %x", frame->error);
        kprintf("  rip : %x", frame->rip);

        // nevermind, halt the system. 
        // This function spammed when just returning, so halt the system. Not like you can recover from a page fault.
        for (;;) asm volatile("cli; hlt");
    }

    kprintf("EXCEPTION vec=%d err=%x rip=%x cs=%x ss=%x rsp=%x\n",
        frame->vector, frame->error, frame->rip, frame->cs, frame->ss, frame->rsp);
        uint64* st = reinterpret_cast<uint64*>(frame->rsp);
    kprintf("  iretq frame: rip=%x cs=%x rflags=%x rsp=%x ss=%x\n",
        st[0], st[1], st[2], st[3], st[4]);
    panic("Unhandled exception");
}

extern "C" uint64 irq_dispatch(InterruptFrame* f) {
    uint8 irq = f->vector - 32;

    if (irq == 1 || irq == 12) {
        ps2::on_irq(irq);
    } else if (irq != 0) {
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

    return (uint64)f;
}