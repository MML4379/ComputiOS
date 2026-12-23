#include "graphics.hpp"
#include "font.hpp"
#include <kernel/libk/kprint.hpp>
#include <kernel/mm/vmm.hpp>
#include <kernel/drivers/kdm.hpp>

namespace gfx {
    static FramebufferInfo g_fb{};
    static uint8_t* g_lfb = nullptr;
    static bool g_ready = false;

    namespace {
        struct FbDevInfo {
            uint32_t width;
            uint32_t height;
            uint32_t pitch;
            uint32_t bpp;
        };

        constexpr uint64_t FB_DEV_GET_INFO = 0x1001;
        constexpr uint64_t USER_ADDR_MAX = 0x0000800000000000ULL;

        int fb_dev_open(void*) { return g_ready ? 0 : -1; }
        int fb_dev_close(void*) { return 0; }

        int64_t fb_dev_read(void*, void*, size_t, uint64_t) { return -1; }
        int64_t fb_dev_write(void*, const void*, size_t, uint64_t) { return -1; }

        int64_t fb_dev_ioctl(void*, uint64_t req, uint64_t arg) {
            if (!g_ready || req != FB_DEV_GET_INFO) return -1;
            if (arg == 0 || arg >= USER_ADDR_MAX) return -1;
            if (sizeof(FbDevInfo) > USER_ADDR_MAX - arg) return -1;

            auto* out = reinterpret_cast<FbDevInfo*>(arg);
            out->width = g_fb.width;
            out->height = g_fb.height;
            out->pitch = g_fb.pitch;
            out->bpp = g_fb.bpp;
            return 0;
        }
    }

    static constexpr uint64_t FB_VIRT_BASE = 0xFFFF'8040'0000'0000ull;

    static constexpr uint16_t VBE_DISPI_IOPORT_INDEX = 0x01CE;
    static constexpr uint16_t VBE_DISPI_IOPORT_DATA = 0x01CF;
    static constexpr uint16_t VBE_DISPI_INDEX_ID = 0;
    static constexpr uint16_t VBE_DISPI_INDEX_XRES = 1;
    static constexpr uint16_t VBE_DISPI_INDEX_YRES = 2;
    static constexpr uint16_t VBE_DISPI_INDEX_BPP = 3;
    static constexpr uint16_t VBE_DISPI_INDEX_ENABLE = 4;

    static inline uint64_t align_down_4k(uint64_t x) { return x & ~0xFFFull; }
    static inline uint64_t align_up_4k(uint64_t x) { return (x + 0xFFF) & ~0xFFFull; }

    static inline uint32_t encode_pixel(Color c) {
        if (g_fb.format == 1) {
            uint32_t r = (c.value >> 16) & 0xFFu;
            uint32_t g = (c.value >> 8) & 0xFFu;
            uint32_t b = c.value & 0xFFu;
            return (b << 16) | (g << 8) | r;
        }
        return c.value;
    }

    static inline void port_outw(uint16_t port, uint16_t val) {
        asm volatile("outw %0, %1" :: "a"(val), "Nd"(port));
    }

    static inline uint16_t port_inw(uint16_t port) {
        uint16_t val;
        asm volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
        return val;
    }

    static inline void bga_write(uint16_t idx, uint16_t val) {
        port_outw(VBE_DISPI_IOPORT_INDEX, idx);
        port_outw(VBE_DISPI_IOPORT_DATA, val);
    }

    static inline uint16_t bga_read(uint16_t idx) {
        port_outw(VBE_DISPI_IOPORT_INDEX, idx);
        return port_inw(VBE_DISPI_IOPORT_DATA);
    }

    static uint8_t* map_lfb(const FramebufferInfo& fb) {
        const uint64_t bytes = (uint64_t)fb.pitch * (uint64_t)fb.height;
        const uint64_t phys0 = align_down_4k(fb.phys_base);
        const uint64_t end = align_up_4k(fb.phys_base + bytes);
        const uint64_t pages = (end - phys0) / 0x1000;
        const uint64_t offset = fb.phys_base - phys0;

        const uint64_t flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_PCD | vmm::PAGE_PWT;

        for (uint64_t i = 0; i < pages; i++) {
            uint64_t va = FB_VIRT_BASE + i * 0x1000;
            if (vmm::translate(va) == 0) {
                if (!vmm::map_page(va, phys0 + i * 0x1000, flags)) return nullptr;
            }
        }
        return reinterpret_cast<uint8_t*>(FB_VIRT_BASE + offset);
    }

    bool init(const FramebufferInfo* boot_fb) {
        if (!boot_fb || boot_fb->phys_base == 0 || boot_fb->width == 0 || boot_fb->height == 0) {
            return false;
        }
        if (boot_fb->bpp != 32) {
            kprintf("FB: unsupported bpp=%u (expected 32)\n", boot_fb->bpp);
            return false;
        }

        g_fb = *boot_fb;
        g_lfb = map_lfb(g_fb);
        if (!g_lfb) {
            kputs("FB: failed to map linear framebuffer");
            return false;
        }

        g_ready = true;
        kprintf("FB: mapped %ux%u@32bpp (pitch=%u, fmt=%u, phys=%x)\n",
                g_fb.width, g_fb.height, g_fb.pitch, g_fb.format, g_fb.phys_base);
        return true;
    }

    bool set_mode(uint32_t width, uint32_t height) {
        if (!g_ready) return false;
        if (width < 640 || height < 480 || width > 1920 || height > 1200) return false;
        if ((width & 7u) != 0) return false;

        uint16_t id = bga_read(VBE_DISPI_INDEX_ID);
        if (id < 0xB0C0 || id > 0xB0C6) return false;

        bga_write(VBE_DISPI_INDEX_ENABLE, 0x00);
        bga_write(VBE_DISPI_INDEX_XRES, (uint16_t)width);
        bga_write(VBE_DISPI_INDEX_YRES, (uint16_t)height);
        bga_write(VBE_DISPI_INDEX_BPP, 32);
        bga_write(VBE_DISPI_INDEX_ENABLE, 0x01 | 0x40);

        uint32_t actual_w = bga_read(VBE_DISPI_INDEX_XRES);
        uint32_t actual_h = bga_read(VBE_DISPI_INDEX_YRES);
        if (actual_w == 0 || actual_h == 0) return false;

        g_fb.width = actual_w;
        g_fb.height = actual_h;
        g_fb.pitch = actual_w * 4;

        uint8_t* mapped = map_lfb(g_fb);
        if (!mapped) return false;
        g_lfb = mapped;

        kprintf("FB: switched mode to %ux%u (pitch=%u)\n", g_fb.width, g_fb.height, g_fb.pitch);
        return true;
    }

    uint32_t* get_lfb() {
        return g_ready ? reinterpret_cast<uint32_t*>(g_lfb) : nullptr;
    }

    uint32_t width() { return g_fb.width; }
    uint32_t height() { return g_fb.height; }
    uint32_t pitch() { return g_fb.pitch; }
    uint64_t phys_base() { return g_fb.phys_base; }
    uint32_t bpp() { return g_fb.bpp; }
    uint32_t format() { return g_fb.format; }
    bool ready() { return g_ready; }

    void fill_rect(Rect r, Color c) {
        if (!g_ready || r.w <= 0 || r.h <= 0) return;

        int32_t x0 = (r.x < 0) ? 0 : r.x;
        int32_t y0 = (r.y < 0) ? 0 : r.y;
        int32_t x1 = (r.x + r.w > (int32_t)g_fb.width) ? (int32_t)g_fb.width : (r.x + r.w);
        int32_t y1 = (r.y + r.h > (int32_t)g_fb.height) ? (int32_t)g_fb.height : (r.y + r.h);
        uint32_t px = encode_pixel(c);

        for (int32_t y = y0; y < y1; y++) {
            uint32_t* row = reinterpret_cast<uint32_t*>(g_lfb + (uint64_t)y * g_fb.pitch);
            for (int32_t x = x0; x < x1; x++) row[x] = px;
        }
    }

    void clear(Color c) {
        fill_rect({ 0, 0, (int32_t)g_fb.width, (int32_t)g_fb.height }, c);
    }

    void draw_char(int32_t x, int32_t y, char ch, Color fg, Color bg, bool use_bg) {
        if (!g_ready) return;
        uint8_t uc = ((uint8_t)ch < 128) ? (uint8_t)ch : (uint8_t)'?';
        const unsigned char* glyph = font8x16[uc];
        uint32_t fg_px = encode_pixel(fg);
        uint32_t bg_px = encode_pixel(bg);

        for (int row = 0; row < 16; row++) {
            int32_t py = y + row;
            if ((uint32_t)py >= g_fb.height) continue;
            uint32_t* dst = reinterpret_cast<uint32_t*>(g_lfb + (uint64_t)py * g_fb.pitch);
            uint8_t bits = (uint8_t)glyph[row];

            for (int col = 0; col < 8; col++) {
                int32_t px = x + col;
                if ((uint32_t)px >= g_fb.width) continue;
                if ((bits >> (7 - col)) & 1) dst[px] = fg_px;
                else if (use_bg) dst[px] = bg_px;
            }
        }
    }

    void draw_text(int32_t x, int32_t y, const char* s, Color fg) {
        if (!s) return;
        int32_t cx = x;
        while (*s) {
            if (*s == '\n') { cx = x; y += 16; s++; continue; }
            draw_char(cx, y, *s++, fg, Color::hex(0), false);
            cx += 8;
        }
    }

    void draw_text_bg(int32_t x, int32_t y, const char* s, Color fg, Color bg) {
        if (!s) return;
        int32_t cx = x;
        while (*s) {
            if (*s == '\n') { cx = x; y += 16; s++; continue; }
            draw_char(cx, y, *s++, fg, bg, true);
            cx += 8;
        }
    }

    void boot_status(const char* msg) {
        if (!g_ready || !msg) return;
        fill_rect({ 12, 12, (int32_t)g_fb.width - 24, 20 }, Color::hex(0x000000));
        draw_text(16, 14, msg, Color::hex(0x9CB2C9));
    }

    void register_device() {
        if (!g_ready) return;

        kdm::DevNode node{};
        node.name = "Framebuffer0";
        node.type = kdm::DevType::FB;
        node.unit_id = 0;
        node.ctx = nullptr;

        node.ops.open = fb_dev_open;
        node.ops.close = fb_dev_close;
        node.ops.read = fb_dev_read;
        node.ops.write = fb_dev_write;
        node.ops.ioctl = fb_dev_ioctl;

        kdm::kdm_publish_devnode(node);
    }
}