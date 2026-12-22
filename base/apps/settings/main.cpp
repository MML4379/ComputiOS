#include <cpos.h>
#include <stdint.h>
#include <cpos/audio.hpp>

namespace {
    constexpr int32_t WIN_W = 720;
    constexpr int32_t WIN_H = 520;
    constexpr int32_t SIDEBAR_W = 176;
    constexpr int32_t STATUS_H = 30;

    // Shared Personalization layout constants (used by both render and click hit-testing)
    constexpr int32_t PANE_X = SIDEBAR_W + 18;
    constexpr int32_t PANE_W = WIN_W - PANE_X - 18;

    constexpr int32_t MODE_CARD_Y = 56;
    constexpr int32_t MODE_BTN_Y  = 98;
    constexpr int32_t MODE_BTN_W  = 136;
    constexpr int32_t MODE_BTN_H  = 32;

    constexpr int32_t ACC_CARD_Y  = 148;
    constexpr int32_t ACC_GRID_Y  = 190;
    constexpr int32_t ACC_GAP     = 10;
    constexpr int32_t ACC_TILE_W  = (PANE_W - 28 - ACC_GAP * 3) / 4;
    constexpr int32_t ACC_TILE_H  = 36;

    constexpr int32_t WALL_CARD_Y = 286;
    constexpr int32_t WALL_TAB_Y  = 326;
    constexpr int32_t WALL_GRID_Y = 362;

    enum class Tab : int {
        Personalization = 0,
        Accounts = 1,
        StorageSystem = 2,
        PowerAudio = 3
    };

    enum class WallTab : int {
        Scenes = 0,
        Gradients = 1,
        Solid = 2
    };

    enum class InputFocus : int {
        None = 0,
        NewPassword = 1,
        NewUsername = 2
    };

    struct AccentSwatch {
        cpos::ui::AccentColor id;
        const char* name;
        uint32_t hex;
    };

    constexpr AccentSwatch ACCENTS[8] = {
        { cpos::ui::AccentColor::Blue, "Blue", 0x2882DC },
        { cpos::ui::AccentColor::Teal, "Teal", 0x0D9488 },
        { cpos::ui::AccentColor::Green, "Green", 0x239646 },
        { cpos::ui::AccentColor::Gold, "Gold", 0xCA8A04 },
        { cpos::ui::AccentColor::Orange, "Orange", 0xEA580C },
        { cpos::ui::AccentColor::Red, "Red", 0xCF2E2E },
        { cpos::ui::AccentColor::Pink, "Pink", 0xDB2777 },
        { cpos::ui::AccentColor::Purple, "Purple", 0x7A44E3 }
    };

    struct WallOption {
        char label[28];
        char value[128];
        uint32_t c_top;
        uint32_t c_bot;
    };

    constexpr WallOption GRAD_OPTS[6] = {
        { "Beautiful Sky", "grad:2563EB:0A1931", 0x2563EB, 0x0A1931 },
        { "Northern Teal", "grad:0D9488:0A192F", 0x0D9488, 0x0A192F },
        { "Sunset", "grad:EA580C:3B0764", 0xEA580C, 0x3B0764 },
        { "Royal Amethyst", "grad:7C3AED:1E1B4B", 0x7C3AED, 0x1E1B4B },
        { "Emerald Mist", "grad:16A34A:052E16", 0x16A34A, 0x052E16 },
        { "Steel Slate", "grad:64748B:0F172A", 0x64748B, 0x0F172A }
    };

    constexpr WallOption SOLID_OPTS[10] = {
        { "Obsidian", "solid:0B1018", 0x0B1018, 0x0B1018 },
        { "Navy", "solid:102542", 0x102542, 0x102542 },
        { "Slate", "solid:273447", 0x273447, 0x273447 },
        { "Teal", "solid:0F4C5C", 0x0F4C5C, 0x0F4C5C },
        { "Forest", "solid:14452F", 0x14452F, 0x14452F },
        { "Indigo", "solid:2B2D6E", 0x2B2D6E, 0x2B2D6E },
        { "Plum", "solid:4A1D4D", 0x4A1D4D, 0x4A1D4D },
        { "Crimson", "solid:6B1D2A", 0x6B1D2A, 0x6B1D2A },
        { "Copper", "solid:6E3B1E", 0x6E3B1E, 0x6E3B1E },
        { "Royalty", "solid:AB2230", 0xAB2230, 0xAB2230 }
    };

    Tab g_tab = Tab::Personalization;
    WallTab g_wall_tab = WallTab::Scenes;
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
    int32_t g_audio_volume = 67;
    char g_cpu_brand[49] = {};

    WallOption g_scenes[6] = {};
    int g_scene_count = 0;
    char g_wall_path[128] = {};

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    bool starts_with(const char* s, const char* pre) {
        if (!s || !pre) return false;
        for (int i = 0; pre[i]; i++) {
            if (s[i] != pre[i]) return false;
        }
        return true;
    }

    void append_str(char* buf, int& pos, int max_len, const char* s) {
        for (int i = 0; s && s[i] && pos < max_len - 1; i++) buf[pos++] = s[i];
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

    void load_audio_cfg() {
        cpos::ui::load_audio_config(&g_audio_enabled, &g_audio_volume);
    }

    void save_audio_cfg() {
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

    void load_wallpaper_options() {
        g_scene_count = 0;
        auto add_scene = [&](const char* label, const char* val, uint32_t top, uint32_t bot) {
            if (g_scene_count >= 6) return;
            WallOption& o = g_scenes[g_scene_count++];
            cpos::gui::str_copy(o.label, label, sizeof(o.label));
            cpos::gui::str_copy(o.value, val, sizeof(o.value));
            o.c_top = top;
            o.c_bot = bot;
        };

        static cpos::sys::DirEntry ents[8];
        int64_t n = cpos::sys::readdir("1:/cpos/wallpapers", ents, 8);
        for (int64_t i = 0; i < n && g_scene_count < 2; i++) {
            if (ents[i].type == cpos::sys::TYPE_DIR) continue;
            char full[128] = {};
            int p = 0;
            append_str(full, p, sizeof(full), "1:/cpos/wallpapers/");
            append_str(full, p, sizeof(full), ents[i].name);

            char lbl[28] = {};
            cpos::gui::str_copy(lbl, ents[i].name, sizeof(lbl));
            int len = cpos::gui::str_len(lbl);
            if (len > 4 && lbl[len - 4] == '.') lbl[len - 4] = '\0';
            if (lbl[0] >= 'a' && lbl[0] <= 'z') lbl[0] = static_cast<char>(lbl[0] - 'a' + 'A');
            add_scene(lbl, full, 0x5680A8u, 0x162436u);
        }

        add_scene("Twilight Lake", "preset:twilight", 0x5B86ADu, 0x152230u);
        add_scene("Aurora Glass", "preset:aurora",   0x1F8A8Au, 0x081B2Eu);
        add_scene("Midnight", "preset:midnight", 0x26528Au, 0x0A101Au);
        add_scene("Dusk Horizon", "preset:sunset",   0xC9646Au, 0x241B3Du);

        cpos::ui::load_wallpaper_config(g_wall_path, sizeof(g_wall_path));
        if (starts_with(g_wall_path, "grad:")) g_wall_tab = WallTab::Gradients;
        else if (starts_with(g_wall_path, "solid:")) g_wall_tab = WallTab::Solid;
        else g_wall_tab = WallTab::Scenes;
    }

    void broadcast_theme() {
        cpos::sys::IpcMessage tm{};
        tm.type = cpos::sys::MSG_THEME_CHANGED;
        tm.a0 = static_cast<uint64_t>(g_mode);
        tm.a1 = static_cast<uint64_t>(g_accent);
        cpos::sys::ipc_send(cpos::sys::IPC_COMPOSITOR, &tm);
    }

    void apply_theme(cpos::ui::ThemeMode m, cpos::ui::AccentColor a) {
        g_mode = m;
        g_accent = a;
        g_pal = cpos::ui::make_palette(g_mode, g_accent);
        bool saved = cpos::ui::save_appearance(g_mode, g_accent);
        broadcast_theme();
        cpos::gui::str_copy(g_status,
            saved ? "Saved appearance to 1:/cpos/system/theme.cfg."
                  : "Applied theme (failed to write theme.cfg).",
            sizeof(g_status));
    }

    void apply_wallpaper(const char* path) {
        cpos::gui::str_copy(g_wall_path, path, sizeof(g_wall_path));
        bool saved = cpos::ui::save_wallpaper_config(g_wall_path);
        broadcast_theme();
        cpos::gui::str_copy(g_status,
            saved ? "Updated desktop wallpaper."
                  : "Failed to write wallpaper.cfg.",
            sizeof(g_status));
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
        if (len > 0) hash_password(g_pass_buf, hash);

        char pass_path[160] = {};
        int p = 0;
        append_str(pass_path, p, sizeof(pass_path), g_home_dir);
        append_str(pass_path, p, sizeof(pass_path), "/.pass");

        int64_t fd = cpos::sys::open(pass_path,
            cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd >= 0) {
            int hlen = cpos::gui::str_len(hash);
            if (hlen > 0) cpos::sys::write((uint64_t)fd, hash, (uint64_t)hlen);
            cpos::sys::close((uint64_t)fd);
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
            cpos::sys::write((uint64_t)fd, def_hash, 8);
            cpos::sys::close((uint64_t)fd);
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

    void draw_grad_preview(cpos::gui::Surface& s, int32_t x, int32_t y, int32_t w, int32_t h,
                           uint32_t c_top, uint32_t c_bot) {
        for (int32_t row = 0; row < h; row++) {
            uint8_t t = (h > 1) ? static_cast<uint8_t>((row * 255) / (h - 1)) : 0;
            uint32_t col = cpos::ui::blend_rgb(c_bot, c_top, t);
            s.fill_rect(x, y + row, w, 1, col);
        }
    }

    void render(cpos::gui::Window& win, cpos::TrueTypeFont* font) {
        auto& s = win.surface;
        const auto& pal = g_pal;
        s.clear(pal.win_bg);

        int32_t body_h = WIN_H - STATUS_H;

        // Left navigation rail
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

        int32_t cx = PANE_X;
        int32_t cw = PANE_W;

        if (g_tab == Tab::Personalization) {
            cpos::ui::draw_label(s, font, cx, 14, "Appearance & Theme", pal.text_primary, 17.0f, 2);
            cpos::ui::draw_label(s, font, cx, 36, "Customize window surfaces, accent colors, and desktop background.",
                                 pal.text_secondary, 12.0f, 1);

            // Card 1: Color Mode
            cpos::ui::draw_card(s, font, pal, cx, MODE_CARD_Y, cw, 84, "Color Mode");
            cpos::ui::draw_button(s, font, pal, cx + 14, MODE_BTN_Y, MODE_BTN_W, MODE_BTN_H, "Dark Mode",
                                  false, g_mode == cpos::ui::ThemeMode::Dark);
            cpos::ui::draw_button(s, font, pal, cx + 162, MODE_BTN_Y, MODE_BTN_W, MODE_BTN_H, "Light Mode",
                                  false, g_mode == cpos::ui::ThemeMode::Light);

            // Card 2: Accent Color (8 swatches, 2x4 grid)
            cpos::ui::draw_card(s, font, pal, cx, ACC_CARD_Y, cw, 130, "Accent Color");
            for (int i = 0; i < 8; i++) {
                int r = i / 4;
                int c = i % 4;
                int32_t sx = cx + 14 + c * (ACC_TILE_W + ACC_GAP);
                int32_t sy = ACC_GRID_Y + r * (ACC_TILE_H + 8);
                bool active = (g_accent == ACCENTS[i].id);

                s.fill_rect(sx, sy, ACC_TILE_W, ACC_TILE_H, active ? pal.row_selected : pal.win_bg);
                s.fill_rect(sx + 6, sy + 6, 24, 24, ACCENTS[i].hex);
                s.draw_rect(sx + 6, sy + 6, 24, 24, active ? pal.text_primary : pal.border);
                s.draw_rect(sx, sy, ACC_TILE_W, ACC_TILE_H, active ? pal.accent_primary : pal.border);
                if (active) s.draw_rect(sx + 1, sy + 1, ACC_TILE_W - 2, ACC_TILE_H - 2, pal.accent_primary);

                cpos::ui::draw_label(s, font, sx + 38, sy + 10, ACCENTS[i].name, pal.text_primary, 13.0f, 1);
            }

            // Card 3: Desktop Wallpaper (Scenes / Gradients / Solid Color)
            cpos::ui::draw_card(s, font, pal, cx, WALL_CARD_Y, cw, 194, "Desktop Wallpaper");

            cpos::ui::draw_button(s, font, pal, cx + 14,  WALL_TAB_Y, 142, 26, "Pictures & Scenes",
                                  false, g_wall_tab == WallTab::Scenes);
            cpos::ui::draw_button(s, font, pal, cx + 164, WALL_TAB_Y, 104, 26, "Gradients",
                                  false, g_wall_tab == WallTab::Gradients);
            cpos::ui::draw_button(s, font, pal, cx + 276, WALL_TAB_Y, 108, 26, "Solid Color",
                                  false, g_wall_tab == WallTab::Solid);

            if (g_wall_tab == WallTab::Scenes || g_wall_tab == WallTab::Gradients) {
                const WallOption* list = (g_wall_tab == WallTab::Scenes) ? g_scenes : GRAD_OPTS;
                int count = (g_wall_tab == WallTab::Scenes) ? g_scene_count : 6;
                int32_t gap = 10;
                int32_t tile_w = (cw - 28 - gap * 2) / 3;
                int32_t tile_h = 50;

                for (int i = 0; i < count; i++) {
                    int r = i / 3;
                    int c = i % 3;
                    int32_t wx = cx + 14 + c * (tile_w + gap);
                    int32_t wy = WALL_GRID_Y + r * (tile_h + 8);
                    bool active = cpos::gui::str_eq(g_wall_path, list[i].value);

                    s.fill_rect(wx, wy, tile_w, tile_h, active ? pal.row_selected : pal.win_bg);
                    draw_grad_preview(s, wx + 6, wy + 6, tile_w - 12, 21, list[i].c_top, list[i].c_bot);
                    s.draw_rect(wx + 6, wy + 6, tile_w - 12, 21, pal.border);
                    s.draw_rect(wx, wy, tile_w, tile_h, active ? pal.accent_primary : pal.border);
                    if (active) s.draw_rect(wx + 1, wy + 1, tile_w - 2, tile_h - 2, pal.accent_primary);

                    int32_t lw = cpos::ui::measure_label(font, list[i].label, 12.5f, 1);
                    cpos::ui::draw_label(s, font, wx + (tile_w - lw) / 2, wy + 31,
                                         list[i].label, pal.text_primary, 12.5f, 1);
                }
            } else {
                int32_t gap = 8;
                int32_t tile_w = (cw - 28 - gap * 4) / 5;
                int32_t tile_h = 50;

                for (int i = 0; i < 10; i++) {
                    int r = i / 5;
                    int c = i % 5;
                    int32_t wx = cx + 14 + c * (tile_w + gap);
                    int32_t wy = WALL_GRID_Y + r * (tile_h + 8);
                    bool active = cpos::gui::str_eq(g_wall_path, SOLID_OPTS[i].value);

                    s.fill_rect(wx, wy, tile_w, tile_h, active ? pal.row_selected : pal.win_bg);
                    s.fill_rect(wx + 6, wy + 6, tile_w - 12, 21, SOLID_OPTS[i].c_top);
                    s.draw_rect(wx + 6, wy + 6, tile_w - 12, 21, pal.border);
                    s.draw_rect(wx, wy, tile_w, tile_h, active ? pal.accent_primary : pal.border);
                    if (active) s.draw_rect(wx + 1, wy + 1, tile_w - 2, tile_h - 2, pal.accent_primary);

                    int32_t lw = cpos::ui::measure_label(font, SOLID_OPTS[i].label, 12.0f, 1);
                    cpos::ui::draw_label(s, font, wx + (tile_w - lw) / 2, wy + 31,
                                         SOLID_OPTS[i].label, pal.text_primary, 12.0f, 1);
                }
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
        int32_t sy = WIN_H - STATUS_H;
        s.fill_rect(0, sy, WIN_W, STATUS_H, pal.bar_bg);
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
    load_wallpaper_options();

    render(win, font);

    cpos::sys::IpcMessage msg{};
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CLOSE && msg.a0 == win.win_id) break;

        if (msg.type == cpos::sys::MSG_THEME_CHANGED) {
            g_mode = static_cast<cpos::ui::ThemeMode>(msg.a0);
            g_accent = static_cast<cpos::ui::AccentColor>(msg.a1);
            g_pal = cpos::ui::make_palette(g_mode, g_accent);
            cpos::ui::load_wallpaper_config(g_wall_path, sizeof(g_wall_path));
            render(win, font);
            continue;
        }

        if (msg.type == cpos::sys::MSG_KEY_EVENT) {
            uint32_t code = (uint32_t)msg.a0;
            bool pressed  = (msg.a1 == 1);
            if (code == 0x2A || code == 0x36) { g_shift = pressed; continue; }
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
            int32_t cx = PANE_X;
            int32_t cw = PANE_W;

            if (lx < SIDEBAR_W) {
                for (int i = 0; i < 4; i++) {
                    int32_t ny = 68 + i * 36;
                    if (hit(lx, ly, 8, ny, SIDEBAR_W - 16, 30)) {
                        g_tab = static_cast<Tab>(i);
                        g_focus = InputFocus::None;
                        render(win, font);
                        break;
                    }
                }
                continue;
            }

            if (g_tab == Tab::Personalization) {
                if (hit(lx, ly, cx + 14, MODE_BTN_Y, MODE_BTN_W, MODE_BTN_H)) {
                    apply_theme(cpos::ui::ThemeMode::Dark, g_accent);
                } else if (hit(lx, ly, cx + 162, MODE_BTN_Y, MODE_BTN_W, MODE_BTN_H)) {
                    apply_theme(cpos::ui::ThemeMode::Light, g_accent);
                } else if (hit(lx, ly, cx + 14, WALL_TAB_Y, 142, 26)) {
                    g_wall_tab = WallTab::Scenes;
                } else if (hit(lx, ly, cx + 164, WALL_TAB_Y, 104, 26)) {
                    g_wall_tab = WallTab::Gradients;
                } else if (hit(lx, ly, cx + 276, WALL_TAB_Y, 108, 26)) {
                    g_wall_tab = WallTab::Solid;
                } else {
                    bool handled = false;
                    // Accent Color 2x4 grid
                    for (int i = 0; i < 8; i++) {
                        int r = i / 4;
                        int c = i % 4;
                        int32_t sx = cx + 14 + c * (ACC_TILE_W + ACC_GAP);
                        int32_t sy = ACC_GRID_Y + r * (ACC_TILE_H + 8);
                        if (hit(lx, ly, sx, sy, ACC_TILE_W, ACC_TILE_H)) {
                            apply_theme(g_mode, ACCENTS[i].id);
                            handled = true;
                            break;
                        }
                    }

                    // Wallpaper tiles
                    if (!handled && ly >= WALL_GRID_Y) {
                        if (g_wall_tab == WallTab::Scenes || g_wall_tab == WallTab::Gradients) {
                            const WallOption* list = (g_wall_tab == WallTab::Scenes) ? g_scenes : GRAD_OPTS;
                            int count = (g_wall_tab == WallTab::Scenes) ? g_scene_count : 6;
                            int32_t gap = 10;
                            int32_t tile_w = (cw - 28 - gap * 2) / 3;
                            int32_t tile_h = 50;
                            for (int i = 0; i < count; i++) {
                                int r = i / 3;
                                int c = i % 3;
                                int32_t wx = cx + 14 + c * (tile_w + gap);
                                int32_t wy = WALL_GRID_Y + r * (tile_h + 8);
                                if (hit(lx, ly, wx, wy, tile_w, tile_h)) {
                                    apply_wallpaper(list[i].value);
                                    break;
                                }
                            }
                        } else {
                            int32_t gap = 8;
                            int32_t tile_w = (cw - 28 - gap * 4) / 5;
                            int32_t tile_h = 50;
                            for (int i = 0; i < 10; i++) {
                                int r = i / 5;
                                int c = i % 5;
                                int32_t wx = cx + 14 + c * (tile_w + gap);
                                int32_t wy = WALL_GRID_Y + r * (tile_h + 8);
                                if (hit(lx, ly, wx, wy, tile_w, tile_h)) {
                                    apply_wallpaper(SOLID_OPTS[i].value);
                                    break;
                                }
                            }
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