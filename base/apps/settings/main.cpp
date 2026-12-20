#include <cpos.h>
#include <stdint.h>
#include <cpos/audio.hpp>

namespace {
    constexpr int32_t WIN_W = 660;
    constexpr int32_t WIN_H = 430;
    constexpr int32_t SIDEBAR_W = 176;

    enum class Tab : int {
        Personalization = 0,
        Accounts = 1,
        StorageSystem = 2,
        PowerAudio = 3
    };

    enum class InputFocus : int {
        None = 0,
        NewPassword = 1,
        NewUsername = 2
    };

    Tab g_tab = Tab::Personalization;
    InputFocus g_focus = InputFocus::None;
    bool g_shift = false;

    cpos::ui::ThemeMode g_mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor g_accent = cpos::ui::AccentColor::Blue;
    cpos::ui::Palette g_pal{};

    char g_active_user[32] = {};
    char g_home_dir[128] = {};
    char g_pass_buf[32] = {};
    char g_newuser_buf[24] = {};
    char g_status[96] = "Ready.";

    bool g_audio_enabled = true;
    char g_cpu_brand[49] = {};

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    void append_str(char* buf, int& pos, int max_len, const char* s) {
        for (int i = 0; s[i] && pos < max_len - 1; i++) buf[pos++] = s[i];
        buf[pos] = '\0';
    }

    void append_u64(char* buf, int& pos, int max_len, uint64_t v) {
        char tmp[24];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; } }
        for (int i = len - 1; i >= 0 && pos < max_len - 1; i--) buf[pos++] = tmp[i];
        buf[pos] = '\0';
    }

    void format_bytes(uint64_t bytes, char* buf, int& pos, int max_len) {
        if (bytes >= 1024ULL * 1024ULL) {
            append_u64(buf, pos, max_len, bytes / (1024ULL * 1024ULL));
            append_str(buf, pos, max_len, " MiB");
        } else if (bytes >= 1024ULL) {
            append_u64(buf, pos, max_len, bytes / 1024ULL);
            append_str(buf, pos, max_len, " KiB");
        } else {
            append_u64(buf, pos, max_len, bytes);
            append_str(buf, pos, max_len, " B");
        }
    }

    void read_cpu_brand(char out[49]) {
        uint32_t eax, ebx, ecx, edx;
        asm volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000000u));
        if (eax < 0x80000004u) {
            cpos::gui::str_copy(out, "x86_64 Processor", 49);
            return;
        }
        auto* p = reinterpret_cast<uint32_t*>(out);
        for (uint32_t leaf = 0x80000002u; leaf <= 0x80000004u; leaf++) {
            asm volatile("cpuid" : "=a"(p[0]), "=b"(p[1]), "=c"(p[2]), "=d"(p[3]) : "a"(leaf));
            p += 4;
        }
        out[48] = '\0';
        int lead = 0;
        while (out[lead] == ' ') lead++;
        if (lead > 0) {
            int i = 0;
            while (out[lead + i]) { out[i] = out[lead + i]; i++; }
            out[i] = '\0';
        }
    }

    int32_t g_audio_volume = 67;

    void load_audio_cfg() {
        cpos::ui::load_audio_config(&g_audio_enabled, &g_audio_volume);
    }

    void save_audio_cfg() {
        // Reload latest volume first in case the user dragged the top-bar slider
        bool dummy = true;
        cpos::ui::load_audio_config(&dummy, &g_audio_volume);
        cpos::ui::save_audio_config(g_audio_enabled, g_audio_volume);

        int64_t pid = cpos::sys::service_find(audio::SERVICE_NAME);
        if (pid > 0) {
            cpos::sys::IpcMessage m{};
            m.type = audio::MSG_SET_MUTE;
            m.a0 = g_audio_enabled ? 0ULL : 1ULL;
            cpos::sys::ipc_send((uint32_t)pid, &m);
        }
    }

    void apply_theme(cpos::ui::ThemeMode m, cpos::ui::AccentColor a) {
        g_mode = m;
        g_accent = a;
        g_pal = cpos::ui::make_palette(g_mode, g_accent);
        if (cpos::ui::save_appearance(g_mode, g_accent)) {
            cpos::sys::IpcMessage tm{};
            tm.type = cpos::sys::MSG_THEME_CHANGED;
            tm.a0 = static_cast<uint64_t>(g_mode);
            tm.a1 = static_cast<uint64_t>(g_accent);
            cpos::sys::ipc_send(cpos::sys::IPC_COMPOSITOR, &tm);
            cpos::gui::str_copy(g_status, "Saved appearance to 1:/cpos/system/theme.cfg.", sizeof(g_status));
        } else {
            cpos::gui::str_copy(g_status, "Failed to write theme.cfg.", sizeof(g_status));
        }
    }

    void hash_password(const char* pw, char* out_hex) {
        if (!pw || !pw[0]) {
            out_hex[0] = '\0';
            return;
        }
        uint32_t h = 2166136261u;
        for (int i = 0; pw[i]; i++) {
            h ^= (uint8_t)pw[i];
            h *= 16777619u;
        }
        static constexpr char HEX[] = "0123456789ABCDEF";
        for (int i = 7; i >= 0; i--) {
            out_hex[i] = HEX[h & 0xF];
            h >>= 4;
        }
        out_hex[8] = '\0';
    }

    void save_password() {
        int len = cpos::gui::str_len(g_pass_buf);
        char hash[16] = {};
        if (len > 0) {
            hash_password(g_pass_buf, hash);
        }

        char pass_path[160] = {};
        int p = 0;
        append_str(pass_path, p, sizeof(pass_path), g_home_dir);
        append_str(pass_path, p, sizeof(pass_path), "/.pass");

        int64_t fd = cpos::sys::open(pass_path,
            cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd >= 0) {
            int hlen = cpos::gui::str_len(hash);
            if (hlen > 0) {
                cpos::sys::write((int)fd, hash, (uint64_t)hlen);
            }
            cpos::sys::close((int)fd);
            g_pass_buf[0] = '\0';
            g_focus = InputFocus::None;
            cpos::gui::str_copy(g_status,
                len > 0 ? "Updated password for active user." : "Cleared password for active user.",
                sizeof(g_status));
        } else {
            cpos::gui::str_copy(g_status, "Could not write .pass file.", sizeof(g_status));
        }
    }

    void create_user_account() {
        int len = cpos::gui::str_len(g_newuser_buf);
        if (len < 2) {
            cpos::gui::str_copy(g_status, "Username must be at least 2 characters.", sizeof(g_status));
            return;
        }
        for (int i = 0; i < len; i++) {
            char c = g_newuser_buf[i];
            bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '_' || c == '-';
            if (!ok) {
                cpos::gui::str_copy(g_status, "Use letters, digits, underscore, or hyphen.", sizeof(g_status));
                return;
            }
        }

        cpos::sys::mkdir("1:/users");

        char base[128] = {};
        int p = 0;
        append_str(base, p, sizeof(base), "1:/users/");
        append_str(base, p, sizeof(base), g_newuser_buf);

        if (cpos::sys::mkdir(base) != 0) {
            cpos::gui::str_copy(g_status, "User already exists or mkdir failed.", sizeof(g_status));
            return;
        }

        const char* subdirs[6] = {
            "/desktop", "/documents", "/downloads", "/images", "/videos", "/music"
        };
        for (int i = 0; i < 6; i++) {
            char sub[160] = {};
            int sp = 0;
            append_str(sub, sp, sizeof(sub), base);
            append_str(sub, sp, sizeof(sub), subdirs[i]);
            cpos::sys::mkdir(sub);
        }

        char pass_file[160] = {};
        int pp = 0;
        append_str(pass_file, pp, sizeof(pass_file), base);
        append_str(pass_file, pp, sizeof(pass_file), "/.pass");
        int64_t fd = cpos::sys::open(pass_file,
            cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd >= 0) {
            char def_hash[16] = {};
            hash_password("cpos", def_hash);
            cpos::sys::write((int)fd, def_hash, 8);
            cpos::sys::close((int)fd);
        }

        cpos::gui::str_copy(g_status, "Created user '", sizeof(g_status));
        int sp = cpos::gui::str_len(g_status);
        append_str(g_status, sp, sizeof(g_status), g_newuser_buf);
        append_str(g_status, sp, sizeof(g_status), "' (default pass: cpos).");
        g_newuser_buf[0] = '\0';
        g_focus = InputFocus::None;
    }

    void draw_textbox(cpos::gui::Surface& s, cpos::TrueTypeFont* font, const cpos::ui::Palette& pal,
                      int32_t x, int32_t y, int32_t w, int32_t h,
                      const char* text, const char* placeholder, bool focused, bool masked = false) {
        s.fill_rect(x, y, w, h, pal.win_bg);
        s.draw_rect(x, y, w, h, focused ? pal.accent_primary : pal.border);

        char disp[40] = {};
        int len = cpos::gui::str_len(text);
        if (len > 0) {
            if (masked) {
                int m = (len < 36) ? len : 36;
                for (int i = 0; i < m; i++) disp[i] = '*';
                disp[m] = '\0';
            } else {
                cpos::gui::str_copy(disp, text, sizeof(disp));
            }
            if (focused && cpos::gui::str_len(disp) + 2 < (int)sizeof(disp)) {
                int dl = cpos::gui::str_len(disp);
                disp[dl] = '_';
                disp[dl + 1] = '\0';
            }
            cpos::ui::draw_label(s, font, x + 8, y + 6, disp, pal.text_primary, 13.0f, 1);
        } else if (focused) {
            cpos::ui::draw_label(s, font, x + 8, y + 6, "_", pal.text_primary, 13.0f, 1);
        } else if (placeholder) {
            cpos::ui::draw_label(s, font, x + 8, y + 6, placeholder, pal.text_secondary, 13.0f, 1);
        }
    }

    void render(cpos::gui::Window& win, cpos::TrueTypeFont* font) {
        auto& s = win.surface;
        const auto& pal = g_pal;
        s.clear(pal.win_bg);

        int32_t status_h = 30;
        int32_t body_h   = WIN_H - status_h;

        // Left navigation rail (Windows Control Panel category sidebar)
        s.fill_rect(0, 0, SIDEBAR_W, body_h, pal.sidebar_bg);
        s.fill_rect(SIDEBAR_W, 0, 1, body_h, pal.border);

        cpos::ui::draw_label(s, font, 16, 14, "Control Panel", pal.text_primary, 16.0f, 2);
        cpos::ui::draw_label(s, font, 16, 36, "System Settings", pal.text_secondary, 12.0f, 1);
        s.fill_rect(12, 56, SIDEBAR_W - 24, 1, pal.border);

        const char* nav_labels[4] = {
            "Personalization",
            "User Accounts",
            "Storage & System",
            "Audio & Power"
        };
        for (int i = 0; i < 4; i++) {
            int32_t ny = 68 + i * 36;
            bool sel = ((int)g_tab == i);
            s.fill_rect(8, ny, SIDEBAR_W - 16, 30, sel ? pal.row_selected : pal.sidebar_bg);
            if (sel) s.fill_rect(8, ny, 3, 30, pal.accent_primary);
            cpos::ui::draw_label(s, font, 20, ny + 7, nav_labels[i],
                                 sel ? pal.text_primary : pal.text_secondary, 14.0f, 1);
        }

        // Right content pane
        int32_t cx = SIDEBAR_W + 18;
        int32_t cw = WIN_W - cx - 18;

        if (g_tab == Tab::Personalization) {
            cpos::ui::draw_label(s, font, cx, 16, "Appearance & Theme", pal.text_primary, 17.0f, 2);
            cpos::ui::draw_label(s, font, cx, 38, "Customize window surfaces and highlight colors across ComputiOS.",
                                 pal.text_secondary, 12.0f, 1);

            cpos::ui::draw_card(s, font, pal, cx, 64, cw, 108, "Color Mode");
            cpos::ui::draw_button(s, font, pal, cx + 16, 112, 130, 34, "Dark Mode",
                                  false, g_mode == cpos::ui::ThemeMode::Dark);
            cpos::ui::draw_button(s, font, pal, cx + 160, 112, 130, 34, "Light Mode",
                                  false, g_mode == cpos::ui::ThemeMode::Light);

            cpos::ui::draw_card(s, font, pal, cx, 186, cw, 136, "Accent Color");
            struct Swatch { cpos::ui::AccentColor id; const char* name; uint32_t hex; };
            Swatch swatches[4] = {
                { cpos::ui::AccentColor::Blue,   "Blue",   0x2563EB },
                { cpos::ui::AccentColor::Red,    "Red",    0xDC2626 },
                { cpos::ui::AccentColor::Green,  "Green",  0x16A34A },
                { cpos::ui::AccentColor::Purple, "Purple", 0x7C3AED }
            };

            for (int i = 0; i < 4; i++) {
                int32_t sx = cx + 16 + i * 106;
                int32_t sy = 232;
                bool active = (g_accent == swatches[i].id);

                s.fill_rect(sx, sy, 94, 44, swatches[i].hex);
                s.draw_rect(sx, sy, 94, 44, active ? pal.text_primary : pal.border);
                if (active) {
                    s.draw_rect(sx - 2, sy - 2, 98, 48, pal.text_primary);
                }
                int32_t tw = cpos::ui::measure_label(font, swatches[i].name, 13.0f, 1);
                cpos::ui::draw_label(s, font, sx + (94 - tw) / 2, sy + 52,
                                     swatches[i].name, pal.text_primary, 13.0f, 1);
            }
        } else if (g_tab == Tab::Accounts) {
            cpos::ui::draw_label(s, font, cx, 16, "User Accounts", pal.text_primary, 17.0f, 2);
            cpos::ui::draw_label(s, font, cx, 38, "Manage active session credentials and local user profiles.",
                                 pal.text_secondary, 12.0f, 1);

            cpos::ui::draw_card(s, font, pal, cx, 64, cw, 150, "Current Session");
            cpos::ui::draw_label(s, font, cx + 16, 104, "Signed in as:", pal.text_secondary, 13.0f, 1);
            cpos::ui::draw_label(s, font, cx + 120, 104, g_active_user, pal.text_primary, 13.0f, 1);

            cpos::ui::draw_label(s, font, cx + 16, 126, "Home Folder:", pal.text_secondary, 13.0f, 1);
            cpos::ui::draw_label(s, font, cx + 120, 126, g_home_dir, pal.text_primary, 13.0f, 1);

            cpos::ui::draw_label(s, font, cx + 16, 158, "New Password:", pal.text_secondary, 13.0f, 1);
            draw_textbox(s, font, pal, cx + 120, 152, 180, 28, g_pass_buf, "Click to type...",
                         g_focus == InputFocus::NewPassword, true);
            cpos::ui::draw_button(s, font, pal, cx + 310, 152, 118, 28, "Update Pass", false, false);

            cpos::ui::draw_card(s, font, pal, cx, 228, cw, 120, "Create Local Account");
            cpos::ui::draw_label(s, font, cx + 16, 272, "Username:", pal.text_secondary, 13.0f, 1);
            draw_textbox(s, font, pal, cx + 120, 266, 180, 28, g_newuser_buf, "e.g. guest",
                         g_focus == InputFocus::NewUsername, false);
            cpos::ui::draw_button(s, font, pal, cx + 310, 266, 118, 28, "Create User", false, false);
            cpos::ui::draw_label(s, font, cx + 16, 308, "Provisions 1:/users/<name> with default password 'cpos'.",
                                 pal.text_secondary, 12.0f, 1);
        } else if (g_tab == Tab::StorageSystem) {
            cpos::ui::draw_label(s, font, cx, 16, "Storage & System", pal.text_primary, 17.0f, 2);
            cpos::ui::draw_label(s, font, cx, 38, "Live CPFS volume capacity and hardware diagnostics.",
                                 pal.text_secondary, 12.0f, 1);

            cpos::ui::draw_card(s, font, pal, cx, 64, cw, 136, "System Volume (1:/ - CPFS v2)");
            cpos::sys::FsStats st{};
            if (cpos::sys::statfs("1:/", &st) == 0 && st.total_blocks > 0) {
                uint64_t used_b  = st.used_blocks * st.block_size;
                uint64_t free_b  = st.free_blocks * st.block_size;
                uint64_t total_b = st.total_blocks * st.block_size;

                int32_t bx = cx + 16, by = 108, bw = cw - 32, bh = 16;
                s.fill_rect(bx, by, bw, bh, pal.win_bg);
                s.draw_rect(bx, by, bw, bh, pal.border);

                int32_t fw = (int32_t)((used_b * (uint64_t)(bw - 2)) / total_b);
                if (fw < 1 && used_b > 0) fw = 1;
                if (fw > bw - 2) fw = bw - 2;
                s.fill_rect(bx + 1, by + 1, fw, bh - 2, pal.accent_primary);

                char cap_line[80] = {};
                int p = 0;
                append_str(cap_line, p, sizeof(cap_line), "Used: ");
                format_bytes(used_b, cap_line, p, sizeof(cap_line));
                append_str(cap_line, p, sizeof(cap_line), "   |   Free: ");
                format_bytes(free_b, cap_line, p, sizeof(cap_line));
                append_str(cap_line, p, sizeof(cap_line), "   |   Total: ");
                format_bytes(total_b, cap_line, p, sizeof(cap_line));
                cpos::ui::draw_label(s, font, cx + 16, 134, cap_line, pal.text_primary, 13.0f, 1);

                char meta_line[80] = {};
                int mp = 0;
                append_str(meta_line, mp, sizeof(meta_line), "Block Size: ");
                append_u64(meta_line, mp, sizeof(meta_line), st.block_size);
                append_str(meta_line, mp, sizeof(meta_line), " B   |   Active Inodes: ");
                append_u64(meta_line, mp, sizeof(meta_line), st.inode_count);
                cpos::ui::draw_label(s, font, cx + 16, 158, meta_line, pal.text_secondary, 12.0f, 1);
            } else {
                cpos::ui::draw_label(s, font, cx + 16, 112, "Volume statistics unavailable (check SYS_STATFS).",
                                     pal.text_secondary, 13.0f, 1);
            }

            cpos::ui::draw_card(s, font, pal, cx, 214, cw, 148, "Hardware Specifications");
            cpos::sys::SysInfo si{};
            cpos::sys::sysinfo(&si);
            cpos::sys::FbInfo fb{};
            cpos::sys::fb_info(&fb);

            char ram_str[48] = {};
            int rp = 0;
            format_bytes(si.total_ram, ram_str, rp, sizeof(ram_str));

            char disp_str[48] = {};
            int dp = 0;
            append_u64(disp_str, dp, sizeof(disp_str), fb.width);
            append_str(disp_str, dp, sizeof(disp_str), " x ");
            append_u64(disp_str, dp, sizeof(disp_str), fb.height);
            append_str(disp_str, dp, sizeof(disp_str), " @ 32bpp");

            cpos::ui::draw_label(s, font, cx + 16, 256, "Processor:", pal.text_secondary, 13.0f, 1);
            cpos::ui::draw_label(s, font, cx + 114, 256, g_cpu_brand, pal.text_primary, 13.0f, 1);

            cpos::ui::draw_label(s, font, cx + 16, 282, "Installed RAM:", pal.text_secondary, 13.0f, 1);
            cpos::ui::draw_label(s, font, cx + 114, 282, ram_str, pal.text_primary, 13.0f, 1);

            cpos::ui::draw_label(s, font, cx + 16, 308, "Display Mode:", pal.text_secondary, 13.0f, 1);
            cpos::ui::draw_label(s, font, cx + 114, 308, disp_str, pal.text_primary, 13.0f, 1);

            cpos::ui::draw_button(s, font, pal, cx + cw - 126, 322, 110, 28, "About OS...", false, false);
        } else if (g_tab == Tab::PowerAudio) {
            cpos::ui::draw_label(s, font, cx, 16, "Audio & Power", pal.text_primary, 17.0f, 2);
            cpos::ui::draw_label(s, font, cx, 38, "Configure system audio and machine power state.",
                                 pal.text_secondary, 12.0f, 1);

            cpos::ui::draw_card(s, font, pal, cx, 64, cw, 108, "System Audio");
            cpos::ui::draw_label(s, font, cx + 16, 112,
                                 g_audio_enabled ? "Status: Enabled" : "Status: Muted",
                                 pal.text_primary, 14.0f, 1);
            cpos::ui::draw_button(s, font, pal, cx + 170, 104, 140, 32,
                                  g_audio_enabled ? "Mute Audio" : "Enable Audio",
                                  false, !g_audio_enabled);

            cpos::ui::draw_card(s, font, pal, cx, 188, cw, 124, "Machine Power Actions");
            cpos::ui::draw_label(s, font, cx + 16, 228,
                                 "Save open work in Terminal or File Manager before restarting.",
                                 pal.text_secondary, 12.0f, 1);
            cpos::ui::draw_button(s, font, pal, cx + 16, 260, 130, 34, "Restart System", false, false);
            cpos::ui::draw_button(s, font, pal, cx + 160, 260, 130, 34, "Shut Down", false, true);
        }

        // Bottom status bar
        int32_t sy = WIN_H - status_h;
        s.fill_rect(0, sy, WIN_W, status_h, pal.bar_bg);
        s.fill_rect(0, sy, WIN_W, 1, pal.bar_border);
        cpos::ui::draw_label(s, font, 12, sy + 7, g_status, pal.text_secondary, 12.0f, 1);

        win.present();
    }
}

int main() {
    cpos::gui::Window win;
    if (!win.create("Settings", WIN_W, WIN_H)) return 1;

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::load_appearance(&g_mode, &g_accent);
    g_pal = cpos::ui::make_palette(g_mode, g_accent);

    cpos::gui::get_active_user(g_active_user, sizeof(g_active_user));
    cpos::gui::get_user_home(g_home_dir, sizeof(g_home_dir));
    read_cpu_brand(g_cpu_brand);
    load_audio_cfg();

    render(win, font);

    cpos::sys::IpcMessage msg{};
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CLOSE && msg.a0 == win.win_id) {
            break;
        }

        if (msg.type == cpos::sys::MSG_THEME_CHANGED) {
            g_mode = static_cast<cpos::ui::ThemeMode>(msg.a0);
            g_accent = static_cast<cpos::ui::AccentColor>(msg.a1);
            g_pal = cpos::ui::make_palette(g_mode, g_accent);
            render(win, font);
            continue;
        }

        if (msg.type == cpos::sys::MSG_KEY_EVENT) {
            uint32_t code = (uint32_t)msg.a0;
            bool pressed  = (msg.a1 == 1);
            if (code == 0x2A || code == 0x36) {
                g_shift = pressed;
                continue;
            }
            if (!pressed || g_focus == InputFocus::None) continue;

            char* target = (g_focus == InputFocus::NewPassword) ? g_pass_buf : g_newuser_buf;
            int max_len  = (g_focus == InputFocus::NewPassword) ? (int)sizeof(g_pass_buf) : (int)sizeof(g_newuser_buf);
            int cur_len  = cpos::gui::str_len(target);

            char ch = cpos::gui::scancode_to_ascii(code, g_shift);
            if (ch == '\b') {
                if (cur_len > 0) target[cur_len - 1] = '\0';
                render(win, font);
            } else if (ch == '\n') {
                if (g_focus == InputFocus::NewPassword) save_password();
                else if (g_focus == InputFocus::NewUsername) create_user_account();
                render(win, font);
            } else if (ch >= 32 && ch < 127 && cur_len < max_len - 1) {
                target[cur_len] = ch;
                target[cur_len + 1] = '\0';
                render(win, font);
            }
        } else if (msg.type == cpos::sys::MSG_MOUSE_EVENT && msg.a3 == 1) {
            int32_t lx = (int32_t)msg.a0;
            int32_t ly = (int32_t)msg.a1;
            int32_t cx = SIDEBAR_W + 18;
            int32_t cw = WIN_W - cx - 18;

            // Left sidebar category clicks
            if (lx < SIDEBAR_W) {
                for (int i = 0; i < 4; i++) {
                    int32_t ny = 68 + i * 36;
                    if (hit(lx, ly, 8, ny, SIDEBAR_W - 16, 30)) {
                        g_tab   = static_cast<Tab>(i);
                        g_focus = InputFocus::None;
                        render(win, font);
                        break;
                    }
                }
                continue;
            }

            // Right pane clicks per tab
            if (g_tab == Tab::Personalization) {
                if (hit(lx, ly, cx + 16, 112, 130, 34)) {
                    apply_theme(cpos::ui::ThemeMode::Dark, g_accent);
                } else if (hit(lx, ly, cx + 160, 112, 130, 34)) {
                    apply_theme(cpos::ui::ThemeMode::Light, g_accent);
                } else {
                    cpos::ui::AccentColor ids[4] = {
                        cpos::ui::AccentColor::Blue,
                        cpos::ui::AccentColor::Red,
                        cpos::ui::AccentColor::Green,
                        cpos::ui::AccentColor::Purple
                    };
                    for (int i = 0; i < 4; i++) {
                        int32_t sx = cx + 16 + i * 106;
                        if (hit(lx, ly, sx, 232, 94, 44)) {
                            apply_theme(g_mode, ids[i]);
                            break;
                        }
                    }
                }
                render(win, font);
            } else if (g_tab == Tab::Accounts) {
                if (hit(lx, ly, cx + 120, 152, 180, 28)) {
                    g_focus = InputFocus::NewPassword;
                } else if (hit(lx, ly, cx + 310, 152, 118, 28)) {
                    save_password();
                } else if (hit(lx, ly, cx + 120, 266, 180, 28)) {
                    g_focus = InputFocus::NewUsername;
                } else if (hit(lx, ly, cx + 310, 266, 118, 28)) {
                    create_user_account();
                } else {
                    g_focus = InputFocus::None;
                }
                render(win, font);
            } else if (g_tab == Tab::StorageSystem) {
                if (hit(lx, ly, cx + cw - 126, 322, 110, 28)) {
                    cpos::sys::spawn("1:/cpos/system/about.elf");
                }
            } else if (g_tab == Tab::PowerAudio) {
                if (hit(lx, ly, cx + 170, 104, 140, 32)) {
                    g_audio_enabled = !g_audio_enabled;
                    save_audio_cfg();
                    cpos::gui::str_copy(g_status,
                                        g_audio_enabled ? "System audio enabled." : "System audio muted.",
                                        sizeof(g_status));
                    render(win, font);
                } else if (hit(lx, ly, cx + 16, 260, 130, 34)) {
                    cpos::sys::power(cpos::sys::POWER_RESTART);
                } else if (hit(lx, ly, cx + 160, 260, 130, 34)) {
                    cpos::sys::power(cpos::sys::POWER_SHUTDOWN);
                }
            }
        }
    }

    return 0;
}