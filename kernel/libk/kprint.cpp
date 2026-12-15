#include "kprint.hpp"
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <kernel/arch/x86_64/serial.hpp>

void kputc(char c) {
    serial_write_char(c);
}

void kputs(const char* s) {
    // print string then newline
    while (*s) {
        if (*s == '\n') {
            kputc('\r'); // CRLF for terminals
        }
        kputc(*s++);
    }
    kputc('\n');
}

// integer to string helpers

static void kprint_dec_uint64(uint64_t val) {
    char buf[20];
    int i = 0;

    if (val == 0) {
        kputc('0');
        return;
    }

    while (val > 0 && i < 20) {
        uint8_t digit = (uint8_t)(val % 10);
        buf[i++] = (char)('0' + digit);
        val /= 10;
    }

    while (i > 0) {
        --i;
        kputc(buf[i]);
    }
}

static void kprint_dec_int64(int64_t val) {
    if (val < 0) {
        kputc('-');
        // careful with INT64_MIN; cast to unsigned magnitude
        uint64_t mag = (uint64_t)(-(val + 1)) + 1;
        kprint_dec_uint64(mag);
    } else {
        kprint_dec_uint64((uint64_t)val);
    }
}

static void kprint_hex_uint64(uint64_t val) {
    kputc('0');
    kputc('x');
    for (int i = 15; i >= 0; --i) {
        uint8_t nib = (uint8_t)((val >> (i * 4)) & 0xF);
        char c = (nib < 10) ? ('0' + nib) : ('A' + (nib - 10));
        kputc(c);
    }
}

// --- kprintf implementation ---

void kprintf(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);

    while (*fmt) {
        if (*fmt != '%') {
            if (*fmt == '\n') {
                kputc('\r');
            }
            kputc(*fmt++);
            continue;
        }

        // '%' encountered
        ++fmt;
        if (*fmt == '\0') break;

        char spec = *fmt++;
        switch (spec) {
        case '%':
            kputc('%');
            break;

        case 'c': {
            int c = va_arg(args, int);
            kputc((char)c);
            break;
        }

        case 's': {
            const char* s = va_arg(args, const char*);
            if (!s) s = "(null)";
            while (*s) {
                if (*s == '\n') {
                    kputc('\r');
                }
                kputc(*s++);
            }
            break;
        }

        case 'd':
        case 'i': {
            int64_t v = va_arg(args, int64_t);
            kprint_dec_int64(v);
            break;
        }

        case 'u': {
            uint64_t v = va_arg(args, uint64_t);
            kprint_dec_uint64(v);
            break;
        }

        case 'x':
        case 'X': {
            uint64_t v = va_arg(args, uint64_t);
            kprint_hex_uint64(v);
            break;
        }

        default:
            // unknown specifier, print it literally
            kputc('%');
            kputc(spec);
            break;
        }
    }

    va_end(args);
}
