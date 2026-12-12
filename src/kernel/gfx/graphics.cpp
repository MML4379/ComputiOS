#include "graphics.hpp"
#include "font.hpp"
#include <kernel/libk/kprint.hpp>
#include <kernel/libk/memory.hpp>
#include <kernel/mm/heap.hpp>
#include <kernel/mm/vmm.hpp>

namespace gfx {
    // internal framebuffer state
    static FramebufferInfo g_fb{};
    static bool g_ready = false;

    static uint8* g_lfb = nullptr; // mapped linear framebuffer (virtual)
    static uint8* g_draw = nullptr; // current draw target (lfb or backbuffer)
    static uint8* g_back = nullptr; // backbuffer (heap)
    static bool g_double = false;

    static uint64 align_down_4k(uint64 x) { return x & ~0xFFFull; }
    static uint64 align_up_4k(uint64 x)   { return (x + 0xFFF) & ~0xFFFull; }

    static constexpr uint64 FB_VIRT_BASE = 0xFFFF'8000'1000'0000ull;

    // Bochs / QEMU BGA VBE Dispi registers
    static constexpr uint16 VBE_DISPI_IOPORT_INDEX = 0x01CE;
    static constexpr uint16 VBE_DISPI_IOPORT_DATA  = 0x01CF;
    static constexpr uint16 VBE_DISPI_INDEX_ID     = 0;
    static constexpr uint16 VBE_DISPI_INDEX_XRES   = 1;
    static constexpr uint16 VBE_DISPI_INDEX_YRES   = 2;
    static constexpr uint16 VBE_DISPI_INDEX_BPP    = 3;
    static constexpr uint16 VBE_DISPI_INDEX_ENABLE = 4;

    static inline void port_outw(uint16 port, uint16 val) {
        asm volatile("outw %0, %1" :: "a"(val), "Nd"(port));
    }

    static inline uint16 port_inw(uint16 port) {
        uint16 val;
        asm volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
        return val;
    }

    static inline void bga_write(uint16 idx, uint16 val) {
        port_outw(VBE_DISPI_IOPORT_INDEX, idx);
        port_outw(VBE_DISPI_IOPORT_DATA, val);
    }

    static inline uint16 bga_read(uint16 idx) {
        port_outw(VBE_DISPI_IOPORT_INDEX, idx);
        return port_inw(VBE_DISPI_IOPORT_DATA);
    }

    // mapping framebuffer
    static void* map_lfb(const FramebufferInfo& fb) {
        const uint64 bytes = (uint64)fb.pitch * (uint64)fb.height;

        const uint64 phys_base = fb.phys_base;
        const uint64 phys0 = align_down_4k(phys_base);
        const uint64 end  = align_up_4k(phys_base + bytes);
        const uint64 pages = (end - phys0) / 0x1000;
        const uint64 offset = phys_base - phys0;

        const uint64 flags =
            vmm::PAGE_PRESENT |
            vmm::PAGE_RW |
            vmm::PAGE_PCD |
            vmm::PAGE_PWT;

        for (uint64 i = 0; i < pages; i++) {
            uint64 va = FB_VIRT_BASE + i * 0x1000;
            if (vmm::translate(va) == 0) {
                if (!vmm::map_page(va, phys0 + i * 0x1000, flags)) return nullptr;
            }
        }

        return (void*)(FB_VIRT_BASE + offset);
    }

    // public API
    bool init(const FramebufferInfo* boot_fb) {
        kputs("CPOS_GFX: setting up...");
        if (!boot_fb) return false;

        g_fb = *boot_fb;
        if (g_fb.phys_base == 0 || g_fb.width == 0 || g_fb.height == 0) return false;
        if (g_fb.bpp != 32) {
            kprintf("CPOS_GFX: unsupported bpp=%u (expected 32)\n", g_fb.bpp);
            return false;
        }

        g_lfb = (uint8*)map_lfb(g_fb);
        if (!g_lfb) {
            kprintf("CPOS_GFX: failed to map LFB\n");
            return false;
        }

        g_draw = g_lfb;
        g_ready = true;

        kprintf("CPOS_GFX: LFB mapped virt=%x phys=%x %ux%u pitch=%u\n",
            (uint64)g_lfb, g_fb.phys_base, g_fb.width, g_fb.height, g_fb.pitch);

        return true;
    }

    bool set_mode(uint32 width, uint32 height) {
        if (!g_ready) return false;
        if (width < 640 || height < 480 || width > 1920 || height > 1200) return false;
        if ((width & 7u) != 0) return false; // BGA expects XRES divisible by 8 (note: 1366 -> align or allow 1360/1368; BGA accepts 2-8px multiples depending on version)

        uint16 id = bga_read(VBE_DISPI_INDEX_ID);
        if (id < 0xB0C0 || id > 0xB0C6) {
            return false;
        }

        bga_write(VBE_DISPI_INDEX_ENABLE, 0x00);
        bga_write(VBE_DISPI_INDEX_XRES, (uint16)width);
        bga_write(VBE_DISPI_INDEX_YRES, (uint16)height);
        bga_write(VBE_DISPI_INDEX_BPP,  32);
        bga_write(VBE_DISPI_INDEX_ENABLE, 0x01 | 0x40); // Enabled + Linear Framebuffer

        // Verify hardware accepted XRES/YRES
        uint32 actual_w = bga_read(VBE_DISPI_INDEX_XRES);
        uint32 actual_h = bga_read(VBE_DISPI_INDEX_YRES);
        if (actual_w == 0 || actual_h == 0) return false;

        g_fb.width  = actual_w;
        g_fb.height = actual_h;
        g_fb.pitch  = actual_w * 4;

        void* mapped = map_lfb(g_fb);
        if (!mapped) return false;
        g_lfb = (uint8*)mapped;

        if (g_double && g_back) {
            kfree(g_back);
            g_back = nullptr;
            enable_double_buffer(true);
        } else {
            g_draw = g_lfb;
        }

        kprintf("CPOS_GFX: switched BGA mode to %ux%u (pitch=%u)\n",
                g_fb.width, g_fb.height, g_fb.pitch);
        return true;
    }

    bool enable_double_buffer(bool enable) {
        if (!g_ready) return false;

        if (!enable) {
            if (g_back) {
                kfree(g_back);
                g_back = nullptr;
            }
            g_double = false;
            g_draw = g_lfb;
            return true;
        }

        if (g_back) {
            g_double = true;
            g_draw = g_back;
            return true;
        }

        const uint64 bytes = (uint64)g_fb.pitch * (uint64)g_fb.height;
        g_back = (uint8*)kmalloc(bytes);
        if (!g_back) return false;

        for (uint64 i = 0; i < bytes; i++) g_back[i] = 0;

        g_double = true;
        g_draw = g_back;
        return true;
    }

    void present() {
        if (!g_ready || !g_double || !g_back) return;

        const uint64 qwords = ((uint64)g_fb.pitch * (uint64)g_fb.height) / 8;
        volatile uint64* dst = (volatile uint64*)g_lfb;
        const uint64* src = (const uint64*)g_back;

        for (uint64 i = 0; i < qwords; i++) dst[i] = src[i];
    }

    void present_rect(Rect r) {
        if (!g_ready || !g_double || !g_back) return;
        if (r.w <= 0 || r.h <= 0) return;

        int32 x0 = r.x < 0 ? 0 : r.x;
        int32 y0 = r.y < 0 ? 0 : r.y;
        int32 x1 = r.x + r.w - 1;
        int32 y1 = r.y + r.h - 1;
        if (x1 >= (int32)g_fb.width) x1 = (int32)g_fb.width - 1;
        if (y1 >= (int32)g_fb.height) y1 = (int32)g_fb.height - 1;

        for (int32 y = y0; y <= y1; y++) {
            uint64 off = (uint64)y * g_fb.pitch + (uint64)x0 * 4;
            volatile uint32* dst = (volatile uint32*)(g_lfb + off);
            const uint32* src = (const uint32*)(g_back + off);
            int32 count = x1 - x0 + 1;
            for (int32 i = 0; i < count; i++) dst[i] = src[i];
        }
    }

    uint32 width() { return g_fb.width; }
    uint32 height() { return g_fb.height; }
    uint32 pitch() { return g_fb.pitch; }
    uint64 phys_base() { return g_fb.phys_base; }
    uint32 bpp() { return g_fb.bpp; }
    bool ready() { return g_ready; }

    static inline void put32(uint8* base, uint32 x, uint32 y, uint32 pitch, uint32 c) {
        *(uint32*)(base + (uint64)y * pitch + (uint64)x * 4) = c;
    }

    void clear(Color c) {
        if (!g_ready) return;
        for (uint32 y = 0; y < g_fb.height; y++) {
            uint8* row = g_draw + (uint64)y * g_fb.pitch;
            uint32* px = (uint32*)row;
            for (uint32 x = 0; x < g_fb.width; x++) {
                px[x] = c.value;
            }
        }
    }

    void put_pixel(int32 x, int32 y, Color c) {
        if (!g_ready) return;
        if ((uint32)x >= g_fb.width || (uint32)y >= g_fb.height) return;
        put32(g_draw, (uint32)x, (uint32)y, g_fb.pitch, c.value);
    }

    void hline(int32 x, int32 y, int32 w, Color c) {
        if (!g_ready || w <= 0) return;
        if ((uint32)y >= g_fb.height) return;

        int32 x0 = x;
        int32 x1 = x + w - 1;
        if (x0 < 0) x0 = 0;
        if (x1 >= (int32)g_fb.width) x1 = (int32)g_fb.width - 1;

        uint8* row = g_draw + (uint64)(uint32)y * g_fb.pitch;
        uint32* px = (uint32*)row;
        for (int32 xi = x0; xi <= x1; xi++) px[xi] = c.value;
    }

    void vline(int32 x, int32 y, int32 h, Color c) {
        if (!g_ready || h <= 0) return;
        if ((uint32)x >= g_fb.width) return;

        int32 y0 = y;
        int32 y1 = y + h - 1;
        if (y0 < 0) y0 = 0;
        if (y1 >= (int32)g_fb.height) y1 = (int32)g_fb.height - 1;

        for (int32 yi = y0; yi <= y1; yi++) {
            put32(g_draw, (uint32)x, (uint32)yi, g_fb.pitch, c.value);
        }
    }

    void fill_rect(Rect r, Color c) {
        if (!g_ready) return;
        if (r.w <= 0 || r.h <= 0) return;

        int32 x0 = r.x, y0 = r.y;
        int32 x1 = r.x + r.w - 1;
        int32 y1 = r.y + r.h - 1;

        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 >= (int32)g_fb.width)  x1 = (int32)g_fb.width - 1;
        if (y1 >= (int32)g_fb.height) y1 = (int32)g_fb.height - 1;

        for (int32 y = y0; y <= y1; y++) {
            uint8* row = g_draw + (uint64)(uint32)y * g_fb.pitch;
            uint32* px = (uint32*)row;
            for (int32 x = x0; x <= x1; x++) px[x] = c.value;
        }
    }

    void rect(Rect r, Color c) {
        hline(r.x, r.y, r.w, c);
        hline(r.x, r.y + r.h - 1, r.w, c);
        vline(r.x, r.y, r.h, c);
        vline(r.x + r.w - 1, r.y, r.h, c);
    }

    void draw_char(int32 x, int32 y, char ch, Color fg, Color bg, bool use_bg) {
        if (!g_ready) return;

        uint8 uc = (uint8)ch;
        if (uc >= 128) uc = '?';

        const unsigned char* glyph = font8x16[uc];

        for (int row = 0; row < 16; row++) {
            uint8 bits = (uint8)glyph[row];

            for (int col = 0; col < 8; col++) {
                bool on = (bits >> (7 - col)) & 1;
                if (on) put_pixel(x + col, y + row, fg);
                else if (use_bg) put_pixel(x + col, y + row, bg);
            }
        }
    }

    void draw_text(int32 x, int32 y, const char* s, Color fg) {
        if (!s) return;
        int32 cx = x;
        while (*s) {
            if (*s == '\n') { cx = x; y += 16; s++; continue; }
            draw_char(cx, y, *s, fg, Color::hex(0), false);
            cx += 8;
            s++;
        }
    }

    void draw_text_bg(int32 x, int32 y, const char* s, Color fg, Color bg) {
        if (!s) return;
        int32 cx = x;
        while (*s) {
            if (*s == '\n') { cx = x; y += 16; s++; continue; }
            draw_char(cx, y, *s, fg, bg, true);
            cx += 8;
            s++;
        }
    }

    static Window g_windows[16];
    static int g_win_count = 0;

    static const char* g_status_left = "ComputiOS";
    static const char* g_status_right = "1.00.0";

    void ui_begin() {
        g_win_count = 0;
    }

    int ui_add_window(const Window& w) {
        if (g_win_count >= 16) return -1;
        g_windows[g_win_count] = w;
        return g_win_count++;
    }

    void ui_set_status(const char* left, const char* right) {
        if (left)  g_status_left = left;
        if (right) g_status_right = right;
    }

    static void draw_window(const Window& w) {
        if (!w.visible) return;

        fill_rect(w.bounds, w.frame);

        Rect title{ w.bounds.x + 2, w.bounds.y + 2, w.bounds.w - 4, 18 };
        fill_rect(title, w.title_bg);

        Rect body{ w.bounds.x + 2, w.bounds.y + 2 + 18, w.bounds.w - 4, w.bounds.h - 4 - 18 };
        fill_rect(body, w.body_bg);

        draw_text(title.x + 6, title.y + 5, w.title ? w.title : "Window", w.title_fg);

        rect(w.bounds, Color::rgb(255,255,255));
    }

    void ui_draw() {
        if (!g_ready) return;

        clear(Color::rgb(18, 18, 22));

        for (int i = 0; i < g_win_count; i++) draw_window(g_windows[i]);

        const int bar_h = 24;
        Rect bar{ 0, (int32)g_fb.height - bar_h, (int32)g_fb.width, bar_h };
        fill_rect(bar, Color::rgb(20, 20, 28));
        hline(0, bar.y, (int32)g_fb.width, Color::hex(0x0a0a0a));

        draw_text(bar.x + 6, bar.y + 4, g_status_left, Color::rgb(220,220,230));

        int len = 0;
        for (const char* p = g_status_right; p && *p; ++p) len++;
        int32 rx = (int32)g_fb.width - 6 - len * 16;
        if (rx < 0) rx = 0;
        draw_text(rx, bar.y + 4, g_status_right, Color::rgb(220,220,230));
    }
}