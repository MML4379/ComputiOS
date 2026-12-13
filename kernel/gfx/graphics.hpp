#pragma once
#include <kernel/libk/types.hpp>

namespace gfx {
    struct FramebufferInfo {
        uint64 phys_base;
        uint32 width;
        uint32 height;
        uint32 pitch;
        uint32 bpp;
        uint32 format;
    } __attribute__((packed));

    struct Rect { int32 x, y, w, h; };

    struct Color {
        uint32 value = 0;
        explicit constexpr Color(uint32 rrggbb = 0) : value(rrggbb & 0xFFFFFFu) {}

        static constexpr Color rgb(uint8 r, uint8 g, uint8 b) {
            return Color((uint32(r) << 16) | (uint32(g) << 8) | uint32(b));
        }

        static constexpr Color hex(uint32 rrggbb) {
            return Color(rrggbb & 0x00FFFFFFu);
        }
    };

    // Lifecycle & hardware mode control
    bool init(const FramebufferInfo* boot_fb);
    bool set_mode(uint32 width, uint32 height);

    // Hardware queries
    uint32 width();
    uint32 height();
    uint32 pitch();
    uint64 phys_base();
    uint32 bpp();
    bool ready();

    // Emergency / early-boot direct LFB output (used only by panic / early kernel)
    void clear(Color c);
    void fill_rect(Rect r, Color c);
    void draw_char(int32 x, int32 y, char ch, Color fg, Color bg, bool use_bg = false);
    void draw_text(int32 x, int32 y, const char* s, Color fg);
    void draw_text_bg(int32 x, int32 y, const char* s, Color fg, Color bg);
}