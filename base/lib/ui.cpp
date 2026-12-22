#include <cpos/ui.hpp>
#include <cpos/syscall.hpp>
#include <string.h>

namespace cpos::ui {
    namespace {
        bool contains(const char* s, const char* sub) {
            if (!s || !sub || !sub[0]) return false;
            size_t n = strlen(sub);
            for (size_t i = 0; s[i]; i++) {
                if (strncmp(s + i, sub, n) == 0) return true;
            }
            return false;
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

        int days_in_month(uint32_t year, uint32_t month) {
            static constexpr int DAYS[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
            if (month < 1 || month > 12) return 30;
            if (month == 2) {
                bool leap = ((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0);
                return leap ? 29 : 28;
            }
            return DAYS[month - 1];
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

        void append_u32_pad(char* out, int& p, uint32_t v, bool pad2) {
            char tmp[12];
            int len = 0;
            if (v == 0) tmp[len++] = '0';
            else { while (v > 0) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; } }
            if (pad2 && len < 2) out[p++] = '0';
            for (int i = len - 1; i >= 0; i--) out[p++] = tmp[i];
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

        inline int32_t ui_max(int32_t a, int32_t b) { return a > b ? a : b; }
        inline int32_t ui_min(int32_t a, int32_t b) { return a < b ? a : b; }

        // 0 = outside, 1 = outer border, 2 = inner specular rim, 3 = interior
        int ui_rounded_zone(int32_t lx, int32_t ly, int32_t w, int32_t h, int32_t r) {
            if (r > 0) {
                bool in_top   = (ly < r);
                bool in_bot   = (ly >= h - r);
                bool in_left  = (lx < r);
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

        void draw_aero_pill_opaque(gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                                   uint32_t top_col, uint32_t mid_col, uint32_t bot_col,
                                   uint32_t border_col, uint8_t rim_top_a, uint8_t rim_side_a,
                                   int32_t radius) {
            if (w <= 0 || h <= 0) return;
            int32_t cx0 = ui_max(0, cv.clip_x0);
            int32_t cy0 = ui_max(0, cv.clip_y0);
            int32_t cx1 = (cv.clip_x1 > 0 && cv.clip_x1 < cv.w) ? cv.clip_x1 : cv.w;
            int32_t cy1 = (cv.clip_y1 > 0 && cv.clip_y1 < cv.h) ? cv.clip_y1 : cv.h;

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
                    int zone = ui_rounded_zone(px - x, ly, w, h, radius);
                    if (zone == 0) continue;
                    if (zone == 1)      drow[px] = border_col;
                    else if (zone == 2) drow[px] = inner_rim_col;
                    else                drow[px] = base;
                }
            }
        }
    }

    bool load_time_config(int32_t* out_tz_minutes, bool* out_use_24h) {
        int32_t tz_min = -300; // Default EST (UTC-5)
        bool use_24h   = false;

        int64_t fd = sys::open("1:/cpos/system/time.cfg", sys::O_READ);
        if (fd >= 0) {
            char buf[128] = {};
            int64_t n = sys::read((uint64_t)fd, buf, sizeof(buf) - 1);
            sys::close((uint64_t)fd);
            if (n > 0) {
                buf[n] = '\0';
                tz_min  = parse_int_after(buf, "tz_min=", -300);
                use_24h = (parse_int_after(buf, "use_24h=", 0) != 0);
            }
        }
        if (out_tz_minutes) *out_tz_minutes = tz_min;
        if (out_use_24h)    *out_use_24h    = use_24h;
        return fd >= 0;
    }

    bool save_time_config(int32_t tz_minutes, bool use_24h) {
        char buf[64] = {};
        int p = 0;
        const char* k1 = "tz_min=";
        for (int i = 0; k1[i]; i++) buf[p++] = k1[i];
        if (tz_minutes < 0) {
            buf[p++] = '-';
            append_u32_pad(buf, p, (uint32_t)(-tz_minutes), false);
        } else {
            append_u32_pad(buf, p, (uint32_t)tz_minutes, false);
        }
        buf[p++] = '\n';

        const char* k2 = use_24h ? "use_24h=1\n" : "use_24h=0\n";
        for (int i = 0; k2[i]; i++) buf[p++] = k2[i];
        buf[p] = '\0';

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
        int32_t day  = (int32_t)t->day;
        int32_t mon  = (int32_t)t->month;
        int32_t year = (int32_t)t->year;

        while (total_min < 0) {
            total_min += 1440;
            day--;
            if (day < 1) {
                mon--;
                if (mon < 1) { mon = 12; year--; }
                day = days_in_month((uint32_t)year, (uint32_t)mon);
            }
        }
        while (total_min >= 1440) {
            total_min -= 1440;
            day++;
            if (day > days_in_month((uint32_t)year, (uint32_t)mon)) {
                day = 1;
                mon++;
                if (mon > 12) { mon = 1; year++; }
            }
        }

        t->hour   = (uint8_t)(total_min / 60);
        t->minute = (uint8_t)(total_min % 60);
        t->day    = (uint8_t)day;
        t->month  = (uint8_t)mon;
        t->year   = (uint16_t)year;
    }

    void format_clock_str(const sys::RtcTime& utc_time, int32_t tz_minutes, bool use_24h, char* out) {
        sys::RtcTime loc = utc_time;
        apply_tz_offset(&loc, tz_minutes);

        int p = 0;
        if (use_24h) {
            append_u32_pad(out, p, loc.hour, true);
            out[p++] = ':';
            append_u32_pad(out, p, loc.minute, true);
        } else {
            uint32_t hr = loc.hour % 12;
            if (hr == 0) hr = 12;
            append_u32_pad(out, p, hr, false);
            out[p++] = ':';
            append_u32_pad(out, p, loc.minute, true);
            out[p++] = ' ';
            out[p++] = (loc.hour >= 12) ? 'P' : 'A';
            out[p++] = 'M';
        }
        out[p++] = ' ';
        out[p++] = ' ';
        append_u32_pad(out, p, loc.month, false);
        out[p++] = '/';
        append_u32_pad(out, p, loc.day, false);
        out[p++] = '/';
        append_u32_pad(out, p, loc.year, false);
        out[p] = '\0';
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
                volume = parse_int_after(buf, "vol=", 75);
                if (volume < 0) volume = 0;
                if (volume > 100) volume = 100;
            }
        }
        if (out_enabled) *out_enabled = enabled;
        if (out_volume)  *out_volume  = volume;
        return fd >= 0;
    }

    bool save_audio_config(bool enabled, int32_t volume) {
        if (volume < 0) volume = 0;
        if (volume > 100) volume = 100;

        char buf[32] = {};
        int p = 0;
        buf[p++] = enabled ? '1' : '0';
        buf[p++] = '\n';
        const char* k = "vol=";
        for (int i = 0; k[i]; i++) buf[p++] = k[i];
        append_u32_pad(buf, p, (uint32_t)volume, false);
        buf[p++] = '\n';
        buf[p] = '\0';

        int64_t fd = sys::open("1:/cpos/system/audio.cfg",
                               sys::O_WRITE | sys::O_CREATE | sys::O_TRUNC);
        if (fd < 0) return false;
        int64_t w = sys::write((uint64_t)fd, buf, (uint64_t)p);
        sys::close((uint64_t)fd);
        return w == p;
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
            // 10x10 geometric fallback if cursor image file is missing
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
        uint32_t g = (((fg >> 8)  & 0xFFu) * alpha + ((bg >> 8)  & 0xFFu) * inv + 127u) / 255u;
        uint32_t b = ((fg & 0xFFu) * alpha + (bg & 0xFFu) * inv + 127u) / 255u;
        return (r << 16) | (g << 8) | b;
    }

    void fill_alpha(gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                    uint32_t col, uint8_t alpha) {
        if (w <= 0 || h <= 0 || alpha == 0) return;
        int32_t cx0 = cv.clip_x0;
        int32_t cy0 = cv.clip_y0;
        int32_t cx1 = (cv.clip_x1 > 0) ? cv.clip_x1 : cv.w;
        int32_t cy1 = (cv.clip_y1 > 0) ? cv.clip_y1 : cv.h;

        int32_t x0 = (x < cx0) ? cx0 : x;
        int32_t y0 = (y < cy0) ? cy0 : y;
        int32_t x1 = (x + w > cx1) ? cx1 : (x + w);
        int32_t y1 = (y + h > cy1) ? cy1 : (y + h);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > cv.w) x1 = cv.w;
        if (y1 > cv.h) y1 = cv.h;
        if (x0 >= x1 || y0 >= y1) return;

        for (int32_t py = y0; py < y1; py++) {
            uint32_t* row = cv.pixels + (uint64_t)py * cv.stride;
            for (int32_t px = x0; px < x1; px++) {
                row[px] = blend_rgb(col, row[px], alpha);
            }
        }
    }

    void draw_label(gui::Surface& cv, TrueTypeFont* font, int32_t x, int32_t y,
                    const char* text, uint32_t fg, float px_size, int32_t fallback_scale) {
        if (!text || !text[0]) return;
        if (!font || !font->valid()) {
            cv.draw_text(x, y, text, fg, fallback_scale);
            return;
        }

        int32_t cx0 = cv.clip_x0;
        int32_t cy0 = cv.clip_y0;
        int32_t cx1 = (cv.clip_x1 > 0) ? cv.clip_x1 : cv.w;
        int32_t cy1 = (cv.clip_y1 > 0) ? cv.clip_y1 : cv.h;

        int32_t ascent_px = (int32_t)(px_size * 0.82f);
        int32_t cur_x = x;
        int32_t baseline_y = y + ascent_px;

        for (const char* p = text; *p; p++) {
            GlyphCoverage g{};
            if (!font->get_glyph((uint8_t)*p, px_size, &g)) continue;

            if (g.alpha && g.width > 0 && g.height > 0) {
                for (int32_t gy = 0; gy < g.height; gy++) {
                    int32_t py = baseline_y + g.yoff + gy;
                    if (py < cy0 || py >= cy1 || py < 0 || py >= cv.h) continue;
                    uint32_t* row = cv.pixels + (uint64_t)py * cv.stride;
                    const uint8_t* arow = g.alpha + (size_t)gy * (size_t)g.width;
                    for (int32_t gx = 0; gx < g.width; gx++) {
                        int32_t px = cur_x + g.xoff + gx;
                        if (px < cx0 || px >= cx1 || px < 0 || px >= cv.w) continue;
                        uint8_t a = arow[gx];
                        if (a > 0) row[px] = blend_rgb(fg, row[px], a);
                    }
                }
            }
            cur_x += g.advance;
        }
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

        int32_t cx0 = ui_max(0, cv.clip_x0);
        int32_t cy0 = ui_max(0, cv.clip_y0);
        int32_t cx1 = (cv.clip_x1 > 0 && cv.clip_x1 < cv.w) ? cv.clip_x1 : cv.w;
        int32_t cy1 = (cv.clip_y1 > 0 && cv.clip_y1 < cv.h) ? cv.clip_y1 : cv.h;

        int32_t rx0 = ui_max(x, cx0), ry0 = ui_max(y, cy0);
        int32_t rx1 = ui_min(x + w, cx1), ry1 = ui_min(y + h, cy1);
        if (rx0 >= rx1 || ry0 >= ry1) return;

        bool has_title = (title && title[0]);
        uint32_t top_sheen = light ? 0xFFFFFFu : blend_rgb(0xA6CCF0u, pal.card_bg, 26);
        uint32_t bot_shade = light ? 0xEDF4FBu : blend_rgb(0x060B12u, pal.card_bg, 55);
        uint32_t hdr_top   = light ? 0xFFFFFFu : blend_rgb(0xA6CCF0u, pal.card_bg, 44);
        uint32_t hdr_bot   = light ? 0xE6EFF8u : blend_rgb(0x7EAAD6u, pal.card_bg, 18);
        uint32_t rim_top   = light ? 0xFFFFFFu : blend_rgb(0xFFFFFFu, pal.card_bg, 68);
        uint32_t rim_side  = light ? 0xF8FBFEu : blend_rgb(0xFFFFFFu, pal.card_bg, 24);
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
                int zone = ui_rounded_zone(px - x, ly, w, h, r);
                if (zone == 0) continue;
                if (zone == 1)      drow[px] = pal.border;
                else if (zone == 2) drow[px] = rim_col;
                else                drow[px] = base;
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

        // Clear full row cleanly so rounded hover/selected pills never leave corner artifacts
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

        // Glossy rounded Aero badge icon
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
            int64_t n = sys::read((int)fd, buf, sizeof(buf) - 1);
            sys::close((int)fd);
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
        const char* k1 = "theme=";
        for (int i = 0; k1[i]; i++) line[p++] = k1[i];
        for (int i = 0; m_str[i]; i++) line[p++] = m_str[i];
        line[p++] = '\n';
        const char* k2 = "accent=";
        for (int i = 0; k2[i]; i++) line[p++] = k2[i];
        for (int i = 0; a_str[i]; i++) line[p++] = a_str[i];
        line[p++] = '\n';
        line[p] = '\0';

        int64_t fd = sys::open("1:/cpos/system/theme.cfg",
                            sys::O_WRITE | sys::O_CREATE | sys::O_TRUNC);
        if (fd < 0) return false;
        int64_t w = sys::write((int)fd, line, (uint64_t)p);
        sys::close((int)fd);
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
        const char* key = "wallpaper=";
        for (int i = 0; key[i] && p < (int)sizeof(buf) - 2; i++) buf[p++] = key[i];
        for (int i = 0; path[i] && p < (int)sizeof(buf) - 2; i++) buf[p++] = path[i];
        buf[p++] = '\n';
        buf[p] = '\0';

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

        // Read optional channel bitmasks (offsets 54..69) and skip to pixel data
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

        constexpr uint32_t TARGET_BUF = 8388608; // 8 MiB, 64KiB was not going to cut it and I am not waiting 30 seconds for a 10MiB bitmap to load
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

        bool has_any_alpha = false;
        int32_t y_done = 0;
        while (y_done < h) {
            int32_t batch = h - y_done;
            if ((uint32_t)batch > rows_per_chunk) batch = (int32_t)rows_per_chunk;
            size_t need = (size_t)batch * (size_t)row_stride;
            bool standard_bgra = (bpp == 32 && r_mask == 0x00FF0000u && g_mask == 0x0000FF00u &&
                      b_mask == 0x000000FFu && a_mask == 0xFF000000u);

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

                    for (int32_t x = 0; x < w; x++) {
                        uint32_t px = rd_u32(srow + x * 4);
                        uint8_t r = (uint8_t)((px & r_mask) >> r_sh);
                        uint8_t g = (uint8_t)((px & g_mask) >> g_sh);
                        uint8_t b = (uint8_t)((px & b_mask) >> b_sh);
                        uint8_t a = a_mask ? (uint8_t)((px & a_mask) >> a_sh) : 255;
                        if (a != 0) has_any_alpha = true;
                        drow[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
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

        // If a 32-bit BMP left all alpha bytes as 0 (XRGB), treat pixels as opaque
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

        int32_t cx0 = (cv.clip_x0 > 0) ? cv.clip_x0 : 0;
        int32_t cy0 = (cv.clip_y0 > 0) ? cv.clip_y0 : 0;
        int32_t cx1 = (cv.clip_x1 > 0 && cv.clip_x1 < cv.w) ? cv.clip_x1 : cv.w;
        int32_t cy1 = (cv.clip_y1 > 0 && cv.clip_y1 < cv.h) ? cv.clip_y1 : cv.h;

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
                if (a == 255) {
                    drow[px] = argb & 0x00FFFFFFu;
                } else {
                    drow[px] = blend_rgb(argb & 0x00FFFFFFu, drow[px], a);
                }
            }
        }
    }
}