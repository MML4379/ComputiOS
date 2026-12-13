#pragma once
#include "idt.hpp"

struct PageFaultInfo {
    bool present;
    bool write;
    bool user;
    bool reserved;
    bool instruction;
};

inline PageFaultInfo decode_pf(uint64 err) {
    return {
        .present     = (err & 1) != 0,
        .write       = (err & 2) != 0,
        .user        = (err & 4) != 0,
        .reserved    = (err & 8) != 0,
        .instruction = (err & 16) != 0
    };
}

extern "C" void exception_dispatch(InterruptFrame* frame);
extern "C" uint64 irq_dispatch(InterruptFrame* frame);