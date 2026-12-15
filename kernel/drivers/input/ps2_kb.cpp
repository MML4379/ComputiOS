#include "ps2_kb.hpp"
#include "ps2.hpp"
#include <stdint.h>
#include <stddef.h>
#include <kernel/libk/kprint.hpp>
#include <kernel/libk/string.hpp>
#include <kernel/drivers/kdm.hpp>

static const kdm::MatchRule g_ps2kb_rules[] = {
    kdm::make_named_rule(kdm::BusType::PLATFORM, "ps2-kb", 10),
};

static int kb_open(void*)  { return 0; }
static int kb_close(void*) { return 0; }

static int64_t kb_read(void*, void* buf, size_t n, uint64_t) {
    if (!buf || n == 0) return 0;

    uint8_t* out = (uint8_t*)buf;
    size_t got = 0;

    while (got < n) {
        uint8_t b = 0;
        if (!ps2::kb_try_read(&b)) break;
        out[got++] = b;
    }

    return (int64_t)got;
}

static int64_t kb_write(void*, const void*, size_t, uint64_t) { return -1; }
static int64_t kb_ioctl(void*, uint64_t, uint64_t) { return -1; }

static bool kb_probe(kdm::Device*) {
    ps2::init_controller();

    kdm::DevNode node{};
    node.name = "Keyboard0";
    node.type = kdm::DevType::INPUT;
    node.unit_id = 0;
    node.ctx = nullptr;

    node.ops.open = kb_open;
    node.ops.close = kb_close;
    node.ops.read = kb_read;
    node.ops.write = kb_write;
    node.ops.ioctl = kb_ioctl;

    if (!kdm::kdm_publish_devnode(node)) {
        kprintf("ps2-kb: failed to publish devnode Keyboard0\n");
        return false;
    }

    kprintf("ps2-kb: ready (\\Devices\\Keyboard0)\n");
    return true;
}

static void kb_remove(kdm::Device*) {}

extern "C" void ps2_kb_register() {
    kdm::Driver drv{};
    drv.name = "ps2-kb";
    drv.bus = kdm::BusType::PLATFORM;
    drv.rules = g_ps2kb_rules;
    drv.rule_count = 1;
    drv.probe = kb_probe;
    drv.remove = kb_remove;

    kdm::kdm_register_driver(drv);
}