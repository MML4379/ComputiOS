#pragma once
#include "idt.hpp"

struct PageFaultInfo {
    bool present;
    bool write;
    bool user;
    bool reserved;
    bool instruction;
};

inline PageFaultInfo decode_pf(uint64_t err) {
    return {
        .present     = (err & 1) != 0,
        .write       = (err & 2) != 0,
        .user        = (err & 4) != 0,
        .reserved    = (err & 8) != 0,
        .instruction = (err & 16) != 0
    };
}

extern "C" void exception_dispatch(InterruptFrame* frame);
extern "C" uint64_t irq_dispatch(InterruptFrame* frame);
using IrqVectorHandler = void(*)(void* ctx);
uint8_t irq_alloc_msi_vector(IrqVectorHandler handler, void* ctx);
void irq_register_poll_hook(IrqVectorHandler handler, void* ctx);