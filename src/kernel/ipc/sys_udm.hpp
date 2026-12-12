#pragma once
#include <libk/types.hpp>

namespace udm {
    static constexpr uint32 MSG_IRQ = 100;
    void on_irq(uint8 irq);
}