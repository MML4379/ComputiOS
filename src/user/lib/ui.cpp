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
        p.danger = 0xDC2626;

        switch (accent) {
            case AccentColor::Red:
                p.accent_primary = 0xDC2626;
                p.accent_hover = 0xB91C1C;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Green:
                p.accent_primary = 0x16A34A;
                p.accent_hover = 0x15803D;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Purple:
                p.accent_primary = 0x7C3AED;
                p.accent_hover = 0x6D28D9;
                p.accent_text = 0xFFFFFF;
                break;
            case AccentColor::Blue:
            default:
                p.accent_primary = 0x2563EB;
                p.accent_hover = 0x1D4ED8;
                p.accent_text = 0xFFFFFF;
                break;
        }

        if (mode == ThemeMode::Light) {
            p.wall_top = 0xDCE5F2;
            p.wall_bot = 0xC6D4E8;
            p.bar_bg = 0xF8FAFC;
            p.bar_border = 0xCBD5E1;
            p.win_bg = 0xFFFFFF;
            p.sidebar_bg = 0xF1F5F9;
            p.card_bg = 0xF8FAFC;
            p.row_hover = 0xE2E8F0;
            p.row_selected = blend_rgb(p.accent_primary, 0xFFFFFF, 36);
            p.border = 0xCBD5E1;
            p.text_primary = 0x0F172A;
            p.text_secondary = 0x475569;
        } else {
            p.wall_top = 0x111622;
            p.wall_bot = 0x1A2234;
            p.bar_bg = 0x131926;
            p.bar_border = 0x263146;
            p.win_bg = 0x182030;
            p.sidebar_bg = 0x121824;
            p.card_bg = 0x1E283B;
            p.row_hover = 0x263248;
            p.row_selected = blend_rgb(p.accent_primary, 0x182030, 72);
            p.border = 0x2E3B52;
            p.text_primary = 0xF1F5F9;
            p.text_secondary = 0x94A3B8;
        }

        return p;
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

    void draw_button(gui::Surface& cv, TrueTypeFont* font, const Palette& pal,
                    int32_t x, int32_t y, int32_t w, int32_t h,
                    const char* label, bool hovered, bool active) {
        uint32_t bg = active ? pal.accent_primary : (hovered ? pal.row_hover : pal.card_bg);
        uint32_t bd = active ? pal.accent_primary : (hovered ? pal.accent_primary : pal.border);
        uint32_t fg = active ? pal.accent_text : pal.text_primary;

        cv.fill_rect(x, y, w, h, bg);
        cv.draw_rect(x, y, w, h, bd);

        float px = 14.0f;
        int32_t tw = measure_label(font, label, px, 2);
        int32_t th = (font && font->valid()) ? font->line_height(px) : 14;
        int32_t tx = x + (w - tw) / 2;
        int32_t ty = y + (h - th) / 2;
        draw_label(cv, font, tx, ty, label, fg, px, 2);
    }

    void draw_card(gui::Surface& cv, TrueTypeFont* font, const Palette& pal,
                int32_t x, int32_t y, int32_t w, int32_t h, const char* title) {
        cv.fill_rect(x, y, w, h, pal.card_bg);
        cv.draw_rect(x, y, w, h, pal.border);
        if (title && title[0]) {
            draw_label(cv, font, x + 12, y + 10, title, pal.text_primary, 15.0f, 2);
            cv.fill_rect(x + 12, y + 32, w - 24, 1, pal.border);
        }
    }

    void draw_list_row(gui::Surface& cv, TrueTypeFont* font, const Palette& pal,
                    int32_t x, int32_t y, int32_t w, int32_t h,
                    uint32_t badge_col, const char* title, const char* meta,
                    bool hovered, bool selected) {
        uint32_t bg = selected ? pal.row_selected : (hovered ? pal.row_hover : pal.win_bg);
        cv.fill_rect(x, y, w, h, bg);
        if (selected) {
            cv.fill_rect(x, y, 3, h, pal.accent_primary);
        }

        int32_t badge_sz = (h - 12 > 14) ? (h - 12) : 14;
        int32_t badge_y = y + (h - badge_sz) / 2;
        cv.fill_rect(x + 10, badge_y, badge_sz, badge_sz, badge_col);
        cv.draw_rect(x + 10, badge_y, badge_sz, badge_sz, pal.border);

        float px = 14.0f;
        int32_t th = (font && font->valid()) ? font->line_height(px) : 14;
        int32_t text_x = x + 10 + badge_sz + 10;
        int32_t text_y = y + (h - th) / 2;
        draw_label(cv, font, text_x, text_y, title, pal.text_primary, px, 2);

        if (meta && meta[0]) {
            int32_t mw = measure_label(font, meta, 13.0f, 1);
            int32_t mh = (font && font->valid()) ? font->line_height(13.0f) : 7;
            draw_label(cv, font, x + w - mw - 12, y + (h - mh) / 2,
                    meta, pal.text_secondary, 13.0f, 1);
        }
    }
} // namespace cpos::ui