#include "panic.hpp"
#include <kernel/arch/x86_64/serial.hpp>
#include <kernel/gfx/graphics.hpp>

namespace {
    void fmt_hex(char* out, uint64_t val, int digits) {
        static constexpr char HEX[] = "0123456789ABCDEF";
        out[0] = '0';
        out[1] = 'x';
        for (int i = 0; i < digits; i++) {
            int shift = (digits - 1 - i) * 4;
            out[2 + i] = HEX[(val >> shift) & 0xFu];
        }
        out[2 + digits] = '\0';
    }

    char* append_str(char* dst, const char* src) {
        while (*src) *dst++ = *src++;
        *dst = '\0';
        return dst;
    }

    void draw_rsod(uint32_t code, const char* detail, uint64_t p1, uint64_t p2, uint64_t p3, uint64_t p4) {
        if (!gfx::ready()) return;

        const gfx::Color RED = gfx::Color::hex(0x8B0000);
        const gfx::Color WHITE = gfx::Color::hex(0xFFFFFF);
        gfx::clear(RED);

        int32_t x = 40;
        int32_t y = 40;
        constexpr int32_t LH = 20;

        auto line = [&](const char* text) {
            if (text && text[0]) gfx::draw_text(x, y, text, WHITE);
            y += LH;
        };

        line("A problem has been detected and ComputiOS has been shut down to prevent damage");
        line("to your computer.");
        line("");
        line(stop::name(code));
        line("");
        line("If this is the first time you've seen this Stop error screen,");
        line("restart your computer. If this screen appears again, follow");
        line("these steps:");
        line("");
        line("Check to make sure any new hardware or drivers are properly installed.");
        line("Refer to the ComputiOS Stop Code documentation using the code below.");
        line("");

        if (detail && detail[0]) {
            line(detail);
            line("");
        }

        line("Technical information:");
        line("");

        char code_hex[12];
        char h1[20], h2[20], h3[20], h4[20];
        fmt_hex(code_hex, code, 8);
        fmt_hex(h1, p1, 16);
        fmt_hex(h2, p2, 16);
        fmt_hex(h3, p3, 16);
        fmt_hex(h4, p4, 16);

        char stop_line[160];
        char* p = stop_line;
        p = append_str(p, "*** STOP: ");
        p = append_str(p, code_hex);
        p = append_str(p, " (");
        p = append_str(p, h1);
        p = append_str(p, ", ");
        p = append_str(p, h2);
        p = append_str(p, ", ");
        p = append_str(p, h3);
        p = append_str(p, ", ");
        p = append_str(p, h4);
        p = append_str(p, ")");
        line(stop_line);
    }
}

[[noreturn]] void panic_stop(uint32_t code, const char* detail, uint64_t p1, uint64_t p2, uint64_t p3, uint64_t p4) {
    asm volatile("cli");

    draw_rsod(code, detail, p1, p2, p3, p4);

    char code_hex[12];
    char h1[20], h2[20], h3[20], h4[20];
    fmt_hex(code_hex, code, 8);
    fmt_hex(h1, p1, 16);
    fmt_hex(h2, p2, 16);
    fmt_hex(h3, p3, 16);
    fmt_hex(h4, p4, 16);

    serial_panic_write("=== COMPUTIOS STOP: ");
    serial_panic_write(code_hex);
    serial_panic_write(" (");
    serial_panic_write(stop::name(code));
    serial_panic_write(") ===\n");
    if (detail && detail[0]) {
        serial_panic_write("  detail: ");
        serial_panic_write(detail);
        serial_panic_write("\n");
    }
    serial_panic_write("  params: ");
    serial_panic_write(h1);
    serial_panic_write(" ");
    serial_panic_write(h2);
    serial_panic_write(" ");
    serial_panic_write(h3);
    serial_panic_write(" ");
    serial_panic_write(h4);
    serial_panic_write("\n");

    for (;;) asm volatile("hlt");
}

[[noreturn]] void panic(const char* msg) {
    panic_stop(stop::SYS_KERNEL_PANIC, msg);
}