#include <cpos/ui.hpp>
#include <cpos/syscall.hpp>
#include <string.h>

namespace cpos::ui {
    namespace {
        inline int32_t ui_max(int32_t a, int32_t b) { return a > b ? a : b; }
        inline int32_t ui_min(int32_t a, int32_t b) { return a < b ? a : b; }
        inline int32_t ui_clamp(int32_t v, int32_t lo, int32_t hi) {
            return v < lo ? lo : (v > hi ? hi : v);
        }

        uint32_t isqrt32(uint32_t n) {
            uint32_t r = 0;
            uint32_t bit = 1u << 30;
            while (bit > n) bit >>= 2;
            while (bit != 0) {
                if (n >= r + bit) {
                    n -= r + bit;
                    r = (r >> 1) + bit;
                } else {
                    r >>= 1;
                }
                bit >>= 2;
            }
            return r;
        }

        inline uint32_t mix_dst_src(uint32_t dst, uint32_t src, uint32_t a) {
            if (a == 0) return dst;
            if (a >= 255) return src & 0x00FFFFFFu;
            uint32_t inv = 255u - a;
            uint32_t r = (((src >> 16) & 0xFFu) * a + ((dst >> 16) & 0xFFu) * inv + 127u) / 255u;
            uint32_t g = (((src >> 8) & 0xFFu) * a + ((dst >> 8) & 0xFFu) * inv + 127u) / 255u;
            uint32_t b = ((src & 0xFFu) * a + (dst & 0xFFu) * inv + 127u) / 255u;
            return (r << 16) | (g << 8) | b;
        }

        inline uint32_t add_white(uint32_t col, uint32_t a) {
            return mix_dst_src(col, 0xFFFFFFu, a);
        }

        inline uint32_t sub_black(uint32_t col, uint32_t a) {
            return mix_dst_src(col, 0x000000u, a);
        }

        void get_clip(const gui::Surface& cv, int32_t& cx0, int32_t& cy0, int32_t& cx1, int32_t& cy1) {
            cx0 = ui_max(0, cv.clip_x0);
            cy0 = ui_max(0, cv.clip_y0);
            cx1 = (cv.clip_x1 > 0 && cv.clip_x1 < cv.w) ? cv.clip_x1 : cv.w;
            cy1 = (cv.clip_y1 > 0 && cv.clip_y1 < cv.h) ? cv.clip_y1 : cv.h;
        }

        bool contains(const char* s, const char* sub) {
            if (!s || !sub || !sub[0]) return false;
            size_t n = strlen(sub);
            for (size_t i = 0; s[i]; i++) {
                if (strncmp(s + i, sub, n) == 0) return true;
            }
            return false;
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

        uint16_t rd_u16(const uint8_t* p) {
            return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
        }

        uint32_t rd_u32(const uint8_t* p) {
            return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        }

        int32_t rd_i32(const uint8_t* p) {
            return (int32_t)rd_u32(p);
        }

        int32_t parse_int_after(const char* buf, const char* key, int32_t fallback) {
            int klen = 0;
            while (key[klen]) klen++;
            for (int i = 0; buf[i]; i++) {
                bool match = true;
                for (int j = 0; j < klen; j++) {
                    if (buf[i + j] != key[j]) { match = false; break; }
                }
                if (match) {
                    const char* p = buf + i + klen;
                    bool neg = false;
                    if (*p == '-') { neg = true; p++; }
                    else if (*p == '+') { p++; }
                    if (*p < '0' || *p > '9') return fallback;
                    int32_t val = 0;
                    while (*p >= '0' && *p <= '9') {
                        val = val * 10 + (*p - '0');
                        p++;
                    }
                    return neg ? -val : val;
                }
            }
            return fallback;
        }

        void str_append_cap(char* dst, int& p, int cap, const char* s) {
            while (*s && p < cap - 1) dst[p++] = *s++;
            dst[p] = '\0';
        }

        void append_u32_pad_cap(char* out, int& p, int cap, uint32_t v, bool pad2) {
            char tmp[12];
            int len = 0;
            if (v == 0) tmp[len++] = '0';
            else { while (v > 0) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; } }
            if (pad2 && len < 2 && p < cap - 1) out[p++] = '0';
            for (int i = len - 1; i >= 0 && p < cap - 1; i--) out[p++] = tmp[i];
            out[p] = '\0';
        }

        bool read_exact(uint64_t fd, uint8_t* dst, size_t len) {
            size_t got = 0;
            while (got < len) {
                int64_t n = sys::read(fd, dst + got, (uint64_t)(len - got));
                if (n <= 0) return false;
                got += (size_t)n;
            }
            return true;
        }

        bool skip_exact(uint64_t fd, size_t len) {
            uint8_t scratch[256];
            size_t skipped = 0;
            while (skipped < len) {
                size_t chunk = len - skipped;
                if (chunk > sizeof(scratch)) chunk = sizeof(scratch);
                if (!read_exact(fd, scratch, chunk)) return false;
                skipped += chunk;
            }
            return true;
        }

        // Premultiplied area-averaged (downscale) / bilinear (upscale) sampler for crisp anti-aliased scaling
        uint32_t sample_bitmap_smooth(const Bitmap& bmp,
                                      int32_t bx0, int32_t by0, int32_t bw, int32_t bh,
                                      int32_t lx, int32_t ly, int32_t dw, int32_t dh) {
            if (dw < bw || dh < bh) {
                int32_t fx0 = (int32_t)(((int64_t)lx * bw * 256) / dw);
                int32_t fx1 = (int32_t)(((int64_t)(lx + 1) * bw * 256) / dw);
                int32_t fy0 = (int32_t)(((int64_t)ly * bh * 256) / dh);
                int32_t fy1 = (int32_t)(((int64_t)(ly + 1) * bh * 256) / dh);
                if (fx1 <= fx0) fx1 = fx0 + 1;
                if (fy1 <= fy0) fy1 = fy0 + 1;

                int32_t ix0 = ui_clamp(fx0 >> 8, 0, bw - 1);
                int32_t ix1 = ui_clamp((fx1 - 1) >> 8, ix0, bw - 1);
                int32_t iy0 = ui_clamp(fy0 >> 8, 0, bh - 1);
                int32_t iy1 = ui_clamp((fy1 - 1) >> 8, iy0, bh - 1);

                uint64_t acc_w = 0, acc_a = 0, acc_r = 0, acc_g = 0, acc_b = 0;
                for (int32_t sy = iy0; sy <= iy1; sy++) {
                    int32_t wy = ui_min(fy1, (sy + 1) << 8) - ui_max(fy0, sy << 8);
                    if (wy <= 0) continue;
                    const uint32_t* srow = bmp.pixels + (uint64_t)(by0 + sy) * (uint64_t)bmp.width + bx0;
                    for (int32_t sx = ix0; sx <= ix1; sx++) {
                        int32_t wx = ui_min(fx1, (sx + 1) << 8) - ui_max(fx0, sx << 8);
                        if (wx <= 0) continue;
                        uint32_t argb = srow[sx];
                        uint64_t w = (uint64_t)wx * (uint64_t)wy;
                        uint64_t a = argb >> 24;
                        uint64_t wa = w * a;
                        acc_w += w;
                        acc_a += wa;
                        acc_r += wa * ((argb >> 16) & 0xFFu);
                        acc_g += wa * ((argb >> 8) & 0xFFu);
                        acc_b += wa * (argb & 0xFFu);
                    }
                }
                if (acc_w == 0 || acc_a == 0) return 0;
                uint32_t out_a = (uint32_t)((acc_a + acc_w / 2) / acc_w);
                if (out_a > 255u) out_a = 255u;
                uint32_t out_r = (uint32_t)((acc_r + acc_a / 2) / acc_a);
                uint32_t out_g = (uint32_t)((acc_g + acc_a / 2) / acc_a);
                uint32_t out_b = (uint32_t)((acc_b + acc_a / 2) / acc_a);
                return (out_a << 24) | (out_r << 16) | (out_g << 8) | out_b;
            }

            // Bilinear interpolation for 1:1 or upscaling
            int32_t u = (dw > 1) ? (int32_t)(((int64_t)lx * (bw - 1) * 256) / (dw - 1)) : 0;
            int32_t v = (dh > 1) ? (int32_t)(((int64_t)ly * (bh - 1) * 256) / (dh - 1)) : 0;
            int32_t x0 = ui_clamp(u >> 8, 0, bw - 1);
            int32_t y0 = ui_clamp(v >> 8, 0, bh - 1);
            int32_t x1 = ui_min(x0 + 1, bw - 1);
            int32_t y1 = ui_min(y0 + 1, bh - 1);
            uint32_t fx = (uint32_t)(u & 255);
            uint32_t fy = (uint32_t)(v & 255);
            uint32_t w00 = (256u - fx) * (256u - fy);
            uint32_t w10 = fx * (256u - fy);
            uint32_t w01 = (256u - fx) * fy;
            uint32_t w11 = fx * fy;

            const uint32_t* r0 = bmp.pixels + (uint64_t)(by0 + y0) * (uint64_t)bmp.width + bx0;
            const uint32_t* r1 = bmp.pixels + (uint64_t)(by0 + y1) * (uint64_t)bmp.width + bx0;
            uint32_t p[4] = { r0[x0], r0[x1], r1[x0], r1[x1] };
            uint32_t w[4] = { w00, w10, w01, w11 };

            uint64_t acc_a = 0, acc_r = 0, acc_g = 0, acc_b = 0;
            for (int i = 0; i < 4; i++) {
                uint64_t a = p[i] >> 24;
                uint64_t wa = (uint64_t)w[i] * a;
                acc_a += wa;
                acc_r += wa * ((p[i] >> 16) & 0xFFu);
                acc_g += wa * ((p[i] >> 8) & 0xFFu);
                acc_b += wa * (p[i] & 0xFFu);
            }
            if (acc_a == 0) return 0;
            uint32_t out_a = (uint32_t)((acc_a + 32768ULL) >> 16);
            if (out_a > 255u) out_a = 255u;
            uint32_t out_r = (uint32_t)((acc_r + acc_a / 2) / acc_a);
            uint32_t out_g = (uint32_t)((acc_g + acc_a / 2) / acc_a);
            uint32_t out_b = (uint32_t)((acc_b + acc_a / 2) / acc_a);
            return (out_a << 24) | (out_r << 16) | (out_g << 8) | out_b;
        }

        struct BrandLogoCache {
            bool attempted = false;
            Bitmap bmp{};
            bool has_alpha = false;
            int32_t bx0 = 0;
            int32_t by0 = 0;
            int32_t bw = 0;
            int32_t bh = 0;
        };

        BrandLogoCache g_brand_logo{};

        bool ensure_brand_logo() {
            if (g_brand_logo.attempted) return g_brand_logo.bmp.valid();
            g_brand_logo.attempted = true;

            if (!load_bmp("1:/cpos/icons/cpos-256.bmp", &g_brand_logo.bmp)) {
                load_bmp("1:/cpos/icons/cpos-24.bmp", &g_brand_logo.bmp);
            }
            if (!g_brand_logo.bmp.valid()) return false;

            const Bitmap& bmp = g_brand_logo.bmp;
            auto corner_alpha = [&](int32_t x, int32_t y) -> uint8_t {
                return (uint8_t)(bmp.pixels[(uint64_t)y * (uint64_t)bmp.width + x] >> 24);
            };
            bool transparent_corners =
                corner_alpha(0, 0) < 128 ||
                corner_alpha(bmp.width - 1, 0) < 128 ||
                corner_alpha(0, bmp.height - 1) < 128 ||
                corner_alpha(bmp.width - 1, bmp.height - 1) < 128;
            g_brand_logo.has_alpha = transparent_corners;

            auto is_near_black = [](uint32_t px) -> bool {
                uint32_t r = (px >> 16) & 0xFFu;
                uint32_t g = (px >> 8) & 0xFFu;
                uint32_t b = px & 0xFFu;
                return r < 10 && g < 10 && b < 10;
            };
            bool black_corners = !transparent_corners &&
                is_near_black(bmp.pixels[0]) &&
                is_near_black(bmp.pixels[bmp.width - 1]) &&
                is_near_black(bmp.pixels[(uint64_t)(bmp.height - 1) * (uint64_t)bmp.width]);

            int32_t min_x = bmp.width, min_y = bmp.height, max_x = -1, max_y = -1;
            if (transparent_corners || black_corners) {
                for (int32_t y = 0; y < bmp.height; y++) {
                    const uint32_t* row = bmp.pixels + (uint64_t)y * (uint64_t)bmp.width;
                    for (int32_t x = 0; x < bmp.width; x++) {
                        bool solid = transparent_corners ? ((row[x] >> 24) > 12u) : !is_near_black(row[x]);
                        if (solid) {
                            if (x < min_x) min_x = x;
                            if (x > max_x) max_x = x;
                            if (y < min_y) min_y = y;
                            if (y > max_y) max_y = y;
                        }
                    }
                }
            }

            if (max_x > min_x && max_y > min_y) {
                int32_t tw = max_x - min_x + 1;
                int32_t th = max_y - min_y + 1;
                int32_t side = ui_max(tw, th);
                int32_t cx = (min_x + max_x + 1) / 2;
                int32_t cy = (min_y + max_y + 1) / 2;
                int32_t x0 = ui_clamp(cx - side / 2, 0, ui_max(0, bmp.width - side));
                int32_t y0 = ui_clamp(cy - side / 2, 0, ui_max(0, bmp.height - side));
                g_brand_logo.bx0 = x0;
                g_brand_logo.by0 = y0;
                g_brand_logo.bw = ui_min(side, bmp.width - x0);
                g_brand_logo.bh = ui_min(side, bmp.height - y0);
            } else {
                g_brand_logo.bx0 = 0;
                g_brand_logo.by0 = 0;
                g_brand_logo.bw = bmp.width;
                g_brand_logo.bh = bmp.height;
            }
            return true;
        }

        void draw_aero_pill_opaque(gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                                   uint32_t top_col, uint32_t mid_col, uint32_t bot_col,
                                   uint32_t border_col, uint8_t rim_top_a, uint8_t rim_side_a,
                                   int32_t radius) {
            if (w <= 0 || h <= 0) return;
            int32_t cx0, cy0, cx1, cy1;
            get_clip(cv, cx0, cy0, cx1, cy1);

            int32_t rx0 = ui_max(x, cx0), ry0 = ui_max(y, cy0);
            int32_t rx1 = ui_min(x + w, cx1), ry1 = ui_min(y + h, cy1);
            if (rx0 >= rx1 || ry0 >= ry1) return;

            int32_t half_h = (h / 2 > 1) ? (h / 2) : 1;
            int32_t bot_span = (h - half_h > 1) ? (h - half_h) : 1;

            for (int32_t py = ry0; py < ry1; py++) {
                int32_t ly = py - y;
                uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;

                uint32_t base;
                if (ly < half_h) {
                    uint8_t t = (uint8_t)((ly * 255) / half_h);
                    base = blend_rgb(mid_col, top_col, t);
                } else {
                    uint8_t t = (uint8_t)(((ly - half_h) * 140) / bot_span);
                    base = blend_rgb(mid_col, bot_col, t);
                }

                uint32_t inner_rim_col = blend_rgb(0xFFFFFFu, base, (ly <= 2) ? rim_top_a : rim_side_a);

                for (int32_t px = rx0; px < rx1; px++) {
                    int zone = rounded_pixel_zone(px - x, ly, w, h, radius, true, true);
                    if (zone == 0) continue;
                    if (zone == 1) drow[px] = border_col;
                    else if (zone == 2) drow[px] = inner_rim_col;
                    else drow[px] = base;
                }
            }
        }
    }

    int cal_days_in_month(int y, int m) {
        static constexpr int DAYS[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
        if (m < 1 || m > 12) return 30;
        if (m == 2) {
            bool leap = ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
            return leap ? 29 : 28;
        }
        return DAYS[m - 1];
    }

    int cal_day_of_week(int y, int m, int d) {
        static constexpr int T[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
        if (m < 3) y -= 1;
        return (y + y / 4 - y / 100 + y / 400 + T[m - 1] + d) % 7;
    }

    void format_time_only(const sys::RtcTime& loc, bool use_24h, bool show_sec, char* out, int cap) {
        if (!out || cap < 2) return;
        int p = 0;
        out[0] = '\0';
        if (use_24h) {
            append_u32_pad_cap(out, p, cap, loc.hour, true);
            str_append_cap(out, p, cap, ":");
            append_u32_pad_cap(out, p, cap, loc.minute, true);
            if (show_sec) {
                str_append_cap(out, p, cap, ":");
                append_u32_pad_cap(out, p, cap, loc.second, true);
            }
        } else {
            uint32_t hr = loc.hour % 12;
            if (hr == 0) hr = 12;
            append_u32_pad_cap(out, p, cap, hr, false);
            str_append_cap(out, p, cap, ":");
            append_u32_pad_cap(out, p, cap, loc.minute, true);
            if (show_sec) {
                str_append_cap(out, p, cap, ":");
                append_u32_pad_cap(out, p, cap, loc.second, true);
            }
            str_append_cap(out, p, cap, (loc.hour >= 12) ? " PM" : " AM");
        }
    }

    void format_long_date(const sys::RtcTime& loc, char* out, int cap) {
        if (!out || cap < 2) return;
        static constexpr const char* DOW[7] = {
            "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
        };
        static constexpr const char* MON[12] = {
            "January", "February", "March", "April", "May", "June",
            "July", "August", "September", "October", "November", "December"
        };
        int dow = cal_day_of_week((int)loc.year, (int)loc.month, (int)loc.day);
        int mon = ui_clamp((int)loc.month, 1, 12) - 1;
        int p = 0;
        out[0] = '\0';
        str_append_cap(out, p, cap, DOW[ui_clamp(dow, 0, 6)]);
        str_append_cap(out, p, cap, ", ");
        str_append_cap(out, p, cap, MON[mon]);
        str_append_cap(out, p, cap, " ");
        append_u32_pad_cap(out, p, cap, loc.day, false);
        str_append_cap(out, p, cap, ", ");
        append_u32_pad_cap(out, p, cap, loc.year, false);
    }

    bool load_time_config(int32_t* out_tz_minutes, bool* out_use_24h) {
        int32_t tz_min = -300;
        bool use_24h = false;

        int64_t fd = sys::open("1:/cpos/system/time.cfg", sys::O_READ);
        if (fd >= 0) {
            char buf[128] = {};
            int64_t n = sys::read((uint64_t)fd, buf, sizeof(buf) - 1);
            sys::close((uint64_t)fd);
            if (n > 0) {
                buf[n] = '\0';
                tz_min = parse_int_after(buf, "tz_min=", -300);
                use_24h = (parse_int_after(buf, "use_24h=", 0) != 0);
            }
        }
        if (out_tz_minutes) *out_tz_minutes = tz_min;
        if (out_use_24h) *out_use_24h = use_24h;
        return fd >= 0;
    }

    bool save_time_config(int32_t tz_minutes, bool use_24h) {
        char buf[64] = {};
        int p = 0;
        str_append_cap(buf, p, sizeof(buf), "tz_min=");
        if (tz_minutes < 0) {
            str_append_cap(buf, p, sizeof(buf), "-");
            append_u32_pad_cap(buf, p, sizeof(buf), (uint32_t)(-tz_minutes), false);
        } else {
            append_u32_pad_cap(buf, p, sizeof(buf), (uint32_t)tz_minutes, false);
        }
        str_append_cap(buf, p, sizeof(buf), use_24h ? "\nuse_24h=1\n" : "\nuse_24h=0\n");

        int64_t fd = sys::open("1:/cpos/system/time.cfg",
                               sys::O_WRITE | sys::O_CREATE | sys::O_TRUNC);
        if (fd < 0) return false;
        int64_t w = sys::write((uint64_t)fd, buf, (uint64_t)p);
        sys::close((uint64_t)fd);
        return w == p;
    }

    void apply_tz_offset(sys::RtcTime* t, int32_t tz_minutes) {
        if (!t) return;
        int32_t total_min = (int32_t)t->hour * 60 + (int32_t)t->minute + tz_minutes;
        int32_t day = (int32_t)t->day;
        int32_t mon = (int32_t)t->month;
        int32_t year = (int32_t)t->year;

        while (total_min < 0) {
            total_min += 1440;
            day--;
            if (day < 1) {
                mon--;
                if (mon < 1) { mon = 12; year--; }
                day = cal_days_in_month(year, mon);
            }
        }
        while (total_min >= 1440) {
            total_min -= 1440;
            day++;
            if (day > cal_days_in_month(year, mon)) {
                day = 1;
                mon++;
                if (mon > 12) { mon = 1; year++; }
            }
        }

        t->hour = (uint8_t)(total_min / 60);
        t->minute = (uint8_t)(total_min % 60);
        t->day = (uint8_t)day;
        t->month = (uint8_t)mon;
        t->year = (uint16_t)year;
    }

    void format_clock_str(const sys::RtcTime& utc_time, int32_t tz_minutes, bool use_24h, char* out) {
        sys::RtcTime loc = utc_time;
        apply_tz_offset(&loc, tz_minutes);

        int p = 0;
        if (use_24h) {
            append_u32_pad_cap(out, p, 32, loc.hour, true);
            str_append_cap(out, p, 32, ":");
            append_u32_pad_cap(out, p, 32, loc.minute, true);
        } else {
            uint32_t hr = loc.hour % 12;
            if (hr == 0) hr = 12;
            append_u32_pad_cap(out, p, 32, hr, false);
            str_append_cap(out, p, 32, ":");
            append_u32_pad_cap(out, p, 32, loc.minute, true);
            str_append_cap(out, p, 32, (loc.hour >= 12) ? " PM" : " AM");
        }
        str_append_cap(out, p, 32, "  ");
        append_u32_pad_cap(out, p, 32, loc.month, false);
        str_append_cap(out, p, 32, "/");
        append_u32_pad_cap(out, p, 32, loc.day, false);
        str_append_cap(out, p, 32, "/");
        append_u32_pad_cap(out, p, 32, loc.year, false);
    }

    bool load_audio_config(bool* out_enabled, int32_t* out_volume) {
        bool enabled = true;
        int32_t volume = 75;

        int64_t fd = sys::open("1:/cpos/system/audio.cfg", sys::O_READ);
        if (fd >= 0) {
            char buf[64] = {};
            int64_t n = sys::read((uint64_t)fd, buf, sizeof(buf) - 1);
            sys::close((uint64_t)fd);
            if (n > 0) {
                buf[n] = '\0';
                enabled = (buf[0] != '0');
                volume = ui_clamp(parse_int_after(buf, "vol=", 75), 0, 100);
            }
        }
        if (out_enabled) *out_enabled = enabled;
        if (out_volume) *out_volume = volume;
        return fd >= 0;
    }

    bool save_audio_config(bool enabled, int32_t volume) {
        volume = ui_clamp(volume, 0, 100);
        char buf[32] = {};
        int p = 0;
        str_append_cap(buf, p, sizeof(buf), enabled ? "1\nvol=" : "0\nvol=");
        append_u32_pad_cap(buf, p, sizeof(buf), (uint32_t)volume, false);
        str_append_cap(buf, p, sizeof(buf), "\n");

        int64_t fd = sys::open("1:/cpos/system/audio.cfg",
                               sys::O_WRITE | sys::O_CREATE | sys::O_TRUNC);
        if (fd < 0) return false;
        int64_t w = sys::write((uint64_t)fd, buf, (uint64_t)p);
        sys::close((uint64_t)fd);
        return w == p;
    }

    bool load_user_avatar(const char* user, char* out_path, int max_len) {
        if (!out_path || max_len <= 1) return false;
        const char* fallback = "1:/cpos/profile_img/orb.bmp";
        if (user && user[0]) {
            char cfg[128] = {};
            int p = 0;
            str_append_cap(cfg, p, sizeof(cfg), "1:/users/");
            str_append_cap(cfg, p, sizeof(cfg), user);
            str_append_cap(cfg, p, sizeof(cfg), "/.avatar");

            int64_t fd = sys::open(cfg, sys::O_READ);
            if (fd >= 0) {
                char buf[160] = {};
                int64_t n = sys::read((uint64_t)fd, buf, sizeof(buf) - 1);
                sys::close((uint64_t)fd);
                if (n > 0) {
                    buf[n] = '\0';
                    int i = 0;
                    while (buf[i] && buf[i] != '\n' && buf[i] != '\r' && i < max_len - 1) {
                        out_path[i] = buf[i];
                        i++;
                    }
                    out_path[i] = '\0';
                    if (i > 0) return true;
                }
            }
        }
        int i = 0;
        for (; fallback[i] && i < max_len - 1; i++) out_path[i] = fallback[i];
        out_path[i] = '\0';
        return false;
    }

    bool save_user_avatar(const char* user, const char* path) {
        if (!user || !user[0] || !path || !path[0]) return false;
        char cfg[128] = {};
        int p = 0;
        str_append_cap(cfg, p, sizeof(cfg), "1:/users/");
        str_append_cap(cfg, p, sizeof(cfg), user);
        str_append_cap(cfg, p, sizeof(cfg), "/.avatar");

        int64_t fd = sys::open(cfg, sys::O_WRITE | sys::O_CREATE | sys::O_TRUNC);
        if (fd < 0) return false;
        int len = gui::str_len(path);
        int64_t w = sys::write((uint64_t)fd, path, (uint64_t)len);
        sys::close((uint64_t)fd);
        return w == len;
    }

    bool alloc_blur_buffers(BlurBuffers& bb, int32_t w, int32_t h) {
        int32_t bw = (w / 2) + 4;
        int32_t bh = (h / 2) + 4;
        uint64_t bytes = (uint64_t)bw * (uint64_t)bh * 4ULL;
        auto* a = static_cast<uint32_t*>(sys::mmap(bytes));
        auto* b = static_cast<uint32_t*>(sys::mmap(bytes));
        if (!a || !b) {
            if (a) sys::munmap(a, bytes);
            if (b) sys::munmap(b, bytes);
            return false;
        }
        free_blur_buffers(bb);
        bb.a = a;
        bb.b = b;
        bb.bytes = bytes;
        bb.max_w = bw;
        bb.max_h = bh;
        return true;
    }

    void free_blur_buffers(BlurBuffers& bb) {
        if (bb.a) sys::munmap(bb.a, bb.bytes);
        if (bb.b) sys::munmap(bb.b, bb.bytes);
        bb = {};
    }

    int rounded_pixel_zone(int32_t lx, int32_t ly, int32_t w, int32_t h,
                           int32_t r, bool round_top, bool round_bot) {
        if (r > 0) {
            int32_t mr = ui_min(w / 2, h / 2);
            if (r > mr) r = mr;
            bool in_top = round_top && (ly < r);
            bool in_bot = round_bot && (ly >= h - r);
            bool in_left = (lx < r);
            bool in_right = (lx >= w - r);
            if ((in_top || in_bot) && (in_left || in_right)) {
                int32_t cx = in_left ? (2 * r - 1) : (2 * (w - r) - 1);
                int32_t cy = in_top ? (2 * r - 1) : (2 * (h - r) - 1);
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

    void draw_aero_glass(gui::Surface& cv, BlurBuffers& bb,
                         int32_t x, int32_t y, int32_t w, int32_t h,
                         uint32_t tint_col, uint8_t tint_alpha,
                         int32_t radius, bool round_top, bool round_bot,
                         bool glossy_split, bool diagonal_sheen, bool has_border) {
        if (w <= 0 || h <= 0) return;

        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);

        int32_t rx0 = ui_max(x, cx0);
        int32_t ry0 = ui_max(y, cy0);
        int32_t rx1 = ui_min(x + w, cx1);
        int32_t ry1 = ui_min(y + h, cy1);
        int32_t rw = rx1 - rx0;
        int32_t rh = ry1 - ry0;
        if (rw <= 0 || rh <= 0) return;

        bool can_blur = (bb.a != nullptr && bb.b != nullptr);
        int32_t bw = (rw + 1) / 2;
        int32_t bh = (rh + 1) / 2;
        if (bw <= 0 || bh <= 0 || bw > bb.max_w || bh > bb.max_h) can_blur = false;

        if (can_blur) {
            for (int32_t by = 0; by < bh; by++) {
                int32_t sy0 = ry0 + by * 2;
                int32_t sy1 = ui_min(sy0 + 1, ry1 - 1);
                const uint32_t* row0 = cv.pixels + (uint64_t)sy0 * cv.stride;
                const uint32_t* row1 = cv.pixels + (uint64_t)sy1 * cv.stride;
                uint32_t* dst = bb.a + (uint64_t)by * bw;
                for (int32_t bx = 0; bx < bw; bx++) {
                    int32_t sx0 = rx0 + bx * 2;
                    int32_t sx1 = ui_min(sx0 + 1, rx1 - 1);
                    uint32_t p0 = row0[sx0], p1 = row0[sx1];
                    uint32_t p2 = row1[sx0], p3 = row1[sx1];
                    uint32_t r = (((p0 >> 16) & 0xFFu) + ((p1 >> 16) & 0xFFu) +
                                  ((p2 >> 16) & 0xFFu) + ((p3 >> 16) & 0xFFu) + 2u) >> 2;
                    uint32_t g = (((p0 >> 8) & 0xFFu) + ((p1 >> 8) & 0xFFu) +
                                  ((p2 >> 8) & 0xFFu) + ((p3 >> 8) & 0xFFu) + 2u) >> 2;
                    uint32_t b = ((p0 & 0xFFu) + (p1 & 0xFFu) +
                                  (p2 & 0xFFu) + (p3 & 0xFFu) + 2u) >> 2;
                    dst[bx] = (r << 16) | (g << 8) | b;
                }
            }

            constexpr int32_t RAD = 3;
            constexpr uint32_t DIV = (uint32_t)(RAD * 2 + 1);
            for (int pass = 0; pass < 2; pass++) {
                for (int32_t by = 0; by < bh; by++) {
                    const uint32_t* src = bb.a + (uint64_t)by * bw;
                    uint32_t* dst = bb.b + (uint64_t)by * bw;
                    for (int32_t bx = 0; bx < bw; bx++) {
                        uint32_t sr = 0, sg = 0, sb = 0;
                        for (int32_t k = -RAD; k <= RAD; k++) {
                            uint32_t p = src[ui_clamp(bx + k, 0, bw - 1)];
                            sr += (p >> 16) & 0xFFu;
                            sg += (p >> 8) & 0xFFu;
                            sb += p & 0xFFu;
                        }
                        dst[bx] = ((sr / DIV) << 16) | ((sg / DIV) << 8) | (sb / DIV);
                    }
                }
                for (int32_t by = 0; by < bh; by++) {
                    uint32_t* dst = bb.a + (uint64_t)by * bw;
                    for (int32_t bx = 0; bx < bw; bx++) {
                        uint32_t sr = 0, sg = 0, sb = 0;
                        for (int32_t k = -RAD; k <= RAD; k++) {
                            uint32_t p = bb.b[(uint64_t)ui_clamp(by + k, 0, bh - 1) * bw + bx];
                            sr += (p >> 16) & 0xFFu;
                            sg += (p >> 8) & 0xFFu;
                            sb += p & 0xFFu;
                        }
                        dst[bx] = ((sr / DIV) << 16) | ((sg / DIV) << 8) | (sb / DIV);
                    }
                }
            }
        }

        int32_t half_h = ui_max(1, h / 2);
        for (int32_t py = ry0; py < ry1; py++) {
            int32_t ly = py - y;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;

            int32_t by0 = ui_min((py - ry0) >> 1, bh - 1);
            int32_t by1 = ui_min(by0 + 1, bh - 1);
            uint32_t fy = ((py - ry0) & 1) ? 128u : 0u;
            const uint32_t* brow0 = can_blur ? (bb.a + (uint64_t)by0 * bw) : nullptr;
            const uint32_t* brow1 = can_blur ? (bb.a + (uint64_t)by1 * bw) : nullptr;

            uint32_t top_gloss = 0;
            uint32_t bot_shade = 0;
            if (glossy_split) {
                if (ly < half_h) {
                    top_gloss = 52u - (uint32_t)((ly * 36) / half_h);
                } else {
                    bot_shade = 28u;
                    int32_t rem = h - 1 - ly;
                    if (rem < 6) top_gloss = (uint32_t)((6 - rem) * 4);
                }
            } else {
                int32_t gloss_h = ui_max(1, h / 3);
                top_gloss = (ly < gloss_h) ? (uint32_t)(24 - (ly * 24) / gloss_h) : 0u;
            }

            for (int32_t px = rx0; px < rx1; px++) {
                int32_t lx = px - x;
                int zone = rounded_pixel_zone(lx, ly, w, h, radius, round_top, round_bot);
                if (zone == 0) continue;

                uint32_t bg = drow[px];
                if (can_blur) {
                    int32_t bx0 = ui_min((px - rx0) >> 1, bw - 1);
                    int32_t bx1 = ui_min(bx0 + 1, bw - 1);
                    uint32_t fx = ((px - rx0) & 1) ? 128u : 0u;
                    uint32_t t0 = mix_dst_src(brow0[bx0], brow0[bx1], fx);
                    uint32_t t1 = mix_dst_src(brow1[bx0], brow1[bx1], fx);
                    bg = mix_dst_src(t0, t1, fy);
                }

                uint32_t col = mix_dst_src(bg, tint_col, tint_alpha);
                if (bot_shade) col = sub_black(col, bot_shade);
                if (top_gloss) col = add_white(col, top_gloss);

                if (diagonal_sheen) {
                    int32_t diag = lx * 2 + ly;
                    int32_t streak_edge = (w * 2 + h) * 38 / 100;
                    if (diag < streak_edge) {
                        uint32_t sa = (uint32_t)(20 - (diag * 14) / ui_max(1, streak_edge));
                        col = add_white(col, sa);
                    }
                }

                if (has_border) {
                    if (zone == 1) {
                        col = sub_black(col, 135u);
                    } else if (zone == 2) {
                        uint32_t rim_a = (ly <= 2) ? 130u : ((ly >= h - 3) ? 40u : 70u);
                        col = add_white(col, rim_a);
                    }
                }

                drow[px] = col;
            }
        }
    }

    void draw_aero_pill(gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                        uint32_t top_col, uint32_t mid_col, uint32_t bot_col,
                        uint32_t border_col, uint8_t alpha, int32_t radius) {
        if (w <= 0 || h <= 0 || alpha == 0) return;
        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);
        int32_t rx0 = ui_max(x, cx0), ry0 = ui_max(y, cy0);
        int32_t rx1 = ui_min(x + w, cx1), ry1 = ui_min(y + h, cy1);
        if (rx0 >= rx1 || ry0 >= ry1) return;

        int32_t half_h = ui_max(1, h / 2);
        for (int32_t py = ry0; py < ry1; py++) {
            int32_t ly = py - y;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;
            uint32_t base;
            if (ly < half_h) {
                uint32_t t = (uint32_t)((ly * 255) / half_h);
                base = mix_dst_src(top_col, mid_col, t);
            } else {
                uint32_t t = (uint32_t)(((ly - half_h) * 255) / ui_max(1, h - half_h));
                base = mix_dst_src(bot_col, mid_col, t / 2u);
            }

            for (int32_t px = rx0; px < rx1; px++) {
                int32_t lx = px - x;
                int zone = rounded_pixel_zone(lx, ly, w, h, radius, true, true);
                if (zone == 0) continue;
                uint32_t col = mix_dst_src(drow[px], base, alpha);
                if (zone == 1) {
                    col = mix_dst_src(col, border_col, (uint32_t)(190u * alpha) / 255u);
                } else if (zone == 2) {
                    col = add_white(col, (uint32_t)(((ly <= 2) ? 135u : 45u) * alpha) / 255u);
                }
                drow[px] = col;
            }
        }
    }

    void draw_soft_shadow(gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                          bool strong, int32_t radius) {
        if (w <= 0 || h <= 0) return;
        int32_t layers[3] = { 10, 6, 3 };
        uint8_t alphas[3] = {
            strong ? (uint8_t)24 : (uint8_t)14,
            strong ? (uint8_t)38 : (uint8_t)22,
            strong ? (uint8_t)54 : (uint8_t)32
        };
        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);

        for (int li = 0; li < 3; li++) {
            int32_t pad = layers[li];
            int32_t sx = x - pad / 2 + 1;
            int32_t sy = y + pad / 2 + 2;
            int32_t sw = w + pad;
            int32_t sh = h + pad;
            int32_t sr = radius + pad / 2;

            int32_t rx0 = ui_max(sx, cx0), ry0 = ui_max(sy, cy0);
            int32_t rx1 = ui_min(sx + sw, cx1), ry1 = ui_min(sy + sh, cy1);
            if (rx0 >= rx1 || ry0 >= ry1) continue;

            for (int32_t py = ry0; py < ry1; py++) {
                uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;
                int32_t ly = py - sy;
                for (int32_t px = rx0; px < rx1; px++) {
                    if (rounded_pixel_zone(px - sx, ly, sw, sh, sr, true, true) > 0) {
                        drow[px] = sub_black(drow[px], alphas[li]);
                    }
                }
            }
        }
    }

    void draw_c_orb(gui::Surface& cv, int32_t cx, int32_t cy, int32_t radius,
                    bool glowing, uint8_t glow_boost, uint8_t alpha) {
        if (radius < 6 || alpha == 0) return;
        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);

        int32_t eff_glow = (int32_t)glow_boost + (glowing ? 150 : 0);
        if (eff_glow > 255) eff_glow = 255;

        // 1. Soft outer cyan/blue glow halo behind the orb when active/hovered/blooming
        if (eff_glow > 0) {
            int32_t halo_r = radius + (radius * (24 + eff_glow / 3)) / 100;
            int32_t rx0 = ui_max(cx - halo_r, cx0);
            int32_t ry0 = ui_max(cy - halo_r, cy0);
            int32_t rx1 = ui_min(cx + halo_r + 1, cx1);
            int32_t ry1 = ui_min(cy + halo_r + 1, cy1);
            int32_t halo_r2 = halo_r * halo_r;
            int32_t inner_r = ui_max(1, radius - 2);
            int32_t inner_r2 = inner_r * inner_r;
            int32_t span = ui_max(1, halo_r - inner_r);

            for (int32_t py = ry0; py < ry1; py++) {
                uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;
                int32_t dy = py - cy;
                for (int32_t px = rx0; px < rx1; px++) {
                    int32_t dx = px - cx;
                    int32_t d2 = dx * dx + dy * dy;
                    if (d2 <= inner_r2 || d2 > halo_r2) continue;
                    uint32_t dist = isqrt32((uint32_t)d2);
                    int32_t rem = halo_r - (int32_t)dist;
                    if (rem <= 0) continue;
                    uint32_t fall = (uint32_t)((rem * 255) / span);
                    uint32_t ha = (fall * fall * (uint32_t)eff_glow) / (255u * 255u * 2u);
                    ha = (ha * alpha) / 255u;
                    if (ha > 0) {
                        uint32_t gcol = (glow_boost > 110) ? 0x67E8F9u : 0x38BDF8u;
                        drow[px] = mix_dst_src(drow[px], gcol, ha > 255u ? 255u : ha);
                    }
                }
            }
        }

        // 2. Render the real ComputiOS bitmap asset (1:/cpos/icons/cpos-256.bmp) with smooth area downsampling
        if (ensure_brand_logo()) {
            const Bitmap& bmp = g_brand_logo.bmp;
            int32_t diam = radius * 2;
            int32_t dx0 = cx - radius;
            int32_t dy0 = cy - radius;

            int32_t rx0 = ui_max(dx0, cx0);
            int32_t ry0 = ui_max(dy0, cy0);
            int32_t rx1 = ui_min(dx0 + diam, cx1);
            int32_t ry1 = ui_min(dy0 + diam, cy1);
            if (rx0 >= rx1 || ry0 >= ry1) return;

            int32_t r_hi = radius * 256;
            int32_t r_lo = (radius - 1) * 256;

            for (int32_t py = ry0; py < ry1; py++) {
                uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;
                int32_t ly = py - dy0;
                int32_t oy = (2 * ly + 1) - diam; // -diam+1 .. +diam-1
                for (int32_t px = rx0; px < rx1; px++) {
                    int32_t lx = px - dx0;
                    uint32_t mask_a = 255u;
                    if (!g_brand_logo.has_alpha) {
                        int32_t ox = (2 * lx + 1) - diam;
                        uint32_t dist256 = isqrt32((uint32_t)(ox * ox + oy * oy) * 16384u); // *128 -> half-units*256
                        if ((int32_t)dist256 >= r_hi) continue;
                        if ((int32_t)dist256 > r_lo) {
                            mask_a = (uint32_t)(r_hi - (int32_t)dist256);
                        }
                    }

                    uint32_t argb = sample_bitmap_smooth(
                        bmp, g_brand_logo.bx0, g_brand_logo.by0, g_brand_logo.bw, g_brand_logo.bh,
                        lx, ly, diam, diam
                    );
                    uint32_t sa = ((argb >> 24) * mask_a) / 255u;
                    sa = (sa * alpha) / 255u;
                    if (sa == 0) continue;

                    uint32_t rgb = argb & 0x00FFFFFFu;
                    if (glow_boost > 0) {
                        rgb = mix_dst_src(rgb, 0xCCF4FFu, (uint32_t)glow_boost / 3u);
                    }
                    drow[px] = mix_dst_src(drow[px], rgb, sa);
                }
            }
            return;
        }

        // 3. Fallback procedural orb only if no icon BMP exists on disk
        int32_t rx0 = ui_max(cx - radius, cx0);
        int32_t ry0 = ui_max(cy - radius, cy0);
        int32_t rx1 = ui_min(cx + radius + 1, cx1);
        int32_t ry1 = ui_min(cy + radius + 1, cy1);
        if (rx0 >= rx1 || ry0 >= ry1) return;

        int32_t r2 = radius * radius;
        int32_t ring_in2 = ((radius * 36) / 100) * ((radius * 36) / 100);
        int32_t ring_out2 = ((radius * 66) / 100) * ((radius * 66) / 100);

        for (int32_t py = ry0; py < ry1; py++) {
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;
            int32_t dy = py - cy;
            for (int32_t px = rx0; px < rx1; px++) {
                int32_t dx = px - cx;
                int32_t d2 = dx * dx + dy * dy;
                if (d2 > r2) continue;

                uint32_t bd = isqrt32((uint32_t)d2);
                uint32_t bt = ui_min(255, (int32_t)((bd * 255u) / (uint32_t)ui_max(1, radius)));
                uint32_t col = mix_dst_src(0x2563EBu, 0x0B1F4Bu, bt);

                int32_t gy = dy - (radius * 62) / 100;
                uint32_t gd = isqrt32((uint32_t)(dx * dx + gy * gy));
                int32_t gr = (radius * 88) / 100;
                if ((int32_t)gd < gr) {
                    uint32_t gf = (uint32_t)(((gr - (int32_t)gd) * 255) / ui_max(1, gr));
                    uint32_t ga = (gf * gf * 200u) / (255u * 255u);
                    col = mix_dst_src(col, 0x5CEEFFu, ga > 255u ? 255u : ga);
                }

                if (glow_boost > 0) col = mix_dst_src(col, 0xCCF4FFu, (uint32_t)glow_boost / 3u);

                bool in_c = (d2 >= ring_in2 && d2 <= ring_out2) &&
                            !(dx > 0 && dy > -(dx * 78) / 100 && dy < (dx * 78) / 100);
                if (in_c) col = 0xFFFFFFu;

                uint32_t edge_a = (d2 > (radius - 1) * (radius - 1)) ? 170u : 255u;
                drow[px] = mix_dst_src(drow[px], col, (edge_a * alpha) / 255u);
            }
        }
    }

    void draw_bitmap_scaled(gui::Surface& cv, const Bitmap& bmp,
                            int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                            int32_t clip_radius, uint8_t alpha) {
        if (!bmp.valid() || dw <= 0 || dh <= 0 || alpha == 0) return;
        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);

        int32_t rx0 = ui_max(dx, cx0), ry0 = ui_max(dy, cy0);
        int32_t rx1 = ui_min(dx + dw, cx1), ry1 = ui_min(dy + dh, cy1);
        if (rx0 >= rx1 || ry0 >= ry1) return;

        for (int32_t py = ry0; py < ry1; py++) {
            int32_t ly = py - dy;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;

            for (int32_t px = rx0; px < rx1; px++) {
                int32_t lx = px - dx;
                if (clip_radius > 0 && rounded_pixel_zone(lx, ly, dw, dh, clip_radius, true, true) == 0) {
                    continue;
                }
                uint32_t argb = sample_bitmap_smooth(bmp, 0, 0, bmp.width, bmp.height, lx, ly, dw, dh);
                uint32_t sa = ((argb >> 24) * alpha) / 255u;
                if (sa == 0) continue;
                drow[px] = mix_dst_src(drow[px], argb & 0x00FFFFFFu, sa);
            }
        }
    }

    void draw_profile_tile(gui::Surface& cv, int32_t x, int32_t y, int32_t size,
                           int32_t radius, const Bitmap* img,
                           bool selected, bool hovered) {
        if (size < 16) return;
        draw_soft_shadow(cv, x, y, size, size, selected, radius);

        uint32_t bdr = selected ? 0x38BDF8u : (hovered ? 0xE0F2FEu : 0xBAE6FDu);
        uint32_t f_top = selected ? 0x67E8F9u : 0x93C5FDu;
        uint32_t f_mid = selected ? 0x0EA5E9u : 0x334155u;
        uint32_t f_bot = selected ? 0x0369A1u : 0x1E293Bu;
        draw_aero_pill(cv, x, y, size, size, f_top, f_mid, f_bot, bdr, 215, radius);

        int32_t pad = (size >= 80) ? 4 : 3;
        int32_t ix = x + pad;
        int32_t iy = y + pad;
        int32_t isz = size - pad * 2;
        int32_t ir = ui_max(4, radius - pad);

        if (img && img->valid()) {
            draw_bitmap_scaled(cv, *img, ix, iy, isz, isz, ir, 255);
        } else {
            draw_aero_pill(cv, ix, iy, isz, isz, 0x172554u, 0x0F172Au, 0x090F1Au, 0x60A5FAu, 255, ir);
            draw_c_orb(cv, ix + isz / 2, iy + isz / 2, (isz * 40) / 100, false, 0, 255);
        }

        // Subtle glass rim sheen across upper edge of tile
        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);
        int32_t sheen_h = (isz * 30) / 100;
        int32_t rx0 = ui_max(ix, cx0), ry0 = ui_max(iy, cy0);
        int32_t rx1 = ui_min(ix + isz, cx1), ry1 = ui_min(iy + sheen_h, cy1);
        for (int32_t py = ry0; py < ry1; py++) {
            int32_t ly = py - iy;
            uint32_t sa = (uint32_t)(28 - (ly * 26) / ui_max(1, sheen_h));
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;
            for (int32_t px = rx0; px < rx1; px++) {
                if (rounded_pixel_zone(px - ix, ly, isz, isz, ir, true, true) > 0) {
                    drow[px] = add_white(drow[px], sa);
                }
            }
        }
    }

    void build_wallpaper(uint32_t* wall_buf, int32_t w, int32_t h, int32_t stride,
                         ThemeMode mode, const Palette& pal,
                         const char* wall_id, const Bitmap& wall_bmp) {
        if (wall_bmp.valid()) {
            int64_t scale_x = ((int64_t)wall_bmp.width << 16) / ui_max(1, w);
            int64_t scale_y = ((int64_t)wall_bmp.height << 16) / ui_max(1, h);
            int64_t step = (scale_x < scale_y) ? scale_x : scale_y;
            int64_t src_w_used = (step * w) >> 16;
            int64_t src_h_used = (step * h) >> 16;
            int64_t off_x = ((int64_t)wall_bmp.width - src_w_used) / 2;
            int64_t off_y = ((int64_t)wall_bmp.height - src_h_used) / 2;

            for (int32_t y = 0; y < h; y++) {
                int32_t sy = ui_clamp((int32_t)(off_y + ((step * y) >> 16)), 0, wall_bmp.height - 1);
                const uint32_t* srow = wall_bmp.pixels + (uint64_t)sy * wall_bmp.width;
                uint32_t* drow = wall_buf + (uint64_t)y * stride;
                for (int32_t x = 0; x < w; x++) {
                    int32_t sx = ui_clamp((int32_t)(off_x + ((step * x) >> 16)), 0, wall_bmp.width - 1);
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
            int32_t diag_max = ui_max(1, w + h);
            for (int32_t y = 0; y < h; y++) {
                uint32_t* row = wall_buf + (uint64_t)y * stride;
                for (int32_t x = 0; x < w; x++) {
                    uint32_t t = (uint32_t)(((x / 2 + y) * 255) / ui_max(1, w / 2 + h));
                    uint32_t col = mix_dst_src(c0, c1, t > 255u ? 255u : t);
                    int32_t sheen = (x + y) - (diag_max * 35 / 100);
                    if (sheen < 0) sheen = -sheen;
                    int32_t span = ui_max(1, diag_max / 3);
                    if (sheen < span) {
                        uint32_t a = (uint32_t)(((span - sheen) * 32) / span);
                        col = add_white(col, a);
                    }
                    row[x] = col;
                }
            }
            return;
        }

        bool light = (mode == ThemeMode::Light);

        if (wall_id && gui::str_eq(wall_id, "preset:aurora")) {
            uint32_t c_top = light ? 0x1A6B8Au : 0x061322u;
            uint32_t c_mid = light ? 0x3CB8A8u : 0x0D3D4Eu;
            uint32_t c_bot = light ? 0x1E4E7Au : 0x040B14u;
            uint32_t glow1 = light ? 0xA4FFF0u : 0x2CE6B8u;
            uint32_t glow2 = light ? 0x80C8FFu : 0x2E7CF5u;

            for (int32_t y = 0; y < h; y++) {
                uint32_t* row = wall_buf + (uint64_t)y * stride;
                int32_t ty = (y * 255) / ui_max(1, h);
                uint32_t base = (ty < 128) ? mix_dst_src(c_top, c_mid, (uint32_t)(ty * 2))
                                           : mix_dst_src(c_mid, c_bot, (uint32_t)((ty - 128) * 2));
                for (int32_t x = 0; x < w; x++) {
                    int32_t band1 = (h * 42) / 100 + ((x * 22) / ui_max(1, w)) - ((x * x) / ui_max(1, w * 4));
                    int32_t d1 = y - band1;
                    if (d1 < 0) d1 = -d1;
                    uint32_t col = base;
                    int32_t span1 = ui_max(1, h / 3);
                    if (d1 < span1) {
                        uint32_t a = (uint32_t)(((span1 - d1) * 140) / span1);
                        col = mix_dst_src(col, glow1, (a * a) / 255u);
                    }
                    int32_t band2 = (h * 64) / 100 - ((x * 28) / ui_max(1, w));
                    int32_t d2 = y - band2;
                    if (d2 < 0) d2 = -d2;
                    int32_t span2 = ui_max(1, h / 3);
                    if (d2 < span2) {
                        uint32_t a = (uint32_t)(((span2 - d2) * 125) / span2);
                        col = mix_dst_src(col, glow2, (a * a) / 255u);
                    }
                    row[x] = col;
                }
            }
            return;
        }

        if (wall_id && gui::str_eq(wall_id, "preset:midnight")) {
            uint32_t c0 = light ? mix_dst_src(0xE8F1FAu, pal.accent_primary, 55u)
                                : mix_dst_src(0x0B1420u, pal.accent_primary, 75u);
            uint32_t c1 = light ? mix_dst_src(0xB8D0E8u, pal.accent_primary, 95u)
                                : mix_dst_src(0x060A10u, pal.accent_primary, 30u);
            uint32_t hi = mix_dst_src(pal.accent_primary, 0xFFFFFFu, 110u);
            int32_t diag_max = ui_max(1, w + h);
            for (int32_t y = 0; y < h; y++) {
                uint32_t* row = wall_buf + (uint64_t)y * stride;
                for (int32_t x = 0; x < w; x++) {
                    uint32_t t = (uint32_t)(((x + y) * 255) / diag_max);
                    uint32_t col = mix_dst_src(c0, c1, t);
                    int32_t sheen = (x * 2 + y) - (w * 7 / 10);
                    if (sheen < 0) sheen = -sheen;
                    int32_t sspan = ui_max(1, w / 2);
                    if (sheen < sspan) {
                        uint32_t a = (uint32_t)(((sspan - sheen) * (light ? 75 : 55)) / sspan);
                        col = mix_dst_src(col, hi, a);
                    }
                    row[x] = col;
                }
            }
            return;
        }

        if (wall_id && gui::str_eq(wall_id, "preset:sunset")) {
            uint32_t c_top = light ? 0x4A6FA5u : 0x1C1838u;
            uint32_t c_mid = light ? 0xD47A7Au : 0x7A3252u;
            uint32_t c_hor = light ? 0xFFD498u : 0xE68A4Au;
            uint32_t c_bot = light ? 0x3A3852u : 0x100E1Au;
            int32_t hy = (h * 62) / 100;
            for (int32_t y = 0; y < h; y++) {
                uint32_t* row = wall_buf + (uint64_t)y * stride;
                uint32_t col;
                if (y < hy) {
                    int32_t t = (y * 255) / ui_max(1, hy);
                    col = (t < 140) ? mix_dst_src(c_top, c_mid, (uint32_t)((t * 255) / 140))
                                    : mix_dst_src(c_mid, c_hor, (uint32_t)(((t - 140) * 255) / 115));
                } else {
                    int32_t t = ((y - hy) * 255) / ui_max(1, h - hy);
                    col = mix_dst_src(mix_dst_src(c_hor, c_bot, 110u), c_bot, (uint32_t)t);
                }
                for (int32_t x = 0; x < w; x++) row[x] = col;
            }
            return;
        }

        int32_t horizon_y = (h * 52) / 100;
        int32_t sun_x = (w * 68) / 100;
        int32_t sun_y = horizon_y - (h * 3) / 100;

        uint32_t sky_top = light ? 0x5B92CA : 0x3D5570;
        uint32_t sky_mid = light ? 0xA8C8E6 : 0x7A90A6;
        uint32_t sky_hor = light ? 0xDCE8F2 : 0xC5A888;
        uint32_t sun_col = light ? 0xFFF2D6 : 0xF5C98B;
        uint32_t tree_col = light ? 0x1D2D38 : 0x0E161E;
        uint32_t water_top = light ? 0x4E7699 : 0x243445;
        uint32_t water_mid = light ? 0x2C4C6B : 0x131D29;
        uint32_t water_bot = light ? 0x1A3147 : 0x0A1018;

        for (int32_t y = 0; y < h; y++) {
            uint32_t* row = wall_buf + (uint64_t)y * stride;
            uint32_t base_col;
            if (y < horizon_y) {
                int32_t t = (y * 255) / ui_max(1, horizon_y);
                if (t < 150) {
                    base_col = mix_dst_src(sky_top, sky_mid, (uint32_t)((t * 255) / 150));
                } else {
                    base_col = mix_dst_src(sky_mid, sky_hor, (uint32_t)(((t - 150) * 255) / 105));
                }
            } else {
                int32_t rel = y - horizon_y;
                int32_t span = ui_max(1, h - horizon_y);
                int32_t t = (rel * 255) / span;
                if (t < 110) {
                    base_col = mix_dst_src(water_top, water_mid, (uint32_t)((t * 255) / 110));
                } else {
                    base_col = mix_dst_src(water_mid, water_bot, (uint32_t)(((t - 110) * 255) / 145));
                }
            }

            for (int32_t x = 0; x < w; x++) {
                uint32_t col = base_col;
                int32_t dx = x - sun_x;
                if (y < horizon_y) {
                    int32_t dy = (y - sun_y) * 2;
                    int32_t r2 = (dx * dx) / 256 + (dy * dy) / 256;
                    int32_t max_r2 = ((w * w) / 9) / 256;
                    if (max_r2 > 1 && r2 < max_r2) {
                        uint32_t ga = (uint32_t)(((max_r2 - r2) * (light ? 95 : 135)) / max_r2);
                        col = mix_dst_src(col, sun_col, (ga * ga) / 255u);
                    }
                } else {
                    int32_t wy = y - horizon_y;
                    int32_t spread = 35 + wy / 2;
                    int32_t adx = dx < 0 ? -dx : dx;
                    if (adx < spread && wy < (h - horizon_y) * 2 / 3) {
                        uint32_t x_fall = (uint32_t)(((spread - adx) * 255) / spread);
                        uint32_t y_fall = (uint32_t)(255 - (wy * 255) / ui_max(1, (h - horizon_y) * 2 / 3));
                        uint32_t ripple = ((y & 3) == 0) ? 185u : 255u;
                        uint32_t ga = (x_fall * y_fall * ripple) / (255u * 255u * 3u);
                        col = mix_dst_src(col, sun_col, ga);
                    }
                }

                int32_t hash = ((x * 37) ^ (x >> 2) * 17) & 7;
                int32_t island_boost = (x > (w * 74) / 100) ? (14 + ((x * 13) & 11)) :
                                       (x < (w * 28) / 100) ? (8 + ((x * 7) & 5)) : 4;
                int32_t tree_h = island_boost + (hash / 2);
                if (y >= horizon_y - tree_h && y <= horizon_y + 2) {
                    col = tree_col;
                } else if (y > horizon_y + 2 && y < horizon_y + tree_h + 10) {
                    uint32_t ref_a = (uint32_t)(((horizon_y + tree_h + 10 - y) * 120) / ui_max(1, tree_h + 8));
                    col = mix_dst_src(col, tree_col, ref_a);
                }
                row[x] = col;
            }
        }
    }

    void build_blurred_wallpaper(uint32_t* dst, const uint32_t* src,
                                 int32_t w, int32_t h, int32_t stride,
                                 BlurBuffers& bb, uint8_t dim_alpha) {
        if (!dst || !src || w <= 0 || h <= 0) return;
        int32_t bw = (w + 1) / 2;
        int32_t bh = (h + 1) / 2;
        if (!bb.a || !bb.b || bw > bb.max_w || bh > bb.max_h) {
            for (int32_t y = 0; y < h; y++) {
                const uint32_t* sr = src + (uint64_t)y * stride;
                uint32_t* dr = dst + (uint64_t)y * stride;
                for (int32_t x = 0; x < w; x++) dr[x] = sub_black(sr[x], dim_alpha);
            }
            return;
        }

        for (int32_t by = 0; by < bh; by++) {
            int32_t sy0 = by * 2;
            int32_t sy1 = ui_min(sy0 + 1, h - 1);
            const uint32_t* r0 = src + (uint64_t)sy0 * stride;
            const uint32_t* r1 = src + (uint64_t)sy1 * stride;
            uint32_t* out = bb.a + (uint64_t)by * bw;
            for (int32_t bx = 0; bx < bw; bx++) {
                int32_t sx0 = bx * 2;
                int32_t sx1 = ui_min(sx0 + 1, w - 1);
                uint32_t p0 = r0[sx0], p1 = r0[sx1], p2 = r1[sx0], p3 = r1[sx1];
                uint32_t r = (((p0 >> 16) & 0xFFu) + ((p1 >> 16) & 0xFFu) + ((p2 >> 16) & 0xFFu) + ((p3 >> 16) & 0xFFu) + 2u) >> 2;
                uint32_t g = (((p0 >> 8) & 0xFFu) + ((p1 >> 8) & 0xFFu) + ((p2 >> 8) & 0xFFu) + ((p3 >> 8) & 0xFFu) + 2u) >> 2;
                uint32_t b = ((p0 & 0xFFu) + (p1 & 0xFFu) + (p2 & 0xFFu) + (p3 & 0xFFu) + 2u) >> 2;
                out[bx] = (r << 16) | (g << 8) | b;
            }
        }

        constexpr int32_t RAD = 5;
        constexpr uint32_t DIV = (uint32_t)(RAD * 2 + 1);
        for (int pass = 0; pass < 2; pass++) {
            for (int32_t by = 0; by < bh; by++) {
                const uint32_t* sr = bb.a + (uint64_t)by * bw;
                uint32_t* dr = bb.b + (uint64_t)by * bw;
                for (int32_t bx = 0; bx < bw; bx++) {
                    uint32_t sr_c = 0, sg_c = 0, sb_c = 0;
                    for (int32_t k = -RAD; k <= RAD; k++) {
                        uint32_t p = sr[ui_clamp(bx + k, 0, bw - 1)];
                        sr_c += (p >> 16) & 0xFFu;
                        sg_c += (p >> 8) & 0xFFu;
                        sb_c += p & 0xFFu;
                    }
                    dr[bx] = ((sr_c / DIV) << 16) | ((sg_c / DIV) << 8) | (sb_c / DIV);
                }
            }
            for (int32_t by = 0; by < bh; by++) {
                uint32_t* dr = bb.a + (uint64_t)by * bw;
                for (int32_t bx = 0; bx < bw; bx++) {
                    uint32_t sr_c = 0, sg_c = 0, sb_c = 0;
                    for (int32_t k = -RAD; k <= RAD; k++) {
                        uint32_t p = bb.b[(uint64_t)ui_clamp(by + k, 0, bh - 1) * bw + bx];
                        sr_c += (p >> 16) & 0xFFu;
                        sg_c += (p >> 8) & 0xFFu;
                        sb_c += p & 0xFFu;
                    }
                    dr[bx] = ((sr_c / DIV) << 16) | ((sg_c / DIV) << 8) | (sb_c / DIV);
                }
            }
        }

        for (int32_t y = 0; y < h; y++) {
            int32_t by0 = ui_min(y >> 1, bh - 1);
            int32_t by1 = ui_min(by0 + 1, bh - 1);
            uint32_t fy = (y & 1) ? 128u : 0u;
            const uint32_t* r0 = bb.a + (uint64_t)by0 * bw;
            const uint32_t* r1 = bb.a + (uint64_t)by1 * bw;
            uint32_t* out = dst + (uint64_t)y * stride;
            for (int32_t x = 0; x < w; x++) {
                int32_t bx0 = ui_min(x >> 1, bw - 1);
                int32_t bx1 = ui_min(bx0 + 1, bw - 1);
                uint32_t fx = (x & 1) ? 128u : 0u;
                uint32_t t0 = mix_dst_src(r0[bx0], r0[bx1], fx);
                uint32_t t1 = mix_dst_src(r1[bx0], r1[bx1], fx);
                uint32_t c = mix_dst_src(t0, t1, fy);
                out[x] = dim_alpha ? sub_black(c, dim_alpha) : c;
            }
        }
    }

    void blit_wallpaper(gui::Surface& cv, const uint32_t* wall_buf) {
        int32_t x0, y0, x1, y1;
        get_clip(cv, x0, y0, x1, y1);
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

    bool load_cursor_bmp(const char* path, CursorImage* out) {
        if (!path || !out) return false;
        *out = {};

        int64_t fd = sys::open(path, sys::O_READ);
        if (fd < 0) return false;

        constexpr uint64_t MAX_BMP_BYTES = 65536;
        auto* raw = static_cast<uint8_t*>(sys::mmap(MAX_BMP_BYTES));
        if (!raw) {
            sys::close((uint64_t)fd);
            return false;
        }

        int64_t n = sys::read((uint64_t)fd, raw, MAX_BMP_BYTES);
        sys::close((uint64_t)fd);

        if (n < 54 || raw[0] != 'B' || raw[1] != 'M') {
            sys::munmap(raw, MAX_BMP_BYTES);
            return false;
        }

        uint32_t data_off = rd_u32(raw + 10);
        uint32_t dib_size = rd_u32(raw + 14);
        int32_t w = rd_i32(raw + 18);
        int32_t raw_h = rd_i32(raw + 22);
        uint16_t bpp = rd_u16(raw + 28);
        uint32_t comp = rd_u32(raw + 30);

        bool top_down = (raw_h < 0);
        int32_t h = top_down ? -raw_h : raw_h;

        if (w <= 0 || h <= 0 || w > 128 || h > 128 || (bpp != 24 && bpp != 32) ||
            (comp != 0 && comp != 3 && comp != 6)) {
            sys::munmap(raw, MAX_BMP_BYTES);
            return false;
        }

        int32_t bytes_per_px = (int32_t)(bpp / 8);
        uint32_t row_stride = ((uint32_t)(w * bytes_per_px) + 3u) & ~3u;
        uint64_t needed_bytes = (uint64_t)data_off + (uint64_t)row_stride * (uint64_t)h;

        if ((uint64_t)n < needed_bytes) {
            sys::munmap(raw, MAX_BMP_BYTES);
            return false;
        }

        uint64_t px_bytes = (uint64_t)w * (uint64_t)h * 4ULL;
        auto* pixels = static_cast<uint32_t*>(sys::mmap(px_bytes));
        if (!pixels) {
            sys::munmap(raw, MAX_BMP_BYTES);
            return false;
        }

        uint32_t r_mask = 0x00FF0000u;
        uint32_t g_mask = 0x0000FF00u;
        uint32_t b_mask = 0x000000FFu;
        uint32_t a_mask = 0xFF000000u;
        if (bpp == 32 && (comp == 3 || comp == 6) && n >= 70) {
            r_mask = rd_u32(raw + 54);
            g_mask = rd_u32(raw + 58);
            b_mask = rd_u32(raw + 62);
            if (dib_size >= 56 || comp == 6) {
                uint32_t am = rd_u32(raw + 66);
                if (am != 0) a_mask = am;
            }
        }

        auto mask_shift = [](uint32_t m) -> int {
            if (!m) return 0;
            int s = 0;
            while ((m & 1u) == 0) { m >>= 1; s++; }
            return s;
        };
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
                    uint32_t px = rd_u32(srow + x * 4);
                    if ((px & a_mask) != 0) {
                        has_any_alpha = true;
                        break;
                    }
                }
            }
        }

        for (int32_t y = 0; y < h; y++) {
            int32_t src_y = top_down ? y : (h - 1 - y);
            const uint8_t* srow = src_base + (uint64_t)src_y * row_stride;
            uint32_t* drow = pixels + (uint64_t)y * (uint64_t)w;

            for (int32_t x = 0; x < w; x++) {
                uint8_t r, g, b, a = 255;
                if (bpp == 32) {
                    uint32_t px = rd_u32(srow + x * 4);
                    r = (uint8_t)((px & r_mask) >> r_sh);
                    g = (uint8_t)((px & g_mask) >> g_sh);
                    b = (uint8_t)((px & b_mask) >> b_sh);
                    if (has_any_alpha) a = (uint8_t)((px & a_mask) >> a_sh);
                    else if (r == 255 && g == 0 && b == 255) a = 0;
                } else {
                    b = srow[x * 3 + 0];
                    g = srow[x * 3 + 1];
                    r = srow[x * 3 + 2];
                    if (r == 255 && g == 0 && b == 255) a = 0;
                }
                drow[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
            }
        }

        sys::munmap(raw, MAX_BMP_BYTES);
        out->pixels = pixels;
        out->width = w;
        out->height = h;
        out->hot_x = 0;
        out->hot_y = 0;
        return true;
    }

    void draw_cursor_image(gui::Surface& cv, const CursorImage& cur, int32_t mx, int32_t my) {
        int32_t ox = mx - cur.hot_x;
        int32_t oy = my - cur.hot_y;

        if (!cur.valid()) {
            for (int32_t r = 0; r < 10; r++) {
                for (int32_t c = 0; c <= r && c < 7; c++) {
                    int32_t px = ox + c, py = oy + r;
                    if (px >= 0 && py >= 0 && px < cv.w && py < cv.h) {
                        bool edge = (c == 0 || c == r || r == 9);
                        cv.pixels[(uint64_t)py * cv.stride + px] = edge ? 0x000000 : 0xFFFFFF;
                    }
                }
            }
            return;
        }

        for (int32_t y = 0; y < cur.height; y++) {
            int32_t py = oy + y;
            if (py < 0 || py >= cv.h) continue;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;
            const uint32_t* srow = cur.pixels + (uint64_t)y * (uint64_t)cur.width;

            for (int32_t x = 0; x < cur.width; x++) {
                int32_t px = ox + x;
                if (px < 0 || px >= cv.w) continue;
                uint32_t argb = srow[x];
                uint8_t a = (uint8_t)(argb >> 24);
                if (a == 0) continue;
                drow[px] = blend_rgb(argb & 0x00FFFFFFu, drow[px], a);
            }
        }
    }

    uint32_t blend_rgb(uint32_t fg, uint32_t bg, uint8_t alpha) {
        if (alpha == 0) return bg;
        if (alpha == 255) return fg;
        uint32_t inv = 255u - alpha;
        uint32_t r = (((fg >> 16) & 0xFFu) * alpha + ((bg >> 16) & 0xFFu) * inv + 127u) / 255u;
        uint32_t g = (((fg >> 8) & 0xFFu) * alpha + ((bg >> 8) & 0xFFu) * inv + 127u) / 255u;
        uint32_t b = ((fg & 0xFFu) * alpha + (bg & 0xFFu) * inv + 127u) / 255u;
        return (r << 16) | (g << 8) | b;
    }

    void fill_alpha(gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                    uint32_t col, uint8_t alpha) {
        if (w <= 0 || h <= 0 || alpha == 0) return;
        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);

        int32_t x0 = ui_max(x, cx0);
        int32_t y0 = ui_max(y, cy0);
        int32_t x1 = ui_min(x + w, cx1);
        int32_t y1 = ui_min(y + h, cy1);
        if (x0 >= x1 || y0 >= y1) return;

        for (int32_t py = y0; py < y1; py++) {
            uint32_t* row = cv.pixels + (uint64_t)py * cv.stride;
            for (int32_t px = x0; px < x1; px++) {
                row[px] = blend_rgb(col, row[px], alpha);
            }
        }
    }

    void draw_label_alpha(gui::Surface& cv, TrueTypeFont* font, int32_t x, int32_t y,
                          const char* text, uint32_t fg, uint8_t alpha,
                          float px_size, int32_t fallback_scale) {
        if (!text || !text[0] || alpha == 0) return;
        if (!font || !font->valid()) {
            if (alpha > 80) cv.draw_text(x, y, text, fg, fallback_scale);
            return;
        }

        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);

        int32_t ascent_px = (int32_t)(px_size * 0.82f);
        int32_t cur_x = x;
        int32_t baseline_y = y + ascent_px;

        for (const char* p = text; *p; p++) {
            GlyphCoverage g{};
            if (!font->get_glyph((uint8_t)*p, px_size, &g)) continue;

            if (g.alpha && g.width > 0 && g.height > 0) {
                for (int32_t gy = 0; gy < g.height; gy++) {
                    int32_t py = baseline_y + g.yoff + gy;
                    if (py < cy0 || py >= cy1) continue;
                    uint32_t* row = cv.pixels + (uint64_t)py * cv.stride;
                    const uint8_t* arow = g.alpha + (size_t)gy * (size_t)g.width;
                    for (int32_t gx = 0; gx < g.width; gx++) {
                        int32_t px = cur_x + g.xoff + gx;
                        if (px < cx0 || px >= cx1) continue;
                        uint32_t a = ((uint32_t)arow[gx] * (uint32_t)alpha) / 255u;
                        if (a > 0) row[px] = blend_rgb(fg, row[px], (uint8_t)a);
                    }
                }
            }
            cur_x += g.advance;
        }
    }

    void draw_label(gui::Surface& cv, TrueTypeFont* font, int32_t x, int32_t y,
                    const char* text, uint32_t fg, float px_size, int32_t fallback_scale) {
        draw_label_alpha(cv, font, x, y, text, fg, 255, px_size, fallback_scale);
    }

    void draw_shadow_label(gui::Surface& cv, TrueTypeFont* font, int32_t x, int32_t y,
                           const char* text, uint32_t fg, float px_size, int32_t fallback_scale) {
        draw_label(cv, font, x, y + 1, text, 0x060C14u, px_size, fallback_scale);
        draw_label(cv, font, x, y, text, fg, px_size, fallback_scale);
    }

    int32_t measure_label(TrueTypeFont* font, const char* text, float px_size,
                          int32_t fallback_scale) {
        if (!text || !text[0]) return 0;
        if (font && font->valid()) return (int32_t)font->measure_text(text, px_size);
        return (int32_t)gui::str_len(text) * 6 * fallback_scale;
    }

    Palette make_palette(ThemeMode mode, AccentColor accent) {
        Palette p{};
        p.mode = mode;
        p.accent = accent;
        p.danger = 0xCF2E2E;

        switch (accent) {
            case AccentColor::Red:
                p.accent_primary = 0xCF2E2E;
                p.accent_hover = 0xE84848;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Green:
                p.accent_primary = 0x239646;
                p.accent_hover = 0x34B35B;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Purple:
                p.accent_primary = 0x7A44E3;
                p.accent_hover = 0x9362F2;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Orange:
                p.accent_primary = 0xEA580C;
                p.accent_hover = 0xF97316;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Teal:
                p.accent_primary = 0x0D9488;
                p.accent_hover = 0x14B8A6;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Pink:
                p.accent_primary = 0xDB2777;
                p.accent_hover = 0xEC4899;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Gold:
                p.accent_primary = 0xCA8A04;
                p.accent_hover = 0xEAB308;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Blue:
            default:
                p.accent_primary = 0x2882DC;
                p.accent_hover = 0x459EF5;
                p.accent_text = 0xFFFFFF;
                break;
        }

        if (mode == ThemeMode::Light) {
            p.wall_top = 0xDCE8F5;
            p.wall_bot = 0xC2D6EB;
            p.bar_bg = 0xEEF4FA;
            p.bar_border = 0xB8CBE0;
            p.win_bg = 0xF2F6FA;
            p.sidebar_bg = 0xE4EDF6;
            p.card_bg = 0xF8FBFE;
            p.row_hover = 0xDCEAF7;
            p.row_selected = blend_rgb(p.accent_primary, 0xFFFFFF, 55);
            p.border = 0xB4C8DF;
            p.text_primary = 0x0F1C2B;
            p.text_secondary = 0x4A627A;
        } else {
            p.wall_top = 0x101926;
            p.wall_bot = 0x0A1018;
            p.bar_bg = 0x0E1826;
            p.bar_border = 0x263B54;
            p.win_bg = 0x0E1621;
            p.sidebar_bg = 0x0A111A;
            p.card_bg = 0x131F2E;
            p.row_hover = 0x1B2D42;
            p.row_selected = blend_rgb(p.accent_primary, 0x0E1621, 95);
            p.border = 0x2B4059;
            p.text_primary = 0xF3F6FA;
            p.text_secondary = 0x9CB2C9;
        }

        return p;
    }

    void draw_button(gui::Surface& cv, TrueTypeFont* font, const Palette& pal,
                     int32_t x, int32_t y, int32_t w, int32_t h,
                     const char* label, bool hovered, bool active) {
        bool light = (pal.mode == ThemeMode::Light);
        int32_t r = (h >= 24) ? 5 : 3;

        uint32_t top_col, mid_col, bot_col, bdr_col;
        uint8_t rim_top_a = 120, rim_side_a = 45;

        if (active) {
            top_col = blend_rgb(0xFFFFFFu, pal.accent_primary, 115);
            mid_col = pal.accent_primary;
            bot_col = blend_rgb(0x000000u, pal.accent_primary, 75);
            bdr_col = blend_rgb(0xFFFFFFu, pal.accent_primary, 125);
            rim_top_a = 150;
            rim_side_a = 65;
        } else if (hovered) {
            if (light) {
                top_col = 0xFFFFFFu;
                mid_col = blend_rgb(pal.accent_primary, 0xFFFFFFu, 38);
                bot_col = blend_rgb(pal.accent_primary, 0xFFFFFFu, 68);
                bdr_col = pal.accent_primary;
            } else {
                uint32_t tint = blend_rgb(pal.accent_primary, pal.card_bg, 105);
                top_col = blend_rgb(0xFFFFFFu, tint, 75);
                mid_col = tint;
                bot_col = blend_rgb(0x000000u, tint, 65);
                bdr_col = blend_rgb(0xFFFFFFu, pal.accent_primary, 115);
            }
            rim_top_a = 140;
            rim_side_a = 55;
        } else {
            if (light) {
                top_col = 0xFFFFFFu;
                mid_col = 0xEBF2F9u;
                bot_col = 0xD6E3F0u;
                bdr_col = 0x9EB4CCu;
                rim_top_a = 180;
                rim_side_a = 95;
            } else {
                top_col = 0x2F455Eu;
                mid_col = 0x1C2C3Eu;
                bot_col = 0x111C2Au;
                bdr_col = 0x45607Du;
                rim_top_a = 110;
                rim_side_a = 38;
            }
        }

        draw_aero_pill_opaque(cv, x, y, w, h, top_col, mid_col, bot_col, bdr_col,
                              rim_top_a, rim_side_a, r);

        uint32_t fg = active ? pal.accent_text : pal.text_primary;
        float px = 14.0f;
        int32_t tw = measure_label(font, label, px, 2);
        int32_t th = (font && font->valid()) ? font->line_height(px) : 14;
        int32_t tx = x + (w - tw) / 2;
        int32_t ty = y + (h - th) / 2;
        if (active || !light) {
            draw_label(cv, font, tx, ty + 1, label, 0x050A12u, px, 2);
        }
        draw_label(cv, font, tx, ty, label, fg, px, 2);
    }

    void draw_card(gui::Surface& cv, TrueTypeFont* font, const Palette& pal,
                   int32_t x, int32_t y, int32_t w, int32_t h, const char* title) {
        if (w <= 0 || h <= 0) return;
        bool light = (pal.mode == ThemeMode::Light);
        int32_t r = 6;

        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);
        int32_t rx0 = ui_max(x, cx0), ry0 = ui_max(y, cy0);
        int32_t rx1 = ui_min(x + w, cx1), ry1 = ui_min(y + h, cy1);
        if (rx0 >= rx1 || ry0 >= ry1) return;

        bool has_title = (title && title[0]);
        uint32_t top_sheen = light ? 0xFFFFFFu : blend_rgb(0xA6CCF0u, pal.card_bg, 26);
        uint32_t bot_shade = light ? 0xEDF4FBu : blend_rgb(0x060B12u, pal.card_bg, 55);
        uint32_t hdr_top = light ? 0xFFFFFFu : blend_rgb(0xA6CCF0u, pal.card_bg, 44);
        uint32_t hdr_bot = light ? 0xE6EFF8u : blend_rgb(0x7EAAD6u, pal.card_bg, 18);
        uint32_t rim_top = light ? 0xFFFFFFu : blend_rgb(0xFFFFFFu, pal.card_bg, 68);
        uint32_t rim_side = light ? 0xF8FBFEu : blend_rgb(0xFFFFFFu, pal.card_bg, 24);
        int32_t sheen_h = (h / 3 > 28) ? (h / 3) : 28;

        for (int32_t py = ry0; py < ry1; py++) {
            int32_t ly = py - y;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;

            uint32_t base;
            if (has_title && ly < 33) {
                base = (ly < 16) ? hdr_top : hdr_bot;
            } else if (ly < sheen_h) {
                uint8_t t = (uint8_t)((ly * 255) / sheen_h);
                base = blend_rgb(pal.card_bg, top_sheen, t);
            } else {
                uint8_t t = (uint8_t)(((ly - sheen_h) * 255) / ui_max(1, h - sheen_h));
                base = blend_rgb(bot_shade, pal.card_bg, t);
            }

            uint32_t rim_col = (ly <= 2) ? rim_top : rim_side;
            for (int32_t px = rx0; px < rx1; px++) {
                int zone = rounded_pixel_zone(px - x, ly, w, h, r, true, true);
                if (zone == 0) continue;
                if (zone == 1) drow[px] = pal.border;
                else if (zone == 2) drow[px] = rim_col;
                else drow[px] = base;
            }
        }

        if (has_title) {
            if (!light) draw_label(cv, font, x + 12, y + 11, title, 0x050A12u, 15.0f, 2);
            draw_label(cv, font, x + 12, y + 10, title, pal.text_primary, 15.0f, 2);
            cv.fill_rect(x + 2, y + 33, w - 4, 1, pal.border);
        }
    }

    void draw_list_row(gui::Surface& cv, TrueTypeFont* font, const Palette& pal,
                       int32_t x, int32_t y, int32_t w, int32_t h,
                       uint32_t badge_col, const char* title, const char* meta,
                       bool hovered, bool selected) {
        bool light = (pal.mode == ThemeMode::Light);
        cv.fill_rect(x, y, w, h, pal.win_bg);

        if (selected) {
            uint32_t top_col = light ? blend_rgb(pal.accent_primary, 0xFFFFFFu, 42)
                                     : blend_rgb(0xFFFFFFu, blend_rgb(pal.accent_primary, pal.win_bg, 145), 62);
            uint32_t mid_col = light ? blend_rgb(pal.accent_primary, 0xFFFFFFu, 72)
                                     : blend_rgb(pal.accent_primary, pal.win_bg, 135);
            uint32_t bot_col = light ? blend_rgb(pal.accent_primary, 0xFFFFFFu, 95)
                                     : blend_rgb(pal.accent_primary, pal.win_bg, 95);
            uint32_t bdr_col = blend_rgb(0xFFFFFFu, pal.accent_primary, light ? 20 : 95);
            draw_aero_pill_opaque(cv, x + 2, y + 1, w - 4, h - 2,
                                  top_col, mid_col, bot_col, bdr_col, 130, 48, 5);
            cv.fill_rect(x + 3, y + 5, 3, h - 10,
                         light ? pal.accent_primary : blend_rgb(0xFFFFFFu, pal.accent_primary, 140));
        } else if (hovered) {
            uint32_t top_col = light ? 0xF5FAFFu : 0x263C54u;
            uint32_t mid_col = light ? 0xDCEAF8u : 0x19293Bu;
            uint32_t bot_col = light ? 0xCBE0F4u : 0x12202Fu;
            uint32_t bdr_col = light ? 0x99BEE3u : 0x3D5A78u;
            draw_aero_pill_opaque(cv, x + 2, y + 1, w - 4, h - 2,
                                  top_col, mid_col, bot_col, bdr_col, 110, 35, 5);
        }

        int32_t badge_sz = (h - 12 > 14) ? (h - 12) : 14;
        int32_t badge_y = y + (h - badge_sz) / 2;
        draw_aero_pill_opaque(cv, x + 10, badge_y, badge_sz, badge_sz,
                              blend_rgb(0xFFFFFFu, badge_col, 110),
                              badge_col,
                              blend_rgb(0x000000u, badge_col, 85),
                              blend_rgb(0xFFFFFFu, badge_col, 95),
                              135, 45, 4);

        float px = 14.0f;
        int32_t th = (font && font->valid()) ? font->line_height(px) : 14;
        int32_t text_x = x + 10 + badge_sz + 10;
        int32_t text_y = y + (h - th) / 2;
        if (!light) draw_label(cv, font, text_x, text_y + 1, title, 0x050A12u, px, 2);
        draw_label(cv, font, text_x, text_y, title, pal.text_primary, px, 2);

        if (meta && meta[0]) {
            int32_t mw = measure_label(font, meta, 13.0f, 1);
            int32_t mh = (font && font->valid()) ? font->line_height(13.0f) : 7;
            draw_label(cv, font, x + w - mw - 14, y + (h - mh) / 2,
                       meta, pal.text_secondary, 13.0f, 1);
        }
    }

    bool load_appearance(ThemeMode* out_mode, AccentColor* out_accent) {
        ThemeMode mode = ThemeMode::Dark;
        AccentColor accent = AccentColor::Blue;

        int64_t fd = sys::open("1:/cpos/system/theme.cfg", sys::O_READ);
        if (fd >= 0) {
            char buf[128] = {};
            int64_t n = sys::read((uint64_t)fd, buf, sizeof(buf) - 1);
            sys::close((uint64_t)fd);
            if (n > 0) {
                buf[n] = '\0';
                if (contains(buf, "theme=light")) mode = ThemeMode::Light;
                else if (contains(buf, "theme=dark")) mode = ThemeMode::Dark;

                if (contains(buf, "accent=red")) accent = AccentColor::Red;
                else if (contains(buf, "accent=green")) accent = AccentColor::Green;
                else if (contains(buf, "accent=purple")) accent = AccentColor::Purple;
                else if (contains(buf, "accent=orange")) accent = AccentColor::Orange;
                else if (contains(buf, "accent=teal")) accent = AccentColor::Teal;
                else if (contains(buf, "accent=pink")) accent = AccentColor::Pink;
                else if (contains(buf, "accent=gold")) accent = AccentColor::Gold;
                else if (contains(buf, "accent=blue")) accent = AccentColor::Blue;
            }
        }

        if (out_mode) *out_mode = mode;
        if (out_accent) *out_accent = accent;
        return fd >= 0;
    }

    bool save_appearance(ThemeMode mode, AccentColor accent) {
        const char* m_str = (mode == ThemeMode::Light) ? "light" : "dark";
        const char* a_str = "blue";
        if (accent == AccentColor::Red) a_str = "red";
        else if (accent == AccentColor::Green) a_str = "green";
        else if (accent == AccentColor::Purple) a_str = "purple";
        else if (accent == AccentColor::Orange) a_str = "orange";
        else if (accent == AccentColor::Teal) a_str = "teal";
        else if (accent == AccentColor::Pink) a_str = "pink";
        else if (accent == AccentColor::Gold) a_str = "gold";

        char line[64] = {};
        int p = 0;
        str_append_cap(line, p, sizeof(line), "theme=");
        str_append_cap(line, p, sizeof(line), m_str);
        str_append_cap(line, p, sizeof(line), "\naccent=");
        str_append_cap(line, p, sizeof(line), a_str);
        str_append_cap(line, p, sizeof(line), "\n");

        int64_t fd = sys::open("1:/cpos/system/theme.cfg",
                               sys::O_WRITE | sys::O_CREATE | sys::O_TRUNC);
        if (fd < 0) return false;
        int64_t w = sys::write((uint64_t)fd, line, (uint64_t)p);
        sys::close((uint64_t)fd);
        return w == p;
    }

    bool load_wallpaper_config(char* out_path, int max_len) {
        if (!out_path || max_len <= 1) return false;
        const char* fallback = "1:/cpos/wallpapers/lake.bmp";

        int64_t fd = sys::open("1:/cpos/system/wallpaper.cfg", sys::O_READ);
        if (fd >= 0) {
            char buf[160] = {};
            int64_t n = sys::read((uint64_t)fd, buf, sizeof(buf) - 1);
            sys::close((uint64_t)fd);
            if (n > 0) {
                buf[n] = '\0';
                const char* key = "wallpaper=";
                const char* p = buf;
                while (*p) {
                    if (strncmp(p, key, 10) == 0) {
                        p += 10;
                        int i = 0;
                        while (p[i] && p[i] != '\n' && p[i] != '\r' && i < max_len - 1) {
                            out_path[i] = p[i];
                            i++;
                        }
                        out_path[i] = '\0';
                        if (i > 0) return true;
                        break;
                    }
                    while (*p && *p != '\n') p++;
                    if (*p == '\n') p++;
                }
            }
        }

        int i = 0;
        for (; fallback[i] && i < max_len - 1; i++) out_path[i] = fallback[i];
        out_path[i] = '\0';
        return false;
    }

    bool save_wallpaper_config(const char* path) {
        if (!path || !path[0]) return false;
        char buf[160] = {};
        int p = 0;
        str_append_cap(buf, p, sizeof(buf), "wallpaper=");
        str_append_cap(buf, p, sizeof(buf), path);
        str_append_cap(buf, p, sizeof(buf), "\n");

        int64_t fd = sys::open("1:/cpos/system/wallpaper.cfg",
                               sys::O_WRITE | sys::O_CREATE | sys::O_TRUNC);
        if (fd < 0) return false;
        int64_t w = sys::write((uint64_t)fd, buf, (uint64_t)p);
        sys::close((uint64_t)fd);
        return w == p;
    }

    bool load_bmp(const char* path, Bitmap* out, bool magenta_key) {
        if (!path || !out) return false;
        *out = {};

        int64_t fd = sys::open(path, sys::O_READ);
        if (fd < 0) return false;

        uint8_t hdr[54];
        if (!read_exact((uint64_t)fd, hdr, sizeof(hdr)) || hdr[0] != 'B' || hdr[1] != 'M') {
            sys::close((uint64_t)fd);
            return false;
        }

        uint32_t data_off = rd_u32(hdr + 10);
        uint32_t dib_size = rd_u32(hdr + 14);
        int32_t w = rd_i32(hdr + 18);
        int32_t raw_h = rd_i32(hdr + 22);
        uint16_t bpp = rd_u16(hdr + 28);
        uint32_t comp = rd_u32(hdr + 30);

        if (raw_h == 0 || raw_h == (int32_t)0x80000000u) {
            sys::close((uint64_t)fd);
            return false;
        }
        bool top_down = (raw_h < 0);
        int32_t h = top_down ? -raw_h : raw_h;

        if (w <= 0 || h <= 0 || w > 4096 || h > 4096 ||
            (bpp != 24 && bpp != 32) ||
            (comp != 0 && comp != 3 && comp != 6) ||
            data_off < 54 || data_off > 65536) {
            sys::close((uint64_t)fd);
            return false;
        }

        uint8_t masks_raw[16] = {};
        uint32_t masks_read = 0;
        uint32_t extra = data_off - 54;
        if (extra > 0) {
            masks_read = (extra < 16u) ? extra : 16u;
            if (!read_exact((uint64_t)fd, masks_raw, masks_read)) {
                sys::close((uint64_t)fd);
                return false;
            }
            if (extra > masks_read && !skip_exact((uint64_t)fd, extra - masks_read)) {
                sys::close((uint64_t)fd);
                return false;
            }
        }

        uint32_t r_mask = 0x00FF0000u;
        uint32_t g_mask = 0x0000FF00u;
        uint32_t b_mask = 0x000000FFu;
        uint32_t a_mask = 0xFF000000u;
        if (bpp == 32 && (comp == 3 || comp == 6) && masks_read >= 12) {
            r_mask = rd_u32(masks_raw + 0);
            g_mask = rd_u32(masks_raw + 4);
            b_mask = rd_u32(masks_raw + 8);
            if ((dib_size >= 56 || comp == 6) && masks_read >= 16) {
                uint32_t am = rd_u32(masks_raw + 12);
                if (am != 0) a_mask = am;
            }
        }

        auto mask_shift = [](uint32_t m) -> int {
            if (!m) return 0;
            int s = 0;
            while ((m & 1u) == 0) { m >>= 1; s++; }
            return s;
        };
        int r_sh = mask_shift(r_mask);
        int g_sh = mask_shift(g_mask);
        int b_sh = mask_shift(b_mask);
        int a_sh = mask_shift(a_mask);

        uint32_t bytes_per_px = (uint32_t)(bpp / 8);
        uint32_t row_stride = ((uint32_t)w * bytes_per_px + 3u) & ~3u;
        uint64_t px_bytes = (uint64_t)w * (uint64_t)h * 4ULL;

        auto* pixels = static_cast<uint32_t*>(sys::mmap(px_bytes));
        if (!pixels) {
            sys::close((uint64_t)fd);
            return false;
        }

        constexpr uint32_t TARGET_BUF = 8388608;
        uint32_t rows_per_chunk = TARGET_BUF / row_stride;
        if (rows_per_chunk < 1) rows_per_chunk = 1;
        if (rows_per_chunk > (uint32_t)h) rows_per_chunk = (uint32_t)h;
        uint64_t chunk_bytes = (uint64_t)rows_per_chunk * (uint64_t)row_stride;

        auto* row_buf = static_cast<uint8_t*>(sys::mmap(chunk_bytes));
        if (!row_buf) {
            sys::munmap(pixels, px_bytes);
            sys::close((uint64_t)fd);
            return false;
        }

        bool standard_bgra = (bpp == 32 && r_mask == 0x00FF0000u && g_mask == 0x0000FF00u &&
                              b_mask == 0x000000FFu && a_mask == 0xFF000000u);
        bool has_any_alpha = false;
        int32_t y_done = 0;

        while (y_done < h) {
            int32_t batch = h - y_done;
            if ((uint32_t)batch > rows_per_chunk) batch = (int32_t)rows_per_chunk;
            size_t need = (size_t)batch * (size_t)row_stride;

            if (!read_exact((uint64_t)fd, row_buf, need)) {
                sys::munmap(row_buf, chunk_bytes);
                sys::munmap(pixels, px_bytes);
                sys::close((uint64_t)fd);
                return false;
            }

            for (int32_t i = 0; i < batch; i++) {
                int32_t file_y = y_done + i;
                int32_t dst_y = top_down ? file_y : (h - 1 - file_y);
                const uint8_t* srow = row_buf + (uint64_t)i * row_stride;
                uint32_t* drow = pixels + (uint64_t)dst_y * (uint64_t)w;

                if (bpp == 32) {
                    if (standard_bgra) {
                        const uint32_t* s32 = reinterpret_cast<const uint32_t*>(srow);
                        for (int32_t x = 0; x < w; x++) {
                            uint32_t px = s32[x];
                            if ((px & 0xFF000000u) != 0) has_any_alpha = true;
                            drow[x] = px;
                        }
                    } else {
                        for (int32_t x = 0; x < w; x++) {
                            uint32_t px = rd_u32(srow + x * 4);
                            uint8_t r = (uint8_t)((px & r_mask) >> r_sh);
                            uint8_t g = (uint8_t)((px & g_mask) >> g_sh);
                            uint8_t b = (uint8_t)((px & b_mask) >> b_sh);
                            uint8_t a = a_mask ? (uint8_t)((px & a_mask) >> a_sh) : 255;
                            if (a != 0) has_any_alpha = true;
                            drow[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
                        }
                    }
                } else {
                    for (int32_t x = 0; x < w; x++) {
                        uint8_t b = srow[x * 3 + 0];
                        uint8_t g = srow[x * 3 + 1];
                        uint8_t r = srow[x * 3 + 2];
                        uint8_t a = (magenta_key && r == 255 && g == 0 && b == 255) ? 0 : 255;
                        drow[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
                    }
                }
            }
            y_done += batch;
        }

        sys::munmap(row_buf, chunk_bytes);
        sys::close((uint64_t)fd);

        if (bpp == 32 && !has_any_alpha) {
            uint64_t total = (uint64_t)w * (uint64_t)h;
            for (uint64_t i = 0; i < total; i++) {
                uint32_t rgb = pixels[i] & 0x00FFFFFFu;
                uint32_t a = (magenta_key && rgb == 0x00FF00FFu) ? 0u : 0xFF000000u;
                pixels[i] = a | rgb;
            }
        }

        out->pixels = pixels;
        out->width = w;
        out->height = h;
        return true;
    }

    void free_bmp(Bitmap* bmp) {
        if (!bmp || !bmp->pixels) return;
        uint64_t px_bytes = (uint64_t)bmp->width * (uint64_t)bmp->height * 4ULL;
        sys::munmap(bmp->pixels, px_bytes);
        *bmp = {};
    }

    void draw_bitmap(gui::Surface& cv, const Bitmap& bmp, int32_t dx, int32_t dy) {
        if (!bmp.valid()) return;
        int32_t cx0, cy0, cx1, cy1;
        get_clip(cv, cx0, cy0, cx1, cy1);

        int32_t sy0 = (dy < cy0) ? (cy0 - dy) : 0;
        int32_t sy1 = (dy + bmp.height > cy1) ? (cy1 - dy) : bmp.height;
        int32_t sx0 = (dx < cx0) ? (cx0 - dx) : 0;
        int32_t sx1 = (dx + bmp.width > cx1) ? (cx1 - dx) : bmp.width;
        if (sx0 >= sx1 || sy0 >= sy1) return;

        for (int32_t sy = sy0; sy < sy1; sy++) {
            uint32_t* drow = cv.pixels + (uint64_t)(dy + sy) * cv.stride;
            const uint32_t* srow = bmp.pixels + (uint64_t)sy * (uint64_t)bmp.width;
            for (int32_t sx = sx0; sx < sx1; sx++) {
                uint32_t argb = srow[sx];
                uint8_t a = (uint8_t)(argb >> 24);
                if (a == 0) continue;
                int32_t px = dx + sx;
                if (a == 255) drow[px] = argb & 0x00FFFFFFu;
                else drow[px] = blend_rgb(argb & 0x00FFFFFFu, drow[px], a);
            }
        }
    }
}