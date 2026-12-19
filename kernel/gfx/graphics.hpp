#pragma once
#include <stdint.h>
#include <stddef.h>

namespace gfx {
    struct FramebufferInfo {
        uint64_t phys_base;
        uint32_t width;
        uint32_t height;
        uint32_t pitch;
        uint32_t bpp;
        uint32_t format;
    } __attribute__((packed));

    struct Rect { int32_t x, y, w, h; };

    struct Color {
        uint32_t value = 0;
        explicit constexpr Color(uint32_t rrggbb = 0) : value(rrggbb & 0xFFFFFFu) {}

        static constexpr Color rgb(uint8_t r, uint8_t g, uint8_t b) {
            return Color((uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b));
        }

        static constexpr Color hex(uint32_t rrggbb) {
            return Color(rrggbb & 0x00FFFFFFu);
        }
    };

    // Lifecycle & hardware mode control
    bool init(const FramebufferInfo* boot_fb);
    bool set_mode(uint32_t width, uint32_t height);
    void register_device();

    // Hardware queries
    uint32_t* get_lfb();
    uint32_t width();
    uint32_t height();
    uint32_t pitch();
    uint64_t phys_base();
    uint32_t bpp();
    bool ready();

    // Emergency / early-boot direct LFB output (used only by panic / early kernel)
    void clear(Color c);
    void fill_rect(Rect r, Color c);
    void draw_char(int32_t x, int32_t y, char ch, Color fg, Color bg, bool use_bg = false);
    void draw_text(int32_t x, int32_t y, const char* s, Color fg);
    void draw_text_bg(int32_t x, int32_t y, const char* s, Color fg, Color bg);
}