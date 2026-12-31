#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr int32_t INIT_W = 740;
    constexpr int32_t INIT_H = 500;
    constexpr int32_t TOOLBAR_H = 44;
    constexpr int32_t STATUS_H = 28;
    constexpr int32_t GUTTER_W = 48;
    constexpr int32_t LINE_H = 19;
    constexpr float MONO_PX = 14.0f;
    constexpr int32_t BUF_CAP = 65536;

    constexpr const char* LAUNCH_CMD_FILE = "1:/cpos/system/launch_cmd.txt";
    constexpr const char* LAUNCH_EDIT_FILE = "1:/cpos/system/launch_edit.txt";
    constexpr const char* EDITOR_OPEN_FILE = "1:/cpos/system/editor_open.txt";

    inline int32_t imin(int32_t a, int32_t b) { return a < b ? a : b; }
    inline int32_t imax(int32_t a, int32_t b) { return a > b ? a : b; }

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    void append_str(char* buf, int& pos, int cap, const char* s) {
        if (!s) return;
        for (int i = 0; s[i] && pos < cap - 1; i++) buf[pos++] = s[i];
        buf[pos] = '\0';
    }

    void append_u32(char* buf, int& pos, int cap, uint32_t v) {
        char tmp[16];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0) { tmp[len++] = static_cast<char>('0' + (v % 10)); v /= 10; } }
        for (int i = len - 1; i >= 0 && pos < cap - 1; i--) buf[pos++] = tmp[i];
        buf[pos] = '\0';
    }

    bool ends_with_ci(const char* s, const char* suf) {
        int sl = cpos::gui::str_len(s);
        int fl = cpos::gui::str_len(suf);
        if (sl < fl) return false;
        for (int i = 0; i < fl; i++) {
            char a = s[sl - fl + i];
            char b = suf[i];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) return false;
        }
        return true;
    }

    char* g_buf = nullptr;
    int32_t g_len = 0;
    int32_t g_cursor = 0;
    int32_t g_sel_anchor = -1;
    int32_t g_scroll_line = 0;
    bool g_modified = false;
    bool g_path_focus = false;

    char g_path[128] = "";
    char g_home[128] = "";
    char g_status[96] = "Ready.";

    void get_sel_range(int32_t& a, int32_t& b) {
        if (g_sel_anchor < 0 || g_sel_anchor == g_cursor) {
            a = b = g_cursor;
            return;
        }
        a = imin(g_sel_anchor, g_cursor);
        b = imax(g_sel_anchor, g_cursor);
    }

    bool has_sel() {
        return g_sel_anchor >= 0 && g_sel_anchor != g_cursor;
    }

    void delete_range(int32_t a, int32_t b) {
        if (a < 0) a = 0;
        if (b > g_len) b = g_len;
        if (a >= b) return;
        int32_t count = b - a;
        for (int32_t i = a; i < g_len - count; i++) {
            g_buf[i] = g_buf[i + count];
        }
        g_len -= count;
        g_buf[g_len] = '\0';
        g_cursor = a;
        g_sel_anchor = -1;
        g_modified = true;
    }

    void insert_bytes(const char* src, int32_t n) {
        if (n <= 0) return;
        if (has_sel()) {
            int32_t a, b;
            get_sel_range(a, b);
            delete_range(a, b);
        }
        if (g_len + n >= BUF_CAP - 1) n = (BUF_CAP - 1) - g_len;
        if (n <= 0) return;
        for (int32_t i = g_len; i >= g_cursor; i--) {
            g_buf[i + n] = g_buf[i];
        }
        for (int32_t i = 0; i < n; i++) {
            g_buf[g_cursor + i] = src[i];
        }
        g_len += n;
        g_cursor += n;
        g_buf[g_len] = '\0';
        g_modified = true;
    }

    void cursor_line_col(int32_t pos, int32_t& out_line, int32_t& out_col) {
        int32_t line = 0, col = 0;
        for (int32_t i = 0; i < pos && i < g_len; i++) {
            if (g_buf[i] == '\n') { line++; col = 0; }
            else col++;
        }
        out_line = line;
        out_col = col;
    }

    int32_t total_lines() {
        int32_t n = 1;
        for (int32_t i = 0; i < g_len; i++) {
            if (g_buf[i] == '\n') n++;
        }
        return n;
    }

    int32_t line_start_offset(int32_t target_line) {
        if (target_line <= 0) return 0;
        int32_t line = 0;
        for (int32_t i = 0; i < g_len; i++) {
            if (g_buf[i] == '\n') {
                line++;
                if (line == target_line) return i + 1;
            }
        }
        return g_len;
    }

    int32_t line_end_offset(int32_t start) {
        int32_t i = start;
        while (i < g_len && g_buf[i] != '\n') i++;
        return i;
    }

    void move_cursor_vertical(int32_t delta, bool extend_sel) {
        if (extend_sel) {
            if (g_sel_anchor < 0) g_sel_anchor = g_cursor;
        } else {
            g_sel_anchor = -1;
        }
        int32_t line, col;
        cursor_line_col(g_cursor, line, col);
        int32_t target = line + delta;
        int32_t max_l = total_lines() - 1;
        if (target < 0) target = 0;
        if (target > max_l) target = max_l;
        int32_t ls = line_start_offset(target);
        int32_t le = line_end_offset(ls);
        g_cursor = imin(ls + col, le);
    }

    void ensure_cursor_visible(int32_t visible_lines) {
        if (visible_lines < 1) visible_lines = 1;
        int32_t line, col;
        cursor_line_col(g_cursor, line, col);
        if (line < g_scroll_line) g_scroll_line = line;
        if (line >= g_scroll_line + visible_lines) g_scroll_line = line - visible_lines + 1;
        if (g_scroll_line < 0) g_scroll_line = 0;
    }

    bool load_file(const char* path) {
        int64_t fd = cpos::sys::open(path, cpos::sys::O_READ);
        if (fd < 0) {
            cpos::gui::str_copy(g_status, "Could not open file (new file ready to save).", sizeof(g_status));
            return false;
        }
        int64_t n = cpos::sys::read(static_cast<uint64_t>(fd), g_buf, static_cast<uint64_t>(BUF_CAP - 1));
        cpos::sys::close(static_cast<uint64_t>(fd));
        if (n < 0) n = 0;

        int32_t out = 0;
        for (int64_t i = 0; i < n; i++) {
            if (g_buf[i] != '\r') g_buf[out++] = g_buf[i];
        }
        g_len = out;
        g_buf[g_len] = '\0';
        g_cursor = 0;
        g_sel_anchor = -1;
        g_scroll_line = 0;
        g_modified = false;

        int p = 0;
        g_status[0] = '\0';
        append_str(g_status, p, sizeof(g_status), "Opened ");
        append_str(g_status, p, sizeof(g_status), path);
        return true;
    }

    bool save_file(const char* path) {
        if (!path || !path[0]) {
            cpos::gui::str_copy(g_status, "Enter a valid file path first.", sizeof(g_status));
            return false;
        }
        int64_t fd = cpos::sys::open(path,
            cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd < 0) {
            cpos::gui::str_copy(g_status, "Could not save file (check directory exists).", sizeof(g_status));
            return false;
        }
        if (g_len > 0) {
            cpos::sys::write(static_cast<uint64_t>(fd), g_buf, static_cast<uint64_t>(g_len));
        }
        cpos::sys::close(static_cast<uint64_t>(fd));
        g_modified = false;

        int p = 0;
        g_status[0] = '\0';
        append_str(g_status, p, sizeof(g_status), "Saved ");
        append_str(g_status, p, sizeof(g_status), path);
        return true;
    }

    void run_current_script() {
        if (!ends_with_ci(g_path, ".cmd")) {
            cpos::gui::str_copy(g_status, "You can only run terminal scripts (ends with .cmd)!", sizeof(g_status));
            return;
        }
        if (!save_file(g_path)) return;

        int64_t fd = cpos::sys::open(LAUNCH_CMD_FILE,
            cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd < 0) {
            cpos::gui::str_copy(g_status, "Failed to hand off script to Terminal.", sizeof(g_status));
            return;
        }
        cpos::sys::write(static_cast<uint64_t>(fd), g_path, static_cast<uint64_t>(cpos::gui::str_len(g_path)));
        cpos::sys::close(static_cast<uint64_t>(fd));
        cpos::sys::spawn("1:/cpos/system/terminal.elf");
        cpos::gui::str_copy(g_status, "Launched script in Terminal.", sizeof(g_status));
    }

    bool consume_handoff(const char* file, char* out_path, int cap) {
        int64_t fd = cpos::sys::open(file, cpos::sys::O_READ);
        if (fd < 0) return false;
        int64_t n = cpos::sys::read(static_cast<uint64_t>(fd), out_path, static_cast<uint64_t>(cap - 1));
        cpos::sys::close(static_cast<uint64_t>(fd));
        cpos::sys::unlink(file);
        if (n <= 0) return false;
        while (n > 0 && (out_path[n - 1] == '\n' || out_path[n - 1] == '\r' || out_path[n - 1] == ' ')) n--;
        out_path[n] = '\0';
        return n > 0;
    }

    bool consume_launch_edit(char* out_path, int cap) {
        if (consume_handoff(LAUNCH_EDIT_FILE, out_path, cap)) return true;
        return consume_handoff(EDITOR_OPEN_FILE, out_path, cap);
    }
}

int main() {
    g_buf = static_cast<char*>(cpos::sys::mmap(BUF_CAP));
    if (!g_buf) return 1;
    g_buf[0] = '\0';

    cpos::gui::Window win;
    if (!win.create("Text Editor", INIT_W, INIT_H)) return 1;

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* ufont = ui_font.valid() ? &ui_font : nullptr;

    cpos::TrueTypeFont mono_font;
    mono_font.load_from_file("1:/cpos/system/fonts/terminal.ttf");
    cpos::TrueTypeFont* mfont = mono_font.valid() ? &mono_font : ufont;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    cpos::gui::get_user_home(g_home, sizeof(g_home));

    char initial_file[128] = {};
    if (consume_launch_edit(initial_file, sizeof(initial_file))) {
        cpos::gui::str_copy(g_path, initial_file, sizeof(g_path));
        load_file(g_path);
    } else {
        int p = 0;
        g_path[0] = '\0';
        append_str(g_path, p, sizeof(g_path), g_home);
        append_str(g_path, p, sizeof(g_path), "/desktop/TextDocument.txt");
    }

    auto render = [&]() {
        auto& s = win.surface;
        int32_t w = s.w;
        int32_t h = s.h;
        bool dark = (pal.mode == cpos::ui::ThemeMode::Dark);
        uint32_t editor_bg = dark ? 0x0A101Au : 0xFAFDFEu;
        s.clear(editor_bg);

        // Top Aero toolbar
        s.fill_rect(0, 0, w, TOOLBAR_H, pal.bar_bg);
        s.fill_rect(0, TOOLBAR_H - 1, w, 1, pal.bar_border);
        cpos::ui::fill_alpha(s, 0, 0, w, 1, 0xFFFFFFu, dark ? 24 : 110);

        cpos::ui::draw_button(s, ufont, pal, 10, 8, 50, 28, "New", false, false);
        cpos::ui::draw_button(s, ufont, pal, 66, 8, 54, 28, "Open", false, false);
        cpos::ui::draw_button(s, ufont, pal, 126, 8, 56, 28, "Save", false, g_modified);

        bool is_cmd = ends_with_ci(g_path, ".cmd");
        if (is_cmd) {
            cpos::ui::draw_aero_pill(s, 188, 8, 54, 28, 0x6EE7B7u, 0x10B981u, 0x047857u, 0xA7F3D0u, 240, 6);
            int32_t rw = cpos::ui::measure_label(ufont, "Run", 13.5f, 1);
            cpos::ui::draw_shadow_label(s, ufont, 188 + (54 - rw) / 2, 15, "Run", 0xFFFFFFu, 13.5f, 1);
        } else {
            cpos::ui::draw_button(s, ufont, pal, 188, 8, 54, 28, "Run", false, false);
        }

        // Recessed pill file-path field
        int32_t pbox_x = 252;
        int32_t pbox_w = imax(90, w - pbox_x - 10);
        uint32_t pbg = dark ? 0x0B1320u : 0xE8F0F8u;
        uint32_t pbdr = g_path_focus ? pal.accent_primary : (dark ? 0x324B68u : 0x9FB7D0u);
        cpos::ui::draw_aero_pill(s, pbox_x, 8, pbox_w, 28, pbg, pbg, pbg, pbdr, 235, 14);

        char path_disp[132] = {};
        cpos::gui::str_copy(path_disp, g_path, sizeof(path_disp));
        if (g_path_focus) {
            int pl = cpos::gui::str_len(path_disp);
            if (pl < 130) { path_disp[pl] = '_'; path_disp[pl + 1] = '\0'; }
        }
        cpos::ui::draw_label(s, ufont, pbox_x + 12, 15, path_disp, pal.text_primary, 13.0f, 1);

        // Editor body & line-number gutter
        int32_t body_y = TOOLBAR_H;
        int32_t body_h = h - TOOLBAR_H - STATUS_H;
        int32_t text_x = GUTTER_W + 12;
        int32_t visible_lines = imax(1, (body_h - 12) / LINE_H);

        s.fill_rect(0, body_y, GUTTER_W, body_h, pal.sidebar_bg);
        s.fill_rect(GUTTER_W, body_y, 1, body_h, pal.border);

        int32_t cur_line, cur_col;
        cursor_line_col(g_cursor, cur_line, cur_col);
        int32_t sel_a, sel_b;
        get_sel_range(sel_a, sel_b);
        bool sel_on = (sel_a < sel_b);

        int32_t cur_off = line_start_offset(g_scroll_line);
        int32_t line_idx = g_scroll_line;
        int32_t tot_l = total_lines();

        for (int32_t row = 0; row < visible_lines && line_idx < tot_l; row++) {
            int32_t ry = body_y + 8 + row * LINE_H;
            int32_t ls = cur_off;
            int32_t le = line_end_offset(ls);

            if (line_idx == cur_line && !g_path_focus) {
                cpos::ui::fill_alpha(s, GUTTER_W + 1, ry - 2, w - GUTTER_W - 1, LINE_H,
                                     pal.accent_primary, dark ? 24 : 18);
                s.fill_rect(GUTTER_W - 2, ry - 1, 2, LINE_H - 2, pal.accent_primary);
            }

            char lnum[12] = {};
            int lp = 0;
            append_u32(lnum, lp, sizeof(lnum), static_cast<uint32_t>(line_idx + 1));
            int32_t lw = cpos::ui::measure_label(mfont, lnum, 12.5f, 1);
            cpos::ui::draw_label(s, mfont, GUTTER_W - lw - 10, ry + 1, lnum,
                                 (line_idx == cur_line) ? pal.accent_primary : pal.text_secondary,
                                 12.5f, 1);

            char lbuf[256] = {};
            int32_t llen = imin(le - ls, 255);
            for (int32_t i = 0; i < llen; i++) lbuf[i] = g_buf[ls + i];
            lbuf[llen] = '\0';

            if (sel_on && sel_b > ls && sel_a <= le) {
                int32_t sa = imax(sel_a, ls) - ls;
                int32_t sb = imin(sel_b, le) - ls;
                if (sa > llen) sa = llen;
                if (sb > llen) sb = llen;

                char pre[256] = {};
                for (int32_t i = 0; i < sa; i++) pre[i] = lbuf[i];
                pre[sa] = '\0';
                char mid[256] = {};
                for (int32_t i = sa; i < sb; i++) mid[i - sa] = lbuf[i];
                mid[sb - sa] = '\0';

                int32_t sx0 = text_x + cpos::ui::measure_label(mfont, pre, MONO_PX, 1);
                int32_t sw = cpos::ui::measure_label(mfont, mid, MONO_PX, 1);
                if (sel_b > le) sw += 8;
                if (sw < 4) sw = 4;
                s.fill_rect(sx0, ry - 1, sw, LINE_H, pal.row_selected);
            }

            if (llen > 0) {
                cpos::ui::draw_label(s, mfont, text_x, ry, lbuf, pal.text_primary, MONO_PX, 1);
            }

            if (line_idx == cur_line && !g_path_focus) {
                int32_t ccol = imin(cur_col, llen);
                char pre[256] = {};
                for (int32_t i = 0; i < ccol; i++) pre[i] = lbuf[i];
                pre[ccol] = '\0';
                int32_t cx = text_x + cpos::ui::measure_label(mfont, pre, MONO_PX, 1);
                s.fill_rect(cx, ry - 1, 2, LINE_H - 1, pal.accent_primary);
            }

            cur_off = (le < g_len) ? (le + 1) : g_len;
            line_idx++;
        }

        // Subtle pill scrollbar when document overflows
        if (tot_l > visible_lines) {
            int32_t track_x = w - 10;
            int32_t track_y = body_y + 8;
            int32_t track_h = body_h - 16;
            int32_t max_sc = imax(1, tot_l - visible_lines);
            cpos::ui::draw_aero_pill(s, track_x, track_y, 5, track_h,
                                     pal.card_bg, pal.card_bg, pal.card_bg, pal.border, 160, 2);
            int32_t thumb_h = imax(22, (track_h * visible_lines) / tot_l);
            int32_t thumb_y = track_y + ((track_h - thumb_h) * imin(g_scroll_line, max_sc)) / max_sc;
            cpos::ui::draw_aero_pill(s, track_x, thumb_y, 5, thumb_h,
                                     pal.accent_hover, pal.accent_primary, pal.accent_primary, pal.accent_hover, 235, 2);
        }

        // Bottom status bar with pill badges
        int32_t sy = h - STATUS_H;
        s.fill_rect(0, sy, w, STATUS_H, pal.bar_bg);
        s.fill_rect(0, sy, w, 1, pal.bar_border);
        cpos::ui::draw_label(s, ufont, 12, sy + 7, g_status, pal.text_secondary, 12.0f, 1);

        char pos_str[48] = {};
        int pp = 0;
        append_str(pos_str, pp, sizeof(pos_str), "Ln ");
        append_u32(pos_str, pp, sizeof(pos_str), static_cast<uint32_t>(cur_line + 1));
        append_str(pos_str, pp, sizeof(pos_str), ", Col ");
        append_u32(pos_str, pp, sizeof(pos_str), static_cast<uint32_t>(cur_col + 1));
        int32_t pw = cpos::ui::measure_label(ufont, pos_str, 12.0f, 1);
        int32_t right_x = w - pw - 14;
        cpos::ui::draw_label(s, ufont, right_x, sy + 7, pos_str, pal.text_secondary, 12.0f, 1);

        const char* kind_lbl = is_cmd ? "CMD Script" : "Plain Text";
        int32_t kw = cpos::ui::measure_label(ufont, kind_lbl, 11.5f, 1) + 14;
        right_x -= kw + 10;
        uint32_t kbg = is_cmd ? (dark ? 0x0D3326u : 0xD1FAE5u) : (dark ? 0x152234u : 0xE2ECF6u);
        uint32_t kbdr = is_cmd ? 0x10B981u : pal.border;
        cpos::ui::draw_aero_pill(s, right_x, sy + 4, kw, 20, kbg, kbg, kbg, kbdr, 220, 10);
        cpos::ui::draw_label(s, ufont, right_x + 7, sy + 8, kind_lbl,
                             is_cmd ? (dark ? 0x6EE7B7u : 0x047857u) : pal.text_secondary, 11.5f, 1);

        if (g_modified) {
            int32_t mw = cpos::ui::measure_label(ufont, "Modified", 11.5f, 1) + 14;
            right_x -= mw + 8;
            cpos::ui::draw_aero_pill(s, right_x, sy + 4, mw, 20,
                                     dark ? 0x3B2A0Au : 0xFEF3C7u,
                                     dark ? 0x3B2A0Au : 0xFEF3C7u,
                                     dark ? 0x3B2A0Au : 0xFEF3C7u,
                                     0xF59E0Bu, 220, 10);
            cpos::ui::draw_label(s, ufont, right_x + 7, sy + 8, "Modified",
                                 dark ? 0xFCD34Du : 0xB45309u, 11.5f, 1);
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

        if (msg.type == cpos::sys::MSG_WIN_RESIZE && msg.a0 == win.win_id) {
            if (win.resize(static_cast<int32_t>(msg.a1), static_cast<int32_t>(msg.a2))) {
                render();
            }
            continue;
        }

        int32_t visible_lines = imax(1, (win.surface.h - TOOLBAR_H - STATUS_H - 12) / LINE_H);

        if (msg.type == cpos::sys::MSG_MOUSE_EVENT && msg.a3 == 1) {
            int32_t mx = static_cast<int32_t>(msg.a0);
            int32_t my = static_cast<int32_t>(msg.a1);

            if (my < TOOLBAR_H) {
                g_path_focus = false;
                if (hit(mx, my, 10, 8, 50, 28)) {
                    g_len = 0;
                    g_buf[0] = '\0';
                    g_cursor = 0;
                    g_sel_anchor = -1;
                    g_scroll_line = 0;
                    g_modified = false;
                    cpos::gui::str_copy(g_status, "New document.", sizeof(g_status));
                } else if (hit(mx, my, 66, 8, 54, 28)) {
                    load_file(g_path);
                } else if (hit(mx, my, 126, 8, 56, 28)) {
                    save_file(g_path);
                } else if (hit(mx, my, 188, 8, 54, 28)) {
                    run_current_script();
                } else if (mx >= 252 && my >= 8 && my < 36) {
                    g_path_focus = true;
                }
                render();
                continue;
            }

            if (my >= TOOLBAR_H && my < win.surface.h - STATUS_H) {
                g_path_focus = false;
                g_sel_anchor = -1;
                int32_t clicked_row = (my - (TOOLBAR_H + 8)) / LINE_H;
                if (clicked_row < 0) clicked_row = 0;
                int32_t target_line = g_scroll_line + clicked_row;
                int32_t max_l = total_lines() - 1;
                if (target_line > max_l) target_line = max_l;

                int32_t ls = line_start_offset(target_line);
                int32_t le = line_end_offset(ls);
                int32_t rel_x = mx - (GUTTER_W + 12);
                if (rel_x <= 0) {
                    g_cursor = ls;
                } else {
                    char pre[256] = {};
                    int32_t llen = imin(le - ls, 255);
                    int32_t best = llen;
                    for (int32_t c = 0; c <= llen; c++) {
                        if (c > 0) pre[c - 1] = g_buf[ls + c - 1];
                        pre[c] = '\0';
                        int32_t w_px = cpos::ui::measure_label(mfont, pre, MONO_PX, 1);
                        if (w_px >= rel_x) { best = c; break; }
                    }
                    g_cursor = ls + best;
                }
                render();
            }
            continue;
        }

        if (msg.type == cpos::sys::MSG_KEY_EVENT) {
            uint32_t code = static_cast<uint32_t>(msg.a0);
            bool pressed = (msg.a1 != 0);
            if (code == 0x2A || code == 0x36) { shift = pressed; continue; }
            if (code == 0x1D || code == 0x11D) { ctrl = pressed; continue; }
            if (!pressed) continue;

            if (g_path_focus) {
                if (code == 0x01) {
                    g_path_focus = false;
                } else {
                    char ch = cpos::gui::scancode_to_ascii(code, shift);
                    int pl = cpos::gui::str_len(g_path);
                    if (ch == '\b') {
                        if (pl > 0) g_path[pl - 1] = '\0';
                    } else if (ch == '\n') {
                        g_path_focus = false;
                        load_file(g_path);
                    } else if (ch >= 32 && ch < 127 && pl < 126) {
                        g_path[pl] = ch;
                        g_path[pl + 1] = '\0';
                    }
                }
                render();
                continue;
            }

            if (ctrl) {
                if (code == 0x1F) {
                    save_file(g_path);
                    render();
                } else if (code == 0x1E) {
                    g_sel_anchor = 0;
                    g_cursor = g_len;
                    render();
                } else if (code == 0x2E || code == 0x2D) {
                    int32_t a, b;
                    if (has_sel()) {
                        get_sel_range(a, b);
                    } else {
                        int32_t line, col;
                        cursor_line_col(g_cursor, line, col);
                        a = line_start_offset(line);
                        b = line_end_offset(a);
                        if (b < g_len && g_buf[b] == '\n') b++;
                    }
                    if (b > a) {
                        cpos::sys::clipboard_set(g_buf + a, static_cast<uint64_t>(b - a));
                        if (code == 0x2D) delete_range(a, b);
                        cpos::gui::str_copy(g_status, (code == 0x2D) ? "Cut to clipboard." : "Copied to clipboard.", sizeof(g_status));
                        ensure_cursor_visible(visible_lines);
                        render();
                    }
                } else if (code == 0x2F) {
                    static char clip[8192];
                    int64_t n = cpos::sys::clipboard_get(clip, sizeof(clip));
                    if (n > 0) {
                        int32_t out = 0;
                        for (int64_t i = 0; i < n; i++) {
                            if (clip[i] != '\r') clip[out++] = clip[i];
                        }
                        insert_bytes(clip, out);
                        ensure_cursor_visible(visible_lines);
                        render();
                    }
                }
                continue;
            }

            if (code == 0x4B || code == 0x14B) {
                if (shift) { if (g_sel_anchor < 0) g_sel_anchor = g_cursor; }
                else g_sel_anchor = -1;
                if (g_cursor > 0) g_cursor--;
            } else if (code == 0x4D || code == 0x14D) {
                if (shift) { if (g_sel_anchor < 0) g_sel_anchor = g_cursor; }
                else g_sel_anchor = -1;
                if (g_cursor < g_len) g_cursor++;
            } else if (code == 0x48 || code == 0x148) {
                move_cursor_vertical(-1, shift);
            } else if (code == 0x50 || code == 0x150) {
                move_cursor_vertical(1, shift);
            } else if (code == 0x49 || code == 0x149) {
                move_cursor_vertical(-visible_lines, shift);
            } else if (code == 0x51 || code == 0x151) {
                move_cursor_vertical(visible_lines, shift);
            } else if (code == 0x47 || code == 0x147) {
                if (shift) { if (g_sel_anchor < 0) g_sel_anchor = g_cursor; }
                else g_sel_anchor = -1;
                int32_t l, c;
                cursor_line_col(g_cursor, l, c);
                g_cursor = line_start_offset(l);
            } else if (code == 0x4F || code == 0x14F) {
                if (shift) { if (g_sel_anchor < 0) g_sel_anchor = g_cursor; }
                else g_sel_anchor = -1;
                int32_t l, c;
                cursor_line_col(g_cursor, l, c);
                g_cursor = line_end_offset(line_start_offset(l));
            } else if (code == 0x53 || code == 0x153) {
                if (has_sel()) {
                    int32_t a, b;
                    get_sel_range(a, b);
                    delete_range(a, b);
                } else if (g_cursor < g_len) {
                    delete_range(g_cursor, g_cursor + 1);
                }
            } else if (code == 0x0F) {
                insert_bytes("    ", 4);
            } else {
                char ch = cpos::gui::scancode_to_ascii(code, shift);
                if (ch == '\b') {
                    if (has_sel()) {
                        int32_t a, b;
                        get_sel_range(a, b);
                        delete_range(a, b);
                    } else if (g_cursor > 0) {
                        delete_range(g_cursor - 1, g_cursor);
                    }
                } else if (ch == '\n' || (ch >= 32 && ch < 127)) {
                    insert_bytes(&ch, 1);
                }
            }

            ensure_cursor_visible(visible_lines);
            render();
        }
    }

    return 0;
}