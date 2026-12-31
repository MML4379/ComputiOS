#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr int32_t WIN_W = 304;
    constexpr int32_t WIN_H = 420;

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    void append_str(char* buf, int& pos, int cap, const char* s) {
        for (int i = 0; s && s[i] && pos < cap - 1; i++) buf[pos++] = s[i];
        buf[pos] = '\0';
    }

    void append_u64(char* buf, int& pos, int cap, uint64_t v) {
        char tmp[24];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0 && len < 23) { tmp[len++] = static_cast<char>('0' + (v % 10)); v /= 10; } }
        for (int i = len - 1; i >= 0 && pos < cap - 1; i--) buf[pos++] = tmp[i];
        buf[pos] = '\0';
    }

    double parse_double(const char* s) {
        bool neg = false;
        int i = 0;
        if (s[i] == '-') { neg = true; i++; }
        double val = 0.0;
        while (s[i] >= '0' && s[i] <= '9') {
            val = val * 10.0 + static_cast<double>(s[i] - '0');
            i++;
        }
        if (s[i] == '.') {
            i++;
            double scale = 0.1;
            while (s[i] >= '0' && s[i] <= '9') {
                val += static_cast<double>(s[i] - '0') * scale;
                scale *= 0.1;
                i++;
            }
        }
        return neg ? -val : val;
    }

    void format_double(double v, char* out, int cap) {
        if (v != v || v > 1e14 || v < -1e14) {
            cpos::gui::str_copy(out, "Overflow", cap);
            return;
        }
        int p = 0;
        out[0] = '\0';
        if (v < 0.0) {
            if (v > -0.0000005) v = 0.0;
            else { append_str(out, p, cap, "-"); v = -v; }
        }

        uint64_t scaled = static_cast<uint64_t>(v * 1000000.0 + 0.5);
        uint64_t int_part = scaled / 1000000ULL;
        uint64_t frac_part = scaled % 1000000ULL;

        append_u64(out, p, cap, int_part);
        if (frac_part > 0) {
            char fbuf[7];
            for (int i = 5; i >= 0; i--) {
                fbuf[i] = static_cast<char>('0' + (frac_part % 10ULL));
                frac_part /= 10ULL;
            }
            fbuf[6] = '\0';
            int flen = 6;
            while (flen > 0 && fbuf[flen - 1] == '0') flen--;
            fbuf[flen] = '\0';
            append_str(out, p, cap, ".");
            append_str(out, p, cap, fbuf);
        }
    }

    struct CalcState {
        char display[32] = "0";
        char expr[48] = "";
        double acc = 0.0;
        char op = 0;
        bool fresh_entry = true;
        bool error = false;

        void clear_all() {
            cpos::gui::str_copy(display, "0", sizeof(display));
            expr[0] = '\0';
            acc = 0.0;
            op = 0;
            fresh_entry = true;
            error = false;
        }

        void backspace() {
            if (error || fresh_entry) { clear_all(); return; }
            int len = cpos::gui::str_len(display);
            if (len <= 1 || (len == 2 && display[0] == '-')) {
                cpos::gui::str_copy(display, "0", sizeof(display));
                fresh_entry = true;
            } else {
                display[len - 1] = '\0';
            }
        }

        void push_digit(char d) {
            if (error) clear_all();
            if (fresh_entry) {
                display[0] = d;
                display[1] = '\0';
                fresh_entry = false;
                return;
            }
            if (cpos::gui::str_eq(display, "0")) {
                display[0] = d;
                display[1] = '\0';
                return;
            }
            int len = cpos::gui::str_len(display);
            if (len < 16) {
                display[len] = d;
                display[len + 1] = '\0';
            }
        }

        void push_dot() {
            if (error) clear_all();
            if (fresh_entry) {
                cpos::gui::str_copy(display, "0.", sizeof(display));
                fresh_entry = false;
                return;
            }
            for (int i = 0; display[i]; i++) if (display[i] == '.') return;
            int len = cpos::gui::str_len(display);
            if (len < 15) {
                display[len] = '.';
                display[len + 1] = '\0';
            }
        }

        void toggle_sign() {
            if (error || cpos::gui::str_eq(display, "0")) return;
            if (display[0] == '-') {
                for (int i = 0; display[i]; i++) display[i] = display[i + 1];
            } else {
                int len = cpos::gui::str_len(display);
                if (len < 16) {
                    for (int i = len; i >= 0; i--) display[i + 1] = display[i];
                    display[0] = '-';
                }
            }
        }

        void compute_pending() {
            double rhs = parse_double(display);
            if (op == '+') acc += rhs;
            else if (op == '-') acc -= rhs;
            else if (op == '*') acc *= rhs;
            else if (op == '/') {
                if (rhs == 0.0) {
                    cpos::gui::str_copy(display, "Cannot divide by 0", sizeof(display));
                    expr[0] = '\0';
                    op = 0;
                    error = true;
                    fresh_entry = true;
                    return;
                }
                acc /= rhs;
            } else {
                acc = rhs;
            }
            format_double(acc, display, sizeof(display));
        }

        void push_op(char next_op) {
            if (error) clear_all();
            if (op != 0 && !fresh_entry) {
                compute_pending();
                if (error) return;
            } else {
                acc = parse_double(display);
            }
            op = next_op;
            int p = 0;
            expr[0] = '\0';
            append_str(expr, p, sizeof(expr), display);
            append_str(expr, p, sizeof(expr), " ");
            char op_s[2] = { next_op, '\0' };
            append_str(expr, p, sizeof(expr), op_s);
            fresh_entry = true;
        }

        void evaluate() {
            if (error || op == 0) return;
            int p = 0;
            expr[0] = '\0';
            char acc_s[32];
            format_double(acc, acc_s, sizeof(acc_s));
            append_str(expr, p, sizeof(expr), acc_s);
            append_str(expr, p, sizeof(expr), " ");
            char op_s[2] = { op, '\0' };
            append_str(expr, p, sizeof(expr), op_s);
            append_str(expr, p, sizeof(expr), " ");
            append_str(expr, p, sizeof(expr), display);
            append_str(expr, p, sizeof(expr), " =");

            compute_pending();
            op = 0;
            fresh_entry = true;
        }
    };
}

int main() {
    cpos::gui::Window win;
    if (!win.create("Calculator", WIN_W, WIN_H)) return 1;

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    CalcState calc{};

    static constexpr const char* KEYS[5][4] = {
        { "C",   "CE", "<-", "/" },
        { "7",   "8",  "9",  "*" },
        { "4",   "5",  "6",  "-" },
        { "1",   "2",  "3",  "+" },
        { "+/-", "0",  ".",  "=" }
    };

    auto render = [&]() {
        auto& s = win.surface;
        bool light = (pal.mode == cpos::ui::ThemeMode::Light);
        s.clear(pal.win_bg);

        // Subtle ambient top wash
        for (int32_t y = 0; y < 96; y++) {
            uint8_t a = static_cast<uint8_t>(((96 - y) * (light ? 22 : 34)) / 96);
            s.fill_rect(0, y, WIN_W, 1, cpos::ui::blend_rgb(pal.accent_primary, pal.win_bg, a));
        }

        // Recessed rounded Aero LCD display panel
        int32_t dx = 14, dy = 14, dw = WIN_W - 28, dh = 96;
        uint32_t d_top = light ? 0xE6EFF8u : 0x09111Cu;
        uint32_t d_mid = light ? 0xF3F8FDu : 0x0E1826u;
        uint32_t d_bot = light ? 0xFFFFFFu : 0x132032u;
        uint32_t d_bdr = light ? 0x9EB6D0u : 0x354E6Bu;
        cpos::ui::draw_aero_pill(s, dx, dy, dw, dh, d_top, d_mid, d_bot, d_bdr, 245, 12);

        // Expression line
        int32_t ew = cpos::ui::measure_label(font, calc.expr, 13.5f, 1);
        cpos::ui::draw_label(s, font, dx + dw - 16 - ew, dy + 14,
                             calc.expr, pal.text_secondary, 13.5f, 1);

        // Main numeric display
        float disp_sz = (cpos::gui::str_len(calc.display) > 12) ? 21.0f : 32.0f;
        int32_t tw = cpos::ui::measure_label(font, calc.display, disp_sz, 2);
        int32_t ty = (disp_sz > 24.0f) ? (dy + 44) : (dy + 52);
        if (!light) {
            cpos::ui::draw_shadow_label(s, font, dx + dw - 16 - tw, ty,
                                        calc.display, pal.text_primary, disp_sz, 2);
        } else {
            cpos::ui::draw_label(s, font, dx + dw - 16 - tw, ty,
                                 calc.display, pal.text_primary, disp_sz, 2);
        }

        // 5x4 Glossy Aero keypad grid
        int32_t gx = 14, gy = 124;
        int32_t gap = 9;
        int32_t bw = (WIN_W - 28 - gap * 3) / 4;
        int32_t bh = 50;

        for (int r = 0; r < 5; r++) {
            for (int c = 0; c < 4; c++) {
                int32_t bx = gx + c * (bw + gap);
                int32_t by = gy + r * (bh + gap);
                const char* k = KEYS[r][c];
                bool is_eq = (r == 4 && c == 3);
                bool is_op = (c == 3 && !is_eq);
                bool is_fn = (r == 0 && c < 3);
                bool op_active = is_op && (calc.op == k[0]);

                uint32_t top_c, mid_c, bot_c, bdr_c, fg_c;
                bool shadow_txt = !light;

                if (is_eq || op_active) {
                    top_c = cpos::ui::blend_rgb(0xFFFFFFu, pal.accent_primary, 120);
                    mid_c = pal.accent_primary;
                    bot_c = cpos::ui::blend_rgb(0x000000u, pal.accent_primary, 85);
                    bdr_c = cpos::ui::blend_rgb(0xFFFFFFu, pal.accent_primary, 150);
                    fg_c = 0xFFFFFFu;
                    shadow_txt = true;
                } else if (is_op) {
                    uint32_t tint = cpos::ui::blend_rgb(pal.accent_primary,
                                                        light ? 0xE6EFF8u : 0x1A293Du,
                                                        light ? 48 : 88);
                    top_c = cpos::ui::blend_rgb(0xFFFFFFu, tint, light ? 150 : 65);
                    mid_c = tint;
                    bot_c = cpos::ui::blend_rgb(0x000000u, tint, light ? 25 : 70);
                    bdr_c = cpos::ui::blend_rgb(pal.accent_primary, pal.border, 130);
                    fg_c = light ? pal.text_primary : 0xE2F0FFu;
                } else if (is_fn) {
                    top_c = light ? 0xF5F8FCu : 0x354860u;
                    mid_c = light ? 0xDFE9F4u : 0x223246u;
                    bot_c = light ? 0xC9D9EAu : 0x162232u;
                    bdr_c = light ? 0x9AB0C8u : 0x4E6886u;
                    fg_c = (c == 0) ? (light ? 0xC82828u : 0xFCA5A5u) : pal.text_primary;
                } else {
                    top_c = light ? 0xFFFFFFu : 0x25374Du;
                    mid_c = light ? 0xEFF5FCu : 0x182638u;
                    bot_c = light ? 0xDBE6F2u : 0x101A28u;
                    bdr_c = light ? 0xA8BDD4u : 0x3A526Du;
                    fg_c = pal.text_primary;
                }

                cpos::ui::draw_aero_pill(s, bx, by, bw, bh, top_c, mid_c, bot_c, bdr_c, 245, 10);

                float fsz = (cpos::gui::str_len(k) == 1) ? 17.0f : 14.0f;
                int32_t lw = cpos::ui::measure_label(font, k, fsz, 2);
                int32_t lh = (font && font->valid()) ? font->line_height(fsz) : 14;
                int32_t tx = bx + (bw - lw) / 2;
                int32_t ty_k = by + (bh - lh) / 2;
                if (shadow_txt) {
                    cpos::ui::draw_shadow_label(s, font, tx, ty_k, k, fg_c, fsz, 2);
                } else {
                    cpos::ui::draw_label(s, font, tx, ty_k, k, fg_c, fsz, 2);
                }
            }
        }

        win.present();
    };

    render();

    bool shift = false;
    bool ctrl = false;
    cpos::sys::IpcMessage msg{};
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CLOSE && msg.a0 == win.win_id) break;

        if (msg.type == cpos::sys::MSG_THEME_CHANGED) {
            mode = static_cast<cpos::ui::ThemeMode>(msg.a0);
            accent = static_cast<cpos::ui::AccentColor>(msg.a1);
            pal = cpos::ui::make_palette(mode, accent);
            render();
            continue;
        }

        if (msg.type == cpos::sys::MSG_MOUSE_EVENT && msg.a3 == 1) {
            int32_t mx = static_cast<int32_t>(msg.a0);
            int32_t my = static_cast<int32_t>(msg.a1);

            int32_t gx = 14, gy = 124, gap = 9;
            int32_t bw = (WIN_W - 28 - gap * 3) / 4;
            int32_t bh = 50;

            for (int r = 0; r < 5; r++) {
                for (int c = 0; c < 4; c++) {
                    int32_t bx = gx + c * (bw + gap);
                    int32_t by = gy + r * (bh + gap);
                    if (!hit(mx, my, bx, by, bw, bh)) continue;

                    const char* k = KEYS[r][c];
                    if (cpos::gui::str_eq(k, "C")) calc.clear_all();
                    else if (cpos::gui::str_eq(k, "CE")) {
                        cpos::gui::str_copy(calc.display, "0", sizeof(calc.display));
                        calc.fresh_entry = true;
                        calc.error = false;
                    } else if (cpos::gui::str_eq(k, "<-")) calc.backspace();
                    else if (cpos::gui::str_eq(k, "+/-")) calc.toggle_sign();
                    else if (cpos::gui::str_eq(k, ".")) calc.push_dot();
                    else if (cpos::gui::str_eq(k, "=")) calc.evaluate();
                    else if (k[0] == '+' || k[0] == '-' || k[0] == '*' || k[0] == '/') calc.push_op(k[0]);
                    else if (k[0] >= '0' && k[0] <= '9') calc.push_digit(k[0]);
                    render();
                    break;
                }
            }
            continue;
        }

        if (msg.type == cpos::sys::MSG_KEY_EVENT) {
            uint32_t code = static_cast<uint32_t>(msg.a0);
            bool pressed = (msg.a1 != 0);
            if (code == 0x2A || code == 0x36) { shift = pressed; continue; }
            if (code == 0x1D || code == 0x11D) { ctrl = pressed; continue; }
            if (!pressed) continue;

            if (ctrl && code == 0x2E) {
                cpos::sys::clipboard_set(calc.display, static_cast<uint64_t>(cpos::gui::str_len(calc.display)));
                continue;
            }
            if (code == 0x01) {
                calc.clear_all();
                render();
                continue;
            }
            if (code == 0x11C) {
                calc.evaluate();
                render();
                continue;
            }

            char ch = cpos::gui::scancode_to_ascii(code, shift);
            if (ch >= '0' && ch <= '9') calc.push_digit(ch);
            else if (ch == '.') calc.push_dot();
            else if (ch == '\b') calc.backspace();
            else if (ch == '\n' || ch == '=') calc.evaluate();
            else if (ch == '+' || ch == '-' || ch == '*' || ch == '/') calc.push_op(ch);
            else if (ch == 'c' || ch == 'C') calc.clear_all();
            else continue;
            render();
        }
    }

    return 0;
}