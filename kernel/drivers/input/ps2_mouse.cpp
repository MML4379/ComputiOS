#include "ps2_mouse.hpp"
#include "ps2.hpp"
#include <stdint.h>
#include <stddef.h>
#include <kernel/libk/kprint.hpp>
#include <kernel/drivers/kdm.hpp>

static const kdm::MatchRule g_ps2mouse_rules[] = {
    kdm::make_named_rule(kdm::BusType::PLATFORM, "ps2-mouse", 10),
};

static int mouse_open(void*)  { return 0; }
static int mouse_close(void*) { return 0; }

// Read returns whole 3-byte packets (multiples of 3)
static int64_t mouse_read(void*, void* buf, size_t n, uint64_t) {
    if (!buf || n < 3) return 0;

    uint8_t* out = (uint8_t*)buf;
    size_t out_i = 0;

    while (out_i + 3 <= n) {
        uint8_t b0 = 0, b1 = 0, b2 = 0;

        // Sync to a valid first byte (bit 3 must be 1)
        while (true) {
            if (!ps2::mouse_try_read(&b0)) return (int64_t)out_i;
            if (b0 & 0x08) break;
        }

        if (!ps2::mouse_try_read(&b1)) return (int64_t)out_i;
        if (!ps2::mouse_try_read(&b2)) return (int64_t)out_i;

        out[out_i++] = b0;
        out[out_i++] = b1;
        out[out_i++] = b2;
    }

    return (int64_t)out_i;
}

static int64_t mouse_write(void*, const void*, size_t, uint64_t) {
    return -1;
}

static int64_t mouse_ioctl(void*, uint64_t, uint64_t) {
    return -1;
}

static bool mouse_probe(kdm::Device*) {
    ps2::init_controller();

    kdm::DevNode node{};
    node.name = "Mouse0";
    node.type = kdm::DevType::INPUT;
    node.unit_id = 0;
    node.ctx = nullptr;

    node.ops.open = mouse_open;
    node.ops.close = mouse_close;
    node.ops.read = mouse_read;
    node.ops.write = mouse_write;
    node.ops.ioctl = mouse_ioctl;

    if (!kdm::kdm_publish_devnode(node)) {
        kprintf("ps2-mouse: failed to publish devnode Mouse0\n");
        return false;
    }

    kprintf("ps2-mouse: ready (\\Devices\\Mouse0)\n");
    return true;
}

static void mouse_remove(kdm::Device*) {}

extern "C" void ps2_mouse_register() {
    kdm::Driver drv{};
    drv.name = "ps2-mouse";
    drv.bus = kdm::BusType::PLATFORM;
    drv.rules = g_ps2mouse_rules;
    drv.rule_count = 1;
    drv.probe = mouse_probe;
    drv.remove = mouse_remove;

    kdm::kdm_register_driver(drv);
}