#include <cpos.h>
#include <stdint.h>
#include <cpos/audio.hpp>

namespace {
    constexpr int32_t TOP_BAR_H = 34;
    constexpr int32_t BOTTOM_BAR_H = 48;
    constexpr int32_t TITLE_H = 32;
    constexpr int32_t MAX_WINDOWS = 16;

    constexpr int32_t MENU_X = 6;
    constexpr int32_t MENU_Y = TOP_BAR_H + 6;
    constexpr int32_t MENU_W = 280;
    constexpr int32_t MENU_H = 346;

    constexpr int32_t LOGO_BTN_X = 6;
    constexpr int32_t LOGO_BTN_Y = 3;
    constexpr int32_t LOGO_BTN_W = 44;
    constexpr int32_t LOGO_BTN_H = 28;

    struct ClientWin {
        bool used;
        uint64_t id;
        uint32_t owner_pid;
        int64_t shm_id;
        int32_t x, y, w, h;
        int32_t saved_x, saved_y, saved_w, saved_h;
        bool minimized;
        uint8_t snap_state; // 0 = normal, 1 = left, 2 = right, 3 = maximized
        uint32_t* pixels;
        char title[32];
    };

    struct DockEntry {
        const char* label;
        const char* launch_path;
        int32_t x;
        int32_t w;
        int count;
        bool any_focused;
        bool any_visible;
        int first_slot;
        int next_cycle_slot;
    };

    struct BlurBuffers {
        uint32_t* a = nullptr;
        uint32_t* b = nullptr;
        uint64_t bytes = 0;
        int32_t max_w = 0;
        int32_t max_h = 0;
    };

    inline int32_t imin(int32_t a, int32_t b) { return a < b ? a : b; }
    inline int32_t imax(int32_t a, int32_t b) { return a > b ? a : b; }
    inline int32_t iclamp(int32_t v, int32_t lo, int32_t hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    bool ends_with_ci(const char* s, const char* suf) {
        int sl = cpos::gui::str_len(s), fl = cpos::gui::str_len(suf);
        if (sl < fl) return false;
        for (int i = 0; i < fl; i++) {
            char a = s[sl - fl + i], b = suf[i];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) return false;
        }
        return true;
    }

    void launch_handoff(const char* handoff_file, const char* target, const char* app_elf) {
        int64_t fd = cpos::sys::open(handoff_file,
            cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd >= 0) {
            cpos::sys::write(static_cast<uint64_t>(fd), target,
                static_cast<uint64_t>(cpos::gui::str_len(target)));
            cpos::sys::close(static_cast<uint64_t>(fd));
        }
        cpos::sys::spawn(app_elf);
    }

    inline uint32_t pack_rgb(int32_t r, int32_t g, int32_t b) {
        return ((uint32_t)iclamp(r, 0, 255) << 16) |
               ((uint32_t)iclamp(g, 0, 255) << 8)  |
               (uint32_t)iclamp(b, 0, 255);
    }

    inline uint32_t mix_rgb(uint32_t dst, uint32_t src, uint32_t a) {
        if (a == 0) return dst;
        if (a >= 255) return src & 0x00FFFFFFu;
        uint32_t inv = 255u - a;
        uint32_t r = (((src >> 16) & 0xFFu) * a + ((dst >> 16) & 0xFFu) * inv + 127u) / 255u;
        uint32_t g = (((src >> 8)  & 0xFFu) * a + ((dst >> 8)  & 0xFFu) * inv + 127u) / 255u;
        uint32_t b = (( src        & 0xFFu) * a + ( dst        & 0xFFu) * inv + 127u) / 255u;
        return (r << 16) | (g << 8) | b;
    }

    inline uint32_t add_white(uint32_t col, uint32_t a) {
        return mix_rgb(col, 0xFFFFFFu, a);
    }

    inline uint32_t sub_black(uint32_t col, uint32_t a) {
        return mix_rgb(col, 0x000000u, a);
    }

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    bool rects_overlap(int32_t ax0, int32_t ay0, int32_t ax1, int32_t ay1,
                       int32_t bx0, int32_t by0, int32_t bx1, int32_t by1) {
        return ax0 < bx1 && ax1 > bx0 && ay0 < by1 && ay1 > by0;
    }

    void get_clip_bounds(const cpos::gui::Surface& cv,
                         int32_t& cx0, int32_t& cy0, int32_t& cx1, int32_t& cy1) {
        cx0 = imax(0, cv.clip_x0);
        cy0 = imax(0, cv.clip_y0);
        cx1 = (cv.clip_x1 > 0 && cv.clip_x1 < cv.w) ? cv.clip_x1 : cv.w;
        cy1 = (cv.clip_y1 > 0 && cv.clip_y1 < cv.h) ? cv.clip_y1 : cv.h;
    }

    // Returns 0 = outside rounded rect, 1 = outer border, 2 = inner specular rim, 3 = interior
    int rounded_pixel_zone(int32_t lx, int32_t ly, int32_t w, int32_t h,
                           int32_t r, bool round_top, bool round_bot) {
        if (r > 0) {
            bool in_top = round_top && (ly < r);
            bool in_bot = round_bot && (ly >= h - r);
            bool in_left = (lx < r);
            bool in_right = (lx >= w - r);
            if ((in_top || in_bot) && (in_left || in_right)) {
                int32_t cx = in_left ? (2 * r - 1) : (2 * (w - r) - 1);
                int32_t cy = in_top  ? (2 * r - 1) : (2 * (h - r) - 1);
                int32_t dx = (2 * lx) - cx;
                int32_t dy = (2 * ly) - cy;
                int32_t d2 = dx * dx + dy * dy;
                int32_t ro = 2 * r;
                if (d2 > ro * ro) return 0;
                int32_t rb = 2 * r - 2;
                if (d2 > rb * rb) return 1;
                int32_t ri = 2 * r - 4;
                if (d2 > ri * ri) return 2;
                return 3;
            }
        }
        if (lx == 0 || ly == 0 || lx == w - 1 || ly == h - 1) return 1;
        if (lx == 1 || ly == 1 || lx == w - 2 || ly == h - 2) return 2;
        return 3;
    }

    bool alloc_blur_buffers(BlurBuffers& bb, int32_t w, int32_t h) {
        int32_t bw = (w / 2) + 4;
        int32_t bh = (h / 2) + 4;
        uint64_t bytes = (uint64_t)bw * (uint64_t)bh * 4ULL;
        auto* a = static_cast<uint32_t*>(cpos::sys::mmap(bytes));
        auto* b = static_cast<uint32_t*>(cpos::sys::mmap(bytes));
        if (!a || !b) {
            if (a) cpos::sys::munmap(a, bytes);
            if (b) cpos::sys::munmap(b, bytes);
            return false;
        }
        if (bb.a) cpos::sys::munmap(bb.a, bb.bytes);
        if (bb.b) cpos::sys::munmap(bb.b, bb.bytes);
        bb.a = a;
        bb.b = b;
        bb.bytes = bytes;
        bb.max_w = bw;
        bb.max_h = bh;
        return true;
    }

    // Fast half-res 2-pass Gaussian-like frosted glass + 2006 Vista Aero / Liquid Glass chrome
    void draw_aero_glass(cpos::gui::Surface& cv, BlurBuffers& bb,
                         int32_t x, int32_t y, int32_t w, int32_t h,
                         uint32_t tint_col, uint8_t tint_alpha,
                         int32_t radius, bool round_top, bool round_bot,
                         bool glossy_split, bool diagonal_sheen, bool has_border) {
        if (w <= 0 || h <= 0) return;

        int32_t cx0, cy0, cx1, cy1;
        get_clip_bounds(cv, cx0, cy0, cx1, cy1);

        int32_t rx0 = imax(x, cx0);
        int32_t ry0 = imax(y, cy0);
        int32_t rx1 = imin(x + w, cx1);
        int32_t ry1 = imin(y + h, cy1);
        int32_t rw = rx1 - rx0;
        int32_t rh = ry1 - ry0;
        if (rw <= 0 || rh <= 0) return;

        bool can_blur = (bb.a != nullptr && bb.b != nullptr);
        int32_t bw = (rw + 1) / 2;
        int32_t bh = (rh + 1) / 2;
        if (bw <= 0 || bh <= 0 || bw > bb.max_w || bh > bb.max_h) can_blur = false;

        if (can_blur) {
            // 1. Downsample 2x into bb.a
            for (int32_t by = 0; by < bh; by++) {
                int32_t sy0 = ry0 + by * 2;
                int32_t sy1 = imin(sy0 + 1, ry1 - 1);
                const uint32_t* row0 = cv.pixels + (uint64_t)sy0 * cv.stride;
                const uint32_t* row1 = cv.pixels + (uint64_t)sy1 * cv.stride;
                uint32_t* dst = bb.a + (uint64_t)by * bw;
                for (int32_t bx = 0; bx < bw; bx++) {
                    int32_t sx0 = rx0 + bx * 2;
                    int32_t sx1 = imin(sx0 + 1, rx1 - 1);
                    uint32_t p0 = row0[sx0], p1 = row0[sx1];
                    uint32_t p2 = row1[sx0], p3 = row1[sx1];
                    uint32_t r = (((p0 >> 16) & 0xFFu) + ((p1 >> 16) & 0xFFu) +
                                  ((p2 >> 16) & 0xFFu) + ((p3 >> 16) & 0xFFu) + 2u) >> 2;
                    uint32_t g = (((p0 >> 8)  & 0xFFu) + ((p1 >> 8)  & 0xFFu) +
                                  ((p2 >> 8)  & 0xFFu) + ((p3 >> 8)  & 0xFFu) + 2u) >> 2;
                    uint32_t b = (( p0        & 0xFFu) + ( p1        & 0xFFu) +
                                  ( p2        & 0xFFu) + ( p3        & 0xFFu) + 2u) >> 2;
                    dst[bx] = (r << 16) | (g << 8) | b;
                }
            }

            // 2. Two separable box-blur passes (radius 3 in half-res -> smooth ~12px frost)
            constexpr int32_t RAD = 3;
            constexpr uint32_t DIV = (uint32_t)(RAD * 2 + 1);
            for (int pass = 0; pass < 2; pass++) {
                // Horizontal: bb.a -> bb.b
                for (int32_t by = 0; by < bh; by++) {
                    const uint32_t* src = bb.a + (uint64_t)by * bw;
                    uint32_t* dst = bb.b + (uint64_t)by * bw;
                    for (int32_t bx = 0; bx < bw; bx++) {
                        uint32_t sr = 0, sg = 0, sb = 0;
                        for (int32_t k = -RAD; k <= RAD; k++) {
                            uint32_t p = src[iclamp(bx + k, 0, bw - 1)];
                            sr += (p >> 16) & 0xFFu;
                            sg += (p >> 8)  & 0xFFu;
                            sb +=  p        & 0xFFu;
                        }
                        dst[bx] = ((sr / DIV) << 16) | ((sg / DIV) << 8) | (sb / DIV);
                    }
                }
                // Vertical: bb.b -> bb.a
                for (int32_t by = 0; by < bh; by++) {
                    uint32_t* dst = bb.a + (uint64_t)by * bw;
                    for (int32_t bx = 0; bx < bw; bx++) {
                        uint32_t sr = 0, sg = 0, sb = 0;
                        for (int32_t k = -RAD; k <= RAD; k++) {
                            uint32_t p = bb.b[(uint64_t)iclamp(by + k, 0, bh - 1) * bw + bx];
                            sr += (p >> 16) & 0xFFu;
                            sg += (p >> 8)  & 0xFFu;
                            sb +=  p        & 0xFFu;
                        }
                        dst[bx] = ((sr / DIV) << 16) | ((sg / DIV) << 8) | (sb / DIV);
                    }
                }
            }
        }

        // 3. Composite blurred backdrop + Aero glass shading + specular rim
        int32_t half_h = h / 2;
        if (half_h < 1) half_h = 1;

        for (int32_t py = ry0; py < ry1; py++) {
            int32_t ly = py - y;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;

            int32_t by0 = imin((py - ry0) >> 1, bh - 1);
            int32_t by1 = imin(by0 + 1, bh - 1);
            uint32_t fy = ((py - ry0) & 1) ? 128u : 0u;
            const uint32_t* brow0 = can_blur ? (bb.a + (uint64_t)by0 * bw) : nullptr;
            const uint32_t* brow1 = can_blur ? (bb.a + (uint64_t)by1 * bw) : nullptr;

            // Precompute vertical gloss factor for this scanline
            uint32_t top_gloss = 0;
            uint32_t bot_shade = 0;
            if (glossy_split) {
                if (ly < half_h) {
                    top_gloss = 56u - (uint32_t)((ly * 38) / half_h);
                } else {
                    bot_shade = 30u;
                    int32_t rem = h - 1 - ly;
                    if (rem < 6) top_gloss = (uint32_t)((6 - rem) * 4);
                }
            } else {
                top_gloss = (ly < h / 3) ? (uint32_t)(28 - (ly * 28) / imax(1, h / 3)) : 0u;
            }

            for (int32_t px = rx0; px < rx1; px++) {
                int32_t lx = px - x;
                int zone = rounded_pixel_zone(lx, ly, w, h, radius, round_top, round_bot);
                if (zone == 0) continue;

                uint32_t bg = drow[px];
                if (can_blur) {
                    int32_t bx0 = imin((px - rx0) >> 1, bw - 1);
                    int32_t bx1 = imin(bx0 + 1, bw - 1);
                    uint32_t fx = ((px - rx0) & 1) ? 128u : 0u;
                    uint32_t t0 = mix_rgb(brow0[bx0], brow0[bx1], fx);
                    uint32_t t1 = mix_rgb(brow1[bx0], brow1[bx1], fx);
                    bg = mix_rgb(t0, t1, fy);
                }

                uint32_t col = mix_rgb(bg, tint_col, tint_alpha);

                if (bot_shade) col = sub_black(col, bot_shade);
                if (top_gloss) col = add_white(col, top_gloss);

                // Subtle Vista diagonal glass reflection streak (like the website sidebar)
                if (diagonal_sheen) {
                    int32_t diag = lx * 2 + ly;
                    int32_t streak_edge = (w * 2 + h) * 38 / 100;
                    if (diag < streak_edge) {
                        uint32_t sa = (uint32_t)(22 - (diag * 14) / imax(1, streak_edge));
                        col = add_white(col, sa);
                    }
                }

                if (has_border) {
                    if (zone == 1) {
                        col = sub_black(col, 145u);
                    } else if (zone == 2) {
                        uint32_t rim_a = (ly <= 2) ? 125u : ((ly >= h - 3) ? 35u : 65u);
                        col = add_white(col, rim_a);
                    }
                }

                drow[px] = col;
            }
        }
    }

    // Glossy 2006 Aero / Aqua pill button (matches .aero-btn & .aero-btn-primary on the website)
    void draw_aero_pill(cpos::gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                        uint32_t top_col, uint32_t mid_col, uint32_t bot_col,
                        uint32_t border_col, uint8_t alpha, int32_t radius = 5) {
        if (w <= 0 || h <= 0) return;
        int32_t cx0, cy0, cx1, cy1;
        get_clip_bounds(cv, cx0, cy0, cx1, cy1);
        int32_t rx0 = imax(x, cx0), ry0 = imax(y, cy0);
        int32_t rx1 = imin(x + w, cx1), ry1 = imin(y + h, cy1);
        if (rx0 >= rx1 || ry0 >= ry1) return;

        int32_t half_h = imax(1, h / 2);
        for (int32_t py = ry0; py < ry1; py++) {
            int32_t ly = py - y;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;
            uint32_t base;
            if (ly < half_h) {
                uint8_t t = (uint8_t)((ly * 255) / half_h);
                base = mix_rgb(top_col, mid_col, t);
            } else {
                uint8_t t = (uint8_t)(((ly - half_h) * 255) / imax(1, h - half_h));
                base = mix_rgb(bot_col, mid_col, t / 2);
            }

            for (int32_t px = rx0; px < rx1; px++) {
                int32_t lx = px - x;
                int zone = rounded_pixel_zone(lx, ly, w, h, radius, true, true);
                if (zone == 0) continue;
                uint32_t col = mix_rgb(drow[px], base, alpha);
                if (zone == 1) {
                    col = mix_rgb(col, border_col, 190u);
                } else if (zone == 2) {
                    col = add_white(col, (ly <= 2) ? 135u : 45u);
                }
                drow[px] = col;
            }
        }
    }

    // Soft layered drop shadow for floating Aero windows & menus
    void draw_soft_shadow(cpos::gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                          bool strong) {
        cpos::ui::fill_alpha(cv, x + 2, y + 4, w + 4, h + 4, 0x000000, strong ? 40 : 22);
        cpos::ui::fill_alpha(cv, x + 4, y + 6, w,     h,     0x000000, strong ? 58 : 34);
        cpos::ui::fill_alpha(cv, x + 6, y + 8, w - 4, h - 4, 0x000000, strong ? 64 : 38);
    }

    // Crisp shadowed label for legibility over bright glass or sky
    void draw_shadow_label(cpos::gui::Surface& cv, cpos::TrueTypeFont* font,
                           int32_t x, int32_t y, const char* text,
                           uint32_t fg, float px_size = 15.0f, int32_t fallback_scale = 2) {
        cpos::ui::draw_label(cv, font, x, y + 1, text, 0x060C14, px_size, fallback_scale);
        cpos::ui::draw_label(cv, font, x, y,     text, fg,       px_size, fallback_scale);
    }

    // Clip-aware ARGB (0xAARRGGBB) sprite blitter for BMP icons
    void blit_argb(cpos::gui::Surface& cv, const uint32_t* pixels,
                   int32_t sw, int32_t sh, int32_t dx, int32_t dy) {
        if (!pixels || sw <= 0 || sh <= 0) return;
        int32_t cx0, cy0, cx1, cy1;
        get_clip_bounds(cv, cx0, cy0, cx1, cy1);

        int32_t sy0 = imax(0, cy0 - dy);
        int32_t sy1 = imin(sh, cy1 - dy);
        int32_t sx0 = imax(0, cx0 - dx);
        int32_t sx1 = imin(sw, cx1 - dx);
        if (sx0 >= sx1 || sy0 >= sy1) return;

        for (int32_t sy = sy0; sy < sy1; sy++) {
            uint32_t* drow = cv.pixels + (uint64_t)(dy + sy) * cv.stride;
            const uint32_t* srow = pixels + (uint64_t)sy * sw;
            for (int32_t sx = sx0; sx < sx1; sx++) {
                uint32_t src = srow[sx];
                uint32_t a = src >> 24;
                if (a == 0) continue;
                int32_t px = dx + sx;
                if (a == 255) {
                    drow[px] = src & 0x00FFFFFFu;
                } else {
                    drow[px] = mix_rgb(drow[px], src & 0x00FFFFFFu, a);
                }
            }
        }
    }

    // Procedural fallback 24x24 glossy blue C-orb if cpos-24.bmp isn't found on disk yet
    void draw_fallback_logo(cpos::gui::Surface& cv, int32_t dx, int32_t dy) {
        int32_t cx0, cy0, cx1, cy1;
        get_clip_bounds(cv, cx0, cy0, cx1, cy1);
        constexpr int32_t S = 24;
        for (int32_t ly = 0; ly < S; ly++) {
            int32_t py = dy + ly;
            if (py < cy0 || py >= cy1) continue;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;
            for (int32_t lx = 0; lx < S; lx++) {
                int32_t px = dx + lx;
                if (px < cx0 || px >= cx1) continue;
                int32_t ox = 2 * lx + 1 - S; // -23..23
                int32_t oy = 2 * ly + 1 - S;
                int32_t d2 = ox * ox + oy * oy;
                if (d2 > 22 * 22) continue;

                // Blue sphere with bright cyan bottom glow matching your Paint.NET icon
                int32_t gx = ox;
                int32_t gy = oy - 12;
                int32_t glow_d2 = gx * gx + gy * gy;
                uint32_t col = mix_rgb(0x166CE0, 0x0B387C, (uint32_t)iclamp((d2 * 220) / (22 * 22), 0, 220));
                if (glow_d2 < 20 * 20) {
                    uint32_t ga = (uint32_t)(((20 * 20 - glow_d2) * 215) / (20 * 20));
                    col = mix_rgb(col, 0x62F4FF, ga);
                }
                // Bold white 'C' ring
                bool in_c_ring = (d2 >= 7 * 7 && d2 <= 14 * 14);
                bool in_c_gap  = (ox > 3 && oy >= -5 && oy <= 5);
                if (in_c_ring && !in_c_gap) {
                    col = 0xFFFFFFu;
                }
                // Soft edge antialiasing
                uint32_t edge_a = (d2 > 20 * 20) ? 140u : 255u;
                drow[px] = mix_rgb(drow[px], col, edge_a);
            }
        }
    }

    bool starts_with(const char* s, const char* pre) {
        if (!s || !pre) return false;
        for (int i = 0; pre[i]; i++) {
            if (s[i] != pre[i]) return false;
        }
        return true;
    }

    bool parse_hex6(const char* s, uint32_t& out) {
        if (!s) return false;
        uint32_t v = 0;
        for (int i = 0; i < 6; i++) {
            char c = s[i];
            uint32_t d;
            if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
            else return false;
            v = (v << 4) | d;
        }
        out = v;
        return true;
    }

    void build_wallpaper(uint32_t* wall_buf, int32_t w, int32_t h, int32_t stride,
                         cpos::ui::ThemeMode mode, const cpos::ui::Palette& pal,
                         const char* wall_id, const cpos::ui::Bitmap& wall_bmp) {
        if (wall_bmp.valid()) {
            int64_t scale_x = ((int64_t)wall_bmp.width  << 16) / imax(1, w);
            int64_t scale_y = ((int64_t)wall_bmp.height << 16) / imax(1, h);
            int64_t step = (scale_x < scale_y) ? scale_x : scale_y;
            int64_t src_w_used = (step * w) >> 16;
            int64_t src_h_used = (step * h) >> 16;
            int64_t off_x = ((int64_t)wall_bmp.width  - src_w_used) / 2;
            int64_t off_y = ((int64_t)wall_bmp.height - src_h_used) / 2;

            for (int32_t y = 0; y < h; y++) {
                int32_t sy = iclamp((int32_t)(off_y + ((step * y) >> 16)), 0, wall_bmp.height - 1);
                const uint32_t* srow = wall_bmp.pixels + (uint64_t)sy * wall_bmp.width;
                uint32_t* drow = wall_buf + (uint64_t)y * stride;
                for (int32_t x = 0; x < w; x++) {
                    int32_t sx = iclamp((int32_t)(off_x + ((step * x) >> 16)), 0, wall_bmp.width - 1);
                    drow[x] = srow[sx] & 0x00FFFFFFu;
                }
            }
            return;
        }

        if (wall_id && starts_with(wall_id, "solid:")) {
            uint32_t col = 0x0E1A2Au;
            parse_hex6(wall_id + 6, col);
            for (int32_t y = 0; y < h; y++) {
                uint32_t* row = wall_buf + (uint64_t)y * stride;
                for (int32_t x = 0; x < w; x++) row[x] = col;
            }
            return;
        }

        if (wall_id && starts_with(wall_id, "grad:")) {
            uint32_t c0 = 0x2563EBu, c1 = 0x0A1931u;
            if (parse_hex6(wall_id + 5, c0) && wall_id[11] == ':') {
                parse_hex6(wall_id + 12, c1);
            }
            int32_t diag_max = imax(1, w + h);
            for (int32_t y = 0; y < h; y++) {
                uint32_t* row = wall_buf + (uint64_t)y * stride;
                for (int32_t x = 0; x < w; x++) {
                    uint32_t t = (uint32_t)(((x / 2 + y) * 255) / imax(1, w / 2 + h));
                    uint32_t col = mix_rgb(c0, c1, t > 255u ? 255u : t);
                    int32_t sheen = (x + y) - (diag_max * 35 / 100);
                    if (sheen < 0) sheen = -sheen;
                    int32_t span = imax(1, diag_max / 3);
                    if (sheen < span) {
                        uint32_t a = (uint32_t)(((span - sheen) * 32) / span);
                        col = add_white(col, a);
                    }
                    row[x] = col;
                }
            }
            return;
        }

        bool light = (mode == cpos::ui::ThemeMode::Light);

        // Preset: Aurora Glass (Vista-inspired teal/emerald/indigo glow)
        if (wall_id && cpos::gui::str_eq(wall_id, "preset:aurora")) {
            uint32_t c_top = light ? 0x1A6B8Au : 0x061322u;
            uint32_t c_mid = light ? 0x3CB8A8u : 0x0D3D4Eu;
            uint32_t c_bot = light ? 0x1E4E7Au : 0x040B14u;
            uint32_t glow1 = light ? 0xA4FFF0u : 0x2CE6B8u;
            uint32_t glow2 = light ? 0x80C8FFu : 0x2E7CF5u;

            for (int32_t y = 0; y < h; y++) {
                uint32_t* row = wall_buf + (uint64_t)y * stride;
                int32_t ty = (y * 255) / imax(1, h);
                uint32_t base = (ty < 128) ? mix_rgb(c_top, c_mid, (uint32_t)(ty * 2))
                                           : mix_rgb(c_mid, c_bot, (uint32_t)((ty - 128) * 2));
                for (int32_t x = 0; x < w; x++) {
                    int32_t band1 = (h * 42) / 100 + ((x * 22) / imax(1, w)) - ((x * x) / imax(1, w * 4));
                    int32_t d1 = y - band1;
                    if (d1 < 0) d1 = -d1;
                    uint32_t col = base;
                    int32_t span1 = imax(1, h / 3);
                    if (d1 < span1) {
                        uint32_t a = (uint32_t)(((span1 - d1) * 140) / span1);
                        col = mix_rgb(col, glow1, (a * a) / 255u);
                    }
                    int32_t band2 = (h * 64) / 100 - ((x * 28) / imax(1, w));
                    int32_t d2 = y - band2;
                    if (d2 < 0) d2 = -d2;
                    int32_t span2 = imax(1, h / 3);
                    if (d2 < span2) {
                        uint32_t a = (uint32_t)(((span2 - d2) * 125) / span2);
                        col = mix_rgb(col, glow2, (a * a) / 255u);
                    }
                    row[x] = col;
                }
            }
            return;
        }

        // Preset: Midnight Accent (clean diagonal slate harmonized with active accent)
        if (wall_id && cpos::gui::str_eq(wall_id, "preset:midnight")) {
            uint32_t c0 = light ? mix_rgb(0xE8F1FAu, pal.accent_primary, 55u)
                                : mix_rgb(0x0B1420u, pal.accent_primary, 75u);
            uint32_t c1 = light ? mix_rgb(0xB8D0E8u, pal.accent_primary, 95u)
                                : mix_rgb(0x060A10u, pal.accent_primary, 30u);
            uint32_t hi = mix_rgb(pal.accent_primary, 0xFFFFFFu, 110u);
            int32_t diag_max = imax(1, w + h);
            for (int32_t y = 0; y < h; y++) {
                uint32_t* row = wall_buf + (uint64_t)y * stride;
                for (int32_t x = 0; x < w; x++) {
                    uint32_t t = (uint32_t)(((x + y) * 255) / diag_max);
                    uint32_t col = mix_rgb(c0, c1, t);
                    int32_t sheen = (x * 2 + y) - (w * 7 / 10);
                    if (sheen < 0) sheen = -sheen;
                    int32_t sspan = imax(1, w / 2);
                    if (sheen < sspan) {
                        uint32_t a = (uint32_t)(((sspan - sheen) * (light ? 75 : 55)) / sspan);
                        col = mix_rgb(col, hi, a);
                    }
                    row[x] = col;
                }
            }
            return;
        }

        // Preset: Dusk Horizon (warm amber/violet sunset gradient)
        if (wall_id && cpos::gui::str_eq(wall_id, "preset:sunset")) {
            uint32_t c_top = light ? 0x4A6FA5u : 0x1C1838u;
            uint32_t c_mid = light ? 0xD47A7Au : 0x7A3252u;
            uint32_t c_hor = light ? 0xFFD498u : 0xE68A4Au;
            uint32_t c_bot = light ? 0x3A3852u : 0x100E1Au;
            int32_t hy = (h * 62) / 100;
            for (int32_t y = 0; y < h; y++) {
                uint32_t* row = wall_buf + (uint64_t)y * stride;
                uint32_t col;
                if (y < hy) {
                    int32_t t = (y * 255) / imax(1, hy);
                    col = (t < 140) ? mix_rgb(c_top, c_mid, (uint32_t)((t * 255) / 140))
                                    : mix_rgb(c_mid, c_hor, (uint32_t)(((t - 140) * 255) / 115));
                } else {
                    int32_t t = ((y - hy) * 255) / imax(1, h - hy);
                    col = mix_rgb(mix_rgb(c_hor, c_bot, 110u), c_bot, (uint32_t)t);
                }
                for (int32_t x = 0; x < w; x++) row[x] = col;
            }
            return;
        }

        // Default procedural Twilight Lake scene (preset:twilight or BMP fallback)
        int32_t horizon_y = (h * 52) / 100;
        int32_t sun_x = (w * 49) / 100;
        int32_t sun_y = horizon_y - (h * 3) / 100;

        uint32_t sky_top   = light ? 0x5B92CA : 0x3D5570;
        uint32_t sky_mid   = light ? 0xA8C8E6 : 0x7A90A6;
        uint32_t sky_hor   = light ? 0xDCE8F2 : 0xB8C1C9;
        uint32_t sun_col   = light ? 0xFFF2D6 : 0xF5C98B;
        uint32_t tree_col  = light ? 0x1D2D38 : 0x0E161E;
        uint32_t water_top = light ? 0x4E7699 : 0x243445;
        uint32_t water_mid = light ? 0x2C4C6B : 0x131D29;
        uint32_t water_bot = light ? 0x1A3147 : 0x0A1018;

        for (int32_t y = 0; y < h; y++) {
            uint32_t* row = wall_buf + (uint64_t)y * stride;
            uint32_t base_col;
            if (y < horizon_y) {
                int32_t t = (y * 255) / imax(1, horizon_y);
                if (t < 150) {
                    base_col = mix_rgb(sky_top, sky_mid, (uint32_t)((t * 255) / 150));
                } else {
                    base_col = mix_rgb(sky_mid, sky_hor, (uint32_t)(((t - 150) * 255) / 105));
                }
            } else {
                int32_t rel = y - horizon_y;
                int32_t span = imax(1, h - horizon_y);
                int32_t t = (rel * 255) / span;
                if (t < 110) {
                    base_col = mix_rgb(water_top, water_mid, (uint32_t)((t * 255) / 110));
                } else {
                    base_col = mix_rgb(water_mid, water_bot, (uint32_t)(((t - 110) * 255) / 145));
                }
            }

            for (int32_t x = 0; x < w; x++) {
                uint32_t col = base_col;
                int32_t dx = (x - sun_x);
                if (y < horizon_y) {
                    int32_t dy = (y - sun_y) * 2;
                    int32_t r2 = (dx * dx) / 256 + (dy * dy) / 256;
                    int32_t max_r2 = ((w * w) / 9) / 256;
                    if (max_r2 > 1 && r2 < max_r2) {
                        uint32_t ga = (uint32_t)(((max_r2 - r2) * (light ? 85 : 115)) / max_r2);
                        col = mix_rgb(col, sun_col, (ga * ga) / 255u);
                    }
                } else {
                    int32_t wy = y - horizon_y;
                    int32_t spread = 35 + wy / 2;
                    int32_t adx = dx < 0 ? -dx : dx;
                    if (adx < spread && wy < (h - horizon_y) * 2 / 3) {
                        uint32_t x_fall = (uint32_t)(((spread - adx) * 255) / spread);
                        uint32_t y_fall = (uint32_t)(255 - (wy * 255) / imax(1, (h - horizon_y) * 2 / 3));
                        uint32_t ripple = ((y & 3) == 0) ? 185u : 255u;
                        uint32_t ga = (x_fall * y_fall * ripple) / (255u * 255u * 3u);
                        col = mix_rgb(col, sun_col, ga);
                    }
                }

                int32_t hash = ((x * 37) ^ (x >> 2) * 17) & 7;
                int32_t island_boost = (x > (w * 58) / 100) ? (12 + ((x * 13) & 11)) :
                                       (x < (w * 26) / 100) ? (6 + ((x * 7) & 5)) : 4;
                int32_t tree_h = island_boost + (hash / 2);
                if (y >= horizon_y - tree_h && y <= horizon_y + 2) {
                    col = tree_col;
                } else if (y > horizon_y + 2 && y < horizon_y + tree_h + 10) {
                    uint32_t ref_a = (uint32_t)(((horizon_y + tree_h + 10 - y) * 120) / imax(1, tree_h + 8));
                    col = mix_rgb(col, tree_col, ref_a);
                }
                row[x] = col;
            }
        }
    }

    void draw_wallpaper(cpos::gui::Surface& cv, const uint32_t* wall_buf) {
        int32_t x0, y0, x1, y1;
        get_clip_bounds(cv, x0, y0, x1, y1);
        int32_t count = x1 - x0;
        if (count <= 0 || y0 >= y1) return;

        for (int32_t y = y0; y < y1; y++) {
            uint64_t off = (uint64_t)y * cv.stride + x0;
            uint32_t* dst = cv.pixels + off;
            const uint32_t* src = wall_buf + off;
            uint64_t n = (uint64_t)count;
            asm volatile("rep movsl" : "+D"(dst), "+S"(src), "+c"(n) :: "memory");
        }
    }

    int build_dock_entries(const ClientWin wins[], int max_wins,
                           const int z_order[], int z_count,
                           DockEntry* out, int max_out) {
        int n = 0;
        int32_t cur_x = 12;

        auto add_entry = [&](const char* label, const char* launch_path) {
            if (n >= max_out) return;
            DockEntry& e = out[n];
            e.label = label;
            e.launch_path = launch_path;
            e.x = cur_x;
            e.w = 158;
            e.count = 0;
            e.any_focused = false;
            e.any_visible = false;
            e.first_slot = -1;
            e.next_cycle_slot = -1;

            int top_slot = -1;
            for (int zi = z_count - 1; zi >= 0; zi--) {
                int s = z_order[zi];
                if (wins[s].used && !wins[s].minimized) {
                    top_slot = s;
                    break;
                }
            }
            bool found_top = false;

            for (int i = 0; i < max_wins; i++) {
                if (!wins[i].used) continue;
                if (!cpos::gui::str_eq(wins[i].title, label)) continue;
                if (e.first_slot < 0) e.first_slot = i;
                e.count++;
                if (!wins[i].minimized) e.any_visible = true;
                if (i == top_slot) e.any_focused = true;
            }

            for (int zi = z_count - 1; zi >= 0; zi--) {
                int s = z_order[zi];
                if (wins[s].used && cpos::gui::str_eq(wins[s].title, label)) {
                    if (found_top) {
                        e.next_cycle_slot = s;
                        break;
                    }
                    if (s == top_slot) found_top = true;
                }
            }
            if (e.next_cycle_slot < 0) e.next_cycle_slot = e.first_slot;

            cur_x += e.w + 8;
            n++;
        };

        add_entry("File Manager", "1:/cpos/fm.elf");
        add_entry("Terminal", "1:/cpos/system/terminal.elf");
        add_entry("Settings", "1:/cpos/system/settings.elf");

        for (int i = 0; i < max_wins; i++) {
            if (!wins[i].used) continue;
            if (cpos::gui::str_eq(wins[i].title, "File Manager") ||
                cpos::gui::str_eq(wins[i].title, "Terminal") ||
                cpos::gui::str_eq(wins[i].title, "Settings")) {
                continue;
            }
            bool already = false;
            for (int k = 0; k < n; k++) {
                if (cpos::gui::str_eq(out[k].label, wins[i].title)) {
                    already = true;
                    break;
                }
            }
            if (!already) {
                add_entry(wins[i].title, nullptr);
            }
        }

        return n;
    }

    void blit_surface_rounded(cpos::gui::Surface& dst, const uint32_t* src,
                              int32_t dx, int32_t dy, int32_t sw, int32_t sh,
                              int32_t title_h, int32_t radius) {
        int32_t min_x = (dst.clip_x0 > 0) ? dst.clip_x0 : 0;
        int32_t max_x = (dst.clip_x1 > 0 && dst.clip_x1 < dst.w) ? dst.clip_x1 : dst.w;
        int32_t min_y = (dst.clip_y0 > TOP_BAR_H) ? dst.clip_y0 : TOP_BAR_H;
        int32_t max_y = (dst.clip_y1 > 0 && dst.clip_y1 < dst.h - BOTTOM_BAR_H)
                        ? dst.clip_y1 : (dst.h - BOTTOM_BAR_H);

        int32_t sy0 = (dy < min_y) ? (min_y - dy) : 0;
        int32_t sy1 = (dy + sh > max_y) ? (max_y - dy) : sh;
        int32_t sx0 = (dx < min_x) ? (min_x - dx) : 0;
        int32_t sx1 = (dx + sw > max_x) ? (max_x - dx) : sw;
        int32_t count = sx1 - sx0;
        if (count <= 0 || sy0 >= sy1) return;

        int32_t fw = sw + 4;
        int32_t fh = title_h + sh + 2;
        int32_t corner_start_sy = sh - radius;

        for (int32_t sy = sy0; sy < sy1; sy++) {
            uint32_t* drow = dst.pixels + (uint64_t)(dy + sy) * dst.stride + (dx + sx0);
            const uint32_t* srow = src + (uint64_t)sy * sw + sx0;

            if (sy < corner_start_sy) {
                uint64_t n = (uint64_t)count;
                asm volatile("rep movsl" : "+D"(drow), "+S"(srow), "+c"(n) :: "memory");
            } else {
                int32_t ly = title_h + sy;
                for (int32_t i = 0; i < count; i++) {
                    int32_t sx = sx0 + i;
                    if (sx >= radius && sx < sw - radius) {
                        drow[i] = srow[i];
                    } else if (rounded_pixel_zone(sx + 2, ly, fw, fh, radius, true, true) >= 3) {
                        drow[i] = srow[i];
                    }
                }
            }
        }
    }

    // Draws one continuous 2px Aero border (outer dark rim + inner specular highlight)
    // around the full window (titlebar + client area) with matching top & bottom corners.
    void draw_window_frame_border(cpos::gui::Surface& cv,
                                  int32_t fx, int32_t fy, int32_t fw, int32_t fh,
                                  int32_t radius, bool focused, uint32_t accent_col) {
        int32_t cx0, cy0, cx1, cy1;
        get_clip_bounds(cv, cx0, cy0, cx1, cy1);
        int32_t rx0 = imax(fx, cx0), ry0 = imax(fy, cy0);
        int32_t rx1 = imin(fx + fw, cx1), ry1 = imin(fy + fh, cy1);
        if (rx0 >= rx1 || ry0 >= ry1) return;

        uint32_t inner_tint = focused ? mix_rgb(0xFFFFFFu, accent_col, 95u) : 0xD0DFEEu;
        uint32_t side_inner_a = focused ? 120u : 60u;

        auto paint_px = [&](uint32_t* drow, int32_t px, int32_t lx, int32_t ly) {
            int zone = rounded_pixel_zone(lx, ly, fw, fh, radius, true, true);
            if (zone == 1) {
                drow[px] = mix_rgb(drow[px], 0x050A12u, 215u);
            } else if (zone == 2) {
                if (ly <= 2) {
                    drow[px] = add_white(drow[px], focused ? 140u : 85u);
                } else {
                    drow[px] = mix_rgb(drow[px], inner_tint, side_inner_a);
                }
            }
        };

        for (int32_t py = ry0; py < ry1; py++) {
            int32_t ly = py - fy;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;

            if (ly < radius || ly >= fh - radius) {
                for (int32_t px = rx0; px < rx1; px++) {
                    paint_px(drow, px, px - fx, ly);
                }
            } else {
                // Fast path for middle rows: only touch the 2px left and 2px right rails
                int32_t edge_xs[4] = { fx, fx + 1, fx + fw - 2, fx + fw - 1 };
                for (int e = 0; e < 4; e++) {
                    int32_t px = edge_xs[e];
                    if (px >= rx0 && px < rx1) paint_px(drow, px, px - fx, ly);
                }
            }
        }
    }

    void present_rect(uint32_t* lfb, const uint32_t* back, int32_t w, int32_t h, int32_t stride,
                      int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        int32_t count = x1 - x0;
        if (count <= 0 || y0 >= y1) return;
        for (int32_t y = y0; y < y1; y++) {
            uint64_t off = (uint64_t)y * stride + x0;
            uint32_t* dst = lfb + off;
            const uint32_t* src = back + off;
            uint64_t n = (uint64_t)count;
            asm volatile("rep movsl" : "+D"(dst), "+S"(src), "+c"(n) :: "memory");
        }
    }

    constexpr int32_t CAL_W = 292;
    constexpr int32_t CAL_H = 316;

    constexpr int32_t VOL_BTN_W  = 34;
    constexpr int32_t VOL_FLY_W  = 264;
    constexpr int32_t VOL_FLY_H  = 134;

    enum VolIconIdx : int {
        VOL_ICON_NONE = 0,
        VOL_ICON_MUTE = 1,
        VOL_ICON_LOW  = 2,
        VOL_ICON_MID  = 3,
        VOL_ICON_HIGH = 4,
        VOL_ICON_COUNT = 5
    };

    struct AudioState {
        bool online = false;
        bool muted  = false;
        int32_t volume = 67;
        int64_t service_pid = -1;
        int missed_pings = 0;
    };

    int pick_vol_icon(const AudioState& a) {
        if (!a.online) return VOL_ICON_NONE;
        if (a.muted || a.volume <= 0) return VOL_ICON_MUTE;
        if (a.volume <= 30) return VOL_ICON_LOW;
        if (a.volume <= 60) return VOL_ICON_MID;
        return VOL_ICON_HIGH;
    }

    // Fallback 20x20 glyph if a vol-*.bmp hasn't been added to the disk image yet
    void draw_fallback_vol_icon(cpos::gui::Surface& cv, int idx, int32_t dx, int32_t dy) {
        uint32_t spk = (idx == VOL_ICON_NONE) ? 0x8A99A8u : 0xF2F7FCu;
        cv.fill_rect(dx + 2, dy + 7, 4, 6, spk);
        cv.fill_rect(dx + 6, dy + 5, 2, 10, spk);
        cv.fill_rect(dx + 8, dy + 3, 2, 14, spk);

        if (idx == VOL_ICON_NONE) {
            cv.fill_rect(dx + 12, dy + 5, 6, 10, 0xFFB830u);
            cv.fill_rect(dx + 14, dy + 7, 2, 4, 0x121822u);
            cv.fill_rect(dx + 14, dy + 12, 2, 2, 0x121822u);
        } else if (idx == VOL_ICON_MUTE) {
            for (int i = 0; i < 6; i++) {
                cv.fill_rect(dx + 12 + i, dy + 7 + i, 2, 2, 0xFF4D4Du);
                cv.fill_rect(dx + 17 - i, dy + 7 + i, 2, 2, 0xFF4D4Du);
            }
        } else {
            if (idx >= VOL_ICON_LOW)  cv.fill_rect(dx + 12, dy + 8, 2, 4, 0xD8F2FFu);
            if (idx >= VOL_ICON_MID)  cv.fill_rect(dx + 15, dy + 6, 2, 8, 0xD8F2FFu);
            if (idx >= VOL_ICON_HIGH) cv.fill_rect(dx + 18, dy + 4, 2, 12, 0xD8F2FFu);
        }
    }

    int64_t lookup_audio_pid() {
        return cpos::sys::service_find(audio::SERVICE_NAME);
    }

    bool audio_poll(AudioState& a) {
        bool prev_online = a.online;
        a.service_pid = lookup_audio_pid();
        if (a.service_pid <= 0) {
            a.online = false;
            a.missed_pings = 0;
            return prev_online != a.online;
        }

        cpos::sys::IpcMessage ping{};
        ping.type = audio::MSG_PING;
        if (cpos::sys::ipc_send((uint32_t)a.service_pid, &ping) < 0) {
            a.online = false;
            a.service_pid = -1;
            a.missed_pings = 0;
            return prev_online != a.online;
        }

        if (++a.missed_pings >= 4) {
            a.online = false;
        }
        return prev_online != a.online;
    }

    void audio_push_volume(AudioState& a) {
        if (a.service_pid <= 0) a.service_pid = lookup_audio_pid();
        if (a.service_pid <= 0) { a.online = false; return; }
        cpos::sys::IpcMessage m{};
        m.type = audio::MSG_SET_VOLUME;
        m.a0 = (uint64_t)iclamp(a.volume, 0, 100);
        if (cpos::sys::ipc_send((uint32_t)a.service_pid, &m) < 0) {
            a.online = false;
            a.service_pid = -1;
        }
    }

    void audio_push_mute(AudioState& a) {
        if (a.service_pid <= 0) a.service_pid = lookup_audio_pid();
        if (a.service_pid <= 0) { a.online = false; return; }
        cpos::sys::IpcMessage m{};
        m.type = audio::MSG_SET_MUTE;
        m.a0 = a.muted ? 1ULL : 0ULL;
        if (cpos::sys::ipc_send((uint32_t)a.service_pid, &m) < 0) {
            a.online = false;
            a.service_pid = -1;
        }
    }

    void str_append(char* dst, int& p, int cap, const char* s) {
        while (*s && p < cap - 1) dst[p++] = *s++;
        dst[p] = '\0';
    }

    void u32_append(char* dst, int& p, int cap, uint32_t v, bool pad2) {
        char tmp[12];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; } }
        if (pad2 && len < 2 && p < cap - 1) dst[p++] = '0';
        for (int i = len - 1; i >= 0 && p < cap - 1; i--) dst[p++] = tmp[i];
        dst[p] = '\0';
    }

    int cal_days_in_month(int y, int m) {
        static constexpr int D[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
        if (m < 1 || m > 12) return 30;
        if (m == 2) {
            bool leap = ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
            return leap ? 29 : 28;
        }
        return D[m - 1];
    }

    // Sakamoto's algorithm: 0 = Sun .. 6 = Sat
    int cal_day_of_week(int y, int m, int d) {
        static constexpr int T[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
        if (m < 3) y -= 1;
        return (y + y / 4 - y / 100 + y / 400 + T[m - 1] + d) % 7;
    }

    void format_time_only(const cpos::sys::RtcTime& loc, bool use_24h, bool show_sec,
                          char* out, int cap) {
        int p = 0;
        out[0] = '\0';
        if (use_24h) {
            u32_append(out, p, cap, loc.hour, true);
            str_append(out, p, cap, ":");
            u32_append(out, p, cap, loc.minute, true);
            if (show_sec) {
                str_append(out, p, cap, ":");
                u32_append(out, p, cap, loc.second, true);
            }
        } else {
            uint32_t hr = loc.hour % 12;
            if (hr == 0) hr = 12;
            u32_append(out, p, cap, hr, false);
            str_append(out, p, cap, ":");
            u32_append(out, p, cap, loc.minute, true);
            if (show_sec) {
                str_append(out, p, cap, ":");
                u32_append(out, p, cap, loc.second, true);
            }
            str_append(out, p, cap, (loc.hour >= 12) ? " PM" : " AM");
        }
    }

    void format_long_date(const cpos::sys::RtcTime& loc, char* out, int cap) {
        static constexpr const char* DOW[7] = {
            "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
        };
        static constexpr const char* MON[12] = {
            "January", "February", "March", "April", "May", "June",
            "July", "August", "September", "October", "November", "December"
        };
        int dow = cal_day_of_week((int)loc.year, (int)loc.month, (int)loc.day);
        int mon = iclamp((int)loc.month, 1, 12) - 1;
        int p = 0;
        out[0] = '\0';
        str_append(out, p, cap, DOW[dow]);
        str_append(out, p, cap, ", ");
        str_append(out, p, cap, MON[mon]);
        str_append(out, p, cap, " ");
        u32_append(out, p, cap, loc.day, false);
        str_append(out, p, cap, ", ");
        u32_append(out, p, cap, loc.year, false);
    }

    void format_month_year(int year, int month, char* out, int cap) {
        static constexpr const char* MON[12] = {
            "January", "February", "March", "April", "May", "June",
            "July", "August", "September", "October", "November", "December"
        };
        int p = 0;
        out[0] = '\0';
        str_append(out, p, cap, MON[iclamp(month, 1, 12) - 1]);
        str_append(out, p, cap, " ");
        u32_append(out, p, cap, (uint32_t)year, false);
    }

    void audio_play_ding(AudioState& a) {
        if (!a.online || a.muted || a.volume <= 0) return;
        if (a.service_pid <= 0) a.service_pid = lookup_audio_pid();
        if (a.service_pid <= 0) { a.online = false; return; }

        // Crisp two-note Aero confirmation blip (G5 -> C6, ~140ms total)
        cpos::sys::IpcMessage m1{};
        m1.type = audio::MSG_TONE;
        m1.a0 = 784; // Hz
        m1.a1 = 50;  // ms
        if (cpos::sys::ipc_send((uint32_t)a.service_pid, &m1) < 0) {
            a.online = false;
            a.service_pid = -1;
            return;
        }

        cpos::sys::IpcMessage m2{};
        m2.type = audio::MSG_TONE;
        m2.a0 = 1047; // Hz
        m2.a1 = 90; // ms
        cpos::sys::ipc_send((uint32_t)a.service_pid, &m2);
    }
}

int main() {
    cpos::sys::FbInfo info{};
    if (cpos::sys::fb_info(&info) != 0) return 1;

    uint32_t* lfb = cpos::sys::fb_map();
    if (!lfb) return 1;

    int32_t stride = (info.pitch >= info.width * 4) ? (int32_t)(info.pitch / 4) : (int32_t)info.width;
    uint64_t back_bytes = (uint64_t)stride * info.height * 4ULL;
    auto* back = static_cast<uint32_t*>(cpos::sys::mmap(back_bytes));
    auto* wall_buf = static_cast<uint32_t*>(cpos::sys::mmap(back_bytes));
    if (!back || !wall_buf) return 1;

    BlurBuffers blur{};
    alloc_blur_buffers(blur, (int32_t)info.width, (int32_t)info.height);

    cpos::gui::Surface cv{ back, (int32_t)info.width, (int32_t)info.height, stride };

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font_ptr = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    cpos::ui::Bitmap logo_img{};
    cpos::ui::load_bmp("1:/cpos/icons/cpos-24.bmp", &logo_img);

    static constexpr const char* VOL_ICON_PATHS[VOL_ICON_COUNT] = {
        "1:/cpos/icons/vol-none.bmp",
        "1:/cpos/icons/vol-mute.bmp",
        "1:/cpos/icons/vol-low.bmp",
        "1:/cpos/icons/vol-mid.bmp",
        "1:/cpos/icons/vol-high.bmp"
    };
    cpos::ui::Bitmap vol_icons[VOL_ICON_COUNT] = {};
    for (int i = 0; i < VOL_ICON_COUNT; i++) {
        cpos::ui::load_bmp(VOL_ICON_PATHS[i], &vol_icons[i]);
    }

    cpos::ui::Bitmap wall_bmp{};
    char wall_path[128] = {};
    cpos::ui::load_wallpaper_config(wall_path, sizeof(wall_path));

    auto load_current_wallpaper = [&]() {
        cpos::ui::free_bmp(&wall_bmp);
        if (wall_path[0] && wall_path[1] == ':' && wall_path[2] == '/') {
            cpos::ui::load_bmp(wall_path, &wall_bmp);
        }
        build_wallpaper(wall_buf, cv.w, cv.h, cv.stride, mode, pal, wall_path, wall_bmp);
    };
    load_current_wallpaper();

    int32_t tz_minutes = -300;
    bool use_24h = false;
    cpos::ui::load_time_config(&tz_minutes, &use_24h);

    char active_user[32];
    cpos::gui::get_active_user(active_user, sizeof(active_user));

    char desktop_dir[128];
    cpos::gui::get_user_home(desktop_dir, sizeof(desktop_dir));
    int dlen = cpos::gui::str_len(desktop_dir);
    cpos::gui::str_copy(desktop_dir + dlen, "/desktop", (int)sizeof(desktop_dir) - dlen);

    auto* desk_ents = static_cast<cpos::sys::DirEntry*>(
        cpos::sys::mmap(16 * sizeof(cpos::sys::DirEntry))
    );
    int64_t desk_count = 0;
    if (desk_ents) {
        desk_count = cpos::sys::readdir(desktop_dir, desk_ents, 16);
        if (desk_count < 0) desk_count = 0;
    }

    ClientWin wins[MAX_WINDOWS] = {};
    int z_order[MAX_WINDOWS] = {};
    int z_count = 0;
    uint64_t next_win_id = 1;
    int32_t cascade = 0;

    auto bring_to_front = [&](int slot) {
        int pos = -1;
        for (int i = 0; i < z_count; i++) if (z_order[i] == slot) { pos = i; break; }
        if (pos < 0) return;
        for (int i = pos; i < z_count - 1; i++) z_order[i] = z_order[i + 1];
        z_order[z_count - 1] = slot;
    };

    auto top_visible_slot = [&]() -> int {
        for (int zi = z_count - 1; zi >= 0; zi--) {
            int s = z_order[zi];
            if (wins[s].used && !wins[s].minimized) return s;
        }
        return -1;
    };

    auto close_window = [&](int slot, bool notify_client) {
        if (!wins[slot].used) return;
        if (notify_client) {
            cpos::sys::IpcMessage m{};
            m.type = cpos::sys::MSG_WIN_CLOSE;
            m.a0 = wins[slot].id;
            cpos::sys::ipc_send(wins[slot].owner_pid, &m);
        }
        if (wins[slot].shm_id > 0 && wins[slot].pixels) {
            cpos::sys::shm_unmap(wins[slot].shm_id, wins[slot].pixels);
        }
        wins[slot] = {};
        for (int i = 0; i < z_count; i++) {
            if (z_order[i] == slot) {
                for (int j = i; j < z_count - 1; j++) z_order[j] = z_order[j + 1];
                z_count--;
                break;
            }
        }
    };

    int32_t mx = cv.w / 2, my = cv.h / 2;
    bool prev_left = false;
    bool menu_open = false, power_open = false;
    int dragging = -1;
    int32_t drag_ox = 0, drag_oy = 0;
    int32_t drag_start_mx = 0, drag_start_my = 0;
    uint8_t snap_preview = 0; // 0=none, 1=left, 2=right, 3=max

    bool prev_logo_hov = false;
    int prev_dock_hov = -1;
    int prev_close_hov = -1;
    int prev_title_btn_hov = -1; // 0=close, 1=max, 2=min

    cpos::sys::RtcTime rtc{};
    cpos::sys::get_time(&rtc);
    uint8_t last_minute = rtc.minute;
    uint8_t last_second = rtc.second;

    bool cal_open = false;
    bool prev_clock_hov = false;
    int32_t cal_view_year = 2026;
    int32_t cal_view_month = 12;
    int32_t clk_btn_w = 96;

    AudioState audio{};
    bool audio_en = true;
    cpos::ui::load_audio_config(&audio_en, &audio.volume);
    audio.muted = !audio_en;
    audio_poll(audio);
    bool vol_open = false;
    bool prev_vol_hov = false;
    bool vol_dragging = false;

    auto get_local_time = [&]() {
        cpos::sys::RtcTime loc = rtc;
        cpos::ui::apply_tz_offset(&loc, tz_minutes);
        return loc;
    };

    {
        cpos::sys::RtcTime loc = get_local_time();
        cal_view_year = loc.year;
        cal_view_month = loc.month;
    }

    uint32_t poll_ticks = 0;
    uint32_t sec_ticks = 0;
    int64_t inbox_h = cpos::sys::ipc_inbox_handle();
    int64_t input_h = cpos::sys::ob_open("\\Events\\Input", cpos::sys::OB_RIGHT_READ);
    uint32_t wait_handles[2] = {};
    uint32_t wait_count = 0;
    if (inbox_h > 0) wait_handles[wait_count++] = static_cast<uint32_t>(inbox_h);
    if (input_h > 0) wait_handles[wait_count++] = static_cast<uint32_t>(input_h);

    uint64_t last_poll_ms = cpos::sys::uptime_ms();
    uint64_t last_sec_ms = last_poll_ms;
    uint64_t last_win_check_ms = last_poll_ms;
    bool dirty = false;
    int32_t dx0 = 0, dy0 = 0, dx1 = 0, dy1 = 0;

    auto mark_dirty = [&](int32_t x, int32_t y, int32_t w, int32_t h) {
        int32_t x0 = x < 0 ? 0 : x;
        int32_t y0 = y < 0 ? 0 : y;
        int32_t x1 = (x + w > cv.w) ? cv.w : (x + w);
        int32_t y1 = (y + h > cv.h) ? cv.h : (y + h);
        if (x0 >= x1 || y0 >= y1) return;
        if (!dirty) {
            dx0 = x0; dy0 = y0; dx1 = x1; dy1 = y1;
            dirty = true;
        } else {
            if (x0 < dx0) dx0 = x0;
            if (y0 < dy0) dy0 = y0;
            if (x1 > dx1) dx1 = x1;
            if (y1 > dy1) dy1 = y1;
        }
    };
    auto mark_all = [&]() { mark_dirty(0, 0, cv.w, cv.h); };
    auto apply_snap = [&](int slot, uint8_t target_snap) {
        if (slot < 0 || slot >= MAX_WINDOWS || !wins[slot].used) return;
        ClientWin& w = wins[slot];
        int32_t work_h = cv.h - TOP_BAR_H - BOTTOM_BAR_H;

        if (target_snap == 0) {
            if (w.snap_state == 0) return;
            w.snap_state = 0;
            w.x = w.saved_x;
            w.y = w.saved_y;
            if (w.y < TOP_BAR_H) w.y = TOP_BAR_H;

            cpos::sys::IpcMessage rm{};
            rm.type = cpos::sys::MSG_WIN_RESIZE;
            rm.a0 = w.id;
            rm.a1 = static_cast<uint64_t>(w.saved_w);
            rm.a2 = static_cast<uint64_t>(w.saved_h);
            cpos::sys::ipc_send(w.owner_pid, &rm);
            mark_all();
            return;
        }

        if (w.snap_state == 0) {
            w.saved_x = w.x;
            w.saved_y = w.y;
            w.saved_w = w.w;
            w.saved_h = w.h;
        }
        w.snap_state = target_snap;
        w.minimized = false;

        int32_t req_w = w.w;
        int32_t req_h = imax(120, work_h - TITLE_H - 2);
        if (target_snap == 1) {
            req_w = imax(200, (cv.w / 2) - 4);
            w.x = 2;
            w.y = TOP_BAR_H;
        } else if (target_snap == 2) {
            req_w = imax(200, cv.w - (cv.w / 2) - 4);
            w.x = cv.w - w.w - 2;
            w.y = TOP_BAR_H;
        } else if (target_snap == 3) {
            req_w = imax(200, cv.w - 4);
            w.x = (cv.w - w.w) / 2;
            if (w.x < 2) w.x = 2;
            w.y = TOP_BAR_H;
        }

        cpos::sys::IpcMessage rm{};
        rm.type = cpos::sys::MSG_WIN_RESIZE;
        rm.a0 = w.id;
        rm.a1 = static_cast<uint64_t>(req_w);
        rm.a2 = static_cast<uint64_t>(req_h);
        cpos::sys::ipc_send(w.owner_pid, &rm);
        mark_all();
    };
    mark_all();

    cpos::ui::CursorImage cursor{};
    cpos::ui::load_cursor_bmp("1:/cpos/system/cursors/arrow.bmp", &cursor);
    int32_t cur_dirty_w = (cursor.valid() ? cursor.width : 16) + 8;
    int32_t cur_dirty_h = (cursor.valid() ? cursor.height : 16) + 8;

    for (;;) {
        cpos::sys::IpcMessage msg{};
        while (cpos::sys::ipc_recv(&msg, false) > 0) {
            if (msg.type == cpos::sys::MSG_WIN_CREATE) {
                int slot = -1;
                for (int i = 0; i < MAX_WINDOWS; i++) if (!wins[i].used) { slot = i; break; }
                if (slot < 0) continue;

                auto* px = static_cast<uint32_t*>(cpos::sys::shm_map((int64_t)msg.a2));
                if (!px) continue;

                ClientWin& w = wins[slot];
                w = {};
                w.used = true;
                w.id = next_win_id++;
                w.owner_pid = msg.sender_pid;
                w.shm_id = static_cast<int64_t>(msg.a2);
                w.w = (int32_t)msg.a0;
                w.h = (int32_t)msg.a1;
                w.x = 220 + (cascade % 6) * 40;
                w.y = TOP_BAR_H + 50 + (cascade % 6) * 32;
                w.saved_x = w.x;
                w.saved_y = w.y;
                w.saved_w = w.w;
                w.saved_h = w.h;
                w.minimized = false;
                w.snap_state = 0;
                w.pixels = px;
                cpos::gui::str_copy(w.title, msg.text, sizeof(w.title));
                cascade++;

                z_order[z_count++] = slot;

                cpos::sys::IpcMessage rep{};
                rep.type = cpos::sys::MSG_WIN_CREATED;
                rep.a0 = w.id;
                cpos::sys::ipc_send(w.owner_pid, &rep);
                mark_all();
            } else if (msg.type == cpos::sys::MSG_WIN_PRESENT) {
                for (int i = 0; i < MAX_WINDOWS; i++) {
                    if (wins[i].used && wins[i].id == msg.a0 && wins[i].owner_pid == msg.sender_pid) {
                        if (!wins[i].minimized) {
                            mark_dirty(wins[i].x - 2, wins[i].y + TITLE_H, wins[i].w + 4, wins[i].h + 2);
                        }
                        break;
                    }
                }
            } else if (msg.type == cpos::sys::MSG_WIN_SURFACE) {
                for (int i = 0; i < MAX_WINDOWS; i++) {
                    if (wins[i].used && wins[i].id == msg.a0 && wins[i].owner_pid == msg.sender_pid) {
                        int64_t new_shm = static_cast<int64_t>(msg.a3);
                        auto* new_px = static_cast<uint32_t*>(cpos::sys::shm_map(new_shm));
                        if (!new_px) break;
                        if (wins[i].shm_id > 0 && wins[i].pixels) {
                            cpos::sys::shm_unmap(wins[i].shm_id, wins[i].pixels);
                        }
                        wins[i].shm_id = new_shm;
                        wins[i].pixels = new_px;
                        wins[i].w = static_cast<int32_t>(msg.a1);
                        wins[i].h = static_cast<int32_t>(msg.a2);
                        if (wins[i].snap_state == 1) {
                            wins[i].x = 2;
                            wins[i].y = TOP_BAR_H;
                        } else if (wins[i].snap_state == 2) {
                            wins[i].x = cv.w - wins[i].w - 2;
                            wins[i].y = TOP_BAR_H;
                        } else if (wins[i].snap_state == 3) {
                            wins[i].x = (cv.w - wins[i].w) / 2;
                            if (wins[i].x < 2) wins[i].x = 2;
                            wins[i].y = TOP_BAR_H;
                        }
                        mark_all();
                        break;
                    }
                }
            } else if (msg.type == cpos::sys::MSG_WIN_CLOSE) {
                for (int i = 0; i < MAX_WINDOWS; i++) {
                    if (wins[i].used && wins[i].id == msg.a0 && wins[i].owner_pid == msg.sender_pid) {
                        close_window(i, false);
                        mark_all();
                        break;
                    }
                }
            } else if (msg.type == audio::MSG_PONG) {
                bool was_online = audio.online;
                int32_t new_vol = iclamp((int32_t)msg.a0, 0, 100);
                bool new_muted = (msg.a1 != 0);
                audio.online = true;
                audio.missed_pings = 0;

                bool changed = !was_online;
                if (!vol_dragging) {
                    if (audio.volume != new_vol) { audio.volume = new_vol; changed = true; }
                    if (audio.muted != new_muted) { audio.muted = new_muted; changed = true; }
                }
                if (changed) {
                    mark_dirty(0, 0, cv.w, TOP_BAR_H);
                    if (vol_open) {
                        int32_t vbx = (cv.w - clk_btn_w - 6) - VOL_BTN_W - 6;
                        int32_t vx = iclamp(vbx + VOL_BTN_W - VOL_FLY_W, 6, cv.w - VOL_FLY_W - 6);
                        mark_dirty(vx - 6, TOP_BAR_H, VOL_FLY_W + 20, VOL_FLY_H + 26);
                    }
                }
            } else if (msg.type == cpos::sys::MSG_THEME_CHANGED) {
                mode = (msg.a0 == static_cast<uint64_t>(cpos::ui::ThemeMode::Light))
                       ? cpos::ui::ThemeMode::Light : cpos::ui::ThemeMode::Dark;
                if (msg.a1 <= static_cast<uint64_t>(cpos::ui::AccentColor::Gold)) {
                    accent = static_cast<cpos::ui::AccentColor>(msg.a1);
                } else {
                    cpos::ui::load_appearance(&mode, &accent);
                }
                pal = cpos::ui::make_palette(mode, accent);

                char new_wall[128] = {};
                cpos::ui::load_wallpaper_config(new_wall, sizeof(new_wall));
                if (!cpos::gui::str_eq(new_wall, wall_path)) {
                    cpos::gui::str_copy(wall_path, new_wall, sizeof(wall_path));
                    load_current_wallpaper();
                } else if (!wall_bmp.valid()) {
                    build_wallpaper(wall_buf, cv.w, cv.h, cv.stride, mode, pal, wall_path, wall_bmp);
                }
                mark_all();
            }
        }

        cpos::sys::InputEvent ev{};
        while (cpos::sys::input_poll(&ev) > 0) {
            if (ev.type == cpos::sys::INPUT_KEY) {
                if (ev.dx == 1 && (ev.code == cpos::sys::KEY_LWIN || ev.code == cpos::sys::KEY_RWIN)) {
                    menu_open = !menu_open;
                    if (!menu_open) power_open = false;
                    if (menu_open && cal_open) {
                        cal_open = false;
                        int32_t cal_x = cv.w - CAL_W - 6;
                        int32_t cal_y = TOP_BAR_H + 6;
                        mark_dirty(0, 0, cv.w, TOP_BAR_H);
                        mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
                    } else if (menu_open && vol_open) {
                        vol_open = false;
                        vol_dragging = false;
                        mark_all();
                    }
                    mark_dirty(0, 0, MENU_X + MENU_W + 16, MENU_Y + MENU_H + 16);
                } else {
                    int top_slot = top_visible_slot();
                    if (top_slot >= 0) {
                        ClientWin& top = wins[top_slot];
                        cpos::sys::IpcMessage km{};
                        km.type = cpos::sys::MSG_KEY_EVENT;
                        km.a0 = ev.code;
                        km.a1 = (uint64_t)ev.dx;
                        cpos::sys::ipc_send(top.owner_pid, &km);
                    }
                }
            } else if (ev.type == cpos::sys::INPUT_MOUSE) {
                int32_t old_mx = mx, old_my = my;
                mx += ev.dx;
                my += ev.dy;
                if (mx < 0) mx = 0;
                if (my < 0) my = 0;
                if (mx >= cv.w) mx = cv.w - 1;
                if (my >= cv.h) my = cv.h - 1;

                int32_t cal_x = cv.w - CAL_W - 6;
                int32_t cal_y = TOP_BAR_H + 6;
                int32_t clk_btn_x = cv.w - clk_btn_w - 6;

                int32_t vol_btn_x = clk_btn_x - VOL_BTN_W - 6;
                int32_t vol_x = iclamp(vol_btn_x + VOL_BTN_W - VOL_FLY_W, 6, cv.w - VOL_FLY_W - 6);
                int32_t vol_y = TOP_BAR_H + 6;
                int32_t slider_x = vol_x + 58;
                int32_t slider_y = vol_y + 58;
                int32_t slider_w = VOL_FLY_W - 74;
                int32_t slider_h = 28;

                mark_dirty(old_mx - cursor.hot_x - 2, old_my - cursor.hot_y - 2, cur_dirty_w, cur_dirty_h);
                mark_dirty(mx - cursor.hot_x - 2, my - cursor.hot_y - 2, cur_dirty_w, cur_dirty_h);
                if (menu_open) mark_dirty(MENU_X - 4, MENU_Y - 4, MENU_W + 16, MENU_H + 16);
                if (cal_open)  mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
                if (vol_open) mark_dirty(vol_x - 6, vol_y - 6, VOL_FLY_W + 20, VOL_FLY_H + 20);

                // Hover state tracking
                bool vol_hov = hit(mx, my, vol_btn_x, LOGO_BTN_Y, VOL_BTN_W, LOGO_BTN_H);
                if (vol_hov != prev_vol_hov) {
                    prev_vol_hov = vol_hov;
                    mark_dirty(0, 0, cv.w, TOP_BAR_H);
                }

                bool logo_hov = hit(mx, my, LOGO_BTN_X, LOGO_BTN_Y, LOGO_BTN_W, LOGO_BTN_H);
                if (logo_hov != prev_logo_hov) {
                    prev_logo_hov = logo_hov;
                    mark_dirty(0, 0, cv.w, TOP_BAR_H);
                }

                bool clock_hov = hit(mx, my, clk_btn_x, LOGO_BTN_Y, clk_btn_w, LOGO_BTN_H);
                if (clock_hov != prev_clock_hov) {
                    prev_clock_hov = clock_hov;
                    mark_dirty(0, 0, cv.w, TOP_BAR_H);
                }

                int dock_hov = -1;
                int32_t bar_y = cv.h - BOTTOM_BAR_H;
                if (my >= bar_y) {
                    DockEntry entries[MAX_WINDOWS + 4]{};
                    int cnt = build_dock_entries(wins, MAX_WINDOWS, z_order, z_count,
                                                 entries, MAX_WINDOWS + 4);
                    for (int i = 0; i < cnt; i++) {
                        if (hit(mx, my, entries[i].x, bar_y + 8, entries[i].w, BOTTOM_BAR_H - 16)) {
                            dock_hov = i;
                            break;
                        }
                    }
                }
                if (dock_hov != prev_dock_hov) {
                    prev_dock_hov = dock_hov;
                    mark_dirty(0, bar_y, cv.w, BOTTOM_BAR_H);
                }

                int close_hov = -1;
                int btn_hov = -1;
                for (int zi = z_count - 1; zi >= 0; zi--) {
                    int slot = z_order[zi];
                    const ClientWin& w = wins[slot];
                    if (w.minimized) continue;
                    if (hit(mx, my, w.x, w.y, w.w, w.h + TITLE_H)) {
                        if (hit(mx, my, w.x + w.w - 34, w.y + 6, 28, 20)) { close_hov = slot; btn_hov = 0; }
                        else if (hit(mx, my, w.x + w.w - 66, w.y + 6, 28, 20)) { close_hov = slot; btn_hov = 1; }
                        else if (hit(mx, my, w.x + w.w - 98, w.y + 6, 28, 20)) { close_hov = slot; btn_hov = 2; }
                        break;
                    }
                }
                if (close_hov != prev_close_hov || btn_hov != prev_title_btn_hov) {
                    if (prev_close_hov >= 0 && wins[prev_close_hov].used && !wins[prev_close_hov].minimized) {
                        mark_dirty(wins[prev_close_hov].x, wins[prev_close_hov].y,
                                   wins[prev_close_hov].w, TITLE_H);
                    }
                    if (close_hov >= 0 && wins[close_hov].used && !wins[close_hov].minimized) {
                        mark_dirty(wins[close_hov].x, wins[close_hov].y,
                                   wins[close_hov].w, TITLE_H);
                    }
                    prev_close_hov = close_hov;
                    prev_title_btn_hov = btn_hov;
                }

                bool left = (ev.buttons & 1u) != 0;
                bool clicked = left && !prev_left;
                prev_left = left;

                if (!left && dragging >= 0) {
                    int drop_slot = dragging;
                    uint8_t drop_snap = snap_preview;
                    dragging = -1;
                    snap_preview = 0;
                    if (drop_snap != 0 && wins[drop_slot].used) {
                        apply_snap(drop_slot, drop_snap);
                    } else {
                        mark_all();
                    }
                }
                if (dragging >= 0 && left && wins[dragging].used) {
                    ClientWin& w = wins[dragging];
                    if (w.snap_state != 0) {
                        int32_t ddx = mx - drag_start_mx;
                        int32_t ddy = my - drag_start_my;
                        if (ddx < 0) ddx = -ddx;
                        if (ddy < 0) ddy = -ddy;
                        if (ddx > 10 || ddy > 10) {
                            int32_t rel_x = (w.w > 0) ? ((drag_ox * w.saved_w) / w.w) : (w.saved_w / 2);
                            drag_ox = iclamp(rel_x, 40, imax(40, w.saved_w - 110));
                            w.snap_state = 0;
                            cpos::sys::IpcMessage rm{};
                            rm.type = cpos::sys::MSG_WIN_RESIZE;
                            rm.a0 = w.id;
                            rm.a1 = static_cast<uint64_t>(w.saved_w);
                            rm.a2 = static_cast<uint64_t>(w.saved_h);
                            cpos::sys::ipc_send(w.owner_pid, &rm);
                            mark_all();
                        }
                    }

                    if (w.snap_state == 0) {
                        mark_dirty(w.x - 10, w.y - 10, w.w + 24, w.h + TITLE_H + 24);
                        w.x = mx - drag_ox;
                        w.y = my - drag_oy;
                        if (w.y < TOP_BAR_H) w.y = TOP_BAR_H;
                        mark_dirty(w.x - 10, w.y - 10, w.w + 24, w.h + TITLE_H + 24);

                        uint8_t next_snap = 0;
                        if (mx <= 10) next_snap = 1;
                        else if (mx >= cv.w - 11) next_snap = 2;
                        else if (my <= TOP_BAR_H + 6) next_snap = 3;

                        if (next_snap != snap_preview) {
                            snap_preview = next_snap;
                            mark_all();
                        }
                    }
                }

                if (!left && vol_dragging) {
                    vol_dragging = false;
                    cpos::ui::save_audio_config(!audio.muted, audio.volume);
                    audio_play_ding(audio);
                }
                if (vol_dragging && left && vol_open && audio.online) {
                    int32_t pct = iclamp(((mx - slider_x) * 100 + slider_w / 2) / slider_w, 0, 100);
                    if (pct != audio.volume || (pct > 0 && audio.muted)) {
                        audio.volume = pct;
                        if (pct > 0 && audio.muted) {
                            audio.muted = false;
                            audio_push_mute(audio);
                            cpos::ui::save_audio_config(!audio.muted, audio.volume);
                        }
                        audio_push_volume(audio);
                        mark_dirty(0, 0, cv.w, TOP_BAR_H);
                        mark_dirty(vol_x - 6, vol_y - 6, VOL_FLY_W + 20, VOL_FLY_H + 20);
                    }
                }

                if (clicked) {
                    if (hit(mx, my, 0, 0, LOGO_BTN_X + LOGO_BTN_W + 6, TOP_BAR_H)) {
                        menu_open = !menu_open;
                        if (!menu_open) power_open = false;
                        if (menu_open && cal_open) {
                            cal_open = false;
                            mark_dirty(0, 0, cv.w, TOP_BAR_H);
                            mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
                        }
                        mark_dirty(0, 0, MENU_X + MENU_W + 16, MENU_Y + MENU_H + 16);
                        continue;
                    }

                    // Top-right clock pill toggles the Clock & Calendar flyout
                    if (hit(mx, my, clk_btn_x, 0, clk_btn_w + 6, TOP_BAR_H)) {
                        cal_open = !cal_open;
                        if (cal_open) {
                            if (menu_open) {
                                menu_open = power_open = false;
                                mark_dirty(0, 0, MENU_X + MENU_W + 16, MENU_Y + MENU_H + 16);
                            }
                            cpos::sys::get_time(&rtc);
                            last_second = rtc.second;
                            cpos::sys::RtcTime loc = get_local_time();
                            cal_view_year = loc.year;
                            cal_view_month = loc.month;
                        }
                        mark_dirty(0, 0, cv.w, TOP_BAR_H);
                        mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
                        continue;
                    }

                    // Calendar flyout clicks (< prev month, > next month, click title = jump to Today)
                    if (cal_open) {
                        if (hit(mx, my, cal_x, cal_y, CAL_W, CAL_H)) {
                            int32_t nav_y = cal_y + 82;
                            if (hit(mx, my, cal_x + 14, nav_y, 26, 24)) {
                                if (--cal_view_month < 1) { cal_view_month = 12; cal_view_year--; }
                            } else if (hit(mx, my, cal_x + CAL_W - 40, nav_y, 26, 24)) {
                                if (++cal_view_month > 12) { cal_view_month = 1; cal_view_year++; }
                            } else if (hit(mx, my, cal_x + 44, nav_y, CAL_W - 88, 24)) {
                                cpos::sys::RtcTime loc = get_local_time();
                                cal_view_year = loc.year;
                                cal_view_month = loc.month;
                            }
                            mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
                            continue;
                        } else {
                            cal_open = false;
                            mark_dirty(0, 0, cv.w, TOP_BAR_H);
                            mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
                        }
                    }

                    if (menu_open) {
                        if (hit(mx, my, MENU_X, MENU_Y, MENU_W, MENU_H)) {
                            if (hit(mx, my, MENU_X + 12, MENU_Y + 48, 58, 58)) {
                                cpos::sys::spawn("1:/cpos/fm.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, MENU_X + 78, MENU_Y + 48, 58, 58)) {
                                cpos::sys::spawn("1:/cpos/system/terminal.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, MENU_X + 144, MENU_Y + 48, 58, 58)) {
                                cpos::sys::spawn("1:/cpos/system/settings.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, MENU_X + 210, MENU_Y + 48, 58, 58)) {
                                cpos::sys::spawn("1:/cpos/system/about.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, MENU_X + 12, MENU_Y + 114, 58, 58)) {
                                cpos::sys::spawn("1:/cpos/system/sysmon.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, MENU_X + 78, MENU_Y + 114, 58, 58)) {
                                cpos::sys::spawn("1:/cpos/system/editor.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, MENU_X + 144, MENU_Y + 114, 58, 58)) {
                                cpos::sys::spawn("1:/cpos/system/calc.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, MENU_X, MENU_Y + MENU_H - 40, MENU_W, 40)) {
                                power_open = !power_open;
                            } else if (power_open) {
                                int32_t py = MENU_Y + MENU_H - 40 - 96;
                                if (hit(mx, my, MENU_X, py, MENU_W, 32)) {
                                    cpos::sys::power(cpos::sys::POWER_SHUTDOWN);
                                } else if (hit(mx, my, MENU_X, py + 32, MENU_W, 32)) {
                                    cpos::sys::power(cpos::sys::POWER_RESTART);
                                } else if (hit(mx, my, MENU_X, py + 64, MENU_W, 32)) {
                                    for (int i = 0; i < MAX_WINDOWS; i++) {
                                        if (wins[i].used) close_window(i, true);
                                    }
                                    cpos::sys::spawn("1:/cpos/system/login.elf");
                                    return 0;
                                }
                            }
                            mark_dirty(0, 0, MENU_X + MENU_W + 16, MENU_Y + MENU_H + 16);
                            continue;
                        } else {
                            menu_open = power_open = false;
                            mark_dirty(0, 0, MENU_X + MENU_W + 16, MENU_Y + MENU_H + 16);
                        }
                    }

                    // Top-right audio tray button toggles the Volume flyout
                    if (hit(mx, my, vol_btn_x, 0, VOL_BTN_W, TOP_BAR_H)) {
                        vol_open = !vol_open;
                        vol_dragging = false;
                        if (vol_open) {
                            if (menu_open) {
                                menu_open = power_open = false;
                                mark_dirty(0, 0, MENU_X + MENU_W + 16, MENU_Y + MENU_H + 16);
                            }
                            if (cal_open) {
                                cal_open = false;
                                mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
                            }
                            audio_poll(audio);
                        }
                        mark_dirty(0, 0, cv.w, TOP_BAR_H);
                        mark_dirty(vol_x - 6, vol_y - 6, VOL_FLY_W + 20, VOL_FLY_H + 20);
                        continue;
                    }

                    // Audio flyout interactions (mute button, slider click-and-drag, or offline Retry)
                    if (vol_open) {
                        if (hit(mx, my, vol_x, vol_y, VOL_FLY_W, VOL_FLY_H)) {
                            if (audio.online) {
                                if (hit(mx, my, vol_x + 14, slider_y, 34, 28)) {
                                    audio.muted = !audio.muted;
                                    if (!audio.muted && audio.volume == 0) {
                                        audio.volume = 30;
                                        audio_push_volume(audio);
                                    }
                                    audio_push_mute(audio);
                                } else if (hit(mx, my, slider_x - 6, slider_y, slider_w + 12, slider_h)) {
                                    vol_dragging = true;
                                    int32_t pct = iclamp(((mx - slider_x) * 100 + slider_w / 2) / slider_w, 0, 100);
                                    audio.volume = pct;
                                    if (pct > 0 && audio.muted) {
                                        audio.muted = false;
                                        audio_push_mute(audio);
                                    }
                                    audio_push_volume(audio);
                                }
                            } else {
                                // Offline "Retry" button
                                if (hit(mx, my, vol_x + VOL_FLY_W - 84, vol_y + VOL_FLY_H - 36, 70, 24)) {
                                    audio_poll(audio);
                                }
                            }
                            mark_dirty(0, 0, cv.w, TOP_BAR_H);
                            mark_dirty(vol_x - 6, vol_y - 6, VOL_FLY_W + 20, VOL_FLY_H + 20);
                            continue;
                        } else {
                            vol_open = false;
                            vol_dragging = false;
                            mark_dirty(0, 0, cv.w, TOP_BAR_H);
                            mark_dirty(vol_x - 6, vol_y - 6, VOL_FLY_W + 20, VOL_FLY_H + 20);
                        }
                    }

                    int32_t btn_y = bar_y + 8;
                    int32_t btn_h = BOTTOM_BAR_H - 16;
                    if (my >= bar_y) {
                        DockEntry entries[MAX_WINDOWS + 4]{};
                        int count = build_dock_entries(wins, MAX_WINDOWS, z_order, z_count,
                                                       entries, MAX_WINDOWS + 4);
                        for (int i = 0; i < count; i++) {
                            if (!hit(mx, my, entries[i].x, btn_y, entries[i].w, btn_h)) continue;

                            if (entries[i].count == 0) {
                                if (entries[i].launch_path) {
                                    cpos::sys::spawn(entries[i].launch_path);
                                }
                            } else if (entries[i].count == 1) {
                                int s = entries[i].first_slot;
                                if (wins[s].minimized) {
                                    wins[s].minimized = false;
                                    bring_to_front(s);
                                } else if (entries[i].any_focused) {
                                    wins[s].minimized = true;
                                } else {
                                    bring_to_front(s);
                                }
                                mark_all();
                            } else {
                                int s = entries[i].any_visible ? entries[i].next_cycle_slot : entries[i].first_slot;
                                wins[s].minimized = false;
                                bring_to_front(s);
                                mark_all();
                            }
                            break;
                        }
                        continue;
                    }

                    for (int zi = z_count - 1; zi >= 0; zi--) {
                        int slot = z_order[zi];
                        ClientWin& w = wins[slot];
                        if (w.minimized) continue;
                        if (!hit(mx, my, w.x, w.y, w.w, w.h + TITLE_H)) continue;

                        bring_to_front(slot);
                        if (hit(mx, my, w.x + w.w - 34, w.y + 6, 28, 20)) {
                            close_window(slot, true);
                            mark_all();
                        } else if (hit(mx, my, w.x + w.w - 66, w.y + 6, 28, 20)) {
                            apply_snap(slot, (w.snap_state == 3) ? 0 : 3);
                        } else if (hit(mx, my, w.x + w.w - 98, w.y + 6, 28, 20)) {
                            w.minimized = true;
                            mark_all();
                        } else if (hit(mx, my, w.x, w.y, w.w, TITLE_H)) {
                            dragging = slot;
                            drag_ox = mx - w.x;
                            drag_oy = my - w.y;
                            drag_start_mx = mx;
                            drag_start_my = my;
                            mark_all();
                        } else {
                            mark_all();
                            cpos::sys::IpcMessage mm{};
                            mm.type = cpos::sys::MSG_MOUSE_EVENT;
                            mm.a0 = (uint64_t)(mx - w.x);
                            mm.a1 = (uint64_t)(my - (w.y + TITLE_H));
                            mm.a2 = ev.buttons;
                            mm.a3 = 1;
                            cpos::sys::ipc_send(w.owner_pid, &mm);
                        }
                        break;
                    }
                }
            }
        }

        uint64_t now_ms = cpos::sys::uptime_ms();

        if (cal_open && (now_ms - last_sec_ms >= 250)) {
            last_sec_ms = now_ms;
            cpos::sys::get_time(&rtc);
            if (rtc.second != last_second || rtc.minute != last_minute) {
                last_second = rtc.second;
                if (rtc.minute != last_minute) {
                    last_minute = rtc.minute;
                    mark_dirty(cv.w - 220, 0, 220, TOP_BAR_H);
                }
                int32_t cal_x = cv.w - CAL_W - 6;
                int32_t cal_y = TOP_BAR_H + 6;
                mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
            }
        }

        if (z_count > 0 && (now_ms - last_win_check_ms >= 500)) {
            last_win_check_ms = now_ms;
            cpos::sys::ProcInfo plist[32]{};
            int64_t pcnt = cpos::sys::proc_list(plist, 32);
            if (pcnt > 0) {
                bool closed_any = false;
                for (int i = 0; i < MAX_WINDOWS; i++) {
                    if (!wins[i].used) continue;
                    bool alive = false;
                    for (int64_t k = 0; k < pcnt; k++) {
                        if (plist[k].pid == wins[i].owner_pid) {
                            alive = true;
                            break;
                        }
                    }
                    if (!alive) {
                        close_window(i, false);
                        closed_any = true;
                    }
                }
                if (closed_any) mark_all();
            }
        }

        if (now_ms - last_poll_ms >= 1000) {
            last_poll_ms = now_ms;
            cpos::sys::get_time(&rtc);

            int32_t new_tz = tz_minutes;
            bool new_24h = use_24h;
            cpos::ui::load_time_config(&new_tz, &new_24h);
            if (new_tz != tz_minutes || new_24h != use_24h || rtc.minute != last_minute) {
                tz_minutes = new_tz;
                use_24h = new_24h;
                last_minute = rtc.minute;
                last_second = rtc.second;
                mark_dirty(cv.w - 220, 0, 220, TOP_BAR_H);
                if (cal_open) {
                    int32_t cal_x = cv.w - CAL_W - 6;
                    int32_t cal_y = TOP_BAR_H + 6;
                    mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
                }
            }

            cpos::sys::FbInfo cur_fb{};
            if (cpos::sys::fb_info(&cur_fb) == 0 &&
                ((int32_t)cur_fb.width != cv.w || (int32_t)cur_fb.height != cv.h)) {
                int32_t new_stride = (cur_fb.pitch >= cur_fb.width * 4)
                                     ? (int32_t)(cur_fb.pitch / 4) : (int32_t)cur_fb.width;
                uint64_t new_bytes = (uint64_t)new_stride * cur_fb.height * 4ULL;
                auto* new_back = static_cast<uint32_t*>(cpos::sys::mmap(new_bytes));
                auto* new_wall = static_cast<uint32_t*>(cpos::sys::mmap(new_bytes));
                if (new_back && new_wall) {
                    cpos::sys::munmap(back, back_bytes);
                    cpos::sys::munmap(wall_buf, back_bytes);
                    back = new_back;
                    wall_buf = new_wall;
                    back_bytes = new_bytes;
                    cv = { back, (int32_t)cur_fb.width, (int32_t)cur_fb.height, new_stride };
                    alloc_blur_buffers(blur, cv.w, cv.h);
                    build_wallpaper(wall_buf, cv.w, cv.h, cv.stride, mode, pal, wall_path, wall_bmp);
                    if (mx >= cv.w) mx = cv.w - 1;
                    if (my >= cv.h) my = cv.h - 1;
                    mark_all();
                } else {
                    if (new_back) cpos::sys::munmap(new_back, new_bytes);
                    if (new_wall) cpos::sys::munmap(new_wall, new_bytes);
                }
            }

            if (audio_poll(audio)) {
                mark_dirty(0, 0, cv.w, TOP_BAR_H);
                if (vol_open) {
                    int32_t clk_btn_x = cv.w - clk_btn_w - 6;
                    int32_t vol_btn_x = clk_btn_x - VOL_BTN_W - 6;
                    int32_t vol_x = iclamp(vol_btn_x + VOL_BTN_W - VOL_FLY_W, 6, cv.w - VOL_FLY_W - 6);
                    mark_dirty(vol_x - 6, TOP_BAR_H, VOL_FLY_W + 20, VOL_FLY_H + 26);
                }
            }

            if (desk_ents) {
                static cpos::sys::DirEntry tmp_desk[16];
                int64_t nc = cpos::sys::readdir(desktop_dir, tmp_desk, 16);
                if (nc < 0) nc = 0;
                bool desk_changed = (nc != desk_count);
                for (int64_t i = 0; !desk_changed && i < nc; i++) {
                    if (tmp_desk[i].type != desk_ents[i].type ||
                        !cpos::gui::str_eq(tmp_desk[i].name, desk_ents[i].name)) {
                        desk_changed = true;
                    }
                }
                if (desk_changed) {
                    for (int64_t i = 0; i < nc; i++) desk_ents[i] = tmp_desk[i];
                    desk_count = nc;
                    mark_all();
                }
            }
        }

        if (!dirty) {
            if (inbox_h > 0 && input_h > 0) {
                uint64_t timeout = cal_open ? 200ULL : 500ULL;
                cpos::sys::wait_any(wait_handles, 2, timeout);
            } else {
                cpos::sys::yield();
            }
            continue;
        }

        // Fast RTC-only check while calendar flyout is open so seconds tick smoothly
        if (cal_open && ++sec_ticks >= 25) {
            sec_ticks = 0;
            cpos::sys::get_time(&rtc);
            if (rtc.second != last_second || rtc.minute != last_minute) {
                last_second = rtc.second;
                if (rtc.minute != last_minute) {
                    last_minute = rtc.minute;
                    mark_dirty(cv.w - 220, 0, 220, TOP_BAR_H);
                }
                int32_t cal_x = cv.w - CAL_W - 6;
                int32_t cal_y = TOP_BAR_H + 6;
                mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
            }
        }

        if (++poll_ticks >= 200) {
            poll_ticks = 0;
            cpos::sys::get_time(&rtc);

            cpos::ui::ThemeMode new_mode = mode;
            cpos::ui::AccentColor new_accent = accent;
            cpos::ui::load_appearance(&new_mode, &new_accent);
            if (new_mode != mode || new_accent != accent) {
                mode = new_mode;
                accent = new_accent;
                pal = cpos::ui::make_palette(mode, accent);
                build_wallpaper(wall_buf, cv.w, cv.h, cv.stride, mode, pal, wall_path, wall_bmp);
                mark_all();
            }

            int32_t new_tz = tz_minutes;
            bool new_24h = use_24h;
            cpos::ui::load_time_config(&new_tz, &new_24h);
            if (new_tz != tz_minutes || new_24h != use_24h || rtc.minute != last_minute) {
                tz_minutes = new_tz;
                use_24h = new_24h;
                last_minute = rtc.minute;
                last_second = rtc.second;
                mark_dirty(cv.w - 220, 0, 220, TOP_BAR_H);
                if (cal_open) {
                    int32_t cal_x = cv.w - CAL_W - 6;
                    int32_t cal_y = TOP_BAR_H + 6;
                    mark_dirty(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
                }
            }

            cpos::sys::FbInfo cur_fb{};
            if (cpos::sys::fb_info(&cur_fb) == 0 &&
                ((int32_t)cur_fb.width != cv.w || (int32_t)cur_fb.height != cv.h)) {
                int32_t new_stride = (cur_fb.pitch >= cur_fb.width * 4)
                                     ? (int32_t)(cur_fb.pitch / 4) : (int32_t)cur_fb.width;
                uint64_t new_bytes = (uint64_t)new_stride * cur_fb.height * 4ULL;
                auto* new_back = static_cast<uint32_t*>(cpos::sys::mmap(new_bytes));
                auto* new_wall = static_cast<uint32_t*>(cpos::sys::mmap(new_bytes));
                if (new_back && new_wall) {
                    cpos::sys::munmap(back, back_bytes);
                    cpos::sys::munmap(wall_buf, back_bytes);
                    back = new_back;
                    wall_buf = new_wall;
                    back_bytes = new_bytes;
                    cv = { back, (int32_t)cur_fb.width, (int32_t)cur_fb.height, new_stride };
                    alloc_blur_buffers(blur, cv.w, cv.h);
                    build_wallpaper(wall_buf, cv.w, cv.h, cv.stride, mode, pal, wall_path, wall_bmp);
                    if (mx >= cv.w) mx = cv.w - 1;
                    if (my >= cv.h) my = cv.h - 1;
                    mark_all();
                } else {
                    if (new_back) cpos::sys::munmap(new_back, new_bytes);
                    if (new_wall) cpos::sys::munmap(new_wall, new_bytes);
                }
            }

            if (audio_poll(audio)) {
                mark_dirty(0, 0, cv.w, TOP_BAR_H);
                if (vol_open) {
                    int32_t clk_btn_x = cv.w - clk_btn_w - 6;
                    int32_t vol_btn_x = clk_btn_x - VOL_BTN_W - 6;
                    int32_t vol_x = iclamp(vol_btn_x + VOL_BTN_W - VOL_FLY_W, 6, cv.w - VOL_FLY_W - 6);
                    mark_dirty(vol_x - 6, TOP_BAR_H, VOL_FLY_W + 20, VOL_FLY_H + 26);
                }
            }
        }

        if (!dirty) {
            cpos::sys::yield();
            continue;
        }

        // Expand dirty rect to fully include any Aero frosted-glass region it touches
        // so blurred chrome never shows partial-redraw seams or feedback darkening.
        auto include_rect = [&](int32_t x, int32_t y, int32_t w, int32_t h) -> bool {
            int32_t x0 = imax(0, x), y0 = imax(0, y);
            int32_t x1 = imin(cv.w, x + w), y1 = imin(cv.h, y + h);
            if (x0 >= x1 || y0 >= y1) return false;
            bool ch = false;
            if (x0 < dx0) { dx0 = x0; ch = true; }
            if (y0 < dy0) { dy0 = y0; ch = true; }
            if (x1 > dx1) { dx1 = x1; ch = true; }
            if (y1 > dy1) { dy1 = y1; ch = true; }
            return ch;
        };

        for (int iter = 0; iter < 4; iter++) {
            bool ch = false;
            if (rects_overlap(dx0, dy0, dx1, dy1, 0, 0, cv.w, TOP_BAR_H)) {
                ch |= include_rect(0, 0, cv.w, TOP_BAR_H);
            }
            if (rects_overlap(dx0, dy0, dx1, dy1, 0, cv.h - BOTTOM_BAR_H, cv.w, cv.h)) {
                ch |= include_rect(0, cv.h - BOTTOM_BAR_H, cv.w, BOTTOM_BAR_H);
            }
            if (menu_open && rects_overlap(dx0, dy0, dx1, dy1,
                                           MENU_X - 4, MENU_Y - 4,
                                           MENU_X + MENU_W + 12, MENU_Y + MENU_H + 12)) {
                ch |= include_rect(MENU_X - 4, MENU_Y - 4, MENU_W + 16, MENU_H + 16);
            }
            int32_t cal_x = cv.w - CAL_W - 6;
            int32_t cal_y = TOP_BAR_H + 6;
            if (cal_open && rects_overlap(dx0, dy0, dx1, dy1,
                                          cal_x - 6, cal_y - 6,
                                          cal_x + CAL_W + 14, cal_y + CAL_H + 14)) {
                ch |= include_rect(cal_x - 6, cal_y - 6, CAL_W + 20, CAL_H + 20);
            }
            int32_t vol_btn_x = (cv.w - clk_btn_w - 6) - VOL_BTN_W - 6;
            int32_t vol_x = iclamp(vol_btn_x + VOL_BTN_W - VOL_FLY_W, 6, cv.w - VOL_FLY_W - 6);
            int32_t vol_y = TOP_BAR_H + 6;
            if (vol_open && rects_overlap(dx0, dy0, dx1, dy1,
                                        vol_x - 6, vol_y - 6,
                                        vol_x + VOL_FLY_W + 14, vol_y + VOL_FLY_H + 14)) {
                ch |= include_rect(vol_x - 6, vol_y - 6, VOL_FLY_W + 20, VOL_FLY_H + 20);
            }
            for (int zi = 0; zi < z_count; zi++) {
                const ClientWin& w = wins[z_order[zi]];
                if (rects_overlap(dx0, dy0, dx1, dy1, w.x - 2, w.y, w.x + w.w + 2, w.y + TITLE_H)) {
                    ch |= include_rect(w.x - 2, w.y, w.w + 4, TITLE_H);
                }
                if (w.minimized) continue;
            }
            if (!ch) break;
        }

        // Keep clip strictly on (dx0, dy0, dx1, dy1) through the entire frame
        cv.set_clip(dx0, dy0, dx1, dy1);
        draw_wallpaper(cv, wall_buf);

        bool light_mode = (mode == cpos::ui::ThemeMode::Light);
        uint32_t glass_slate = light_mode ? 0xD8E6F5u : 0x0E1A2Au;
        uint8_t  glass_a = light_mode ? 145u : 160u;

        // Derive all desktop chrome tints and glossy pills from the active theme + accent
        uint32_t bar_tint = mix_rgb(glass_slate, pal.accent_primary, light_mode ? 75u : 90u);
        uint32_t fly_tint = mix_rgb(light_mode ? 0xE6EFF8u : 0x0D1724u,
                                    pal.accent_primary, light_mode ? 55u : 75u);
        uint8_t  fly_a    = 185u;

        uint32_t act_top = mix_rgb(pal.accent_primary, 0xFFFFFFu, 120u);
        uint32_t act_mid = pal.accent_primary;
        uint32_t act_bot = mix_rgb(pal.accent_primary, 0x000000u, 85u);
        uint32_t act_bdr = mix_rgb(pal.accent_primary, 0xFFFFFFu, 155u);

        uint32_t hov_top = mix_rgb(pal.accent_primary, 0xFFFFFFu, 145u);
        uint32_t hov_mid = mix_rgb(pal.accent_primary, light_mode ? 0xFFFFFFu : bar_tint,
                                   light_mode ? 55u : 75u);
        uint32_t hov_bot = mix_rgb(pal.accent_primary, 0x000000u, 95u);
        uint32_t hov_bdr = mix_rgb(pal.accent_primary, 0xFFFFFFu, 150u);

        uint32_t run_base = mix_rgb(bar_tint, pal.accent_primary, 95u);
        uint32_t run_top  = mix_rgb(run_base, 0xFFFFFFu, 95u);
        uint32_t run_mid  = run_base;
        uint32_t run_bot  = mix_rgb(run_base, 0x000000u, 80u);
        uint32_t run_bdr  = mix_rgb(pal.accent_primary, 0xFFFFFFu, 115u);

        uint32_t idle_top = mix_rgb(bar_tint, 0xFFFFFFu, light_mode ? 190u : 75u);
        uint32_t idle_mid = mix_rgb(bar_tint, light_mode ? 0xFFFFFFu : 0x000000u,
                                    light_mode ? 95u : 30u);
        uint32_t idle_bot = mix_rgb(bar_tint, 0x000000u, light_mode ? 40u : 95u);
        uint32_t idle_bdr = mix_rgb(bar_tint, light_mode ? 0x000000u : 0xFFFFFFu,
                                    light_mode ? 80u : 105u);

        uint32_t chrome_fg  = light_mode ? 0x0F1C2Bu : 0xFFFFFFu;
        uint32_t chrome_dim = light_mode ? 0x4A6075u : 0x9CB2C9u;
        uint32_t chrome_out = light_mode ? 0x8BA0B5u : 0x62778Du;
        uint32_t accent_hi  = light_mode ? mix_rgb(pal.accent_primary, 0x000000u, 55u)
                                         : mix_rgb(pal.accent_primary, 0xFFFFFFu, 155u);
        uint32_t div_col    = light_mode ? 0x000000u : 0xFFFFFFu;
        uint8_t  div_a      = light_mode ? 38u : 55u;

        auto draw_chrome_label = [&](int32_t lx, int32_t ly, const char* txt,
                                     uint32_t col, float sz, int32_t fb, bool on_accent = false) {
            if (!light_mode || on_accent) {
                draw_shadow_label(cv, font_ptr, lx, ly, txt, col, sz, fb);
            } else {
                cpos::ui::draw_label(cv, font_ptr, lx, ly, txt, col, sz, fb);
            }
        };

        // Desktop shortcuts
        for (int64_t i = 0; i < desk_count; i++) {
            int32_t ix = 28, iy = TOP_BAR_H + 24 + (int32_t)i * 88;
            bool is_dir = (desk_ents[i].type == cpos::sys::TYPE_DIR);
            bool is_cmd = !is_dir && ends_with_ci(desk_ents[i].name, ".cmd");
            draw_soft_shadow(cv, ix, iy, 48, 48, false);
            if (is_dir) {
                draw_aero_pill(cv, ix, iy, 48, 48, 0xFFD87A, 0xD49428, 0x9C6210, 0xFFF0C0, 230, 7);
            } else if (is_cmd) {
                draw_aero_pill(cv, ix, iy, 48, 48, 0x7CF2A8, 0x20A858, 0x106B38, 0xC8FFDC, 230, 7);
                draw_shadow_label(cv, font_ptr, ix + 10, iy + 15, ">_", 0xFFFFFF, 16.0f, 2);
            } else {
                draw_aero_pill(cv, ix, iy, 48, 48, 0x80C8FF, 0x2B7CD6, 0x164E94, 0xCFE8FF, 225, 7);
            }
            draw_shadow_label(cv, font_ptr, ix, iy + 54, desk_ents[i].name, 0xF3F6FA, 13.0f, 1);
        }

        // Snap live preview overlay
        if (dragging >= 0 && snap_preview != 0) {
            int32_t work_h = cv.h - TOP_BAR_H - BOTTOM_BAR_H;
            int32_t px = 6, py = TOP_BAR_H + 6, pw = cv.w - 12, ph = work_h - 12;
            if (snap_preview == 1) {
                pw = (cv.w / 2) - 10;
            } else if (snap_preview == 2) {
                px = (cv.w / 2) + 4;
                pw = cv.w - (cv.w / 2) - 10;
            }
            cpos::ui::fill_alpha(cv, px, py, pw, ph, pal.accent_primary, 70);
            cpos::ui::fill_alpha(cv, px + 2, py + 2, pw - 4, ph - 4, 0xFFFFFFu, 30);
            cv.draw_rect(px, py, pw, ph, 0xFFFFFFu);
            cv.draw_rect(px + 1, py + 1, pw - 2, ph - 2, pal.accent_primary);
        }

        // Client windows in Z-order
        int focus_slot = top_visible_slot();
        for (int zi = 0; zi < z_count; zi++) {
            int slot = z_order[zi];
            const ClientWin& w = wins[slot];
            if (w.minimized) continue;
            bool focused = (slot == focus_slot);

            constexpr int32_t WIN_R = 7;
            int32_t fx = w.x - 2;
            int32_t fy = w.y;
            int32_t fw = w.w + 4;
            int32_t fh = TITLE_H + w.h + 2;

            draw_soft_shadow(cv, fx, fy, fw, fh, focused);

            // Frosted glass titlebar spanning the full aligned window width (fw)
            uint32_t tb_tint = focused ? mix_rgb(glass_slate, pal.accent_primary, 115u) : glass_slate;
            uint8_t  tb_a    = focused ? (light_mode ? 155u : 150u) : (light_mode ? 120u : 130u);
            draw_aero_glass(cv, blur, fx, fy, fw, TITLE_H,
                            tb_tint, tb_a, WIN_R, true, false, true, focused, false);

            // Subtle separator between glass titlebar and client area
            cpos::ui::fill_alpha(cv, w.x, w.y + TITLE_H - 1, w.w, 1, 0x000000, 115);

            // Title text
            uint32_t title_col = focused ? 0xFFFFFFu : 0xC8D6E6u;
            draw_shadow_label(cv, font_ptr, w.x + 10, w.y + 8, w.title, title_col, 14.5f, 2);

            // Minimize (-), Maximize/Restore ([]), and Close (x) buttons
            int32_t nbx = w.x + w.w - 98;
            int32_t mbx = w.x + w.w - 66;
            int32_t cbx = w.x + w.w - 34;
            int32_t bby = w.y + 6;
            bool n_hov = (prev_close_hov == slot && prev_title_btn_hov == 2);
            bool m_hov = (prev_close_hov == slot && prev_title_btn_hov == 1);
            bool c_hov = (prev_close_hov == slot && prev_title_btn_hov == 0);

            draw_aero_pill(cv, nbx, bby, 28, 20,
                           n_hov ? hov_top : idle_top,
                           n_hov ? hov_mid : idle_mid,
                           n_hov ? hov_bot : idle_bot,
                           n_hov ? hov_bdr : idle_bdr,
                           n_hov ? 225 : (focused ? 170 : 120), 4);
            cv.fill_rect(nbx + 9, bby + 13, 10, 2, 0xFFFFFFu);

            draw_aero_pill(cv, mbx, bby, 28, 20,
                           m_hov ? hov_top : idle_top,
                           m_hov ? hov_mid : idle_mid,
                           m_hov ? hov_bot : idle_bot,
                           m_hov ? hov_bdr : idle_bdr,
                           m_hov ? 225 : (focused ? 170 : 120), 4);
            if (w.snap_state == 3) {
                cv.draw_rect(mbx + 11, bby + 5, 8, 6, 0xFFFFFFu);
                cv.draw_rect(mbx + 8, bby + 8, 8, 6, 0xFFFFFFu);
            } else {
                cv.draw_rect(mbx + 9, bby + 6, 10, 8, 0xFFFFFFu);
                cv.fill_rect(mbx + 9, bby + 7, 10, 1, 0xFFFFFFu);
            }

            if (focused || c_hov) {
                draw_aero_pill(cv, cbx, bby, 28, 20,
                               c_hov ? 0xFF8A8A : 0xE66464,
                               c_hov ? 0xE03030 : 0xB82828,
                               c_hov ? 0xA81414 : 0x821414,
                               0xFFCCCC, 235, 4);
            } else {
                draw_aero_pill(cv, cbx, bby, 28, 20,
                               0x7A8C9E, 0x4A5B6E, 0x2C3846, 0xA8BCD0, 170, 4);
            }
            draw_shadow_label(cv, font_ptr, cbx + 10, bby + 2, "x", 0xFFFFFF, 14.0f, 2);

            // Client surface clipped cleanly to the rounded bottom corners
            blit_surface_rounded(cv, w.pixels, w.x, w.y + TITLE_H, w.w, w.h, TITLE_H, WIN_R);

            // Single continuous rounded Aero glass border around top, sides, and bottom
            draw_window_frame_border(cv, fx, fy, fw, fh, WIN_R, focused, pal.accent_primary);
        }

        // Top Bar
        if (rects_overlap(dx0, dy0, dx1, dy1, 0, 0, cv.w, TOP_BAR_H)) {
            draw_aero_glass(cv, blur, 0, 0, cv.w, TOP_BAR_H,
                            bar_tint, glass_a, 0, false, false, true, false, false);
            cpos::ui::fill_alpha(cv, 0, 0, cv.w, 1, 0xFFFFFF, 95);
            cpos::ui::fill_alpha(cv, 0, TOP_BAR_H - 2, cv.w, 1, 0xFFFFFF, 45);
            cpos::ui::fill_alpha(cv, 0, TOP_BAR_H - 1, cv.w, 1, 0x000000, 140);

            // Logo launcher button
            if (menu_open) {
                draw_aero_pill(cv, LOGO_BTN_X, LOGO_BTN_Y, LOGO_BTN_W, LOGO_BTN_H,
                               act_top, act_mid, act_bot, act_bdr, 220, 6);
            } else if (prev_logo_hov) {
                draw_aero_pill(cv, LOGO_BTN_X, LOGO_BTN_Y, LOGO_BTN_W, LOGO_BTN_H,
                               hov_top, hov_mid, hov_bot, hov_bdr, 175, 6);
            } else {
                draw_aero_pill(cv, LOGO_BTN_X, LOGO_BTN_Y, LOGO_BTN_W, LOGO_BTN_H,
                               idle_top, idle_mid, idle_bot, idle_bdr, 80, 6);
            }

            if (logo_img.valid()) {
                int32_t lx = LOGO_BTN_X + (LOGO_BTN_W - logo_img.width) / 2;
                int32_t ly = LOGO_BTN_Y + (LOGO_BTN_H - logo_img.height) / 2;
                cpos::ui::draw_bitmap(cv, logo_img, lx, ly);
            } else {
                draw_fallback_logo(cv, LOGO_BTN_X + (LOGO_BTN_W - 24) / 2,
                                   LOGO_BTN_Y + (LOGO_BTN_H - 24) / 2);
            }

            // Larger time-only Aero pill (click to open Clock & Calendar flyout)
            cpos::sys::RtcTime loc = get_local_time();
            char time_str[24];
            format_time_only(loc, use_24h, false, time_str, sizeof(time_str));
            int32_t tw = cpos::ui::measure_label(font_ptr, time_str, 16.0f, 2);
            clk_btn_w = tw + 22;
            int32_t clk_btn_x = cv.w - clk_btn_w - 6;

            // Audio tray pill (anchored 6px left of the clock pill)
            int32_t vol_btn_x = clk_btn_x - VOL_BTN_W - 6;
            if (vol_open) {
                draw_aero_pill(cv, vol_btn_x, LOGO_BTN_Y, VOL_BTN_W, LOGO_BTN_H,
                                act_top, act_mid, act_bot, act_bdr, 220, 6);
            } else if (prev_vol_hov) {
                draw_aero_pill(cv, vol_btn_x, LOGO_BTN_Y, VOL_BTN_W, LOGO_BTN_H,
                                hov_top, hov_mid, hov_bot, hov_bdr, 175, 6);
            } else {
                draw_aero_pill(cv, vol_btn_x, LOGO_BTN_Y, VOL_BTN_W, LOGO_BTN_H,
                                idle_top, idle_mid, idle_bot, idle_bdr, 75, 6);
            }

            int vidx = pick_vol_icon(audio);
            if (vol_icons[vidx].valid()) {
                int32_t ix = vol_btn_x + (VOL_BTN_W - vol_icons[vidx].width) / 2;
                int32_t iy = LOGO_BTN_Y + (LOGO_BTN_H - vol_icons[vidx].height) / 2;
                cpos::ui::draw_bitmap(cv, vol_icons[vidx], ix, iy);
            } else {
                draw_fallback_vol_icon(cv, vidx,
                                        vol_btn_x + (VOL_BTN_W - 20) / 2,
                                        LOGO_BTN_Y + (LOGO_BTN_H - 20) / 2);
            }

            bool clk_lit = (cal_open || prev_clock_hov);
            if (cal_open) {
                draw_aero_pill(cv, clk_btn_x, LOGO_BTN_Y, clk_btn_w, LOGO_BTN_H,
                               act_top, act_mid, act_bot, act_bdr, 220, 6);
            } else if (prev_clock_hov) {
                draw_aero_pill(cv, clk_btn_x, LOGO_BTN_Y, clk_btn_w, LOGO_BTN_H,
                               hov_top, hov_mid, hov_bot, hov_bdr, 175, 6);
            } else {
                draw_aero_pill(cv, clk_btn_x, LOGO_BTN_Y, clk_btn_w, LOGO_BTN_H,
                               idle_top, idle_mid, idle_bot, idle_bdr, 75, 6);
            }
            draw_chrome_label(clk_btn_x + 11, LOGO_BTN_Y + 6,
                              time_str, clk_lit ? 0xFFFFFFu : chrome_fg, 16.0f, 2, clk_lit);
        }

        // Floating Aero Glass Launcher Menu
        if (menu_open && rects_overlap(dx0, dy0, dx1, dy1,
                                       MENU_X - 4, MENU_Y - 4,
                                       MENU_X + MENU_W + 12, MENU_Y + MENU_H + 12)) {
            draw_soft_shadow(cv, MENU_X, MENU_Y, MENU_W, MENU_H, true);
            draw_aero_glass(cv, blur, MENU_X, MENU_Y, MENU_W, MENU_H,
                            fly_tint, fly_a, 8, true, true, false, true, true);

            draw_chrome_label(MENU_X + 16, MENU_Y + 14, active_user, chrome_fg, 15.0f, 2);
            cpos::ui::fill_alpha(cv, MENU_X + 12, MENU_Y + 38, MENU_W - 24, 1, div_col, div_a);

            struct Tile {
                int32_t ox;
                const char* tag;
                uint32_t top, mid, bot, bdr;
            };
            Tile tiles[4] = {
                { 12,  "FM",   0x6AC0FF, 0x2478CF, 0x18579E, 0xB8E2FF }, // Blue
                { 78,  "TERM", 0xFFD87A, 0xD49428, 0xA86B14, 0xFFF0C2 }, // Gold
                { 144, "SET",  0x7DE38C, 0x2D9E4D, 0x1D7536, 0xC6F6CE }, // Green
                { 210, "INFO", 0xD8E4F0, 0x7A8E9E, 0x4A5B6B, 0xEEF5FC }  // Silver
            };
            for (int t = 0; t < 4; t++) {
                int32_t tx = MENU_X + tiles[t].ox;
                int32_t ty = MENU_Y + 48;
                bool hov = hit(mx, my, tx, ty, 58, 58);
                if (hov) {
                    draw_aero_pill(cv, tx, ty, 58, 58,
                                   act_top, act_mid, act_bot, act_bdr, 215, 7);
                } else {
                    draw_aero_pill(cv, tx, ty, 58, 58,
                                   idle_top, idle_mid, idle_bot, idle_bdr, 120, 7);
                }
                draw_aero_pill(cv, tx + 13, ty + 8, 32, 26,
                               tiles[t].top, tiles[t].mid, tiles[t].bot, tiles[t].bdr, 235, 5);
                int32_t tw = cpos::ui::measure_label(font_ptr, tiles[t].tag, 12.0f, 1);
                draw_chrome_label(tx + (58 - tw) / 2, ty + 39,
                                  tiles[t].tag, hov ? 0xFFFFFFu : chrome_fg, 12.0f, 1, hov);
            }

            {
                int32_t tx = MENU_X + 12;
                int32_t ty = MENU_Y + 114;
                bool hov = hit(mx, my, tx, ty, 58, 58);
                if (hov) {
                    draw_aero_pill(cv, tx, ty, 58, 58, act_top, act_mid, act_bot, act_bdr, 215, 7);
                } else {
                    draw_aero_pill(cv, tx, ty, 58, 58, idle_top, idle_mid, idle_bot, idle_bdr, 120, 7);
                }
                draw_aero_pill(cv, tx + 13, ty + 8, 32, 26, 0x7CF2E8, 0x1DA8A0, 0x106B68, 0xC8FFF8, 235, 5);
                int32_t tw = cpos::ui::measure_label(font_ptr, "MON", 12.0f, 1);
                draw_chrome_label(tx + (58 - tw) / 2, ty + 39, "MON", hov ? 0xFFFFFFu : chrome_fg, 12.0f, 1, hov);
            }

            struct Tile2 {
                int32_t ox;
                const char* tag;
                uint32_t top, mid, bot, bdr;
            };
            Tile2 row2[2] = {
                { 78,  "EDIT", 0xC8A8FF, 0x7A4CE0, 0x4E28A8, 0xEAD8FF },
                { 144, "CALC", 0xFFB088, 0xE06830, 0xA84214, 0xFFE0CC }
            };
            for (int t = 0; t < 2; t++) {
                int32_t tx = MENU_X + row2[t].ox;
                int32_t ty = MENU_Y + 114;
                bool hov = hit(mx, my, tx, ty, 58, 58);
                if (hov) {
                    draw_aero_pill(cv, tx, ty, 58, 58, act_top, act_mid, act_bot, act_bdr, 215, 7);
                } else {
                    draw_aero_pill(cv, tx, ty, 58, 58, idle_top, idle_mid, idle_bot, idle_bdr, 120, 7);
                }
                draw_aero_pill(cv, tx + 13, ty + 8, 32, 26,
                               row2[t].top, row2[t].mid, row2[t].bot, row2[t].bdr, 235, 5);
                int32_t tw = cpos::ui::measure_label(font_ptr, row2[t].tag, 12.0f, 1);
                draw_chrome_label(tx + (58 - tw) / 2, ty + 39, row2[t].tag,
                                  hov ? 0xFFFFFFu : chrome_fg, 12.0f, 1, hov);
            }

            if (power_open) {
                int32_t py = MENU_Y + MENU_H - 40 - 96;
                uint32_t pop_bg  = mix_rgb(light_mode ? 0xF0F6FCu : 0x070E17u, pal.accent_primary, 45u);
                uint32_t pop_bdr = mix_rgb(pal.accent_primary, light_mode ? 0x000000u : 0xFFFFFFu, 75u);
                cpos::ui::fill_alpha(cv, MENU_X + 6, py, MENU_W - 12, 96, pop_bg, 200);
                cv.draw_rect(MENU_X + 6, py, MENU_W - 12, 96, pop_bdr);
                const char* pitems[3] = { "Shut Down", "Restart", "Log Out" };
                for (int p = 0; p < 3; p++) {
                    int32_t ry = py + p * 32;
                    bool ph = hit(mx, my, MENU_X + 6, ry, MENU_W - 12, 32);
                    if (ph) {
                        draw_aero_pill(cv, MENU_X + 8, ry + 2, MENU_W - 16, 28,
                                       act_top, act_mid, act_bot, act_bdr, 210, 4);
                    }
                    draw_chrome_label(MENU_X + 18, ry + 8, pitems[p],
                                      ph ? 0xFFFFFFu : chrome_fg, 14.0f, 2, ph);
                }
            }

            int32_t pbtn_y = MENU_Y + MENU_H - 40;
            bool phov = hit(mx, my, MENU_X, pbtn_y, MENU_W, 40);
            bool plit = (power_open || phov);
            if (power_open) {
                draw_aero_pill(cv, MENU_X + 6, pbtn_y + 4, MENU_W - 12, 32,
                               act_top, act_mid, act_bot, act_bdr, 215, 5);
            } else if (phov) {
                draw_aero_pill(cv, MENU_X + 6, pbtn_y + 4, MENU_W - 12, 32,
                               hov_top, hov_mid, hov_bot, hov_bdr, 185, 5);
            } else {
                draw_aero_pill(cv, MENU_X + 6, pbtn_y + 4, MENU_W - 12, 32,
                               idle_top, idle_mid, idle_bot, idle_bdr, 135, 5);
            }
            draw_chrome_label(MENU_X + 18, pbtn_y + 12, "Power Options",
                              plit ? 0xFFFFFFu : chrome_fg, 14.0f, 2, plit);
        }

        // Floating Aero Glass Clock & Calendar Flyout
        int32_t cal_x = cv.w - CAL_W - 6;
        int32_t cal_y = TOP_BAR_H + 6;
        if (cal_open && rects_overlap(dx0, dy0, dx1, dy1,
                                      cal_x - 6, cal_y - 6,
                                      cal_x + CAL_W + 14, cal_y + CAL_H + 14)) {
            draw_soft_shadow(cv, cal_x, cal_y, CAL_W, CAL_H, true);
            draw_aero_glass(cv, blur, cal_x, cal_y, CAL_W, CAL_H,
                            fly_tint, fly_a, 8, true, true, false, true, true);

            cpos::sys::RtcTime loc = get_local_time();

            // Enlarged live clock with seconds
            char big_time[24];
            format_time_only(loc, use_24h, true, big_time, sizeof(big_time));
            draw_chrome_label(cal_x + 16, cal_y + 12, big_time, chrome_fg, 28.0f, 3);

            // Full date beneath clock (tinted to accent)
            char date_str[48];
            format_long_date(loc, date_str, sizeof(date_str));
            draw_chrome_label(cal_x + 16, cal_y + 47, date_str, accent_hi, 13.5f, 1);

            cpos::ui::fill_alpha(cv, cal_x + 14, cal_y + 72, CAL_W - 28, 1, div_col, div_a);

            // Month navigation header (<  December 2026  >)
            int32_t nav_y = cal_y + 82;
            bool prev_hov = hit(mx, my, cal_x + 14, nav_y, 26, 24);
            bool next_hov = hit(mx, my, cal_x + CAL_W - 40, nav_y, 26, 24);

            if (prev_hov) {
                draw_aero_pill(cv, cal_x + 14, nav_y, 26, 24,
                               act_top, act_mid, act_bot, act_bdr, 215, 5);
            } else {
                draw_aero_pill(cv, cal_x + 14, nav_y, 26, 24,
                               idle_top, idle_mid, idle_bot, idle_bdr, 130, 5);
            }
            draw_chrome_label(cal_x + 23, nav_y + 4, "<",
                              prev_hov ? 0xFFFFFFu : chrome_fg, 14.0f, 2, prev_hov);

            if (next_hov) {
                draw_aero_pill(cv, cal_x + CAL_W - 40, nav_y, 26, 24,
                               act_top, act_mid, act_bot, act_bdr, 215, 5);
            } else {
                draw_aero_pill(cv, cal_x + CAL_W - 40, nav_y, 26, 24,
                               idle_top, idle_mid, idle_bot, idle_bdr, 130, 5);
            }
            draw_chrome_label(cal_x + CAL_W - 31, nav_y + 4, ">",
                              next_hov ? 0xFFFFFFu : chrome_fg, 14.0f, 2, next_hov);

            char my_str[32];
            format_month_year(cal_view_year, cal_view_month, my_str, sizeof(my_str));
            int32_t my_w = cpos::ui::measure_label(font_ptr, my_str, 14.5f, 2);
            bool title_hov = hit(mx, my, cal_x + 44, nav_y, CAL_W - 88, 24);
            draw_chrome_label(cal_x + (CAL_W - my_w) / 2, nav_y + 4,
                              my_str, title_hov ? accent_hi : chrome_fg, 14.5f, 2);

            // Weekday column headers
            static constexpr const char* WD[7] = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" };
            int32_t grid_x = cal_x + 13;
            int32_t col_w = 38;
            int32_t wd_y = cal_y + 114;
            for (int c = 0; c < 7; c++) {
                int32_t ww = cpos::ui::measure_label(font_ptr, WD[c], 12.5f, 1);
                draw_chrome_label(grid_x + c * col_w + (col_w - ww) / 2, wd_y,
                                  WD[c], chrome_dim, 12.5f, 1);
            }

            // 6x7 Month calendar grid
            int first_dow = cal_day_of_week(cal_view_year, cal_view_month, 1);
            int cur_days  = cal_days_in_month(cal_view_year, cal_view_month);
            int prev_m = (cal_view_month == 1) ? 12 : (cal_view_month - 1);
            int prev_y = (cal_view_month == 1) ? (cal_view_year - 1) : cal_view_year;
            int prev_days = cal_days_in_month(prev_y, prev_m);

            int32_t grid_y = cal_y + 136;
            int32_t row_h = 28;
            for (int cell = 0; cell < 42; cell++) {
                int r = cell / 7;
                int c = cell % 7;
                int day_num = cell - first_dow + 1;
                bool in_month = true;
                if (day_num < 1) {
                    day_num = prev_days + day_num;
                    in_month = false;
                } else if (day_num > cur_days) {
                    day_num = day_num - cur_days;
                    in_month = false;
                }

                int32_t cx = grid_x + c * col_w;
                int32_t cy = grid_y + r * row_h;
                bool is_today = in_month &&
                                (cal_view_year == (int)loc.year) &&
                                (cal_view_month == (int)loc.month) &&
                                (day_num == (int)loc.day);
                bool cell_hov = hit(mx, my, cx + 2, cy + 1, col_w - 4, row_h - 3);
                bool cell_lit = is_today || (cell_hov && in_month);

                if (is_today) {
                    draw_aero_pill(cv, cx + 2, cy + 1, col_w - 4, row_h - 3,
                                   act_top, act_mid, act_bot, act_bdr, 235, 5);
                } else if (cell_hov && in_month) {
                    draw_aero_pill(cv, cx + 2, cy + 1, col_w - 4, row_h - 3,
                                   hov_top, hov_mid, hov_bot, hov_bdr, 155, 5);
                }

                char dstr[4];
                int dp = 0;
                u32_append(dstr, dp, sizeof(dstr), (uint32_t)day_num, false);
                int32_t dw = cpos::ui::measure_label(font_ptr, dstr, 13.5f, 1);
                uint32_t dcol = cell_lit ? 0xFFFFFFu : (in_month ? chrome_fg : chrome_out);
                draw_chrome_label(cx + (col_w - dw) / 2, cy + 6, dstr, dcol, 13.5f, 1, cell_lit);
            }
        }

        // Floating Aero Glass Volume Flyout
        {
            int32_t vol_btn_x = (cv.w - clk_btn_w - 6) - VOL_BTN_W - 6;
            int32_t vol_x = iclamp(vol_btn_x + VOL_BTN_W - VOL_FLY_W, 6, cv.w - VOL_FLY_W - 6);
            int32_t vol_y = TOP_BAR_H + 6;

            if (vol_open && rects_overlap(dx0, dy0, dx1, dy1,
                                        vol_x - 6, vol_y - 6,
                                        vol_x + VOL_FLY_W + 14, vol_y + VOL_FLY_H + 14)) {
                draw_soft_shadow(cv, vol_x, vol_y, VOL_FLY_W, VOL_FLY_H, true);
                draw_aero_glass(cv, blur, vol_x, vol_y, VOL_FLY_W, VOL_FLY_H,
                                fly_tint, fly_a, 8, true, true, false, true, true);

                // Header: "Volume" + live percentage or status
                draw_chrome_label(vol_x + 14, vol_y + 13, "Volume", chrome_fg, 15.0f, 2);

                char status_str[16];
                int sp = 0;
                status_str[0] = '\0';
                uint32_t status_col = accent_hi;
                if (!audio.online) {
                    str_append(status_str, sp, sizeof(status_str), "Offline");
                    status_col = 0xFFC436u;
                } else if (audio.muted || audio.volume == 0) {
                    str_append(status_str, sp, sizeof(status_str), "Muted");
                    status_col = 0xFF7A7Au;
                } else {
                    u32_append(status_str, sp, sizeof(status_str), (uint32_t)audio.volume, false);
                    str_append(status_str, sp, sizeof(status_str), "%");
                }
                int32_t sw_lbl = cpos::ui::measure_label(font_ptr, status_str, 14.5f, 2);
                draw_chrome_label(vol_x + VOL_FLY_W - sw_lbl - 14, vol_y + 13,
                                status_str, status_col, 14.5f, 2);

                cpos::ui::fill_alpha(cv, vol_x + 14, vol_y + 40, VOL_FLY_W - 28, 1, div_col, div_a);

                if (audio.online) {
                    int32_t slider_x = vol_x + 58;
                    int32_t slider_y = vol_y + 58;
                    int32_t slider_w = VOL_FLY_W - 74;

                    // Mute toggle Aero pill on the left
                    bool mute_hov = hit(mx, my, vol_x + 14, slider_y, 34, 28);
                    if (audio.muted) {
                        draw_aero_pill(cv, vol_x + 14, slider_y, 34, 28,
                                        0xE86868, 0xB82828, 0x821414, 0xFFCCCC, 210, 6);
                    } else if (mute_hov) {
                        draw_aero_pill(cv, vol_x + 14, slider_y, 34, 28,
                                        hov_top, hov_mid, hov_bot, hov_bdr, 185, 6);
                    } else {
                        draw_aero_pill(cv, vol_x + 14, slider_y, 34, 28,
                                        idle_top, idle_mid, idle_bot, idle_bdr, 125, 6);
                    }

                    int vidx = pick_vol_icon(audio);
                    if (vol_icons[vidx].valid()) {
                        int32_t ix = vol_x + 14 + (34 - vol_icons[vidx].width) / 2;
                        int32_t iy = slider_y + (28 - vol_icons[vidx].height) / 2;
                        cpos::ui::draw_bitmap(cv, vol_icons[vidx], ix, iy);
                    } else {
                        draw_fallback_vol_icon(cv, vidx, vol_x + 21, slider_y + 4);
                    }

                    // Recessed glass slider track
                    int32_t track_y = slider_y + 10;
                    int32_t track_h = 8;
                    draw_aero_pill(cv, slider_x, track_y, slider_w, track_h,
                                    light_mode ? 0x9CB0C4 : 0x0A121C,
                                    light_mode ? 0xB4C6D8 : 0x101C2A,
                                    light_mode ? 0xCFDCE8 : 0x1A2A3C,
                                    idle_bdr, 200, 4);

                    // Filled accent progress bar
                    int32_t eff_vol = audio.muted ? 0 : audio.volume;
                    int32_t fill_w = (eff_vol * slider_w) / 100;
                    if (fill_w >= 6) {
                        draw_aero_pill(cv, slider_x, track_y, fill_w, track_h,
                                        act_top, act_mid, act_bot, act_bdr, 235, 4);
                    }

                    // Glossy Aero slider thumb knob
                    int32_t knob_w = 14;
                    int32_t knob_h = 20;
                    int32_t knob_x = slider_x + (eff_vol * (slider_w - knob_w)) / 100;
                    int32_t knob_y = slider_y + 4;
                    bool knob_hov = vol_dragging || hit(mx, my, knob_x - 3, knob_y - 2, knob_w + 6, knob_h + 4);
                    if (knob_hov) {
                        draw_aero_pill(cv, knob_x, knob_y, knob_w, knob_h,
                                        act_top, act_mid, act_bot, act_bdr, 245, 5);
                    } else {
                        draw_aero_pill(cv, knob_x, knob_y, knob_w, knob_h,
                                        0xF2F7FC, 0xB8CCE0, 0x7A94AE, 0xFFFFFF, 240, 5);
                    }

                    // Footer label
                    draw_chrome_label(vol_x + 14, vol_y + 102,
                                    "Audio Output (AC97)", chrome_dim, 12.5f, 1);
                } else {
                    // Driver missing / crashed state
                    if (vol_icons[VOL_ICON_NONE].valid()) {
                        cpos::ui::draw_bitmap(cv, vol_icons[VOL_ICON_NONE], vol_x + 16, vol_y + 56);
                    } else {
                        draw_fallback_vol_icon(cv, VOL_ICON_NONE, vol_x + 16, vol_y + 56);
                    }
                    draw_chrome_label(vol_x + 46, vol_y + 53,
                                    "No audio driver loaded", chrome_fg, 13.5f, 1);
                    draw_chrome_label(vol_x + 46, vol_y + 72,
                                    "Audio service is offline.", chrome_dim, 12.5f, 1);

                    // Retry Aero pill
                    int32_t rbx = vol_x + VOL_FLY_W - 84;
                    int32_t rby = vol_y + VOL_FLY_H - 36;
                    bool rhov = hit(mx, my, rbx, rby, 70, 24);
                    draw_aero_pill(cv, rbx, rby, 70, 24,
                                    rhov ? act_top : idle_top,
                                    rhov ? act_mid : idle_mid,
                                    rhov ? act_bot : idle_bot,
                                    rhov ? act_bdr : idle_bdr,
                                    rhov ? 215 : 140, 5);
                    int32_t rw_lbl = cpos::ui::measure_label(font_ptr, "Retry", 13.0f, 1);
                    draw_chrome_label(rbx + (70 - rw_lbl) / 2, rby + 5,
                                    "Retry", rhov ? 0xFFFFFFu : chrome_fg, 13.0f, 1, rhov);
                }
            }
        }

        // Bottom Aero Glass Taskbar (App Bar)
        int32_t bar_y = cv.h - BOTTOM_BAR_H;
        if (rects_overlap(dx0, dy0, dx1, dy1, 0, bar_y, cv.w, cv.h)) {
            draw_aero_glass(cv, blur, 0, bar_y, cv.w, BOTTOM_BAR_H,
                            bar_tint, glass_a, 0, false, false, true, false, false);
            cpos::ui::fill_alpha(cv, 0, bar_y,     cv.w, 1, 0x000000, 140);
            cpos::ui::fill_alpha(cv, 0, bar_y + 1, cv.w, 1, 0xFFFFFF, 90);

            int32_t btn_y = bar_y + 8;
            int32_t btn_h = BOTTOM_BAR_H - 16;

            DockEntry entries[MAX_WINDOWS + 4]{};
            int entry_count = build_dock_entries(wins, MAX_WINDOWS, z_order, z_count,
                                                 entries, MAX_WINDOWS + 4);
            for (int i = 0; i < entry_count; i++) {
                bool hov = hit(mx, my, entries[i].x, btn_y, entries[i].w, btn_h);
                char btn_label[40];
                cpos::gui::str_copy(btn_label, entries[i].label, sizeof(btn_label));
                if (entries[i].count > 1) {
                    int len = cpos::gui::str_len(btn_label);
                    if (len + 4 < (int)sizeof(btn_label)) {
                        btn_label[len++] = ' ';
                        btn_label[len++] = '(';
                        btn_label[len++] = (char)('0' + (entries[i].count % 10));
                        btn_label[len++] = ')';
                        btn_label[len] = '\0';
                    }
                }

                bool btn_lit = (entries[i].any_focused || hov);
                if (entries[i].any_focused) {
                    draw_aero_pill(cv, entries[i].x, btn_y, entries[i].w, btn_h,
                                   act_top, act_mid, act_bot, act_bdr, 225, 5);
                } else if (hov) {
                    draw_aero_pill(cv, entries[i].x, btn_y, entries[i].w, btn_h,
                                   hov_top, hov_mid, hov_bot, hov_bdr, 180, 5);
                } else if (entries[i].count > 0) {
                    draw_aero_pill(cv, entries[i].x, btn_y, entries[i].w, btn_h,
                                   run_top, run_mid, run_bot, run_bdr, 150, 5);
                } else {
                    draw_aero_pill(cv, entries[i].x, btn_y, entries[i].w, btn_h,
                                   idle_top, idle_mid, idle_bot, idle_bdr, 95, 5);
                }

                int32_t lw = cpos::ui::measure_label(font_ptr, btn_label, 14.0f, 2);
                int32_t lx = entries[i].x + imax(10, (entries[i].w - lw) / 2);
                draw_chrome_label(lx, btn_y + 8, btn_label,
                                  btn_lit ? 0xFFFFFFu : chrome_fg, 14.0f, 2, btn_lit);

                if (entries[i].count > 0) {
                    uint32_t ind_col = entries[i].any_focused
                                       ? mix_rgb(pal.accent_primary, 0xFFFFFFu, 175u)
                                       : mix_rgb(pal.accent_primary, 0xFFFFFFu, 85u);
                    cv.fill_rect(entries[i].x + 12, btn_y + btn_h - 3, entries[i].w - 24, 2, ind_col);
                }
            }
        }

        cpos::ui::draw_cursor_image(cv, cursor, mx, my);
        present_rect(lfb, back, cv.w, cv.h, cv.stride, dx0, dy0, dx1, dy1);
        dirty = false;
    }
}