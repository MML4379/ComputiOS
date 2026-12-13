#include "graphics.hpp"
#include "font.hpp"
#include <kernel/libk/kprint.hpp>
#include <kernel/mm/vmm.hpp>

namespace gfx {
    static FramebufferInfo g_fb{};
    static uint8* g_lfb = nullptr;
    static bool g_ready = false;

    static constexpr uint64 FB_VIRT_BASE = 0xFFFF'8000'1000'0000ull;

    // Bochs / QEMU BGA VBE Dispi registers
    static constexpr uint16 VBE_DISPI_IOPORT_INDEX = 0x01CE;
    static constexpr uint16 VBE_DISPI_IOPORT_DATA  = 0x01CF;
    static constexpr uint16 VBE_DISPI_INDEX_ID = 0;
    static constexpr uint16 VBE_DISPI_INDEX_XRES = 1;
    static constexpr uint16 VBE_DISPI_INDEX_YRES  = 2;
    static constexpr uint16 VBE_DISPI_INDEX_BPP = 3;
    static constexpr uint16 VBE_DISPI_INDEX_ENABLE = 4;

    static inline uint64 align_down_4k(uint64 x) { return x & ~0xFFFull; }
    static inline uint64 align_up_4k(uint64 x) { return (x + 0xFFF) & ~0xFFFull; }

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

    static uint8* map_lfb(const FramebufferInfo& fb) {
        const uint64 bytes  = (uint64)fb.pitch * (uint64)fb.height;
        const uint64 phys0  = align_down_4k(fb.phys_base);
        const uint64 end    = align_up_4k(fb.phys_base + bytes);
        const uint64 pages  = (end - phys0) / 0x1000;
        const uint64 offset = fb.phys_base - phys0;

        const uint64 flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_PCD | vmm::PAGE_PWT;

        for (uint64 i = 0; i < pages; i++) {
            uint64 va = FB_VIRT_BASE + i * 0x1000;
            if (vmm::translate(va) == 0) {
                if (!vmm::map_page(va, phys0 + i * 0x1000, flags)) return nullptr;
            }
        }
        return reinterpret_cast<uint8*>(FB_VIRT_BASE + offset);
    }

    bool init(const FramebufferInfo* boot_fb) {
        if (!boot_fb || boot_fb->phys_base == 0 || boot_fb->width == 0 || boot_fb->height == 0) {
            return false;
        }
        if (boot_fb->bpp != 32) {
            kprintf("FB: unsupported bpp=%u (expected 32)\n", boot_fb->bpp);
            return false;
        }

        g_fb  = *boot_fb;
        g_lfb = map_lfb(g_fb);
        if (!g_lfb) {
            kputs("FB: failed to map linear framebuffer");
            return false;
        }

        g_ready = true;
        kprintf("FB: mapped %ux%u@32bpp (pitch=%u, phys=%x)\n",
                g_fb.width, g_fb.height, g_fb.pitch, g_fb.phys_base);
        return true;
    }

    bool set_mode(uint32 width, uint32 height) {
        if (!g_ready) return false;
        if (width < 640 || height < 480 || width > 1920 || height > 1200) return false;
        if ((width & 7u) != 0) return false;

        uint16 id = bga_read(VBE_DISPI_INDEX_ID);
        if (id < 0xB0C0 || id > 0xB0C6) return false;

        bga_write(VBE_DISPI_INDEX_ENABLE, 0x00);
        bga_write(VBE_DISPI_INDEX_XRES, (uint16)width);
        bga_write(VBE_DISPI_INDEX_YRES, (uint16)height);
        bga_write(VBE_DISPI_INDEX_BPP,  32);
        bga_write(VBE_DISPI_INDEX_ENABLE, 0x01 | 0x40);

        uint32 actual_w = bga_read(VBE_DISPI_INDEX_XRES);
        uint32 actual_h = bga_read(VBE_DISPI_INDEX_YRES);
        if (actual_w == 0 || actual_h == 0) return false;

        g_fb.width  = actual_w;
        g_fb.height = actual_h;
        g_fb.pitch  = actual_w * 4;

        uint8* mapped = map_lfb(g_fb);
        if (!mapped) return false;
        g_lfb = mapped;

        kprintf("FB: switched mode to %ux%u (pitch=%u)\n", g_fb.width, g_fb.height, g_fb.pitch);
        return true;
    }

    uint32 width() { return g_fb.width; }
    uint32 height() { return g_fb.height; }
    uint32 pitch() { return g_fb.pitch; }
    uint64 phys_base() { return g_fb.phys_base; }
    uint32 bpp() { return g_fb.bpp; }
    bool ready() { return g_ready; }

    void fill_rect(Rect r, Color c) {
        if (!g_ready || r.w <= 0 || r.h <= 0) return;

        int32 x0 = (r.x < 0) ? 0 : r.x;
        int32 y0 = (r.y < 0) ? 0 : r.y;
        int32 x1 = (r.x + r.w > (int32)g_fb.width)  ? (int32)g_fb.width  : (r.x + r.w);
        int32 y1 = (r.y + r.h > (int32)g_fb.height) ? (int32)g_fb.height : (r.y + r.h);

        for (int32 y = y0; y < y1; y++) {
            uint32* row = reinterpret_cast<uint32*>(g_lfb + (uint64)y * g_fb.pitch);
            for (int32 x = x0; x < x1; x++) row[x] = c.value;
        }
    }

    void clear(Color c) {
        fill_rect({ 0, 0, (int32)g_fb.width, (int32)g_fb.height }, c);
    }

    void draw_char(int32 x, int32 y, char ch, Color fg, Color bg, bool use_bg) {
        if (!g_ready) return;
        uint8 uc = ((uint8)ch < 128) ? (uint8)ch : (uint8)'?';
        const unsigned char* glyph = font8x16[uc];

        for (int row = 0; row < 16; row++) {
            int32 py = y + row;
            if ((uint32)py >= g_fb.height) continue;
            uint32* dst = reinterpret_cast<uint32*>(g_lfb + (uint64)py * g_fb.pitch);
            uint8 bits = (uint8)glyph[row];

            for (int col = 0; col < 8; col++) {
                int32 px = x + col;
                if ((uint32)px >= g_fb.width) continue;
                if ((bits >> (7 - col)) & 1) dst[px] = fg.value;
                else if (use_bg) dst[px] = bg.value;
            }
        }
    }

    void draw_text(int32 x, int32 y, const char* s, Color fg) {
        if (!s) return;
        int32 cx = x;
        while (*s) {
            if (*s == '\n') { cx = x; y += 16; s++; continue; }
            draw_char(cx, y, *s++, fg, Color::hex(0), false);
            cx += 8;
        }
    }

    void draw_text_bg(int32 x, int32 y, const char* s, Color fg, Color bg) {
        if (!s) return;
        int32 cx = x;
        while (*s) {
            if (*s == '\n') { cx = x; y += 16; s++; continue; }
            draw_char(cx, y, *s++, fg, bg, true);
            cx += 8;
        }
    }
}