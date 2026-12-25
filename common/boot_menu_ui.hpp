#pragma once
#include <stdint.h>
#include <stddef.h>
#include <common/boot_info.hpp>
#include <common/font8x16.hpp>

namespace boot_menu {
    enum Key : uint8_t {
        KEY_NONE = 0,
        KEY_ESC,
        KEY_UP,
        KEY_DOWN,
        KEY_ENTER,
        KEY_1,
        KEY_2,
        KEY_3,
        KEY_4,
        KEY_5,
        KEY_ANY,
    };

    struct Surface {
        uint8_t* base;
        int32_t width;
        int32_t height;
        uint32_t pitch;
        uint32_t format;
    };

    struct BmpImage {
        const uint8_t* pixels;
        int32_t width;
        int32_t height;
        uint32_t row_stride;
        uint16_t bpp;
        bool top_down;
        bool has_alpha;
        bool black_glow;
        uint8_t r_shift;
        uint8_t g_shift;
        uint8_t b_shift;
        uint8_t a_shift;
    };

    struct Callbacks {
        void* ctx;
        Key (*poll_key)(void* ctx);
        void (*wait_10ms)(void* ctx);
        void (*reboot)(void* ctx);
    };

    inline uint16_t rd_le16(const uint8_t* p) {
        return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
    }

    inline uint32_t rd_le32(const uint8_t* p) {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    }

    inline uint8_t mask_to_shift(uint32_t mask) {
        if (mask == 0) return 0;
        uint8_t s = 0;
        while ((mask & 1u) == 0) {
            mask >>= 1;
            s++;
        }
        while (mask > 0xFFu) {
            mask >>= 1;
            s++;
        }
        return s;
    }

    inline uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) {
        return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    inline uint32_t lerp_rgb(uint32_t c0, uint32_t c1, int32_t t, int32_t tmax) {
        if (t <= 0 || tmax <= 0) return c0;
        if (t >= tmax) return c1;
        int32_t r0 = (int32_t)((c0 >> 16) & 0xFFu);
        int32_t g0 = (int32_t)((c0 >> 8) & 0xFFu);
        int32_t b0 = (int32_t)(c0 & 0xFFu);
        int32_t r1 = (int32_t)((c1 >> 16) & 0xFFu);
        int32_t g1 = (int32_t)((c1 >> 8) & 0xFFu);
        int32_t b1 = (int32_t)(c1 & 0xFFu);
        uint8_t r = (uint8_t)(r0 + ((r1 - r0) * t) / tmax);
        uint8_t g = (uint8_t)(g0 + ((g1 - g0) * t) / tmax);
        uint8_t b = (uint8_t)(b0 + ((b1 - b0) * t) / tmax);
        return rgb(r, g, b);
    }

    inline uint32_t blend_rgb(uint32_t bg, uint32_t fg, uint32_t alpha) {
        if (alpha == 0) return bg;
        if (alpha >= 255) return fg;
        uint32_t inv = 255u - alpha;
        uint8_t r = (uint8_t)((((fg >> 16) & 0xFFu) * alpha + ((bg >> 16) & 0xFFu) * inv + 127u) / 255u);
        uint8_t g = (uint8_t)((((fg >> 8) & 0xFFu) * alpha + ((bg >> 8) & 0xFFu) * inv + 127u) / 255u);
        uint8_t b = (uint8_t)(((fg & 0xFFu) * alpha + (bg & 0xFFu) * inv + 127u) / 255u);
        return rgb(r, g, b);
    }

    inline uint32_t pack_native(uint32_t format, uint32_t c) {
        if (format == boot::FB_FMT_RGBX) {
            uint32_t r = (c >> 16) & 0xFFu;
            uint32_t g = (c >> 8) & 0xFFu;
            uint32_t b = c & 0xFFu;
            return (b << 16) | (g << 8) | r;
        }
        return c;
    }

    inline void put_px(const Surface& s, int32_t x, int32_t y, uint32_t c) {
        if (x < 0 || y < 0 || x >= s.width || y >= s.height) return;
        auto* row = reinterpret_cast<uint32_t*>(s.base + (uint32_t)y * s.pitch);
        row[x] = pack_native(s.format, c);
    }

    inline void fill_span(const Surface& s, int32_t x0, int32_t x1, int32_t y, uint32_t c) {
        if (y < 0 || y >= s.height) return;
        if (x0 < 0) x0 = 0;
        if (x1 > s.width) x1 = s.width;
        if (x0 >= x1) return;
        uint32_t raw = pack_native(s.format, c);
        auto* row = reinterpret_cast<uint32_t*>(s.base + (uint32_t)y * s.pitch);
        for (int32_t x = x0; x < x1; x++) row[x] = raw;
    }

    inline void fill_rect(const Surface& s, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c) {
        for (int32_t ry = 0; ry < h; ry++) {
            fill_span(s, x, x + w, y + ry, c);
        }
    }

    inline uint32_t backdrop_color_at(int32_t x, int32_t y, int32_t sw, int32_t sh) {
        int32_t dither = ((x ^ y) & 1);
        int32_t r = 7 + (10 * y + dither * (sh / 2)) / (sh > 0 ? sh : 1);
        int32_t g = 11 + (19 * y + dither * (sh / 2)) / (sh > 0 ? sh : 1);
        int32_t b = 22 + (32 * y + dither * (sh / 2)) / (sh > 0 ? sh : 1);

        int32_t dx = x - (sw / 2);
        int32_t dy = y - (sh / 2 - 40);
        if (dx > -480 && dx < 480 && dy > -480 && dy < 480) {
            int32_t d2 = dx * dx + dy * dy;
            constexpr int32_t MAX_D2 = 480 * 480;
            if (d2 < MAX_D2) {
                int32_t glow = (MAX_D2 - d2) >> 11; // 0..112
                r += (glow * 14) >> 7;
                g += (glow * 30) >> 7;
                b += (glow * 58) >> 7;
            }
        }

        if (r > 255) r = 255;
        if (g > 255) g = 255;
        if (b > 255) b = 255;
        return rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
    }

    inline uint32_t card_body_color_at(int32_t y, int32_t cy, int32_t ch) {
        if (y < cy + 36) {
            return lerp_rgb(0x283654u, 0x1A243Au, y - cy, 36);
        }
        return lerp_rgb(0x121B30u, 0x0B1120u, y - (cy + 36), ch - 36);
    }

    inline void draw_backdrop(const Surface& s) {
        for (int32_t y = 0; y < s.height; y++) {
            auto* row = reinterpret_cast<uint32_t*>(s.base + (uint32_t)y * s.pitch);
            for (int32_t x = 0; x < s.width; x++) {
                row[x] = pack_native(s.format, backdrop_color_at(x, y, s.width, s.height));
            }
        }
    }

    inline int32_t corner_inset(int32_t dist_from_edge, int32_t radius) {
        if (radius <= 0 || dist_from_edge >= radius) return 0;
        int32_t dy = radius - 1 - dist_from_edge;
        int32_t r2 = radius * radius;
        int32_t inset = 0;
        while (inset < radius) {
            int32_t dx = radius - 1 - inset;
            if (dx * dx + dy * dy <= r2) break;
            inset++;
        }
        return inset;
    }

    inline int32_t str_len(const char* str) {
        int32_t n = 0;
        if (!str) return 0;
        while (str[n]) n++;
        return n;
    }

    inline void draw_char_1x(const Surface& s, int32_t x, int32_t y, char c, uint32_t fg) {
        uint8_t idx = ((uint8_t)c < 128u) ? (uint8_t)c : (uint8_t)'?';
        for (int32_t row = 0; row < 16; row++) {
            uint8_t bits = font8x16[idx][row];
            if (!bits) continue;
            for (int32_t col = 0; col < 8; col++) {
                if (bits & (0x80u >> col)) {
                    put_px(s, x + col, y + row, fg);
                }
            }
        }
    }

    inline void draw_text(const Surface& s, int32_t x, int32_t y, const char* str, uint32_t fg) {
        if (!str) return;
        while (*str) {
            draw_char_1x(s, x, y, *str++, fg);
            x += 8;
        }
    }

    inline void draw_text_centered(const Surface& s, int32_t cx, int32_t cw, int32_t y, const char* str, uint32_t fg) {
        int32_t tw = str_len(str) * 8;
        draw_text(s, cx + (cw - tw) / 2, y, str, fg);
    }

    inline bool glyph_bit(uint8_t idx, int32_t col, int32_t row) {
        if (col < 0 || col >= 8 || row < 0 || row >= 16) return false;
        return (font8x16[idx][row] & (0x80u >> col)) != 0;
    }

    // Scale2x corner-smoothed 2x title renderer (16x32 per character, write-only blended over card gradient)
    inline void draw_title_2x_centered(const Surface& s, int32_t cx, int32_t cw, int32_t y,
                                       int32_t card_y, int32_t card_h, const char* str, uint32_t fg) {
        int32_t len = str_len(str);
        int32_t total_w = len * 16;
        int32_t start_x = cx + (cw - total_w) / 2;

        for (int32_t ci = 0; ci < len; ci++) {
            uint8_t idx = ((uint8_t)str[ci] < 128u) ? (uint8_t)str[ci] : (uint8_t)'?';
            int32_t gx = start_x + ci * 16;

            for (int32_t row = 0; row < 16; row++) {
                for (int32_t col = 0; col < 8; col++) {
                    bool P = glyph_bit(idx, col, row);
                    bool A = glyph_bit(idx, col, row - 1);
                    bool B = glyph_bit(idx, col + 1, row);
                    bool C = glyph_bit(idx, col - 1, row);
                    bool D = glyph_bit(idx, col, row + 1);

                    bool e0 = (C == A && C != D && A != B) ? A : P;
                    bool e1 = (A == B && A != C && B != D) ? B : P;
                    bool e2 = (D == C && D != B && C != A) ? C : P;
                    bool e3 = (B == D && B != A && D != C) ? D : P;

                    uint32_t a[4] = {
                        P ? 255u : (e0 ? 190u : 0u),
                        P ? 255u : (e1 ? 190u : 0u),
                        P ? 255u : (e2 ? 190u : 0u),
                        P ? 255u : (e3 ? 190u : 0u),
                    };

                    for (int32_t sy = 0; sy < 2; sy++) {
                        int32_t py = y + row * 2 + sy;
                        uint32_t bg = card_body_color_at(py, card_y, card_h);
                        for (int32_t sx = 0; sx < 2; sx++) {
                            uint32_t alpha = a[sy * 2 + sx];
                            if (alpha > 0) {
                                put_px(s, gx + col * 2 + sx, py, blend_rgb(bg, fg, alpha));
                            }
                        }
                    }
                }
            }
        }
    }

    inline bool parse_bmp(const uint8_t* data, uint32_t size, BmpImage* out) {
        if (!data || !out || size < 54) return false;
        if (data[0] != 'B' || data[1] != 'M') return false;

        uint32_t pix_off = rd_le32(data + 10);
        uint32_t dib_sz = rd_le32(data + 14);
        int32_t w = (int32_t)rd_le32(data + 18);
        int32_t h_raw = (int32_t)rd_le32(data + 22);
        uint16_t planes = rd_le16(data + 26);
        uint16_t bpp = rd_le16(data + 28);
        uint32_t comp = rd_le32(data + 30);

        if (planes != 1 || (bpp != 24 && bpp != 32)) return false;
        if (comp != 0 && !(comp == 3 && bpp == 32)) return false;

        bool top_down = (h_raw < 0);
        int32_t h = top_down ? -h_raw : h_raw;
        if (w <= 0 || w > 1024 || h <= 0 || h > 1024) return false;

        uint32_t stride = (((uint32_t)w * (bpp / 8u)) + 3u) & ~3u;
        if (pix_off >= size || stride > (size - pix_off) / (uint32_t)h) return false;

        out->pixels = data + pix_off;
        out->width = w;
        out->height = h;
        out->row_stride = stride;
        out->bpp = bpp;
        out->top_down = top_down;
        out->b_shift = 0;
        out->g_shift = 8;
        out->r_shift = 16;
        out->a_shift = 24;
        bool has_a_mask = (bpp == 32);

        if (comp == 3 && dib_sz >= 52 && size >= 66) {
            uint32_t rm = rd_le32(data + 54);
            uint32_t gm = rd_le32(data + 58);
            uint32_t bm = rd_le32(data + 62);
            uint32_t am = (dib_sz >= 56 && size >= 70) ? rd_le32(data + 66) : ~(rm | gm | bm);
            out->r_shift = mask_to_shift(rm);
            out->g_shift = mask_to_shift(gm);
            out->b_shift = mask_to_shift(bm);
            out->a_shift = mask_to_shift(am);
            has_a_mask = (am != 0);
        }

        bool any_non_zero_a = false;
        bool any_transparent_a = false;
        if (bpp == 32 && has_a_mask) {
            for (int32_t y = 0; y < h; y += 4) {
                int32_t sy = top_down ? y : (h - 1 - y);
                const uint8_t* row = out->pixels + (uint32_t)sy * stride;
                for (int32_t x = 0; x < w; x += 4) {
                    uint32_t px = rd_le32(row + (uint32_t)x * 4u);
                    uint8_t a = (uint8_t)((px >> out->a_shift) & 0xFFu);
                    if (a != 0) any_non_zero_a = true;
                    if (a != 255) any_transparent_a = true;
                }
            }
        }

        out->has_alpha = (any_non_zero_a && any_transparent_a);

        // Check corner pixel (0,0) for black-background glow icons
        int32_t cy0 = top_down ? 0 : (h - 1);
        const uint8_t* r0 = out->pixels + (uint32_t)cy0 * stride;
        uint8_t cr = 0, cg = 0, cb = 0;
        if (bpp == 32) {
            uint32_t px = rd_le32(r0);
            cr = (uint8_t)((px >> out->r_shift) & 0xFFu);
            cg = (uint8_t)((px >> out->g_shift) & 0xFFu);
            cb = (uint8_t)((px >> out->b_shift) & 0xFFu);
        } else {
            cb = r0[0];
            cg = r0[1];
            cr = r0[2];
        }
        out->black_glow = (!out->has_alpha && cr < 8 && cg < 8 && cb < 8);
        return true;
    }

    inline void sample_bmp_px(const BmpImage& img, int32_t x, int32_t y,
                              uint32_t* r, uint32_t* g, uint32_t* b, uint32_t* a) {
        int32_t sy = img.top_down ? y : (img.height - 1 - y);
        const uint8_t* p = img.pixels + (uint32_t)sy * img.row_stride;
        if (img.bpp == 32) {
            uint32_t px = rd_le32(p + (uint32_t)x * 4u);
            *r = (px >> img.r_shift) & 0xFFu;
            *g = (px >> img.g_shift) & 0xFFu;
            *b = (px >> img.b_shift) & 0xFFu;
            *a = img.has_alpha ? ((px >> img.a_shift) & 0xFFu) : 255u;
        } else {
            const uint8_t* px = p + (uint32_t)x * 3u;
            *b = px[0];
            *g = px[1];
            *r = px[2];
            *a = 255u;
        }
    }

    // Smooth box-filtered BMP renderer (works over flat black or card gradient without VRAM reads)
    inline void draw_bmp_scaled(const Surface& s, const BmpImage& img, int32_t dst_x, int32_t dst_y,
                                int32_t dst_w, int32_t dst_h, bool over_card, int32_t card_y, int32_t card_h) {
        for (int32_t dy = 0; dy < dst_h; dy++) {
            int32_t y0 = (dy * img.height) / dst_h;
            int32_t y1 = ((dy + 1) * img.height) / dst_h;
            if (y1 <= y0) y1 = y0 + 1;
            if (y1 > img.height) y1 = img.height;

            uint32_t bg = over_card ? card_body_color_at(dst_y + dy, card_y, card_h) : 0x000000u;

            for (int32_t dx = 0; dx < dst_w; dx++) {
                int32_t x0 = (dx * img.width) / dst_w;
                int32_t x1 = ((dx + 1) * img.width) / dst_w;
                if (x1 <= x0) x1 = x0 + 1;
                if (x1 > img.width) x1 = img.width;

                uint32_t sr = 0, sg = 0, sb = 0, sa = 0, cnt = 0;
                for (int32_t sy = y0; sy < y1; sy++) {
                    for (int32_t sx = x0; sx < x1; sx++) {
                        uint32_t pr, pg, pb, pa;
                        sample_bmp_px(img, sx, sy, &pr, &pg, &pb, &pa);
                        sr += pr;
                        sg += pg;
                        sb += pb;
                        sa += pa;
                        cnt++;
                    }
                }

                uint32_t r = sr / cnt;
                uint32_t g = sg / cnt;
                uint32_t b = sb / cnt;
                uint32_t a = sa / cnt;

                uint32_t out_c = bg;
                if (img.has_alpha) {
                    out_c = blend_rgb(bg, rgb((uint8_t)r, (uint8_t)g, (uint8_t)b), a);
                } else if (img.black_glow) {
                    uint32_t m = r;
                    if (g > m) m = g;
                    if (b > m) m = b;
                    uint32_t inv = 255u - m;
                    uint32_t or_c = r + (((bg >> 16) & 0xFFu) * inv) / 255u;
                    uint32_t og_c = g + (((bg >> 8) & 0xFFu) * inv) / 255u;
                    uint32_t ob_c = b + ((bg & 0xFFu) * inv) / 255u;
                    if (or_c > 255u) or_c = 255u;
                    if (og_c > 255u) og_c = 255u;
                    if (ob_c > 255u) ob_c = 255u;
                    out_c = rgb((uint8_t)or_c, (uint8_t)og_c, (uint8_t)ob_c);
                } else {
                    out_c = rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
                }

                put_px(s, dst_x + dx, dst_y + dy, out_c);
            }
        }
    }

    // 4x4 supersampled procedural ComputiOS emblem fallback (glowing cyan-blue circle + white 'C')
    inline void draw_procedural_logo(const Surface& s, int32_t dst_x, int32_t dst_y, int32_t size,
                                     bool over_card, int32_t card_y, int32_t card_h) {
        int32_t half4 = size * 2; // 4x subpixel coordinate center
        int32_t rad_circle = (half4 * 74) / 100;
        int32_t rad_glow = half4;
        int32_t c_outer = (half4 * 43) / 100;
        int32_t c_inner = (half4 * 25) / 100;

        int32_t rc2 = rad_circle * rad_circle;
        int32_t rg2 = rad_glow * rad_glow;
        int32_t co2 = c_outer * c_outer;
        int32_t ci2 = c_inner * c_inner;

        for (int32_t py = 0; py < size; py++) {
            uint32_t bg = over_card ? card_body_color_at(dst_y + py, card_y, card_h) : 0x000000u;

            for (int32_t px = 0; px < size; px++) {
                uint32_t acc_r = 0, acc_g = 0, acc_b = 0;

                for (int32_t sy = 0; sy < 4; sy++) {
                    int32_t y4 = py * 4 + sy - half4 + 1;
                    for (int32_t sx = 0; sx < 4; sx++) {
                        int32_t x4 = px * 4 + sx - half4 + 1;
                        int32_t d2 = x4 * x4 + y4 * y4;

                        uint32_t sub = bg;
                        if (d2 <= rc2) {
                            int32_t t = (x4 + y4 + rad_circle * 2);
                            int32_t tmax = rad_circle * 4;
                            sub = lerp_rgb(0x2EE2FFu, 0x0B56C8u, t, tmax);

                            int32_t abs_y = (y4 < 0) ? -y4 : y4;
                            bool in_gap = (x4 > 0) && (abs_y * 10 < x4 * 8);
                            if (d2 >= ci2 && d2 <= co2 && !in_gap) {
                                sub = 0xFFFFFFu;
                            }
                        } else if (d2 < rg2) {
                            uint32_t glow_a = (uint32_t)(((rg2 - d2) * 85) / (rg2 - rc2));
                            sub = blend_rgb(bg, 0x1CB8FFu, glow_a);
                        }

                        acc_r += (sub >> 16) & 0xFFu;
                        acc_g += (sub >> 8) & 0xFFu;
                        acc_b += sub & 0xFFu;
                    }
                }

                put_px(s, dst_x + px, dst_y + py,
                       rgb((uint8_t)(acc_r >> 4), (uint8_t)(acc_g >> 4), (uint8_t)(acc_b >> 4)));
            }
        }
    }

    inline void draw_logo(const Surface& s, const BmpImage* bmp, int32_t x, int32_t y, int32_t size,
                          bool over_card, int32_t card_y, int32_t card_h) {
        if (bmp) {
            draw_bmp_scaled(s, *bmp, x, y, size, size, over_card, card_y, card_h);
        } else {
            draw_procedural_logo(s, x, y, size, over_card, card_y, card_h);
        }
    }

    inline void draw_rounded_box(const Surface& s, int32_t x, int32_t y, int32_t w, int32_t h,
                                 int32_t radius, uint32_t top_c, uint32_t bot_c, uint32_t border_c,
                                 bool glossy = false) {
        for (int32_t ry = 0; ry < h; ry++) {
            int32_t edge_dist = (ry < radius) ? ry : ((h - 1 - ry < radius) ? (h - 1 - ry) : radius);
            int32_t inset = corner_inset(edge_dist, radius);
            int32_t x0 = x + inset;
            int32_t x1 = x + w - inset;
            if (x0 >= x1) continue;

            uint32_t fill_c = lerp_rgb(top_c, bot_c, ry, h > 1 ? (h - 1) : 1);
            if (glossy && ry < h / 2) {
                fill_c = lerp_rgb(0x388BFFu, 0x1D68E0u, ry, (h / 2) > 0 ? (h / 2) : 1);
            } else if (glossy) {
                fill_c = lerp_rgb(0x1350BEu, 0x195ED4u, ry - h / 2, (h / 2) > 0 ? (h / 2) : 1);
            }

            if (ry == 0 || ry == h - 1) {
                fill_span(s, x0, x1, y + ry, border_c);
            } else {
                int32_t prev_dist = (ry - 1 < radius) ? (ry - 1) : ((h - ry < radius) ? (h - ry) : radius);
                int32_t next_dist = (ry + 1 < radius) ? (ry + 1) : ((h - 2 - ry < radius) ? (h - 2 - ry) : radius);
                int32_t prev_in = corner_inset(prev_dist, radius);
                int32_t next_in = corner_inset(next_dist, radius);
                int32_t max_neighbor = (prev_in > next_in) ? prev_in : next_in;
                int32_t border_w = (max_neighbor > inset) ? (max_neighbor - inset) : 1;

                fill_span(s, x0, x0 + border_w, y + ry, border_c);
                fill_span(s, x0 + border_w, x1 - border_w, y + ry, fill_c);
                fill_span(s, x1 - border_w, x1, y + ry, border_c);
            }
        }
    }

    inline void draw_preboot_splash(const Surface& s, const BmpImage* logo, const char* status_text, bool esc_badge) {
        fill_rect(s, 0, 0, s.width, s.height, 0x000000u);
        int32_t lsz = 128;
        draw_logo(s, logo, (s.width - lsz) / 2, (s.height - lsz) / 2 - 20, lsz, false, 0, 0);

        int32_t pill_w = 276;
        int32_t pill_h = 30;
        int32_t px = (s.width - pill_w) / 2;
        int32_t py = s.height - 58;
        draw_rounded_box(s, px, py, pill_w, pill_h, 6, 0x0E1626u, 0x0A101Cu, 0x223556u, false);

        if (esc_badge) {
            // "Press ESC for Boot Options" (26 chars * 8 = 208 px)
            int32_t tx = px + (pill_w - 26 * 8) / 2;
            int32_t ty = py + 7;
            draw_text(s, tx, ty, "Press ", 0x8AA4CAu);
            draw_text(s, tx + 6 * 8, ty, "ESC", 0x56C8FFu);
            draw_text(s, tx + 9 * 8, ty, " for Boot Options", 0x8AA4CAu);
        } else {
            draw_text_centered(s, px, pill_w, py + 7, status_text, 0x9BB4D8u);
        }
    }

    inline void update_preboot_caption(const Surface& s, const char* status_text) {
        int32_t pill_w = 296;
        int32_t pill_h = 30;
        int32_t px = (s.width - pill_w) / 2;
        int32_t py = s.height - 58;
        draw_rounded_box(s, px, py, pill_w, pill_h, 6, 0x0E1626u, 0x0A101Cu, 0x243A60u, false);
        draw_text_centered(s, px, pill_w, py + 7, status_text, 0xA8C2E8u);
    }

    struct MenuLayout {
        int32_t cx, cy, cw, ch;
        int32_t bx, bw, bh, bgap, by0;
        int32_t desc_y;
    };

    inline MenuLayout compute_layout(const Surface& s) {
        MenuLayout L{};
        L.cw = (s.width - 40 < 580) ? (s.width - 40) : 580;
        L.ch = (s.height - 32 < 516) ? (s.height - 32) : 516;
        L.cx = (s.width - L.cw) / 2;
        L.cy = (s.height - L.ch) / 2;
        L.bw = L.cw - 64;
        L.bx = L.cx + 32;
        L.bh = 38;
        L.bgap = 6;
        L.by0 = L.cy + 212;
        L.desc_y = L.cy + 450;
        return L;
    }

    inline const char* item_title(int idx) {
        static const char* const TITLES[5] = {
            "Start ComputiOS",
            "Start ComputiOS (Safe Mode)",
            "Start ComputiOS (Verbose Boot)",
            "System Memory Diagnostic",
            "Restart Computer",
        };
        return (idx >= 0 && idx < 5) ? TITLES[idx] : "";
    }

    inline const char* item_desc(int idx) {
        static const char* const DESCS[5] = {
            "Boot normally into the ComputiOS desktop environment.",
            "Load core drivers only; skip user-mode driver services.",
            "Enable verbose kernel diagnostic logging during startup.",
            "Check physical system memory for hardware errors.",
            "Restart the computer and return to system firmware.",
        };
        return (idx >= 0 && idx < 5) ? DESCS[idx] : "";
    }

    inline void draw_divider(const Surface& s, int32_t x, int32_t y, int32_t w) {
        int32_t half = w / 2;
        for (int32_t i = 0; i < w; i++) {
            int32_t dist = (i < half) ? i : (w - 1 - i);
            uint32_t c = lerp_rgb(0x182640u, 0x3D6FB8u, dist, half > 0 ? half : 1);
            put_px(s, x + i, y, c);
        }
    }

    inline void draw_menu_item(const Surface& s, const MenuLayout& L, int idx, bool selected) {
        int32_t by = L.by0 + idx * (L.bh + L.bgap);

        // Repaint underlying card strip around rounded corners first so toggling states leaves zero artifacts
        for (int32_t ry = 0; ry < L.bh; ry++) {
            fill_span(s, L.bx, L.bx + L.bw, by + ry, card_body_color_at(by + ry, L.cy, L.ch));
        }

        if (selected) {
            draw_rounded_box(s, L.bx, by, L.bw, L.bh, 6, 0x297CFFu, 0x1450BEu, 0x66B5FFu, true);
            fill_rect(s, L.bx + 10, by + 9, 3, 20, 0x8CE6FFu);
            draw_rounded_box(s, L.bx + 20, by + 8, 22, 22, 4, 0x154AA8u, 0x0F3988u, 0x7BC4FFu, false);
        } else {
            draw_rounded_box(s, L.bx, by, L.bw, L.bh, 6, 0x162238u, 0x121B2Eu, 0x243656u, false);
            draw_rounded_box(s, L.bx + 20, by + 8, 22, 22, 4, 0x1C2B46u, 0x162238u, 0x2D436Au, false);
        }

        char num[2] = { (char)('1' + idx), '\0' };
        draw_text(s, L.bx + 27, by + 11, num, selected ? 0xFFFFFFu : 0x8AA4CAu);
        draw_text(s, L.bx + 52, by + 11, item_title(idx), selected ? 0xFFFFFFu : 0xC8D6ECu);
        if (selected) {
            draw_text(s, L.bx + L.bw - 22, by + 11, ">", 0xCBE6FFu);
        }
    }

    inline void draw_desc_line(const Surface& s, const MenuLayout& L, int sel) {
        for (int32_t ry = 0; ry < 18; ry++) {
            fill_span(s, L.cx + 16, L.cx + L.cw - 16, L.desc_y + ry,
                      card_body_color_at(L.desc_y + ry, L.cy, L.ch));
        }
        draw_text_centered(s, L.cx, L.cw, L.desc_y, item_desc(sel), 0x8CC2FFu);
    }

    inline void draw_full_menu(const Surface& s, const MenuLayout& L, const BmpImage* logo,
                               bool is_uefi, const char* version_str, int sel) {
        draw_backdrop(s);

        // Outer drop shadow layers
        for (int sh = 3; sh >= 1; sh--) {
            int32_t sx = L.cx - sh * 2 + 2;
            int32_t sy = L.cy - sh + 4;
            int32_t sw = L.cw + sh * 4;
            int32_t sh_h = L.ch + sh * 3;
            for (int32_t ry = 0; ry < sh_h; ry++) {
                if (ry >= 4 && ry < L.ch - 2 && sh == 1) continue;
                int32_t ed = (ry < 12) ? ry : ((sh_h - 1 - ry < 12) ? (sh_h - 1 - ry) : 12);
                int32_t in = corner_inset(ed, 12);
                fill_span(s, sx + in, sx + sw - in, sy + ry, 0x04070Eu);
            }
        }

        // Main rounded window card (titlebar + body gradient + double border)
        const int32_t rad = 10;
        for (int32_t ry = 0; ry < L.ch; ry++) {
            int32_t ed = (ry < rad) ? ry : ((L.ch - 1 - ry < rad) ? (L.ch - 1 - ry) : rad);
            int32_t in = corner_inset(ed, rad);
            int32_t x0 = L.cx + in;
            int32_t x1 = L.cx + L.cw - in;
            uint32_t fill_c = card_body_color_at(L.cy + ry, L.cy, L.ch);

            if (ry == 0 || ry == L.ch - 1) {
                fill_span(s, x0, x1, L.cy + ry, 0x354E7Au);
            } else if (ry == 1) {
                fill_span(s, x0, x1, L.cy + ry, 0x4A699Eu);
            } else if (ry == 36) {
                fill_span(s, x0, x1, L.cy + ry, 0x2A3D62u);
            } else {
                put_px(s, x0, L.cy + ry, 0x354E7Au);
                fill_span(s, x0 + 1, x1 - 1, L.cy + ry, fill_c);
                put_px(s, x1 - 1, L.cy + ry, 0x354E7Au);
            }
        }

        // Window titlebar text + firmware mode badge
        draw_text(s, L.cx + 16, L.cy + 10, "ComputiOS Boot Manager", 0xDCE7F7u);
        const char* fw = is_uefi ? "UEFI" : "BIOS";
        int32_t fw_w = 54;
        draw_rounded_box(s, L.cx + L.cw - fw_w - 14, L.cy + 7, fw_w, 22, 5, 0x1A2B4Au, 0x132038u, 0x3D5E94u, false);
        draw_text_centered(s, L.cx + L.cw - fw_w - 14, fw_w, L.cy + 10, fw, 0x7CC4FFu);

        // Centered ComputiOS Logo + Smoothed 2x Title + Version Subtitle
        draw_logo(s, logo, L.cx + (L.cw - 80) / 2, L.cy + 48, 80, true, L.cy, L.ch);
        draw_title_2x_centered(s, L.cx, L.cw, L.cy + 136, L.cy, L.ch, "ComputiOS", 0xFFFFFFu);
        draw_text_centered(s, L.cx, L.cw, L.cy + 173, version_str, 0x90A8CCu);

        draw_divider(s, L.cx + 36, L.cy + 198, L.cw - 72);

        for (int i = 0; i < 5; i++) {
            draw_menu_item(s, L, i, i == sel);
        }

        draw_divider(s, L.cx + 36, L.cy + 438, L.cw - 72);
        draw_desc_line(s, L, sel);
        draw_text_centered(s, L.cx, L.cw, L.cy + 480,
                           "Up/Down: Select   |   Enter: Boot   |   1-5: Quick Select", 0x6A82A6u);
    }

    inline void show_memtest_modal(const Surface& s, const MenuLayout& L, const Callbacks& cb) {
        int32_t mw = L.cw - 80;
        int32_t mh = 176;
        int32_t mx = L.cx + 40;
        int32_t my = L.cy + (L.ch - mh) / 2;

        draw_rounded_box(s, mx + 4, my + 5, mw, mh, 8, 0x050810u, 0x050810u, 0x050810u, false);
        draw_rounded_box(s, mx, my, mw, mh, 8, 0x1A2742u, 0x10182Au, 0x4E78B8u, false);
        draw_text_centered(s, mx, mw, my + 20, "System Memory Diagnostic", 0xFFFFFFu);
        draw_divider(s, mx + 28, my + 46, mw - 56);
        draw_text_centered(s, mx, mw, my + 64, "Standalone RAM diagnostics are not included", 0xB8CAE4u);
        draw_text_centered(s, mx, mw, my + 84, "in this build of ComputiOS yet.", 0xB8CAE4u);

        int32_t btn_w = 210;
        int32_t btn_x = mx + (mw - btn_w) / 2;
        draw_rounded_box(s, btn_x, my + 122, btn_w, 34, 6, 0x297CFFu, 0x1450BEu, 0x66B5FFu, true);
        draw_text_centered(s, btn_x, btn_w, my + 131, "Return to Boot Menu", 0xFFFFFFu);

        for (;;) {
            Key k = cb.poll_key(cb.ctx);
            if (k != KEY_NONE) break;
            cb.wait_10ms(cb.ctx);
        }
    }

    inline uint32_t run(const boot::BootInfo* bi, bool is_uefi, const uint8_t* logo_data, uint32_t logo_size,
                        const Callbacks& cb, const char* version_str = "Version 0.5.0 (x86_64)") {
        if (!bi || bi->phys_base == 0 || bi->width < 640 || bi->height < 480) {
            return 0;
        }

        Surface s{};
        s.base = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(bi->phys_base));
        s.width = (int32_t)bi->width;
        s.height = (int32_t)bi->height;
        s.pitch = bi->pitch;
        s.format = bi->format;

        BmpImage bmp{};
        const BmpImage* logo = parse_bmp(logo_data, logo_size, &bmp) ? &bmp : nullptr;

        // Drain stale keystrokes
        while (cb.poll_key(cb.ctx) != KEY_NONE) {}

        // 1-second pre-boot ESC window on black splash
        draw_preboot_splash(s, logo, "", true);

        bool enter_menu = false;
        for (int i = 0; i < 100; i++) {
            for (;;) {
                Key k = cb.poll_key(cb.ctx);
                if (k == KEY_NONE) break;
                if (k == KEY_ESC) {
                    enter_menu = true;
                    break;
                }
            }
            if (enter_menu) break;
            cb.wait_10ms(cb.ctx);
        }

        if (!enter_menu) {
            update_preboot_caption(s, "Starting ComputiOS...");
            return 0;
        }

        MenuLayout L = compute_layout(s);
        int sel = 0;
        draw_full_menu(s, L, logo, is_uefi, version_str, sel);

        for (;;) {
            Key k = cb.poll_key(cb.ctx);
            if (k == KEY_NONE) {
                cb.wait_10ms(cb.ctx);
                continue;
            }

            if (k == KEY_UP) {
                int prev = sel;
                sel = (sel == 0) ? 4 : (sel - 1);
                draw_menu_item(s, L, prev, false);
                draw_menu_item(s, L, sel, true);
                draw_desc_line(s, L, sel);
                continue;
            }
            if (k == KEY_DOWN) {
                int prev = sel;
                sel = (sel == 4) ? 0 : (sel + 1);
                draw_menu_item(s, L, prev, false);
                draw_menu_item(s, L, sel, true);
                draw_desc_line(s, L, sel);
                continue;
            }

            bool chosen = (k == KEY_ENTER);
            if (k >= KEY_1 && k <= KEY_5) {
                int target = (int)(k - KEY_1);
                if (target != sel) {
                    int prev = sel;
                    sel = target;
                    draw_menu_item(s, L, prev, false);
                    draw_menu_item(s, L, sel, true);
                    draw_desc_line(s, L, sel);
                }
                chosen = true;
            }

            if (!chosen) continue;

            if (sel == 0) {
                draw_preboot_splash(s, logo, "Starting ComputiOS...", false);
                return 0;
            }
            if (sel == 1) {
                draw_preboot_splash(s, logo, "Starting ComputiOS (Safe Mode)...", false);
                return boot::BOOT_FLAG_SAFE_MODE;
            }
            if (sel == 2) {
                draw_preboot_splash(s, logo, "Starting ComputiOS (Verbose)...", false);
                return boot::BOOT_FLAG_VERBOSE;
            }
            if (sel == 3) {
                show_memtest_modal(s, L, cb);
                draw_full_menu(s, L, logo, is_uefi, version_str, sel);
                continue;
            }
            if (sel == 4) {
                cb.reboot(cb.ctx);
            }
        }
    }
}