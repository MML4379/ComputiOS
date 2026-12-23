#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ps2 {
    void init_controller(); // init controller + enable irqs for kb/mouse

    // IRQ demus called from IRQ handler
    // - irq == 1 -> keyboard
    // - irq == 12 -> mouse
    void on_irq(uint8_t irq);

    // non-blocking reads from internal byte queues
    bool kb_try_read(uint8_t* out);
    bool mouse_try_read(uint8_t* out);

    void inject_kb_scancode(uint8_t sc);
    void inject_kb_ext_scancode(uint8_t sc);
    void inject_mouse_packet(uint8_t b0, uint8_t b1, uint8_t b2);

    // Send commands to keyboard/mouse
    bool kb_write(uint8_t* data);
    bool mouse_write(uint8_t* data);
}