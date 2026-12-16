#pragma once
#include <stdint.h>
#include <stddef.h>

namespace udm {
    static constexpr uint32_t MSG_IRQ = 100;
    void on_irq(uint8_t irq);
    void on_process_exit(uint32_t pid);
}