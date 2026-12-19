#include "idt.hpp"
#include "pic.hpp"
#include <drivers/input/ps2.hpp>

extern "C" void idt_flush(uint64_t);
extern "C" void* isr_stub_table[];

extern "C" void exception_dispatch(InterruptFrame* frame);
extern "C" uint64_t irq_dispatch(InterruptFrame* frame);
extern "C" void isr_spurious();

static IdtEntry idt[256];
static IdtDescriptor idt_desc;

static constexpr uint16_t KERNEL_CS = 0x08;

static void set_gate(int vec, void* handler, uint8_t ist = 0) {
    uint64_t addr = (uint64_t)handler;
    idt[vec] = {
        (uint16_t)(addr & 0xFFFF),
        KERNEL_CS,
        ist,
        0x8E,
        (uint16_t)((addr >> 16) & 0xFFFF),
        (uint32_t)(addr >> 32),
        0
    };
}

void idt_load() {
    idt_flush((uint64_t)&idt_desc);
}

void idt_init() {
    for (int i = 0; i < 80; i++) {
        set_gate(i, isr_stub_table[i], (i == 8 || i == 14) ? 1 : 0);
    }
    set_gate(0xFF, (void*)isr_spurious, 0);

    idt_desc = { sizeof(idt) - 1, (uint64_t)&idt };
    idt_load();
}