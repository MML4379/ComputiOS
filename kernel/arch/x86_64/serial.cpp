// a basic serial driver so we can log to COM1.

#include <stdint.h>
#include <stddef.h>
#include "serial.hpp"
#include "io.hpp"
#include <kernel/drivers/kdm.hpp>

// com1 base port
static const uint16_t COM1_PORT = 0x3F8;

namespace {
    int serial_dev_open(void*) { return 0; }
    int serial_dev_close(void*) { return 0; }

    int64_t serial_dev_write(void*, const void* buf, size_t len, uint64_t) {
        if (!buf || len == 0) return 0;
        const auto* bytes = static_cast<const uint8_t*>(buf);
        for (size_t i = 0; i < len; ++i) {
            serial_write_char(static_cast<char>(bytes[i]));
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
    outb(COM1_PORT + 1, 0x00); // disable interrupts
    outb(COM1_PORT + 3, 0x80); // set baud divisor
    outb(COM1_PORT + 0, 0x03); // divisor low byte (38400 baud)
    outb(COM1_PORT + 1, 0x00); // divisor high byte
    outb(COM1_PORT + 3, 0x03); // 8 bits, no parity, one stop bit
    outb(COM1_PORT + 2, 0xC7); // enable FIFO, clear them, 14-byte threshold
    outb(COM1_PORT + 4, 0x0B); // irqs enabled, rts/dsr set
}

static int serial_is_transmit_empty() {
    return inb(COM1_PORT + 5) & 0x20;
}

void serial_write_char(char c) {
    // wait until not busy
    while (!serial_is_transmit_empty()) {
        // spin
    }
    outb(COM1_PORT, (uint8_t)c);
}

void serial_write_str(const char *s) {
    while (*s) {
        if (*s == '\n') {
            serial_write_char('\r'); // CRLF for nicer terminals
        }
        serial_write_char(*s);
        ++s;
    }
}

void serial_write_hex8(uint8_t v) {
    for (int i = 1; i >= 0; --i) {
        uint8_t nib = (v >> (i * 4)) & 0xF;
        char c = (nib < 10)? ('0' + nib) : ('A' + (nib - 10));
        serial_write_char(c);
    }
}

void serial_write_hex16(uint16_t v) {
    for (int i = 3; i >= 0; --i) {
        uint8_t nib = (v >> (i * 4)) & 0xF;
        char c = (nib < 10)? ('0' + nib) : ('A' + (nib - 10));
        serial_write_char(c);
    }
}

void serial_write_hex32(uint32_t v) {
    for (int i = 7; i >= 0; --i) {
        uint8_t nib = (v >> (i * 4)) & 0xF;
        char c = (nib < 10)? ('0' + nib) : ('A' + (nib - 10));
        serial_write_char(c);
    }
}

void serial_write_hex64(uint64_t v) {
    for (int i = 15; i >= 0; --i) {
        uint8_t nib = (v >> (i * 4)) & 0xF;
        char c = (nib < 10)? ('0' + nib) : ('A' + (nib - 10));
        serial_write_char(c);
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