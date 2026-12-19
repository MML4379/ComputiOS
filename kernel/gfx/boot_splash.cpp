#include "boot_splash.hpp"
#include <stddef.h>

extern "C" {
    extern const uint8_t cpos_splash_bmp_start[];
    extern const uint8_t cpos_splash_bmp_end[];
}

namespace boot_splash {
    namespace {
        uint32_t* g_lfb = nullptr;
        int32_t g_w = 0;
        int32_t g_h = 0;
        int32_t g_stride = 0;

        int32_t g_bar_x = 0;
        int32_t g_bar_y = 0;
        int32_t g_bar_w = 240;
        int32_t g_bar_h = 10;

        uint16_t rd_u16(const uint8_t* p) {
            return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
        }

        uint32_t rd_u32(const uint8_t* p) {
            return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                   ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        }

        int32_t rd_i32(const uint8_t* p) {
            return (int32_t)rd_u32(p);
        }

        int mask_shift(uint32_t m) {
            if (!m) return 0;
            int s = 0;
            while ((m & 1u) == 0) { m >>= 1; s++; }
            return s;
        }

        void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgb) {
            if (!g_lfb || w <= 0 || h <= 0) return;
            int32_t x0 = (x < 0) ? 0 : x;
            int32_t y0 = (y < 0) ? 0 : y;
            int32_t x1 = (x + w > g_w) ? g_w : (x + w);
            int32_t y1 = (y + h > g_h) ? g_h : (y + h);
            for (int32_t py = y0; py < y1; py++) {
                uint32_t* row = g_lfb + (uint64_t)py * (uint64_t)g_stride;
                for (int32_t px = x0; px < x1; px++) {
                    row[px] = rgb;
                }
            }
        }

        void draw_rect_outline(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgb) {
            fill_rect(x, y, w, 1, rgb);
            fill_rect(x, y + h - 1, w, 1, rgb);
            fill_rect(x, y, 1, h, rgb);
            fill_rect(x + w - 1, y, 1, h, rgb);
        }

        // Streams embedded BMP directly onto the black framebuffer; returns drawn logo height.
        int32_t draw_embedded_logo() {
            const uint8_t* raw = cpos_splash_bmp_start;
            size_t size = (size_t)(cpos_splash_bmp_end - cpos_splash_bmp_start);
            if (size < 54 || raw[0] != 'B' || raw[1] != 'M') return 0;

            uint32_t data_off = rd_u32(raw + 10);
            uint32_t dib_size = rd_u32(raw + 14);
            int32_t w = rd_i32(raw + 18);
            int32_t raw_h = rd_i32(raw + 22);
            uint16_t bpp = rd_u16(raw + 28);
            uint32_t comp = rd_u32(raw + 30);

            if (raw_h == 0 || raw_h == (int32_t)0x80000000u) return 0;
            bool top_down = (raw_h < 0);
            int32_t h = top_down ? -raw_h : raw_h;
            if (w <= 0 || h <= 0 || (bpp != 24 && bpp != 32) ||
                (comp != 0 && comp != 3 && comp != 6)) {
                return 0;
            }

            uint32_t bytes_per_px = (uint32_t)(bpp / 8);
            uint32_t row_stride = ((uint32_t)w * bytes_per_px + 3u) & ~3u;
            if ((uint64_t)data_off + (uint64_t)row_stride * (uint64_t)h > (uint64_t)size) {
                return 0;
            }

            uint32_t r_mask = 0x00FF0000u;
            uint32_t g_mask = 0x0000FF00u;
            uint32_t b_mask = 0x000000FFu;
            uint32_t a_mask = 0xFF000000u;
            if (bpp == 32 && (comp == 3 || comp == 6) && size >= 70) {
                r_mask = rd_u32(raw + 54);
                g_mask = rd_u32(raw + 58);
                b_mask = rd_u32(raw + 62);
                if (dib_size >= 56 || comp == 6) {
                    uint32_t am = rd_u32(raw + 66);
                    if (am != 0) a_mask = am;
                }
            }
            int r_sh = mask_shift(r_mask);
            int g_sh = mask_shift(g_mask);
            int b_sh = mask_shift(b_mask);
            int a_sh = mask_shift(a_mask);

            const uint8_t* src_base = raw + data_off;
            bool has_any_alpha = false;
            if (bpp == 32 && a_mask != 0) {
                for (int32_t y = 0; y < h && !has_any_alpha; y++) {
                    const uint8_t* srow = src_base + (uint64_t)y * row_stride;
                    for (int32_t x = 0; x < w; x++) {
                        if ((rd_u32(srow + x * 4) & a_mask) != 0) {
                            has_any_alpha = true;
                            break;
                        }
                    }
                }
            }

            int32_t dx = (g_w - w) / 2;
            int32_t dy = (g_h - h) / 2 - 28;

            for (int32_t y = 0; y < h; y++) {
                int32_t py = dy + y;
                if (py < 0 || py >= g_h) continue;
                int32_t src_y = top_down ? y : (h - 1 - y);
                const uint8_t* srow = src_base + (uint64_t)src_y * row_stride;
                uint32_t* drow = g_lfb + (uint64_t)py * (uint64_t)g_stride;

                for (int32_t x = 0; x < w; x++) {
                    int32_t px = dx + x;
                    if (px < 0 || px >= g_w) continue;

                    uint32_t r, g, b, a = 255;
                    if (bpp == 32) {
                        uint32_t p = rd_u32(srow + x * 4);
                        r = (p & r_mask) >> r_sh;
                        g = (p & g_mask) >> g_sh;
                        b = (p & b_mask) >> b_sh;
                        if (has_any_alpha) a = (p & a_mask) >> a_sh;
                    } else {
                        b = srow[x * 3 + 0];
                        g = srow[x * 3 + 1];
                        r = srow[x * 3 + 2];
                    }

                    if (a == 0) continue;
                    if (a < 255) {
                        // Alpha-blend directly against pure black (#000000)
                        r = (r * a + 127u) / 255u;
                        g = (g * a + 127u) / 255u;
                        b = (b * a + 127u) / 255u;
                    }
                    drow[px] = (r << 16) | (g << 8) | b;
                }
            }

            return h;
        }
    }

    void init(uint32_t* lfb, uint32_t width, uint32_t height, uint32_t pitch_bytes) {
        if (!lfb || width == 0 || height == 0) return;
        g_lfb = lfb;
        g_w = (int32_t)width;
        g_h = (int32_t)height;
        g_stride = (pitch_bytes >= width * 4) ? (int32_t)(pitch_bytes / 4) : (int32_t)width;

        // Solid black screen
        fill_rect(0, 0, g_w, g_h, 0x000000u);

        int32_t logo_h = draw_embedded_logo();
        int32_t logo_bottom = (logo_h > 0) ? ((g_h - logo_h) / 2 - 28 + logo_h) : (g_h / 2);

        g_bar_w = 240;
        g_bar_h = 10;
        g_bar_x = (g_w - g_bar_w) / 2;
        g_bar_y = logo_bottom + 28;

        draw_rect_outline(g_bar_x, g_bar_y, g_bar_w, g_bar_h, 0x3A4654u);
        fill_rect(g_bar_x + 1, g_bar_y + 1, g_bar_w - 2, g_bar_h - 2, 0x10141Au);
    }

    void set_progress(uint32_t percent) {
        if (!g_lfb) return;
        if (percent > 100) percent = 100;

        int32_t inner_x = g_bar_x + 2;
        int32_t inner_y = g_bar_y + 2;
        int32_t inner_w = g_bar_w - 4;
        int32_t inner_h = g_bar_h - 4;

        int32_t fill_w = (int32_t)((inner_w * (int32_t)percent) / 100);
        if (fill_w > 0) {
            fill_rect(inner_x, inner_y, fill_w, inner_h, 0x2882DCu);
        }
        if (fill_w < inner_w) {
            fill_rect(inner_x + fill_w, inner_y, inner_w - fill_w, inner_h, 0x10141Au);
        }
    }
}