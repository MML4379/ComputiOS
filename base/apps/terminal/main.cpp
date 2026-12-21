#include <cpos.h>
#include <cpos/audio.hpp>
#include <stdint.h>

namespace {
    constexpr int32_t INIT_W = 680;
    constexpr int32_t INIT_H = 420;
    constexpr int32_t STATUS_H = 26;
    constexpr int32_t PAD_X = 12;
    constexpr int32_t PAD_Y = 10;
    constexpr int32_t LINE_H = 17;
    constexpr float FONT_PX = 14.0f;

    constexpr int MAX_LINES = 256;
    constexpr int MAX_COLS = 160;
    constexpr int MAX_HISTORY = 24;
    constexpr const char* LAUNCH_CMD_FILE = "1:/cpos/system/launch_cmd.txt";
    constexpr const char* LAUNCH_EDIT_FILE = "1:/cpos/system/launch_edit.txt";

    cpos::ui::ThemeMode g_mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor g_accent = cpos::ui::AccentColor::Blue;
    cpos::ui::Palette g_pal{};

    char g_lines[MAX_LINES][MAX_COLS + 1] = {};
    int g_line_count = 0;
    int g_scroll_up = 0;

    char g_history[MAX_HISTORY][128] = {};
    int g_hist_count = 0;
    int g_hist_pos = -1;

    char g_home[128] = "1:/users/michael";
    char g_cwd[128] = "1:/users/michael";
    char g_input[128] = {};
    int g_input_len = 0;

    int64_t g_sleep_ev = -1;
    int g_script_depth = 0;

    cpos::gui::Window* g_win_ptr = nullptr;
    cpos::TrueTypeFont* g_font_ptr = nullptr;

    void append_str(char* buf, int& pos, int cap, const char* s) {
        if (!s) return;
        for (int i = 0; s[i] && pos < cap - 1; i++) buf[pos++] = s[i];
        buf[pos] = '\0';
    }

    void append_u64(char* buf, int& pos, int cap, uint64_t v, bool pad2 = false) {
        char tmp[24];
        int len = 0;
        if (v == 0) {
            tmp[len++] = '0';
        } else {
            while (v > 0 && len < 23) {
                tmp[len++] = static_cast<char>('0' + (v % 10));
                v /= 10;
            }
        }
        if (pad2 && len < 2 && pos < cap - 1) buf[pos++] = '0';
        for (int i = len - 1; i >= 0 && pos < cap - 1; i--) buf[pos++] = tmp[i];
        buf[pos] = '\0';
    }

    bool parse_u64(const char* s, uint64_t& out) {
        if (!s || !s[0]) return false;
        while (*s == ' ') s++;
        if (*s < '0' || *s > '9') return false;
        uint64_t v = 0;
        while (*s >= '0' && *s <= '9') {
            v = v * 10ULL + static_cast<uint64_t>(*s - '0');
            s++;
        }
        out = v;
        return true;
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

    bool str_eq_ci(const char* a, const char* b) {
        while (*a && *b) {
            char ca = (*a >= 'A' && *a <= 'Z') ? static_cast<char>(*a - 'A' + 'a') : *a;
            char cb = (*b >= 'A' && *b <= 'Z') ? static_cast<char>(*b - 'A' + 'a') : *b;
            if (ca != cb) return false;
            a++;
            b++;
        }
        return *a == *b;
    }

    void format_bytes(uint64_t bytes, char* buf, int& pos, int cap) {
        if (bytes >= 1024ULL * 1024ULL) {
            uint64_t tenths = (bytes * 10ULL + 512ULL * 1024ULL) / (1024ULL * 1024ULL);
            append_u64(buf, pos, cap, tenths / 10ULL);
            append_str(buf, pos, cap, ".");
            append_u64(buf, pos, cap, tenths % 10ULL);
            append_str(buf, pos, cap, " MiB");
        } else if (bytes >= 1024ULL) {
            append_u64(buf, pos, cap, (bytes + 512ULL) / 1024ULL);
            append_str(buf, pos, cap, " KiB");
        } else {
            append_u64(buf, pos, cap, bytes);
            append_str(buf, pos, cap, " B");
        }
    }

    const char* ob_tag_name(uint16_t tag) {
        switch (tag) {
            case cpos::sys::OB_TAG_DIRECTORY: return "Dir ";
            case cpos::sys::OB_TAG_DEVICE:    return "Dev ";
            case cpos::sys::OB_TAG_SECTION:   return "Sec ";
            case cpos::sys::OB_TAG_PORT:      return "Port";
            case cpos::sys::OB_TAG_PROCESS:   return "Proc";
            case cpos::sys::OB_TAG_FILE:      return "File";
            case cpos::sys::OB_TAG_THREAD:    return "Thrd";
            case cpos::sys::OB_TAG_EVENT:     return "Evnt";
            default:                          return "Unk ";
        }
    }

    void push_line(const char* text) {
        if (g_line_count == MAX_LINES) {
            for (int i = 1; i < MAX_LINES; i++) {
                cpos::gui::str_copy(g_lines[i - 1], g_lines[i], MAX_COLS + 1);
            }
            g_line_count--;
        }
        cpos::gui::str_copy(g_lines[g_line_count++], text ? text : "", MAX_COLS + 1);
        g_scroll_up = 0;
    }

    void push_multiline(const char* text, int len) {
        char line[MAX_COLS + 1];
        int lp = 0;
        for (int i = 0; i < len; i++) {
            char c = text[i];
            if (c == '\r') continue;
            if (c == '\n') {
                line[lp] = '\0';
                push_line(line);
                lp = 0;
            } else if (c == '\t') {
                for (int t = 0; t < 4 && lp < MAX_COLS; t++) line[lp++] = ' ';
            } else if (c >= 32 && c < 127) {
                if (lp >= MAX_COLS - 1) {
                    line[lp] = '\0';
                    push_line(line);
                    lp = 0;
                }
                line[lp++] = c;
            }
        }
        if (lp > 0) {
            line[lp] = '\0';
            push_line(line);
        }
    }

    void add_history(const char* cmdline) {
        if (!cmdline || !cmdline[0]) return;
        if (g_hist_count > 0 && cpos::gui::str_eq(g_history[g_hist_count - 1], cmdline)) {
            g_hist_pos = -1;
            return;
        }
        if (g_hist_count == MAX_HISTORY) {
            for (int i = 1; i < MAX_HISTORY; i++) {
                cpos::gui::str_copy(g_history[i - 1], g_history[i], 128);
            }
            g_hist_count--;
        }
        cpos::gui::str_copy(g_history[g_hist_count++], cmdline, 128);
        g_hist_pos = -1;
    }

    void resolve_path(const char* arg, char* out, int max_len) {
        if (!arg || !arg[0]) {
            cpos::gui::str_copy(out, g_cwd, max_len);
            return;
        }
        if (arg[0] == '~' && (arg[1] == '\0' || arg[1] == '/')) {
            int p = 0;
            out[0] = '\0';
            append_str(out, p, max_len, g_home);
            if (arg[1] == '/') append_str(out, p, max_len, arg + 1);
            return;
        }
        if (arg[0] && arg[1] == ':' && arg[2] == '/') {
            cpos::gui::str_copy(out, arg, max_len);
            return;
        }
        if (cpos::gui::str_eq(arg, ".")) {
            cpos::gui::str_copy(out, g_cwd, max_len);
            return;
        }
        if (cpos::gui::str_eq(arg, "..")) {
            cpos::gui::str_copy(out, g_cwd, max_len);
            int len = cpos::gui::str_len(out);
            if (len > 3) {
                for (int i = len - 1; i >= 3; i--) {
                    if (out[i] == '/') { out[i] = '\0'; return; }
                }
                out[3] = '\0';
            }
            return;
        }
        int p = 0;
        for (int i = 0; g_cwd[i] && p < max_len - 2; i++) out[p++] = g_cwd[i];
        if (p > 0 && out[p - 1] != '/') out[p++] = '/';
        for (int i = 0; arg[i] && p < max_len - 1; i++) out[p++] = arg[i];
        out[p] = '\0';
    }

    bool split_two_args(const char* s, char* a, int acap, char* b, int bcap) {
        if (!s) return false;
        int i = 0;
        while (s[i] == ' ') i++;
        int ap = 0;
        while (s[i] && s[i] != ' ' && ap < acap - 1) a[ap++] = s[i++];
        a[ap] = '\0';
        while (s[i] == ' ') i++;
        int bp = 0;
        while (s[i] && s[i] != ' ' && bp < bcap - 1) b[bp++] = s[i++];
        b[bp] = '\0';
        return ap > 0 && bp > 0;
    }

    void render(cpos::gui::Window& win, cpos::TrueTypeFont* font) {
        auto& s = win.surface;
        const auto& pal = g_pal;

        s.clear(pal.win_bg);

        int32_t usable_h = s.h - STATUS_H - PAD_Y * 2;
        int visible_hist = (usable_h / LINE_H) - 1;
        if (visible_hist < 1) visible_hist = 1;

        int max_scroll = g_line_count - visible_hist;
        if (max_scroll < 0) max_scroll = 0;
        if (g_scroll_up > max_scroll) g_scroll_up = max_scroll;

        int end_idx = g_line_count - g_scroll_up;
        int start_idx = end_idx - visible_hist;
        if (start_idx < 0) start_idx = 0;

        int32_t y = PAD_Y;
        for (int i = start_idx; i < end_idx; i++) {
            cpos::ui::draw_label(s, font, PAD_X, y, g_lines[i], pal.text_primary, FONT_PX, 1);
            y += LINE_H;
        }

        if (g_scroll_up == 0) {
            char prefix[140] = {};
            int pp = 0;
            append_str(prefix, pp, sizeof(prefix), g_cwd);
            append_str(prefix, pp, sizeof(prefix), "> ");

            char input_disp[132] = {};
            int ip = 0;
            append_str(input_disp, ip, sizeof(input_disp), g_input);
            append_str(input_disp, ip, sizeof(input_disp), "_");

            cpos::ui::draw_label(s, font, PAD_X, y, prefix, pal.accent_primary, FONT_PX, 1);
            int32_t prefix_w = cpos::ui::measure_label(font, prefix, FONT_PX, 1);
            cpos::ui::draw_label(s, font, PAD_X + prefix_w, y, input_disp, pal.text_primary, FONT_PX, 1);
        }

        int32_t sy = s.h - STATUS_H;
        s.fill_rect(0, sy, s.w, STATUS_H, pal.bar_bg);
        s.fill_rect(0, sy, s.w, 1, pal.bar_border);
        cpos::ui::draw_label(s, font, PAD_X, sy + 6, g_cwd, pal.text_secondary, 12.0f, 1);

        if (g_scroll_up > 0) {
            char sb[32] = {};
            int sp = 0;
            append_str(sb, sp, sizeof(sb), "Scrolled +");
            append_u64(sb, sp, sizeof(sb), static_cast<uint64_t>(g_scroll_up));
            append_str(sb, sp, sizeof(sb), " (PgDn)");
            int32_t sw = cpos::ui::measure_label(font, sb, 12.0f, 1);
            cpos::ui::draw_label(s, font, s.w - sw - 12, sy + 6, sb, pal.accent_primary, 12.0f, 1);
        }

        win.present();
    }

    void cmd_obls(const char* arg) {
        const char* path = (arg && arg[0]) ? arg : "\\";
        int64_t h = cpos::sys::ob_open(path, cpos::sys::OB_RIGHT_READ);
        if (h <= 0) { push_line("obls: path not found or cannot open."); return; }

        static cpos::sys::ObDirEntry entries[64];
        int64_t count = cpos::sys::ob_list(static_cast<uint32_t>(h), entries, 64);
        cpos::sys::ob_close(static_cast<uint32_t>(h));

        if (count < 0) { push_line("obls: target is not a directory."); return; }
        if (count == 0) { push_line("(empty)"); return; }

        for (int64_t i = 0; i < count; i++) {
            char line[128] = {};
            int p = 0;
            append_str(line, p, sizeof(line), "[");
            append_str(line, p, sizeof(line), ob_tag_name(entries[i].tag));
            append_str(line, p, sizeof(line), "] ");
            append_str(line, p, sizeof(line), entries[i].name);
            append_str(line, p, sizeof(line), "  (refs=");
            append_u64(line, p, sizeof(line), entries[i].ref_count);
            append_str(line, p, sizeof(line), ", handles=");
            append_u64(line, p, sizeof(line), entries[i].handle_count);
            append_str(line, p, sizeof(line), ")");
            push_line(line);
        }
    }

    void cmd_obstat(const char* arg) {
        const char* path = (arg && arg[0]) ? arg : "\\";
        int64_t h = cpos::sys::ob_open(path, cpos::sys::OB_RIGHT_READ);
        if (h <= 0) { push_line("obstat: path not found."); return; }

        cpos::sys::ObInfo info{};
        int64_t rc = cpos::sys::ob_stat(static_cast<uint32_t>(h), &info);
        cpos::sys::ob_close(static_cast<uint32_t>(h));

        if (rc != 0) { push_line("obstat: failed to query object."); return; }

        char line[128] = {};
        int p = 0;
        append_str(line, p, sizeof(line), info.name);
        append_str(line, p, sizeof(line), " | type=");
        append_str(line, p, sizeof(line), info.type_name);
        append_str(line, p, sizeof(line), " | refs=");
        append_u64(line, p, sizeof(line), info.ref_count);
        append_str(line, p, sizeof(line), " | handles=");
        append_u64(line, p, sizeof(line), info.handle_count);
        push_line(line);
    }

    void cmd_echo(const char* arg) {
        if (!arg) { push_line(""); return; }

        // Check for > or >> redirection
        int redir_pos = -1;
        bool append_mode = false;
        int len = cpos::gui::str_len(arg);
        for (int i = 0; i < len; i++) {
            if (arg[i] == '>') {
                redir_pos = i;
                if (i + 1 < len && arg[i + 1] == '>') append_mode = true;
                break;
            }
        }

        if (redir_pos < 0) {
            push_line(arg);
            return;
        }

        char text[160] = {};
        int tlen = redir_pos;
        while (tlen > 0 && arg[tlen - 1] == ' ') tlen--;
        if (tlen >= static_cast<int>(sizeof(text)) - 2) tlen = static_cast<int>(sizeof(text)) - 2;
        for (int i = 0; i < tlen; i++) text[i] = arg[i];
        text[tlen++] = '\n';
        text[tlen] = '\0';

        const char* farg = arg + redir_pos + (append_mode ? 2 : 1);
        while (*farg == ' ') farg++;
        if (!farg[0]) { push_line("echo: missing output filename"); return; }

        char target[128];
        resolve_path(farg, target, sizeof(target));

        constexpr uint64_t MAX_APPEND_BUF = 65536;
        char* full_buf = nullptr;
        uint64_t existing_len = 0;

        if (append_mode) {
            full_buf = static_cast<char*>(cpos::sys::mmap(MAX_APPEND_BUF));
            if (full_buf) {
                int64_t rfd = cpos::sys::open(target, cpos::sys::O_READ);
                if (rfd >= 0) {
                    int64_t n = cpos::sys::read(static_cast<uint64_t>(rfd), full_buf, MAX_APPEND_BUF - static_cast<uint64_t>(tlen) - 1);
                    cpos::sys::close(static_cast<uint64_t>(rfd));
                    if (n > 0) existing_len = static_cast<uint64_t>(n);
                }
            }
        }

        int64_t fd = cpos::sys::open(target, cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd < 0) {
            if (full_buf) cpos::sys::munmap(full_buf, MAX_APPEND_BUF);
            push_line("echo: cannot write file");
            return;
        }

        if (append_mode && full_buf) {
            for (int i = 0; i < tlen; i++) full_buf[existing_len + static_cast<uint64_t>(i)] = text[i];
            cpos::sys::write(static_cast<uint64_t>(fd), full_buf, existing_len + static_cast<uint64_t>(tlen));
            cpos::sys::munmap(full_buf, MAX_APPEND_BUF);
        } else {
            cpos::sys::write(static_cast<uint64_t>(fd), text, static_cast<uint64_t>(tlen));
        }
        cpos::sys::close(static_cast<uint64_t>(fd));
    }

    bool copy_file_path(const char* src_path, const char* dst_path) {
        cpos::sys::FileInfo fi{};
        if (cpos::sys::stat(src_path, &fi) != 0) return false;

        uint64_t alloc_sz = (fi.size > 0) ? fi.size : 4096ULL;
        if (alloc_sz > 2ULL * 1024ULL * 1024ULL) return false;

        auto* buf = static_cast<uint8_t*>(cpos::sys::mmap(alloc_sz));
        if (!buf) return false;

        int64_t rfd = cpos::sys::open(src_path, cpos::sys::O_READ);
        if (rfd < 0) { cpos::sys::munmap(buf, alloc_sz); return false; }

        uint64_t total_read = 0;
        while (total_read < fi.size) {
            int64_t n = cpos::sys::read(static_cast<uint64_t>(rfd), buf + total_read, fi.size - total_read);
            if (n <= 0) break;
            total_read += static_cast<uint64_t>(n);
        }
        cpos::sys::close(static_cast<uint64_t>(rfd));

        int64_t wfd = cpos::sys::open(dst_path, cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (wfd < 0) { cpos::sys::munmap(buf, alloc_sz); return false; }
        if (total_read > 0) {
            cpos::sys::write(static_cast<uint64_t>(wfd), buf, total_read);
        }
        cpos::sys::close(static_cast<uint64_t>(wfd));
        cpos::sys::munmap(buf, alloc_sz);
        return true;
    }

    bool exec_command(const char* cmdline);

    bool run_script(const char* script_path) {
        if (g_script_depth >= 4) {
            push_line("cmd: maximum script nesting depth exceeded.");
            return true;
        }

        cpos::sys::FileInfo fi{};
        if (cpos::sys::stat(script_path, &fi) != 0) {
            push_line("cmd: script not found.");
            return true;
        }
        if (fi.size == 0) return true;
        if (fi.size > 65536ULL) {
            push_line("cmd: script exceeds 64 KiB limit.");
            return true;
        }

        uint64_t map_sz = fi.size + 64ULL;
        auto* buf = static_cast<char*>(cpos::sys::mmap(map_sz));
        if (!buf) { push_line("cmd: out of memory."); return true; }

        int64_t fd = cpos::sys::open(script_path, cpos::sys::O_READ);
        if (fd < 0) {
            cpos::sys::munmap(buf, map_sz);
            push_line("cmd: cannot open script.");
            return true;
        }

        uint64_t nread = 0;
        while (nread < fi.size) {
            int64_t n = cpos::sys::read(static_cast<uint64_t>(fd), buf + nread, fi.size - nread);
            if (n <= 0) break;
            nread += static_cast<uint64_t>(n);
        }
        cpos::sys::close(static_cast<uint64_t>(fd));
        buf[nread] = '\0';

        g_script_depth++;
        bool echo_on = true;
        bool keep_going = true;

        uint64_t i = 0;
        while (i < nread && keep_going) {
            char line[256] = {};
            int lp = 0;
            while (i < nread && buf[i] != '\n') {
                if (buf[i] != '\r' && lp < 254) line[lp++] = buf[i];
                i++;
            }
            if (i < nread && buf[i] == '\n') i++;
            line[lp] = '\0';

            const char* p = line;
            while (*p == ' ' || *p == '\t') p++;
            if (!p[0] || p[0] == '#') continue;

            bool suppress_echo = false;
            if (*p == '@') {
                suppress_echo = true;
                p++;
                while (*p == ' ' || *p == '\t') p++;
                if (!p[0]) continue;
            }

            if (str_eq_ci(p, "echo off")) { echo_on = false; continue; }
            if (str_eq_ci(p, "echo on")) { echo_on = true; continue; }

            if (echo_on && !suppress_echo) {
                char ebuf[160] = {};
                int ep = 0;
                append_str(ebuf, ep, sizeof(ebuf), g_cwd);
                append_str(ebuf, ep, sizeof(ebuf), "> ");
                append_str(ebuf, ep, sizeof(ebuf), p);
                push_line(ebuf);
            }

            keep_going = exec_command(p);
        }

        g_script_depth--;
        cpos::sys::munmap(buf, map_sz);
        return keep_going;
    }

    bool exec_command(const char* cmdline) {
        if (!cmdline) return true;
        int i = 0;
        while (cmdline[i] == ' ' || cmdline[i] == '\t') i++;
        if (!cmdline[i] || cmdline[i] == '#') return true;
        if (cmdline[i] == '@') {
            i++;
            while (cmdline[i] == ' ' || cmdline[i] == '\t') i++;
        }

        char cmd[64] = {};
        int ci = 0;
        while (cmdline[i] && cmdline[i] != ' ' && cmdline[i] != '\t' && ci < 63) {
            cmd[ci++] = cmdline[i++];
        }
        cmd[ci] = '\0';
        while (cmdline[i] == ' ' || cmdline[i] == '\t') i++;
        const char* arg = cmdline + i;

        if (!cmd[0] || str_eq_ci(cmd, "rem")) return true;

        if (str_eq_ci(cmd, "help")) {
            push_line("Files:   ls, cd, pwd, cat, touch, cp, mv, mkdir, rm, stat, df, edit");
            push_line("System:  ps, kill, free, uptime, date, whoami, uname, reboot, shutdown");
            push_line("Scripts: cmd <file.cmd>, echo [txt >|>> f], sleep <ms>, beep [hz ms]");
            push_line("Tools:   run <elf|cmd>, clip [txt], obls, obstat, history, clear, exit");
        } else if (str_eq_ci(cmd, "clear") || str_eq_ci(cmd, "cls")) {
            g_line_count = 0;
            g_scroll_up = 0;
        } else if (str_eq_ci(cmd, "exit")) {
            return false;
        } else if (str_eq_ci(cmd, "pwd")) {
            push_line(g_cwd);
        } else if (str_eq_ci(cmd, "whoami")) {
            char user[32] = {};
            cpos::gui::get_active_user(user, sizeof(user));
            push_line(user);
        } else if (str_eq_ci(cmd, "uname")) {
            cpos::sys::CpuStat cpus[16]{};
            int64_t nc = cpos::sys::cpu_stats(cpus, 16);
            if (nc < 1) nc = 1;
            char line[96] = {};
            int p = 0;
            append_str(line, p, sizeof(line), "ComputiOS 0.4.0 x86_64 SMP (");
            append_u64(line, p, sizeof(line), static_cast<uint64_t>(nc));
            append_str(line, p, sizeof(line), " CPUs)");
            push_line(line);
        } else if (str_eq_ci(cmd, "uptime")) {
            uint64_t sec = cpos::sys::uptime_ms() / 1000ULL;
            char line[64] = {};
            int p = 0;
            append_str(line, p, sizeof(line), "Up ");
            append_u64(line, p, sizeof(line), sec / 3600ULL, true);
            append_str(line, p, sizeof(line), ":");
            append_u64(line, p, sizeof(line), (sec % 3600ULL) / 60ULL, true);
            append_str(line, p, sizeof(line), ":");
            append_u64(line, p, sizeof(line), sec % 60ULL, true);
            push_line(line);
        } else if (str_eq_ci(cmd, "date")) {
            cpos::sys::RtcTime t{};
            cpos::sys::get_time(&t);
            int32_t tz = -300;
            bool use_24h = false;
            cpos::ui::load_time_config(&tz, &use_24h);
            cpos::ui::apply_tz_offset(&t, tz);
            char line[64] = {};
            int p = 0;
            append_u64(line, p, sizeof(line), t.year);
            append_str(line, p, sizeof(line), "-");
            append_u64(line, p, sizeof(line), t.month, true);
            append_str(line, p, sizeof(line), "-");
            append_u64(line, p, sizeof(line), t.day, true);
            append_str(line, p, sizeof(line), " ");
            append_u64(line, p, sizeof(line), t.hour, true);
            append_str(line, p, sizeof(line), ":");
            append_u64(line, p, sizeof(line), t.minute, true);
            append_str(line, p, sizeof(line), ":");
            append_u64(line, p, sizeof(line), t.second, true);
            push_line(line);
        } else if (str_eq_ci(cmd, "free")) {
            cpos::sys::MemStats ms{};
            if (cpos::sys::mem_stats(&ms) == 0) {
                uint64_t free_b = ms.free_frames * ms.frame_size;
                uint64_t used_b = (ms.total_ram > free_b) ? (ms.total_ram - free_b) : 0;
                char line[128] = {};
                int p = 0;
                append_str(line, p, sizeof(line), "RAM: ");
                format_bytes(used_b, line, p, sizeof(line));
                append_str(line, p, sizeof(line), " used / ");
                format_bytes(free_b, line, p, sizeof(line));
                append_str(line, p, sizeof(line), " free / ");
                format_bytes(ms.total_ram, line, p, sizeof(line));
                append_str(line, p, sizeof(line), " total");
                push_line(line);
            } else {
                push_line("free: unavailable");
            }
        } else if (str_eq_ci(cmd, "df")) {
            const char* roots[2] = { "1:/", "2:/" };
            for (int r = 0; r < 2; r++) {
                cpos::sys::FsStats st{};
                if (cpos::sys::statfs(roots[r], &st) == 0 && st.total_blocks > 0) {
                    char line[128] = {};
                    int p = 0;
                    append_str(line, p, sizeof(line), roots[r]);
                    append_str(line, p, sizeof(line), "  used=");
                    format_bytes(st.used_blocks * st.block_size, line, p, sizeof(line));
                    append_str(line, p, sizeof(line), "  free=");
                    format_bytes(st.free_blocks * st.block_size, line, p, sizeof(line));
                    append_str(line, p, sizeof(line), "  total=");
                    format_bytes(st.total_blocks * st.block_size, line, p, sizeof(line));
                    push_line(line);
                }
            }
        } else if (str_eq_ci(cmd, "ps")) {
            cpos::sys::ProcInfo plist[32]{};
            int64_t n = cpos::sys::proc_list(plist, 32);
            push_line("PID  THR  HND  MEM        NAME");
            for (int64_t k = 0; k < n; k++) {
                char line[128] = {};
                int p = 0;
                append_u64(line, p, sizeof(line), plist[k].pid);
                while (p < 5) line[p++] = ' ';
                append_u64(line, p, sizeof(line), plist[k].thread_count);
                while (p < 10) line[p++] = ' ';
                append_u64(line, p, sizeof(line), plist[k].handle_count);
                while (p < 15) line[p++] = ' ';
                format_bytes(plist[k].mem_bytes, line, p, sizeof(line));
                while (p < 26) line[p++] = ' ';
                append_str(line, p, sizeof(line), plist[k].name);
                push_line(line);
            }
        } else if (str_eq_ci(cmd, "kill")) {
            uint64_t pid = 0;
            if (!parse_u64(arg, pid) || pid == 0) {
                push_line("Usage: kill <pid>");
            } else if (cpos::sys::kill(static_cast<uint32_t>(pid), -9) == 0) {
                push_line("Process terminated.");
            } else {
                push_line("kill: failed (invalid PID).");
            }
        } else if (str_eq_ci(cmd, "echo")) {
            cmd_echo(arg);
        } else if (str_eq_ci(cmd, "echo.")) {
            push_line("");
        } else if (str_eq_ci(cmd, "sleep")) {
            uint64_t ms = 0;
            if (!parse_u64(arg, ms)) {
                push_line("Usage: sleep <ms>");
            } else {
                if (ms > 30000ULL) ms = 30000ULL;
                if (g_win_ptr) render(*g_win_ptr, g_font_ptr);
                if (g_sleep_ev > 0 && ms > 0) {
                    cpos::sys::wait_one(static_cast<uint32_t>(g_sleep_ev), ms);
                }
            }
        } else if (str_eq_ci(cmd, "beep")) {
            char a[24] = {}, b[24] = {};
            uint64_t freq = 800, dur = 120;
            if (split_two_args(arg, a, sizeof(a), b, sizeof(b))) {
                parse_u64(a, freq);
                parse_u64(b, dur);
            } else if (arg[0]) {
                parse_u64(arg, freq);
            }
            int64_t apid = cpos::sys::service_find(audio::SERVICE_NAME);
            if (apid > 0) {
                cpos::sys::IpcMessage m{};
                m.type = audio::MSG_TONE;
                m.a0 = freq;
                m.a1 = dur;
                cpos::sys::ipc_send(static_cast<uint32_t>(apid), &m);
            } else {
                push_line("beep: audio service offline.");
            }
        } else if (str_eq_ci(cmd, "clip")) {
            if (arg && arg[0]) {
                cpos::sys::clipboard_set(arg, static_cast<uint64_t>(cpos::gui::str_len(arg)));
                push_line("Copied to clipboard.");
            } else {
                char buf[160] = {};
                int64_t n = cpos::sys::clipboard_get(buf, sizeof(buf));
                if (n > 0) push_multiline(buf, static_cast<int>(n));
                else push_line("(clipboard empty)");
            }
        } else if (str_eq_ci(cmd, "history")) {
            for (int h = 0; h < g_hist_count; h++) {
                char line[160] = {};
                int p = 0;
                append_u64(line, p, sizeof(line), static_cast<uint64_t>(h + 1));
                append_str(line, p, sizeof(line), "  ");
                append_str(line, p, sizeof(line), g_history[h]);
                push_line(line);
            }
        } else if (str_eq_ci(cmd, "ls") || str_eq_ci(cmd, "dir")) {
            char target[128];
            resolve_path(arg, target, sizeof(target));
            auto* ents = static_cast<cpos::sys::DirEntry*>(cpos::sys::mmap(32 * sizeof(cpos::sys::DirEntry)));
            if (ents) {
                int64_t n = cpos::sys::readdir(target, ents, 32);
                if (n < 0) {
                    push_line("ls: directory not found");
                } else if (n == 0) {
                    push_line("(empty)");
                } else {
                    for (int64_t k = 0; k < n; k++) {
                        char line[140] = {};
                        int p = 0;
                        if (ents[k].type == cpos::sys::TYPE_DIR) {
                            append_str(line, p, sizeof(line), "[DIR]        ");
                        } else {
                            append_str(line, p, sizeof(line), "      ");
                            format_bytes(ents[k].size, line, p, sizeof(line));
                            while (p < 13) line[p++] = ' ';
                            line[p] = '\0';
                        }
                        append_str(line, p, sizeof(line), ents[k].name);
                        push_line(line);
                    }
                }
                cpos::sys::munmap(ents, 32 * sizeof(cpos::sys::DirEntry));
            }
        } else if (str_eq_ci(cmd, "cd")) {
            if (!arg[0]) {
                cpos::gui::str_copy(g_cwd, g_home, sizeof(g_cwd));
                return true;
            }
            char target[128];
            resolve_path(arg, target, sizeof(target));
            auto* ents = static_cast<cpos::sys::DirEntry*>(cpos::sys::mmap(sizeof(cpos::sys::DirEntry)));
            if (ents) {
                if (cpos::sys::readdir(target, ents, 1) >= 0) {
                    cpos::gui::str_copy(g_cwd, target, sizeof(g_cwd));
                } else {
                    push_line("cd: directory not found");
                }
                cpos::sys::munmap(ents, sizeof(cpos::sys::DirEntry));
            }
        } else if (str_eq_ci(cmd, "cat") || str_eq_ci(cmd, "type")) {
            if (!arg[0]) { push_line("Usage: cat <file>"); return true; }
            char target[128];
            resolve_path(arg, target, sizeof(target));
            int64_t fd = cpos::sys::open(target, cpos::sys::O_READ);
            if (fd < 0) {
                push_line("cat: cannot open file");
            } else {
                auto* buf = static_cast<char*>(cpos::sys::mmap(16384));
                if (buf) {
                    int64_t n = cpos::sys::read(static_cast<uint64_t>(fd), buf, 16383);
                    if (n > 0) push_multiline(buf, static_cast<int>(n));
                    cpos::sys::munmap(buf, 16384);
                }
                cpos::sys::close(static_cast<uint64_t>(fd));
            }
        } else if (str_eq_ci(cmd, "touch")) {
            if (!arg[0]) { push_line("Usage: touch <file>"); return true; }
            char target[128];
            resolve_path(arg, target, sizeof(target));
            int64_t fd = cpos::sys::open(target, cpos::sys::O_WRITE | cpos::sys::O_CREATE);
            if (fd >= 0) {
                cpos::sys::close(static_cast<uint64_t>(fd));
            } else {
                push_line("touch: failed");
            }
        } else if (str_eq_ci(cmd, "cp")) {
            char a[96] = {}, b[96] = {};
            if (!split_two_args(arg, a, sizeof(a), b, sizeof(b))) {
                push_line("Usage: cp <src> <dst>");
            } else {
                char src[128], dst[128];
                resolve_path(a, src, sizeof(src));
                resolve_path(b, dst, sizeof(dst));
                push_line(copy_file_path(src, dst) ? "Copied." : "cp: failed.");
            }
        } else if (str_eq_ci(cmd, "mv")) {
            char a[96] = {}, b[96] = {};
            if (!split_two_args(arg, a, sizeof(a), b, sizeof(b))) {
                push_line("Usage: mv <src> <dst>");
            } else {
                char src[128], dst[128];
                resolve_path(a, src, sizeof(src));
                resolve_path(b, dst, sizeof(dst));
                if (copy_file_path(src, dst) && cpos::sys::unlink(src) == 0) {
                    push_line("Moved.");
                } else {
                    push_line("mv: failed.");
                }
            }
        } else if (str_eq_ci(cmd, "stat")) {
            if (!arg[0]) { push_line("Usage: stat <file>"); return true; }
            char target[128];
            resolve_path(arg, target, sizeof(target));
            cpos::sys::FileInfo fi{};
            if (cpos::sys::stat(target, &fi) == 0) {
                char line[128] = {};
                int p = 0;
                append_str(line, p, sizeof(line), target);
                append_str(line, p, sizeof(line), " | size=");
                append_u64(line, p, sizeof(line), fi.size);
                append_str(line, p, sizeof(line), " bytes");
                push_line(line);
            } else {
                push_line("stat: not found");
            }
        } else if (str_eq_ci(cmd, "mkdir")) {
            char target[128];
            resolve_path(arg, target, sizeof(target));
            push_line(cpos::sys::mkdir(target) == 0 ? "Directory created." : "mkdir failed.");
        } else if (str_eq_ci(cmd, "rm") || str_eq_ci(cmd, "del")) {
            char target[128];
            resolve_path(arg, target, sizeof(target));
            push_line(cpos::sys::unlink(target) == 0 ? "Removed." : "rm failed.");
        } else if (str_eq_ci(cmd, "edit")) {
            if (arg[0]) {
                char target[128];
                resolve_path(arg, target, sizeof(target));
                int64_t fd = cpos::sys::open(LAUNCH_EDIT_FILE,
                    cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
                if (fd >= 0) {
                    cpos::sys::write(static_cast<uint64_t>(fd), target,
                        static_cast<uint64_t>(cpos::gui::str_len(target)));
                    cpos::sys::close(static_cast<uint64_t>(fd));
                }
            }
            cpos::sys::spawn("1:/cpos/system/editor.elf");
        } else if (str_eq_ci(cmd, "cmd")) {
            if (!arg[0]) { push_line("Usage: cmd <script.cmd>"); return true; }
            char target[128];
            resolve_path(arg, target, sizeof(target));
            return run_script(target);
        } else if (str_eq_ci(cmd, "run") || str_eq_ci(cmd, "start")) {
            if (!arg[0]) { push_line("Usage: run <file.elf|file.cmd>"); return true; }
            char target[128];
            resolve_path(arg, target, sizeof(target));
            if (ends_with_ci(target, ".cmd")) {
                return run_script(target);
            }
            push_line(cpos::sys::spawn(target) > 0 ? "Spawned." : "run: spawn failed.");
        } else if (str_eq_ci(cmd, "reboot")) {
            cpos::sys::power(cpos::sys::POWER_RESTART);
        } else if (str_eq_ci(cmd, "shutdown")) {
            cpos::sys::power(cpos::sys::POWER_SHUTDOWN);
        } else if (str_eq_ci(cmd, "obls")) {
            cmd_obls(arg);
        } else if (str_eq_ci(cmd, "obstat")) {
            cmd_obstat(arg);
        } else if (ends_with_ci(cmd, ".cmd")) {
            char target[128];
            resolve_path(cmd, target, sizeof(target));
            return run_script(target);
        } else if (ends_with_ci(cmd, ".elf")) {
            char target[128];
            resolve_path(cmd, target, sizeof(target));
            push_line(cpos::sys::spawn(target) > 0 ? "Spawned." : "spawn failed.");
        } else {
            push_line("Unknown command. Type 'help'.");
        }
        return true;
    }

    bool consume_launch_script(char* out_path, int cap) {
        int64_t fd = cpos::sys::open(LAUNCH_CMD_FILE, cpos::sys::O_READ);
        if (fd < 0) return false;
        int64_t n = cpos::sys::read(static_cast<uint64_t>(fd), out_path, static_cast<uint64_t>(cap - 1));
        cpos::sys::close(static_cast<uint64_t>(fd));
        cpos::sys::unlink(LAUNCH_CMD_FILE);
        if (n <= 0) return false;
        while (n > 0 && (out_path[n - 1] == '\n' || out_path[n - 1] == '\r' || out_path[n - 1] == ' ')) n--;
        out_path[n] = '\0';
        return n > 0;
    }
}

int main() {
    cpos::gui::Window win;
    cpos::gui::get_user_home(g_home, sizeof(g_home));
    cpos::gui::str_copy(g_cwd, g_home, sizeof(g_cwd));
    if (!win.create("Terminal", INIT_W, INIT_H)) return 1;

    cpos::TrueTypeFont term_font;
    term_font.load_from_file("1:/cpos/system/fonts/terminal.ttf");
    cpos::TrueTypeFont* font = term_font.valid() ? &term_font : nullptr;

    g_win_ptr = &win;
    g_font_ptr = font;
    g_sleep_ev = cpos::sys::event_create(nullptr, true, false);

    cpos::ui::load_appearance(&g_mode, &g_accent);
    g_pal = cpos::ui::make_palette(g_mode, g_accent);

    push_line("ComputiOS Terminal v0.4 - type 'help' (supports .cmd scripts & Ctrl+C/V)");

    char startup_script[128] = {};
    if (consume_launch_script(startup_script, sizeof(startup_script))) {
        // Set working directory to the script's parent directory
        int last_slash = -1;
        for (int i = 0; startup_script[i]; i++) {
            if (startup_script[i] == '/') last_slash = i;
        }
        if (last_slash >= 2) {
            int len = (last_slash == 2) ? 3 : last_slash;
            for (int i = 0; i < len && i < 127; i++) g_cwd[i] = startup_script[i];
            g_cwd[len] = '\0';
        }

        char banner[160] = {};
        int bp = 0;
        append_str(banner, bp, sizeof(banner), "Running script: ");
        append_str(banner, bp, sizeof(banner), startup_script);
        push_line(banner);
        render(win, font);

        if (!run_script(startup_script)) {
            cpos::sys::IpcMessage cm{};
            cm.type = cpos::sys::MSG_WIN_CLOSE;
            cm.a0 = win.win_id;
            cpos::sys::ipc_send(cpos::sys::IPC_COMPOSITOR, &cm);
            return 0;
        }
    }

    render(win, font);

    bool shift = false;
    bool ctrl = false;
    cpos::sys::IpcMessage msg{};
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CLOSE) break;

        if (msg.type == cpos::sys::MSG_THEME_CHANGED) {
            g_mode = static_cast<cpos::ui::ThemeMode>(msg.a0);
            g_accent = static_cast<cpos::ui::AccentColor>(msg.a1);
            g_pal = cpos::ui::make_palette(g_mode, g_accent);
            render(win, font);
            continue;
        }

        if (msg.type == cpos::sys::MSG_WIN_RESIZE && msg.a0 == win.win_id) {
            if (win.resize(static_cast<int32_t>(msg.a1), static_cast<int32_t>(msg.a2))) {
                render(win, font);
            }
            continue;
        }

        if (msg.type == cpos::sys::MSG_KEY_EVENT) {
            uint32_t code = (uint32_t)msg.a0;
            bool pressed = (msg.a1 != 0);
            if (code == 0x2A || code == 0x36) { shift = pressed; continue; }
            if (code == 0x1D || code == 0x11D) { ctrl = pressed; continue; }
            if (!pressed) continue;

            if (code == 0x49 || code == 0x149) { // PageUp
                g_scroll_up += 6;
                render(win, font);
                continue;
            }
            if (code == 0x51 || code == 0x151) { // PageDown
                g_scroll_up -= 6;
                if (g_scroll_up < 0) g_scroll_up = 0;
                render(win, font);
                continue;
            }
            if (code == 0x48 || code == 0x148) { // Up arrow: previous command
                if (g_hist_count > 0) {
                    if (g_hist_pos < 0) g_hist_pos = g_hist_count - 1;
                    else if (g_hist_pos > 0) g_hist_pos--;
                    cpos::gui::str_copy(g_input, g_history[g_hist_pos], sizeof(g_input));
                    g_input_len = cpos::gui::str_len(g_input);
                    g_scroll_up = 0;
                    render(win, font);
                }
                continue;
            }
            if (code == 0x50 || code == 0x150) { // Down arrow: next command
                if (g_hist_pos >= 0) {
                    if (g_hist_pos + 1 < g_hist_count) {
                        g_hist_pos++;
                        cpos::gui::str_copy(g_input, g_history[g_hist_pos], sizeof(g_input));
                        g_input_len = cpos::gui::str_len(g_input);
                    } else {
                        g_hist_pos = -1;
                        g_input[0] = '\0';
                        g_input_len = 0;
                    }
                    g_scroll_up = 0;
                    render(win, font);
                }
                continue;
            }

            if (ctrl && code == 0x2E) { // Ctrl+C
                if (g_input_len > 0) {
                    cpos::sys::clipboard_set(g_input, static_cast<uint64_t>(g_input_len));
                }
                continue;
            }
            if (ctrl && code == 0x2F) { // Ctrl+V
                char clip[128] = {};
                int64_t n = cpos::sys::clipboard_get(clip, sizeof(clip));
                for (int64_t i = 0; i < n && g_input_len < 120; i++) {
                    if (clip[i] == '\n' || clip[i] == '\r') break;
                    if (clip[i] >= 32 && clip[i] < 127) {
                        g_input[g_input_len++] = clip[i];
                        g_input[g_input_len] = '\0';
                    }
                }
                g_scroll_up = 0;
                render(win, font);
                continue;
            }

            char ch = cpos::gui::scancode_to_ascii(code, shift);
            if (ch == '\b') {
                if (g_input_len > 0) g_input[--g_input_len] = '\0';
                g_scroll_up = 0;
            } else if (ch == '\n') {
                char echo[256] = {};
                int p = 0;
                append_str(echo, p, sizeof(echo), g_cwd);
                append_str(echo, p, sizeof(echo), "> ");
                append_str(echo, p, sizeof(echo), g_input);
                push_line(echo);

                add_history(g_input);
                char cmd_copy[128] = {};
                cpos::gui::str_copy(cmd_copy, g_input, sizeof(cmd_copy));
                g_input_len = 0;
                g_input[0] = '\0';

                bool keep_going = exec_command(cmd_copy);
                if (!keep_going) {
                    cpos::sys::IpcMessage cm{};
                    cm.type = cpos::sys::MSG_WIN_CLOSE;
                    cm.a0 = win.win_id;
                    cpos::sys::ipc_send(cpos::sys::IPC_COMPOSITOR, &cm);
                    break;
                }
            } else if (ch >= 32 && g_input_len < 120) {
                g_input[g_input_len++] = ch;
                g_input[g_input_len] = '\0';
                g_scroll_up = 0;
            }
            render(win, font);
        }
    }
    return 0;
}