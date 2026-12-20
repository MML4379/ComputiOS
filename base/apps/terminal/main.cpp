#include <cpos/syscall.hpp>
#include <cpos/window.hpp>
#include <cpos/ui.hpp>
#include <cpos/font.hpp>

namespace {
    constexpr int32_t WIN_W    = 640;
    constexpr int32_t WIN_H    = 400;
    constexpr int32_t STATUS_H = 26;
    constexpr int32_t PAD_X    = 12;
    constexpr int32_t PAD_Y    = 10;
    constexpr int32_t LINE_H   = 17;
    constexpr float   FONT_PX  = 14.0f;

    constexpr int MAX_LINES = 19;
    constexpr int MAX_COLS  = 78;

    cpos::ui::ThemeMode   g_mode   = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor g_accent = cpos::ui::AccentColor::Blue;
    cpos::ui::Palette     g_pal{};

    char g_lines[MAX_LINES][MAX_COLS + 1] = {};
    int  g_line_count = 0;
    char g_cwd[128] = "1:/cpos/system";
    char g_input[128] = {};
    int  g_input_len = 0;

    void ob_append_str(char* buf, int& pos, int cap, const char* s) {
        if (!s) return;
        for (int i = 0; s[i] && pos < cap - 1; i++) buf[pos++] = s[i];
        buf[pos] = '\0';
    }

    void ob_append_u32(char* buf, int& pos, int cap, uint32_t v) {
        char tmp[16];
        int len = 0;
        if (v == 0) {
            tmp[len++] = '0';
        } else {
            while (v > 0) {
                tmp[len++] = static_cast<char>('0' + (v % 10));
                v /= 10;
            }
        }
        for (int i = len - 1; i >= 0 && pos < cap - 1; i--) buf[pos++] = tmp[i];
        buf[pos] = '\0';
    }

    const char* ob_tag_name(uint16_t tag) {
        switch (tag) {
            case cpos::sys::OB_TAG_DIRECTORY: return "Dir ";
            case cpos::sys::OB_TAG_DEVICE: return "Dev ";
            case cpos::sys::OB_TAG_SECTION: return "Sec ";
            case cpos::sys::OB_TAG_PORT: return "Port";
            case cpos::sys::OB_TAG_PROCESS: return "Proc";
            case cpos::sys::OB_TAG_FILE: return "File";
            case cpos::sys::OB_TAG_THREAD: return "Thrd";
            case cpos::sys::OB_TAG_EVENT: return "Evnt";
            default: return "Unk ";
        }
    }

    void push_line(const char* text) {
        if (g_line_count == MAX_LINES) {
            for (int i = 1; i < MAX_LINES; i++) {
                cpos::gui::str_copy(g_lines[i - 1], g_lines[i], MAX_COLS + 1);
            }
            g_line_count--;
        }
        cpos::gui::str_copy(g_lines[g_line_count++], text, MAX_COLS + 1);
    }

    void cmd_obls(const char* arg) {
        const char* path = (arg && arg[0]) ? arg : "\\";

        int64_t h = cpos::sys::ob_open(path, cpos::sys::OB_RIGHT_READ);
        if (h <= 0) {
            push_line("obls: path not found or cannot open.");
            return;
        }

        static cpos::sys::ObDirEntry entries[64];
        int64_t count = cpos::sys::ob_list(static_cast<uint32_t>(h), entries, 64);
        cpos::sys::ob_close(static_cast<uint32_t>(h));

        if (count < 0) {
            push_line("obls: target is not a directory.");
            return;
        }

        if (count == 0) {
            push_line("(empty)");
            return;
        }

        for (int64_t i = 0; i < count; i++) {
            char line[128] = {};
            int p = 0;
            ob_append_str(line, p, sizeof(line), "[");
            ob_append_str(line, p, sizeof(line), ob_tag_name(entries[i].tag));
            ob_append_str(line, p, sizeof(line), "] ");
            ob_append_str(line, p, sizeof(line), entries[i].name);
            ob_append_str(line, p, sizeof(line), "  (refs=");
            ob_append_u32(line, p, sizeof(line), entries[i].ref_count);
            ob_append_str(line, p, sizeof(line), ", handles=");
            ob_append_u32(line, p, sizeof(line), entries[i].handle_count);
            ob_append_str(line, p, sizeof(line), ")");
            push_line(line);
        }
    }

    void cmd_obstat(const char* arg) {
        const char* path = (arg && arg[0]) ? arg : "\\";

        int64_t h = cpos::sys::ob_open(path, cpos::sys::OB_RIGHT_READ);
        if (h <= 0) {
            push_line("obstat: path not found.");
            return;
        }

        cpos::sys::ObInfo info{};
        int64_t rc = cpos::sys::ob_stat(static_cast<uint32_t>(h), &info);
        cpos::sys::ob_close(static_cast<uint32_t>(h));

        if (rc != 0) {
            push_line("obstat: failed to query object.");
            return;
        }

        char line[128] = {};
        int p = 0;
        ob_append_str(line, p, sizeof(line), info.name);
        ob_append_str(line, p, sizeof(line), " | type=");
        ob_append_str(line, p, sizeof(line), info.type_name);
        ob_append_str(line, p, sizeof(line), " | refs=");
        ob_append_u32(line, p, sizeof(line), info.ref_count);
        ob_append_str(line, p, sizeof(line), " | handles=");
        ob_append_u32(line, p, sizeof(line), info.handle_count);
        push_line(line);
    }

    void resolve_path(const char* arg, char* out, int max_len) {
        if (!arg || !arg[0]) {
            cpos::gui::str_copy(out, g_cwd, max_len);
            return;
        }
        if (arg[0] && arg[1] == ':' && arg[2] == '/') {
            cpos::gui::str_copy(out, arg, max_len);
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

    bool exec_command(const char* cmdline) {
        char cmd[32] = {};
        const char* arg = "";
        int i = 0;
        while (cmdline[i] == ' ') i++;
        int ci = 0;
        while (cmdline[i] && cmdline[i] != ' ' && ci < 31) cmd[ci++] = cmdline[i++];
        cmd[ci] = '\0';
        while (cmdline[i] == ' ') i++;
        arg = cmdline + i;

        if (!cmd[0]) return true;

        if (cpos::gui::str_eq(cmd, "help")) {
            push_line("Commands: help, ls, cd, cat, mkdir, rm, run, obls, obstat, clear, exit");
        } else if (cpos::gui::str_eq(cmd, "clear")) {
            g_line_count = 0;
        } else if (cpos::gui::str_eq(cmd, "exit")) {
            return false;
        } else if (cpos::gui::str_eq(cmd, "ls")) {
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
                        char line[80] = {};
                        const char* tag = (ents[k].type == cpos::sys::TYPE_DIR) ? "[DIR]  " : "[FILE] ";
                        int p = 0;
                        for (int j = 0; tag[j]; j++) line[p++] = tag[j];
                        for (int j = 0; ents[k].name[j] && p < 78; j++) line[p++] = ents[k].name[j];
                        line[p] = '\0';
                        push_line(line);
                    }
                }
                cpos::sys::munmap(ents, 32 * sizeof(cpos::sys::DirEntry));
            }
        } else if (cpos::gui::str_eq(cmd, "cd")) {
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
        } else if (cpos::gui::str_eq(cmd, "cat")) {
            char target[128];
            resolve_path(arg, target, sizeof(target));
            int64_t fd = cpos::sys::open(target, cpos::sys::O_READ);
            if (fd < 0) {
                push_line("cat: cannot open file");
            } else {
                char buf[256] = {};
                int64_t n = cpos::sys::read(fd, buf, sizeof(buf) - 1);
                cpos::sys::close(fd);
                if (n > 0) {
                    buf[n] = '\0';
                    push_line(buf);
                }
            }
        } else if (cpos::gui::str_eq(cmd, "mkdir")) {
            char target[128];
            resolve_path(arg, target, sizeof(target));
            push_line(cpos::sys::mkdir(target) == 0 ? "Directory created." : "mkdir failed.");
        } else if (cpos::gui::str_eq(cmd, "rm")) {
            char target[128];
            resolve_path(arg, target, sizeof(target));
            push_line(cpos::sys::unlink(target) == 0 ? "Removed." : "rm failed.");
        } else if (cpos::gui::str_eq(cmd, "run")) {
            char target[128];
            resolve_path(arg, target, sizeof(target));
            push_line(cpos::sys::spawn(target) > 0 ? "Spawned." : "run: spawn failed.");
        } else if (cpos::gui::str_eq(cmd, "obls")) {
            cmd_obls(arg);
        } else if (cpos::gui::str_eq(cmd, "obstat")) {
            cmd_obstat(arg);
        } else {
            push_line("Unknown command. Type 'help'.");
        }
        return true;
    }

    void render(cpos::gui::Window& win, cpos::TrueTypeFont* font) {
        auto& s = win.surface;
        const auto& pal = g_pal;

        s.clear(pal.win_bg);

        int32_t y = PAD_Y;
        for (int i = 0; i < g_line_count; i++) {
            cpos::ui::draw_label(s, font, PAD_X, y, g_lines[i], pal.text_primary, FONT_PX, 1);
            y += LINE_H;
        }

        // Prompt prefix in accent color, live input buffer in primary text color
        char prefix[140] = {};
        int pp = 0;
        ob_append_str(prefix, pp, sizeof(prefix), g_cwd);
        ob_append_str(prefix, pp, sizeof(prefix), "> ");

        char input_disp[132] = {};
        int ip = 0;
        ob_append_str(input_disp, ip, sizeof(input_disp), g_input);
        ob_append_str(input_disp, ip, sizeof(input_disp), "_");

        cpos::ui::draw_label(s, font, PAD_X, y, prefix, pal.accent_primary, FONT_PX, 1);
        int32_t prefix_w = cpos::ui::measure_label(font, prefix, FONT_PX, 1);
        cpos::ui::draw_label(s, font, PAD_X + prefix_w, y, input_disp, pal.text_primary, FONT_PX, 1);

        // Bottom themed status bar
        int32_t sy = WIN_H - STATUS_H;
        s.fill_rect(0, sy, WIN_W, STATUS_H, pal.bar_bg);
        s.fill_rect(0, sy, WIN_W, 1, pal.bar_border);
        cpos::ui::draw_label(s, font, PAD_X, sy + 6, g_cwd, pal.text_secondary, 12.0f, 1);

        win.present();
    }
}

int main() {
    cpos::gui::Window win;
    cpos::gui::get_user_home(g_cwd, sizeof(g_cwd));
    if (!win.create("Terminal", WIN_W, WIN_H)) return 1;

    cpos::TrueTypeFont term_font;
    term_font.load_from_file("1:/cpos/system/fonts/terminal.ttf");
    cpos::TrueTypeFont* font = term_font.valid() ? &term_font : nullptr;

    cpos::ui::load_appearance(&g_mode, &g_accent);
    g_pal = cpos::ui::make_palette(g_mode, g_accent);

    push_line("ComputiOS Terminal v0.3 - type 'help'");
    render(win, font);

    bool shift = false;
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

        if (msg.type == cpos::sys::MSG_KEY_EVENT) {
            uint32_t code = (uint32_t)msg.a0;
            bool pressed  = (msg.a1 != 0);
            if (code == 0x2A || code == 0x36) { shift = pressed; continue; }
            if (!pressed) continue;

            char ch = cpos::gui::scancode_to_ascii(code, shift);
            if (ch == '\b') {
                if (g_input_len > 0) g_input[--g_input_len] = '\0';
            } else if (ch == '\n') {
                char echo[256] = {};
                int p = 0;
                ob_append_str(echo, p, sizeof(echo), g_cwd);
                ob_append_str(echo, p, sizeof(echo), "> ");
                ob_append_str(echo, p, sizeof(echo), g_input);
                push_line(echo);

                bool keep_going = exec_command(g_input);
                g_input_len = 0;
                g_input[0]  = '\0';
                if (!keep_going) {
                    cpos::sys::IpcMessage cm{};
                    cm.type = cpos::sys::MSG_WIN_CLOSE;
                    cm.a0   = win.win_id;
                    cpos::sys::ipc_send(cpos::sys::IPC_COMPOSITOR, &cm);
                    break;
                }
            } else if (ch >= 32 && g_input_len < 120) {
                g_input[g_input_len++] = ch;
                g_input[g_input_len]   = '\0';
            }
            render(win, font);
        }
    }
    return 0;
}