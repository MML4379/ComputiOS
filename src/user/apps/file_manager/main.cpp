#include <cpos/syscall.hpp>
#include <cpos/window.hpp>

namespace {
    constexpr int32_t WIN_W = 540;
    constexpr int32_t WIN_H = 380;
    constexpr int32_t ROW_H = 26;

    char g_cwd[128]     = "1:/users/michael";
    char g_preview[128] = "Click a folder to open, .elf to run, or file to preview.";
    cpos::sys::DirEntry* g_ents = nullptr;
    int64_t g_count = 0;

    bool ends_with(const char* s, const char* suf) {
        int sl = cpos::gui::str_len(s), fl = cpos::gui::str_len(suf);
        if (sl < fl) return false;
        for (int i = 0; i < fl; i++) if (s[sl - fl + i] != suf[i]) return false;
        return true;
    }

    void join_path(const char* base, const char* name, char* out, int max_len) {
        int p = 0;
        for (int i = 0; base[i] && p < max_len - 2; i++) out[p++] = base[i];
        if (p > 0 && out[p - 1] != '/') out[p++] = '/';
        for (int i = 0; name[i] && p < max_len - 1; i++) out[p++] = name[i];
        out[p] = '\0';
    }

    void go_up() {
        int len = cpos::gui::str_len(g_cwd);
        if (len <= 3) return;
        for (int i = len - 1; i >= 3; i--) {
            if (g_cwd[i] == '/') { g_cwd[i] = '\0'; return; }
        }
        g_cwd[3] = '\0';
    }

    void refresh() {
        g_count = cpos::sys::readdir(g_cwd, g_ents, 32);
        if (g_count < 0) g_count = 0;
    }

    void render(cpos::gui::Window& win) {
        auto& s = win.surface;
        s.clear(0xF5F5F5);

        // Toolbar with Up button & current path
        s.fill_rect(0, 0, WIN_W, 38, 0xDCDCDC);
        s.fill_rect(8, 7, 54, 24, 0xFFFFFF);
        s.draw_rect(8, 7, 54, 24, 0x606060);
        s.draw_text(22, 12, "Up", 0x101010, 2);

        s.fill_rect(72, 7, WIN_W - 80, 24, 0xFFFFFF);
        s.draw_rect(72, 7, WIN_W - 80, 24, 0x808080);
        s.draw_text(80, 15, g_cwd, 0x101010, 1);

        // Directory listing
        int32_t y = 46;
        for (int64_t i = 0; i < g_count && i < 11; i++) {
            uint32_t row_bg = (i % 2 == 0) ? 0xFFFFFF : 0xEFEFEF;
            s.fill_rect(8, y, WIN_W - 16, ROW_H - 2, row_bg);

            bool is_dir = (g_ents[i].type == cpos::sys::TYPE_DIR);
            s.fill_rect(14, y + 4, 16, 16, is_dir ? 0xE5C05C : 0x7BA7E1);
            s.draw_text(38, y + 8, g_ents[i].name, 0x101010, 1);
            s.draw_text(WIN_W - 60, y + 8, is_dir ? "DIR" : "FILE", 0x606060, 1);
            y += ROW_H;
        }

        // Bottom preview bar
        s.fill_rect(0, WIN_H - 36, WIN_W, 36, 0xE4E4E4);
        s.fill_rect(0, WIN_H - 36, WIN_W, 1, 0xA0A0A0);
        s.draw_text(10, WIN_H - 22, g_preview, 0x202020, 1);

        win.present();
    }
}

int main() {
    g_ents = static_cast<cpos::sys::DirEntry*>(cpos::sys::mmap(32 * sizeof(cpos::sys::DirEntry)));
    if (!g_ents) return 1;

    cpos::gui::Window win;
    if (!win.create("File Manager", WIN_W, WIN_H)) return 1;

    cpos::gui::get_user_home(g_cwd, sizeof(g_cwd));

    refresh();
    render(win);

    cpos::sys::IpcMessage msg{};
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CLOSE) break;

        if (msg.type == cpos::sys::MSG_MOUSE_EVENT && msg.a3 == 1) {
            int32_t lx = (int32_t)msg.a0;
            int32_t ly = (int32_t)msg.a1;

            if (lx >= 8 && lx < 62 && ly >= 7 && ly < 31) {
                go_up();
                refresh();
                render(win);
            } else if (ly >= 46 && ly < 46 + g_count * ROW_H) {
                int idx = (ly - 46) / ROW_H;
                if (idx >= 0 && idx < g_count) {
                    char full[128];
                    join_path(g_cwd, g_ents[idx].name, full, sizeof(full));
                    if (g_ents[idx].type == cpos::sys::TYPE_DIR) {
                        cpos::gui::str_copy(g_cwd, full, sizeof(g_cwd));
                        refresh();
                    } else if (ends_with(g_ents[idx].name, ".elf")) {
                        cpos::sys::spawn(full);
                        cpos::gui::str_copy(g_preview, "Launched executable.", sizeof(g_preview));
                    } else {
                        int64_t fd = cpos::sys::open(full, 1 /* O_RDONLY */);
                        if (fd >= 0) {
                            char buf[120] = {};
                            int64_t n = cpos::sys::read(fd, buf, sizeof(buf) - 1);
                            cpos::sys::close(fd);
                            buf[n > 0 ? n : 0] = '\0';
                            cpos::gui::str_copy(g_preview, n > 0 ? buf : "(empty file)", sizeof(g_preview));
                        }
                    }
                    render(win);
                }
            }
        }
    }
    return 0;
}