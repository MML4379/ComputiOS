#include <stdint.h>
#include <stddef.h>
#include "serial.hpp"
#include "io.hpp"
#include <kernel/drivers/kdm.hpp>
#include <kernel/libk/spinlock.hpp>

static const uint16_t COM1_PORT = 0x3F8;
static const uint32_t SERIAL_TX_TIMEOUT = 100000;
static const size_t KLOG_CAP = 32768;

static Spinlock g_serial_lock;
static bool g_serial_present = false;
static char g_klog[KLOG_CAP];
static size_t g_klog_len = 0;

static void klog_append(char c) {
    if (c == '\r') return;
    if (g_klog_len + 1 < KLOG_CAP) {
        g_klog[g_klog_len++] = c;
        g_klog[g_klog_len] = '\0';
    }
}

static int serial_is_transmit_empty() {
    return inb(COM1_PORT + 5) & 0x20;
}

static void serial_write_char_unlocked(char c) {
    klog_append(c);
    if (!g_serial_present) return;
    for (uint32_t i = 0; i < SERIAL_TX_TIMEOUT; ++i) {
        if (serial_is_transmit_empty()) {
            outb(COM1_PORT, (uint8_t)c);
            return;
        }
        asm volatile("pause");
    }
    g_serial_present = false;
}

namespace {
    int serial_dev_open(void*) { return g_serial_present ? 0 : -1; }
    int serial_dev_close(void*) { return 0; }

    int64_t serial_dev_write(void*, const void* buf, size_t len, uint64_t) {
        if (!buf || len == 0) return 0;
        if (!g_serial_present) return static_cast<int64_t>(len);
        ScopedIrqLock guard(g_serial_lock);
        const auto* bytes = static_cast<const uint8_t*>(buf);
        for (size_t i = 0; i < len; ++i) {
            serial_write_char_unlocked(static_cast<char>(bytes[i]));
        }
        return static_cast<int64_t>(len);
    }

    int64_t serial_dev_read(void*, void*, size_t, uint64_t) {
        return 0;
    }

    int64_t serial_dev_ioctl(void*, uint64_t, uint64_t) {
        return -1;
    }
}

void serial_init() {
    ScopedIrqLock guard(g_serial_lock);

    outb(COM1_PORT + 7, 0x5A);
    uint8_t s1 = inb(COM1_PORT + 7);
    outb(COM1_PORT + 7, 0xA5);
    uint8_t s2 = inb(COM1_PORT + 7);
    if (s1 != 0x5A || s2 != 0xA5) {
        g_serial_present = false;
        return;
    }

    outb(COM1_PORT + 1, 0x00);
    outb(COM1_PORT + 3, 0x80);
    outb(COM1_PORT + 0, 0x03);
    outb(COM1_PORT + 1, 0x00);
    outb(COM1_PORT + 3, 0x03);
    outb(COM1_PORT + 2, 0xC7);
    outb(COM1_PORT + 4, 0x0B);

    g_serial_present = (inb(COM1_PORT + 5) != 0xFF);
}

bool serial_is_present() {
    return g_serial_present;
}

const char* serial_get_klog() {
    return g_klog;
}

size_t serial_get_klog_len() {
    return g_klog_len;
}

void serial_write_char(char c) {
    ScopedIrqLock guard(g_serial_lock);
    serial_write_char_unlocked(c);
}

void serial_write_str(const char* s) {
    if (!s) return;
    ScopedIrqLock guard(g_serial_lock);
    while (*s) {
        if (*s == '\n') {
            serial_write_char_unlocked('\r');
        }
        serial_write_char_unlocked(*s);
        ++s;
    }
}

void serial_panic_write(const char* s) {
    if (!s) return;
    while (*s) {
        if (*s == '\n') {
            serial_write_char_unlocked('\r');
        }
        serial_write_char_unlocked(*s);
        ++s;
    }
}

void serial_write_hex8(uint8_t v) {
    ScopedIrqLock guard(g_serial_lock);
    for (int i = 1; i >= 0; --i) {
        uint8_t nib = (v >> (i * 4)) & 0xF;
        char c = (nib < 10) ? ('0' + nib) : ('A' + (nib - 10));
        serial_write_char_unlocked(c);
    }
}

void serial_write_hex16(uint16_t v) {
    ScopedIrqLock guard(g_serial_lock);
    for (int i = 3; i >= 0; --i) {
        uint8_t nib = (v >> (i * 4)) & 0xF;
        char c = (nib < 10) ? ('0' + nib) : ('A' + (nib - 10));
        serial_write_char_unlocked(c);
    }
}

void serial_write_hex32(uint32_t v) {
    ScopedIrqLock guard(g_serial_lock);
    for (int i = 7; i >= 0; --i) {
        uint8_t nib = (v >> (i * 4)) & 0xF;
        char c = (nib < 10) ? ('0' + nib) : ('A' + (nib - 10));
        serial_write_char_unlocked(c);
    }
}

void serial_write_hex64(uint64_t v) {
    ScopedIrqLock guard(g_serial_lock);
    for (int i = 15; i >= 0; --i) {
        uint8_t nib = (v >> (i * 4)) & 0xF;
        char c = (nib < 10) ? ('0' + nib) : ('A' + (nib - 10));
        serial_write_char_unlocked(c);
    }
}

void serial_register_device() {
    kdm::DevNode node{};
    node.name = "Serial0";
    node.type = kdm::DevType::CHAR;
    node.unit_id = 0;
    node.ctx = nullptr;

    node.ops.open = serial_dev_open;
    node.ops.close = serial_dev_close;
    node.ops.read = serial_dev_read;
    node.ops.write = serial_dev_write;
    node.ops.ioctl = serial_dev_ioctl;

    kdm::kdm_publish_devnode(node);
}