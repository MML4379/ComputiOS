#include "ps2.hpp"
#include <kernel/libk/kprint.hpp>
#include <kernel/libk/spinlock.hpp>
#include <stdint.h>
#include <stddef.h>
#include <kernel/arch/x86_64/io.hpp>
#include <kernel/drivers/kdm.hpp>
#include <kernel/libk/string.hpp>
#include <kernel/obmgr/namespace.hpp>
#include <kernel/obmgr/wait.hpp>

static bool match_ps2_controller(const kdm::Device* d) {
    return d && d->bus == kdm::BusType::PLATFORM && streq(d->name, "ps2");
}

static bool ps2_probe(kdm::Device*) {
    ps2::init_controller();
    return true;
}

static void ps2_remove(kdm::Device*) {}

namespace ps2 {
    static constexpr uint16_t DATA_PORT = 0x60;
    static constexpr uint16_t STATUS_PORT = 0x64;
    static constexpr uint16_t CMD_PORT = 0x64;

    static constexpr uint8_t ST_OUT_FULL = 1 << 0;
    static constexpr uint8_t ST_IN_FULL = 1 << 1;
    static constexpr uint8_t ST_AUX_DATA = 1 << 5;

    static constexpr uint8_t CMD_READ_CFG = 0x20;
    static constexpr uint8_t CMD_WRITE_CFG = 0x60;
    static constexpr uint8_t CMD_DISABLE_KB = 0xAD;
    static constexpr uint8_t CMD_ENABLE_KB = 0xAE;
    static constexpr uint8_t CMD_DISABLE_MOUSE = 0xA7;
    static constexpr uint8_t CMD_ENABLE_MOUSE = 0xA8;
    static constexpr uint8_t CMD_WRITE_AUX = 0xD4;

    static constexpr uint8_t CFG_KB_IRQ = 1 << 0;
    static constexpr uint8_t CFG_AUX_IRQ = 1 << 1;
    static constexpr uint8_t CFG_TRANSLATE = 1 << 6;

    template<size_t N>
    struct Ring {
        uint8_t buf[N];
        size_t head = 0;
        size_t tail = 0;

        bool empty() const {
            return head == tail;
        }

        size_t free_space() const {
            size_t used = (head >= tail) ? (head - tail) : (N - tail + head);
            return (N - 1) - used;
        }

        bool push(uint8_t val) {
            size_t next_head = (head + 1) % N;
            if (next_head == tail) return false;
            buf[head] = val;
            head = next_head;
            return true;
        }

        bool pop(uint8_t* out) {
            if (head == tail) return false;
            *out = buf[tail];
            tail = (tail + 1) % N;
            return true;
        }
    };

    static Spinlock g_ps2_lock;
    static Ring<256> kb_ring;
    static Ring<256> mouse_ring;
    static obmgr::EventObject g_input_event;
    static bool g_input_event_ready = false;
    static bool g_ps2_present = false;

    static inline void io_wait() { outb(0x80, 0); }

    static bool wait_in_empty(uint32_t timeout = 100000) {
        while (timeout--) {
            uint8_t st = inb(STATUS_PORT);
            if (st == 0xFF) return false;
            if ((st & ST_IN_FULL) == 0) return true;
        }
        return false;
    }

    static bool wait_out_full(uint32_t timeout = 100000) {
        while (timeout--) {
            uint8_t st = inb(STATUS_PORT);
            if (st == 0xFF) return false;
            if (st & ST_OUT_FULL) return true;
        }
        return false;
    }

    static void drain_output() {
        for (int i = 0; i < 32; ++i) {
            uint8_t st = inb(STATUS_PORT);
            if (st == 0xFF || !(st & ST_OUT_FULL)) break;
            (void)inb(DATA_PORT);
        }
    }

    static bool write_cmd(uint8_t cmd) {
        if (!wait_in_empty()) return false;
        outb(CMD_PORT, cmd);
        io_wait();
        return true;
    }

    static bool write_data(uint8_t data) {
        if (!wait_in_empty()) return false;
        outb(DATA_PORT, data);
        io_wait();
        return true;
    }

    static bool read_data(uint8_t& out) {
        if (!wait_out_full()) return false;
        out = inb(DATA_PORT);
        return true;
    }

    bool kb_write(uint8_t data) {
        if (!g_ps2_present) return false;
        ScopedIrqLock guard(g_ps2_lock);
        return write_data(data);
    }

    bool mouse_write(uint8_t data) {
        if (!g_ps2_present) return false;
        ScopedIrqLock guard(g_ps2_lock);
        if (!write_cmd(CMD_WRITE_AUX)) return false;
        return write_data(data);
    }

    static bool expect_ack() {
        uint8_t b = 0;
        for (int tries = 0; tries < 3; ++tries) {
            if (!read_data(b)) return false;
            if (b == 0xFA) return true;
            if (b == 0xFE) return false;
        }
        return false;
    }

    void init_controller() {
        static bool initialized = false;
        if (initialized) return;
        initialized = true;

        obmgr::ob_init_event(
            &g_input_event,
            "Input",
            true,
            false,
            obmgr::OB_FLAG_STATIC | obmgr::OB_FLAG_PERMANENT
        );
        bool ev_ok = obmgr::ob_root_dir() && obmgr::ob_insert("\\Events\\Input", &g_input_event);
        kprintf("PS2: \\Events\\Input registered=%d\n", ev_ok ? 1 : 0);
        g_input_event_ready = ev_ok;

        if (inb(STATUS_PORT) == 0xFF) {
            g_ps2_present = false;
            kputs("PS2: No 8042 controller present (USB HID input still available)");
            return;
        }

        write_cmd(CMD_DISABLE_KB);
        write_cmd(CMD_DISABLE_MOUSE);
        drain_output();

        if (!write_cmd(CMD_READ_CFG)) {
            kputs("PS2: Failed to send READ_CFG command");
            return;
        }

        uint8_t cfg = 0;
        if (!read_data(cfg)) {
            kputs("PS2: Failed to read controller config");
            return;
        }

        cfg |= (CFG_KB_IRQ | CFG_AUX_IRQ | CFG_TRANSLATE);
        cfg &= ~((1 << 4) | (1 << 5));

        if (!write_cmd(CMD_WRITE_CFG)) {
            kputs("PS2: Failed to send WRITE_CFG command");
            return;
        }
        if (!write_data(cfg)) {
            kputs("PS2: Failed to write controller config");
            return;
        }

        write_cmd(CMD_ENABLE_KB);
        write_cmd(CMD_ENABLE_MOUSE);
        g_ps2_present = true;

        (void)mouse_write(0xF6);
        (void)expect_ack();
        (void)mouse_write(0xF4);
        (void)expect_ack();

        drain_output();

        kputs("PS2: Controller initialized");
    }

    void on_irq(uint8_t irq) {
        if (!g_ps2_present) return;
        ScopedIrqLock guard(g_ps2_lock);
        uint8_t st = inb(STATUS_PORT);
        if (st == 0xFF || !(st & ST_OUT_FULL)) return;

        uint8_t data = inb(DATA_PORT);

        bool pushed = false;
        if (st & ST_AUX_DATA) {
            pushed = mouse_ring.push(data);
        } else {
            pushed = kb_ring.push(data);
        }

        if (pushed && g_input_event_ready) {
            obmgr::ob_signal(&g_input_event);
        }

        (void)irq;
    }

    void inject_kb_scancode(uint8_t sc) {
        ScopedIrqLock guard(g_ps2_lock);
        if (kb_ring.push(sc) && g_input_event_ready) {
            obmgr::ob_signal(&g_input_event);
        }
    }

    void inject_kb_ext_scancode(uint8_t sc) {
        ScopedIrqLock guard(g_ps2_lock);
        if (kb_ring.free_space() < 2) return;
        kb_ring.push(0xE0);
        kb_ring.push(sc);
        if (g_input_event_ready) {
            obmgr::ob_signal(&g_input_event);
        }
    }

    void inject_mouse_packet(uint8_t b0, uint8_t b1, uint8_t b2) {
        ScopedIrqLock guard(g_ps2_lock);
        if (mouse_ring.free_space() < 3) return;
        mouse_ring.push(b0);
        mouse_ring.push(b1);
        mouse_ring.push(b2);
        if (g_input_event_ready) {
            obmgr::ob_signal(&g_input_event);
        }
    }

    bool kb_try_read(uint8_t* out) {
        ScopedIrqLock guard(g_ps2_lock);
        bool ok = kb_ring.pop(out);
        if (g_input_event_ready && kb_ring.empty() && mouse_ring.empty()) {
            obmgr::ob_reset(&g_input_event);
        }
        return ok;
    }

    bool mouse_try_read(uint8_t* out) {
        ScopedIrqLock guard(g_ps2_lock);
        bool ok = mouse_ring.pop(out);
        if (g_input_event_ready && kb_ring.empty() && mouse_ring.empty()) {
            obmgr::ob_reset(&g_input_event);
        }
        return ok;
    }

    static kdm::Driver g_ps2;
    extern "C" void ps2_register() {
        g_ps2.name = "ps2";
        g_ps2.bus = kdm::BusType::PLATFORM;
        g_ps2.match = match_ps2_controller;
        g_ps2.probe = ps2_probe;
        g_ps2.remove = ps2_remove;
    }
}