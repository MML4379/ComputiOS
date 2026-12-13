#include <cpos/syscall.hpp>
#include <cpos/window.hpp>

namespace {
    constexpr int MAX_LINES = 22;
    constexpr int MAX_COLS  = 78;

    char g_lines[MAX_LINES][MAX_COLS + 1] = {};
    int  g_line_count = 0;
    char g_cwd[128]   = "1:/users/michael";
    char g_input[128] = {};
    int  g_input_len  = 0;

    void push_line(const char* text) {
        if (g_line_count == MAX_LINES) {
            for (int i = 1; i < MAX_LINES; i++) {
                cpos::gui::str_copy(g_lines[i - 1], g_lines[i], MAX_COLS + 1);
            }
            g_line_count--;
        }
        cpos::gui::str_copy(g_lines[g_line_count++], text, MAX_COLS + 1);
    }

    void resolve_path(const char* arg, char* out, int max_len) {
        if (!arg || !arg[0]) {
            cpos::gui::str_copy(out, g_cwd, max_len);
            return;
        }
        // Absolute if it contains ":/"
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
            push_line("Commands: help, ls, cd, cat, mkdir, rm, run, clear, exit");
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
            int64_t fd = cpos::sys::open(target, 1 /* O_RDONLY */);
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
        } else {
            push_line("Unknown command. Type 'help'.");
        }
        return true;
    }

    void render(cpos::gui::Window& win) {
        win.surface.clear(0x141824);
        int32_t y = 10;
        for (int i = 0; i < g_line_count; i++) {
            win.surface.draw_text(10, y, g_lines[i], 0xE6E6E6, 1);
            y += 14;
        }
        char prompt[256] = {};
        int p = 0;
        for (int i = 0; g_cwd[i]; i++) prompt[p++] = g_cwd[i];
        prompt[p++] = '>';
        prompt[p++] = ' ';
        for (int i = 0; i < g_input_len; i++) prompt[p++] = g_input[i];
        prompt[p++] = '_';
        prompt[p] = '\0';
        win.surface.draw_text(10, y, prompt, 0x7CF29C, 1);
        win.present();
    }
}

int main() {
    cpos::gui::Window win;
    cpos::gui::get_user_home(g_cwd, sizeof(g_cwd));
    if (!win.create("Terminal", 560, 360)) return 1;

    push_line("ComputiOS Terminal v0.1 - type 'help'");
    render(win);

    bool shift = false;
    cpos::sys::IpcMessage msg{};
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CLOSE) break;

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
                for (int i = 0; g_cwd[i]; i++) echo[p++] = g_cwd[i];
                echo[p++] = '>'; echo[p++] = ' ';
                for (int i = 0; i < g_input_len; i++) echo[p++] = g_input[i];
                echo[p] = '\0';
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
            render(win);
        }
    }
    return 0;
}