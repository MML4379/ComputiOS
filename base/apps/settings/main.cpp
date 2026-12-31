#include <cpos.h>
#include <stdint.h>
#include <cpos/audio.hpp>

namespace {
    constexpr int32_t WIN_W = 760;
    constexpr int32_t WIN_H = 548;
    constexpr int32_t SIDEBAR_W = 192;
    constexpr int32_t STATUS_H = 30;
    constexpr int MAX_AVATARS = 6;
    constexpr int MAX_PICTURES = 6;
    constexpr int GRAD_COUNT = 6;

    constexpr int32_t PANE_X = SIDEBAR_W + 20;
    constexpr int32_t PANE_W = WIN_W - PANE_X - 20;

    constexpr int32_t MODE_CARD_Y = 58;
    constexpr int32_t MODE_BTN_Y  = 100;
    constexpr int32_t MODE_BTN_W  = 176;
    constexpr int32_t MODE_BTN_H  = 32;

    constexpr int32_t ACC_CARD_Y = 154;
    constexpr int32_t ACC_GRID_Y = 196;
    constexpr int32_t ACC_GAP = 10;
    constexpr int32_t ACC_TILE_W = (PANE_W - 28 - ACC_GAP * 3) / 4;
    constexpr int32_t ACC_TILE_H = 36;

    constexpr int32_t WALL_CARD_Y = 296;
    constexpr int32_t WALL_CARD_H = 212;
    constexpr int32_t WALL_TAB_Y = 337;
    constexpr int32_t WALL_GRID_Y = 374;

    enum class Tab : int {
        Personalization = 0,
        Accounts = 1,
        StorageSystem = 2,
        PowerAudio = 3
    };

    enum class WallTab : int {
        Pictures = 0,
        Gradients = 1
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

    struct PictureOption {
        char label[32];
        char value[128];
        uint32_t fallback_top;
        uint32_t fallback_bot;
        cpos::ui::Bitmap thumb;
    };

    struct GradOption {
        const char* label;
        const char* value;
        uint32_t c_top;
        uint32_t c_bot;
        bool uses_accent;
    };

    struct AvatarOption {
        char path[96];
        cpos::ui::Bitmap bmp;
    };

    constexpr GradOption GRAD_OPTS[GRAD_COUNT] = {
        { "Midnight", "preset:midnight", 0x26528A, 0x0A101A, true  },
        { "Aurora", "preset:aurora", 0x1F8A8A, 0x081B2E, false },
        { "Dusk Horizon", "preset:sunset", 0xC9646A, 0x241B3D, false },
        { "Beautiful Sky", "grad:2563EB:0A1931", 0x2563EB, 0x0A1931, false },
        { "Northern Teal", "grad:0D9488:0A192F", 0x0D9488, 0x0A192F, false },
        { "Royal Amethyst", "grad:7C3AED:1E1B4B", 0x7C3AED, 0x1E1B4B, false }
    };

    Tab g_tab = Tab::Personalization;
    WallTab g_wall_tab = WallTab::Pictures;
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

    PictureOption g_pictures[MAX_PICTURES] = {};
    int g_pic_count = 0;
    char g_wall_path[128] = {};

    AvatarOption g_avatars[MAX_AVATARS] = {};
    int g_avatar_count = 0;
    int g_selected_avatar = 0;

    inline int32_t imax(int32_t a, int32_t b) { return a > b ? a : b; }
    inline int32_t iclamp(int32_t v, int32_t lo, int32_t hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    char to_lower_ch(char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }

    int str_cmp_ci(const char* a, const char* b) {
        while (*a && *b) {
            char ca = to_lower_ch(*a), cb = to_lower_ch(*b);
            if (ca != cb) return (ca < cb) ? -1 : 1;
            a++; b++;
        }
        if (*a == *b) return 0;
        return (*a == '\0') ? -1 : 1;
    }

    bool starts_with(const char* s, const char* pre) {
        if (!s || !pre) return false;
        for (int i = 0; pre[i]; i++) {
            if (s[i] != pre[i]) return false;
        }
        return true;
    }

    bool ends_with_bmp(const char* s) {
        int n = cpos::gui::str_len(s);
        if (n < 4) return false;
        return s[n - 4] == '.' &&
               to_lower_ch(s[n - 3]) == 'b' &&
               to_lower_ch(s[n - 2]) == 'm' &&
               to_lower_ch(s[n - 1]) == 'p';
    }

    void append_str(char* buf, int& pos, int max_len, const char* s) {
        for (int i = 0; s && s[i] && pos < max_len - 1; i++) buf[pos++] = s[i];
        buf[pos] = '\0';
    }

    void append_u64(char* buf, int& pos, int max_len, uint64_t v) {
        char tmp[24];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0) { tmp[len++] = static_cast<char>('0' + (v % 10)); v /= 10; } }
        for (int i = len - 1; i >= 0 && pos < max_len - 1; i--) buf[pos++] = tmp[i];
        buf[pos] = '\0';
    }

    void format_bytes(uint64_t bytes, char* buf, int& pos, int max_len) {
        if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
            uint64_t tenths = (bytes * 10ULL + 512ULL * 1024ULL * 1024ULL) / (1024ULL * 1024ULL * 1024ULL);
            append_u64(buf, pos, max_len, tenths / 10ULL);
            append_str(buf, pos, max_len, ".");
            append_u64(buf, pos, max_len, tenths % 10ULL);
            append_str(buf, pos, max_len, " GiB");
        } else if (bytes >= 1024ULL * 1024ULL) {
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

    void format_picture_label(const char* filename, char* out, int cap) {
        int len = cpos::gui::str_len(filename);
        if (len > 4 && filename[len - 4] == '.') len -= 4;
        int p = 0;
        bool cap_next = true;
        for (int i = 0; i < len && p < cap - 1; i++) {
            char c = filename[i];
            if (c == '_' || c == '-') {
                out[p++] = ' ';
                cap_next = true;
            } else {
                if (cap_next && c >= 'a' && c <= 'z') {
                    c = static_cast<char>(c - 'a' + 'A');
                }
                out[p++] = c;
                cap_next = (c == ' ');
            }
        }
        out[p] = '\0';
    }

    bool make_wallpaper_thumb(const char* path, cpos::ui::Bitmap* out, int32_t tw, int32_t th) {
        if (!path || !out || tw <= 0 || th <= 0) return false;
        *out = {};

        cpos::sys::FileInfo fi{};
        if (cpos::sys::stat(path, &fi) != 0 || fi.size == 0 || fi.size > 16ULL * 1024ULL * 1024ULL) {
            return false;
        }

        cpos::ui::Bitmap src{};
        if (!cpos::ui::load_bmp(path, &src) || !src.valid()) return false;

        uint64_t bytes = static_cast<uint64_t>(tw) * static_cast<uint64_t>(th) * 4ULL;
        auto* dst = static_cast<uint32_t*>(cpos::sys::mmap(bytes));
        if (!dst) {
            cpos::ui::free_bmp(&src);
            return false;
        }

        // Aspect-preserving center-crop cover downsample (2x2 tap average per pixel)
        int64_t scale_x = (static_cast<int64_t>(src.width) << 16) / tw;
        int64_t scale_y = (static_cast<int64_t>(src.height) << 16) / th;
        int64_t step = (scale_x < scale_y) ? scale_x : scale_y;
        int64_t src_w_used = (step * tw) >> 16;
        int64_t src_h_used = (step * th) >> 16;
        int64_t off_x = (static_cast<int64_t>(src.width) - src_w_used) / 2;
        int64_t off_y = (static_cast<int64_t>(src.height) - src_h_used) / 2;
        int32_t tap_dx = imax(1, static_cast<int32_t>(step >> 17));
        int32_t tap_dy = imax(1, static_cast<int32_t>(step >> 17));

        for (int32_t y = 0; y < th; y++) {
            int32_t sy0 = iclamp(static_cast<int32_t>(off_y + ((step * y) >> 16)), 0, src.height - 1);
            int32_t sy1 = iclamp(sy0 + tap_dy, 0, src.height - 1);
            const uint32_t* r0 = src.pixels + static_cast<uint64_t>(sy0) * src.width;
            const uint32_t* r1 = src.pixels + static_cast<uint64_t>(sy1) * src.width;
            uint32_t* drow = dst + static_cast<uint64_t>(y) * tw;

            for (int32_t x = 0; x < tw; x++) {
                int32_t sx0 = iclamp(static_cast<int32_t>(off_x + ((step * x) >> 16)), 0, src.width - 1);
                int32_t sx1 = iclamp(sx0 + tap_dx, 0, src.width - 1);
                uint32_t p0 = r0[sx0], p1 = r0[sx1], p2 = r1[sx0], p3 = r1[sx1];
                uint32_t r = (((p0 >> 16) & 0xFFu) + ((p1 >> 16) & 0xFFu) +
                              ((p2 >> 16) & 0xFFu) + ((p3 >> 16) & 0xFFu) + 2u) >> 2;
                uint32_t g = (((p0 >> 8) & 0xFFu) + ((p1 >> 8) & 0xFFu) +
                              ((p2 >> 8) & 0xFFu) + ((p3 >> 8) & 0xFFu) + 2u) >> 2;
                uint32_t b = ((p0 & 0xFFu) + (p1 & 0xFFu) +
                              (p2 & 0xFFu) + (p3 & 0xFFu) + 2u) >> 2;
                drow[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }

        cpos::ui::free_bmp(&src);
        out->pixels = dst;
        out->width = tw;
        out->height = th;
        return true;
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

    void load_avatar_options() {
        g_avatar_count = 0;
        static constexpr const char* FALLBACKS[MAX_AVATARS] = {
            "orb.bmp", "lake.bmp", "aurora.bmp", "botanical.bmp", "cat.bmp", "compass.bmp"
        };
        auto* ents = static_cast<cpos::sys::DirEntry*>(
            cpos::sys::mmap(16 * sizeof(cpos::sys::DirEntry))
        );
        if (ents) {
            int64_t n = cpos::sys::readdir("1:/cpos/profile_img", ents, 16);
            for (int64_t i = 0; i < n && g_avatar_count < MAX_AVATARS; i++) {
                if (ents[i].type == cpos::sys::TYPE_DIR || !ends_with_bmp(ents[i].name)) continue;
                int p = 0;
                g_avatars[g_avatar_count].path[0] = '\0';
                append_str(g_avatars[g_avatar_count].path, p, sizeof(g_avatars[g_avatar_count].path), "1:/cpos/profile_img/");
                append_str(g_avatars[g_avatar_count].path, p, sizeof(g_avatars[g_avatar_count].path), ents[i].name);
                cpos::ui::load_bmp(g_avatars[g_avatar_count].path, &g_avatars[g_avatar_count].bmp);
                g_avatar_count++;
            }
            cpos::sys::munmap(ents, 16 * sizeof(cpos::sys::DirEntry));
        }
        if (g_avatar_count == 0) {
            for (int i = 0; i < MAX_AVATARS; i++) {
                int p = 0;
                g_avatars[i].path[0] = '\0';
                append_str(g_avatars[i].path, p, sizeof(g_avatars[i].path), "1:/cpos/profile_img/");
                append_str(g_avatars[i].path, p, sizeof(g_avatars[i].path), FALLBACKS[i]);
                cpos::ui::load_bmp(g_avatars[i].path, &g_avatars[i].bmp);
                g_avatar_count++;
            }
        }

        char cur_av[128] = {};
        cpos::ui::load_user_avatar(g_active_user, cur_av, sizeof(cur_av));
        g_selected_avatar = 0;
        for (int i = 0; i < g_avatar_count; i++) {
            if (cpos::gui::str_eq(g_avatars[i].path, cur_av)) {
                g_selected_avatar = i;
                break;
            }
        }
    }

    void load_wallpaper_options() {
        for (int i = 0; i < g_pic_count; i++) {
            cpos::ui::free_bmp(&g_pictures[i].thumb);
            g_pictures[i] = {};
        }
        g_pic_count = 0;

        static cpos::sys::DirEntry ents[16];
        int64_t n = cpos::sys::readdir("1:/cpos/wallpapers", ents, 16);

        char names[MAX_PICTURES][64] = {};
        int ncnt = 0;
        for (int64_t i = 0; i < n && ncnt < MAX_PICTURES; i++) {
            if (ents[i].type == cpos::sys::TYPE_DIR || !ends_with_bmp(ents[i].name)) continue;
            cpos::gui::str_copy(names[ncnt++], ents[i].name, 64);
        }

        // Sort wallpaper filenames alphabetically for consistent ordering
        for (int i = 0; i < ncnt; i++) {
            for (int j = i + 1; j < ncnt; j++) {
                if (str_cmp_ci(names[i], names[j]) > 0) {
                    char tmp[64];
                    cpos::gui::str_copy(tmp, names[i], 64);
                    cpos::gui::str_copy(names[i], names[j], 64);
                    cpos::gui::str_copy(names[j], tmp, 64);
                }
            }
        }

        for (int i = 0; i < ncnt; i++) {
            PictureOption& po = g_pictures[g_pic_count++];
            format_picture_label(names[i], po.label, sizeof(po.label));
            int p = 0;
            po.value[0] = '\0';
            append_str(po.value, p, sizeof(po.value), "1:/cpos/wallpapers/");
            append_str(po.value, p, sizeof(po.value), names[i]);
            po.fallback_top = (i == 0) ? 0x5B86ADu : 0x364152u;
            po.fallback_bot = (i == 0) ? 0x152230u : 0xD99652u;
            make_wallpaper_thumb(po.value, &po.thumb, 232, 84);
        }

        cpos::ui::load_wallpaper_config(g_wall_path, sizeof(g_wall_path));
        if (ends_with_bmp(g_wall_path) || starts_with(g_wall_path, "1:/cpos/wallpapers/")) {
            g_wall_tab = WallTab::Pictures;
        } else {
            g_wall_tab = WallTab::Gradients;
        }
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

    void apply_wallpaper(const char* path, bool accent_reactive = false) {
        cpos::gui::str_copy(g_wall_path, path, sizeof(g_wall_path));
        bool saved = cpos::ui::save_wallpaper_config(g_wall_path);
        broadcast_theme();
        if (!saved) {
            cpos::gui::str_copy(g_status, "Failed to write wallpaper.cfg.", sizeof(g_status));
        } else if (accent_reactive) {
            cpos::gui::str_copy(g_status, "Applied accent-adaptive gradient (changes with Accent Color).", sizeof(g_status));
        } else {
            cpos::gui::str_copy(g_status, "Updated desktop wallpaper.", sizeof(g_status));
        }
    }

    void hash_password(const char* pw, char* out_hex) {
        if (!pw || !pw[0]) {
            out_hex[0] = '\0';
            return;
        }
        uint32_t h = 2166136261u;
        for (int i = 0; pw[i]; i++) {
            h ^= static_cast<uint8_t>(pw[i]);
            h *= 16777619u;
        }
        static constexpr char HEX[] = "0123456789ABCDEF";
        for (int i = 7; i >= 0; i--) {
            out_hex[i] = HEX[h & 0xFu];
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
            if (hlen > 0) cpos::sys::write(static_cast<uint64_t>(fd), hash, static_cast<uint64_t>(hlen));
            cpos::sys::close(static_cast<uint64_t>(fd));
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
            cpos::sys::write(static_cast<uint64_t>(fd), def_hash, 8);
            cpos::sys::close(static_cast<uint64_t>(fd));
        }

        cpos::ui::save_user_avatar(g_newuser_buf, "1:/cpos/profile_img/orb.bmp");

        cpos::gui::str_copy(g_status, "Created user '", sizeof(g_status));
        int sp = cpos::gui::str_len(g_status);
        append_str(g_status, sp, sizeof(g_status), g_newuser_buf);
        append_str(g_status, sp, sizeof(g_status), "' (default pass: cpos).");
        g_newuser_buf[0] = '\0';
        g_focus = InputFocus::None;
    }

    void draw_pill_input(cpos::gui::Surface& s, cpos::TrueTypeFont* font, const cpos::ui::Palette& pal,
                         int32_t x, int32_t y, int32_t w, int32_t h,
                         const char* text, const char* placeholder, bool focused, bool masked = false) {
        bool dark = (pal.mode == cpos::ui::ThemeMode::Dark);
        uint32_t bg = dark ? 0x09111Cu : 0xE8F0F8u;
        uint32_t bdr = focused ? pal.accent_primary : (dark ? 0x324B68u : 0x9FB7D0u);
        cpos::ui::draw_aero_pill(s, x, y, w, h, bg, bg, bg, bdr, 235, 10);

        char disp[40] = {};
        int len = cpos::gui::str_len(text);
        int32_t ty = y + (h - 14) / 2;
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
            cpos::ui::draw_label(s, font, x + 12, ty, disp, pal.text_primary, 13.0f, 1);
        } else if (focused) {
            cpos::ui::draw_label(s, font, x + 12, ty, "_", pal.text_primary, 13.0f, 1);
        } else if (placeholder) {
            cpos::ui::draw_label(s, font, x + 12, ty, placeholder, pal.text_secondary, 13.0f, 1);
        }
    }

    void draw_grad_preview(cpos::gui::Surface& s, int32_t x, int32_t y, int32_t w, int32_t h,
                           uint32_t c_top, uint32_t c_bot) {
        cpos::ui::draw_aero_pill(s, x, y, w, h, c_top, cpos::ui::blend_rgb(c_top, c_bot, 128), c_bot, c_bot, 255, 6);
    }

    void render(cpos::gui::Window& win, cpos::TrueTypeFont* font) {
        auto& s = win.surface;
        const auto& pal = g_pal;
        bool dark = (pal.mode == cpos::ui::ThemeMode::Dark);
        s.clear(pal.win_bg);

        int32_t body_h = WIN_H - STATUS_H;

        // Left navigation rail with real ComputiOS Orb badge
        s.fill_rect(0, 0, SIDEBAR_W, body_h, pal.sidebar_bg);
        s.fill_rect(SIDEBAR_W, 0, 1, body_h, pal.border);

        cpos::ui::draw_c_orb(s, 30, 32, 15, false, 15, 255);
        cpos::ui::draw_label(s, font, 54, 15, "Settings", pal.text_primary, 16.5f, 2);
        cpos::ui::draw_label(s, font, 54, 36, "ComputiOS 0.5.0", pal.text_secondary, 11.5f, 1);
        s.fill_rect(14, 62, SIDEBAR_W - 28, 1, pal.border);

        const char* nav_labels[4] = {
            "Personalization",
            "User Accounts",
            "Storage & System",
            "Audio & Power"
        };
        for (int i = 0; i < 4; i++) {
            int32_t ny = 76 + i * 38;
            bool sel = (static_cast<int>(g_tab) == i);
            if (sel) {
                uint32_t bg = pal.row_selected;
                cpos::ui::draw_aero_pill(s, 10, ny, SIDEBAR_W - 20, 32,
                                         cpos::ui::blend_rgb(0xFFFFFFu, bg, 40), bg, bg,
                                         pal.accent_primary, 240, 8);
                s.fill_rect(12, ny + 7, 3, 18, pal.accent_hover);
            }
            cpos::ui::draw_label(s, font, 24, ny + 8, nav_labels[i],
                                 sel ? (dark ? 0xFFFFFFu : pal.text_primary) : pal.text_secondary,
                                 13.5f, 1);
        }

        int32_t cx = PANE_X;
        int32_t cw = PANE_W;

        if (g_tab == Tab::Personalization) {
            cpos::ui::draw_label(s, font, cx, 14, "Appearance & Theme", pal.text_primary, 18.0f, 2);
            cpos::ui::draw_label(s, font, cx, 37, "Customize glass surfaces, accent colors, and desktop background.",
                                 pal.text_secondary, 12.0f, 1);

            cpos::ui::draw_card(s, font, pal, cx, MODE_CARD_Y, cw, 86, "Glass Material");
            cpos::ui::draw_button(s, font, pal, cx + 14, MODE_BTN_Y, MODE_BTN_W, MODE_BTN_H, "Smoked Dark Glass",
                                  false, g_mode == cpos::ui::ThemeMode::Dark);
            cpos::ui::draw_button(s, font, pal, cx + 198, MODE_BTN_Y, MODE_BTN_W, MODE_BTN_H, "Frosted Light Glass",
                                  false, g_mode == cpos::ui::ThemeMode::Light);

            cpos::ui::draw_card(s, font, pal, cx, ACC_CARD_Y, cw, 132, "Accent Color");
            for (int i = 0; i < 8; i++) {
                int r = i / 4;
                int c = i % 4;
                int32_t sx = cx + 14 + c * (ACC_TILE_W + ACC_GAP);
                int32_t sy = ACC_GRID_Y + r * (ACC_TILE_H + 8);
                bool active = (g_accent == ACCENTS[i].id);

                uint32_t bg = active ? pal.row_selected : pal.win_bg;
                cpos::ui::draw_aero_pill(s, sx, sy, ACC_TILE_W, ACC_TILE_H,
                                         bg, bg, bg, active ? pal.accent_primary : pal.border, 235, 8);
                cpos::ui::draw_aero_pill(s, sx + 7, sy + 7, 22, 22,
                                         cpos::ui::blend_rgb(0xFFFFFFu, ACCENTS[i].hex, 120),
                                         ACCENTS[i].hex,
                                         cpos::ui::blend_rgb(0x000000u, ACCENTS[i].hex, 75),
                                         active ? 0xFFFFFFu : ACCENTS[i].hex, 255, 6);
                cpos::ui::draw_label(s, font, sx + 36, sy + 10, ACCENTS[i].name, pal.text_primary, 13.0f, 1);
            }

            cpos::ui::draw_card(s, font, pal, cx, WALL_CARD_Y, cw, WALL_CARD_H, "Desktop Wallpaper");

            cpos::ui::draw_button(s, font, pal, cx + 14,  WALL_TAB_Y, 112, 28, "Pictures",
                                  false, g_wall_tab == WallTab::Pictures);
            cpos::ui::draw_button(s, font, pal, cx + 134, WALL_TAB_Y, 112, 28, "Gradients",
                                  false, g_wall_tab == WallTab::Gradients);

            if (g_wall_tab == WallTab::Pictures) {
                const char* dir_note = "1:/cpos/wallpapers/";
                int32_t dnw = cpos::ui::measure_label(font, dir_note, 11.5f, 1);
                cpos::ui::draw_label(s, font, cx + cw - 14 - dnw, WALL_TAB_Y + 8,
                                     dir_note, pal.text_secondary, 11.5f, 1);

                if (g_pic_count == 0) {
                    cpos::ui::draw_label(s, font, cx + 16, WALL_GRID_Y + 24,
                                         "No .bmp wallpapers found in 1:/cpos/wallpapers/.",
                                         pal.text_secondary, 13.0f, 1);
                } else if (g_pic_count <= 2) {
                    int32_t gap = 12;
                    int32_t tile_w = (cw - 28 - gap) / 2;
                    int32_t tile_h = 120;
                    for (int i = 0; i < g_pic_count; i++) {
                        int32_t wx = cx + 14 + i * (tile_w + gap);
                        int32_t wy = WALL_GRID_Y;
                        bool active = cpos::gui::str_eq(g_wall_path, g_pictures[i].value);

                        uint32_t bg = active ? pal.row_selected : pal.win_bg;
                        cpos::ui::draw_aero_pill(s, wx, wy, tile_w, tile_h,
                                                 bg, bg, bg, active ? pal.accent_primary : pal.border, 235, 10);
                        if (g_pictures[i].thumb.valid()) {
                            cpos::ui::draw_bitmap_scaled(s, g_pictures[i].thumb,
                                                         wx + 6, wy + 6, tile_w - 12, 84, 7, 255);
                        } else {
                            draw_grad_preview(s, wx + 6, wy + 6, tile_w - 12, 84,
                                              g_pictures[i].fallback_top, g_pictures[i].fallback_bot);
                        }
                        int32_t lw = cpos::ui::measure_label(font, g_pictures[i].label, 13.0f, 1);
                        cpos::ui::draw_label(s, font, wx + (tile_w - lw) / 2, wy + 96,
                                             g_pictures[i].label, pal.text_primary, 13.0f, 1);
                    }
                } else {
                    int32_t gap = 10;
                    int32_t tile_w = (cw - 28 - gap * 2) / 3;
                    int32_t tile_h = 56;
                    for (int i = 0; i < g_pic_count; i++) {
                        int r = i / 3;
                        int c = i % 3;
                        int32_t wx = cx + 14 + c * (tile_w + gap);
                        int32_t wy = WALL_GRID_Y + r * (tile_h + 8);
                        bool active = cpos::gui::str_eq(g_wall_path, g_pictures[i].value);

                        uint32_t bg = active ? pal.row_selected : pal.win_bg;
                        cpos::ui::draw_aero_pill(s, wx, wy, tile_w, tile_h,
                                                 bg, bg, bg, active ? pal.accent_primary : pal.border, 235, 9);
                        if (g_pictures[i].thumb.valid()) {
                            cpos::ui::draw_bitmap_scaled(s, g_pictures[i].thumb,
                                                         wx + 6, wy + 6, tile_w - 12, 26, 6, 255);
                        } else {
                            draw_grad_preview(s, wx + 6, wy + 6, tile_w - 12, 26,
                                              g_pictures[i].fallback_top, g_pictures[i].fallback_bot);
                        }
                        int32_t lw = cpos::ui::measure_label(font, g_pictures[i].label, 12.0f, 1);
                        cpos::ui::draw_label(s, font, wx + (tile_w - lw) / 2, wy + 37,
                                             g_pictures[i].label, pal.text_primary, 12.0f, 1);
                    }
                }
            } else {
                // Legend indicating that Accent-badged gradients change with the theme accent color
                const char* note = "Accent badge follows theme";
                int32_t nw = cpos::ui::measure_label(font, note, 11.5f, 1);
                int32_t nx = cx + cw - 14 - nw;
                cpos::ui::draw_aero_pill(s, nx - 14, WALL_TAB_Y + 10, 8, 8,
                                         cpos::ui::blend_rgb(0xFFFFFFu, pal.accent_primary, 110),
                                         pal.accent_primary, pal.accent_primary, 0xFFFFFFu, 255, 4);
                cpos::ui::draw_label(s, font, nx, WALL_TAB_Y + 8, note, pal.text_secondary, 11.5f, 1);

                int32_t gap = 10;
                int32_t tile_w = (cw - 28 - gap * 2) / 3;
                int32_t tile_h = 56;

                for (int i = 0; i < GRAD_COUNT; i++) {
                    int r = i / 3;
                    int c = i % 3;
                    int32_t wx = cx + 14 + c * (tile_w + gap);
                    int32_t wy = WALL_GRID_Y + r * (tile_h + 8);
                    bool active = cpos::gui::str_eq(g_wall_path, GRAD_OPTS[i].value);

                    uint32_t bg = active ? pal.row_selected : pal.win_bg;
                    cpos::ui::draw_aero_pill(s, wx, wy, tile_w, tile_h,
                                             bg, bg, bg, active ? pal.accent_primary : pal.border, 235, 9);

                    uint32_t c_top = GRAD_OPTS[i].c_top;
                    uint32_t c_bot = GRAD_OPTS[i].c_bot;
                    if (GRAD_OPTS[i].uses_accent) {
                        if (dark) {
                            c_top = cpos::ui::blend_rgb(pal.accent_primary, 0x0B1420u, 118);
                            c_bot = cpos::ui::blend_rgb(pal.accent_primary, 0x060A10u, 42);
                        } else {
                            c_top = cpos::ui::blend_rgb(pal.accent_primary, 0xE8F1FAu, 70);
                            c_bot = cpos::ui::blend_rgb(pal.accent_primary, 0xB8D0E8u, 115);
                        }
                    }

                    draw_grad_preview(s, wx + 6, wy + 6, tile_w - 12, 26, c_top, c_bot);

                    if (GRAD_OPTS[i].uses_accent) {
                        const char* tag = "Accent";
                        int32_t tw = cpos::ui::measure_label(font, tag, 10.0f, 1);
                        int32_t bw = tw + 12;
                        int32_t bx = wx + tile_w - 10 - bw;
                        int32_t by = wy + 11;
                        uint32_t b_top = cpos::ui::blend_rgb(0xFFFFFFu, pal.accent_primary, 95);
                        uint32_t b_bot = cpos::ui::blend_rgb(0x000000u, pal.accent_primary, 65);
                        cpos::ui::draw_aero_pill(s, bx, by, bw, 16, b_top, pal.accent_primary, b_bot, 0xFFFFFFu, 235, 8);
                        cpos::ui::draw_shadow_label(s, font, bx + 6, by + 2, tag, 0xFFFFFFu, 10.0f, 1);
                    }

                    int32_t lw = cpos::ui::measure_label(font, GRAD_OPTS[i].label, 12.0f, 1);
                    cpos::ui::draw_label(s, font, wx + (tile_w - lw) / 2, wy + 37,
                                         GRAD_OPTS[i].label, pal.text_primary, 12.0f, 1);
                }
            }
        } else if (g_tab == Tab::Accounts) {
            cpos::ui::draw_label(s, font, cx, 14, "User Accounts", pal.text_primary, 18.0f, 2);
            cpos::ui::draw_label(s, font, cx, 37, "Manage profile picture, credentials, and local user accounts.",
                                 pal.text_secondary, 12.0f, 1);

            cpos::ui::draw_card(s, font, pal, cx, 60, cw, 152, "Current Session");
            const cpos::ui::Bitmap* cur_bmp = (g_avatar_count > 0) ? &g_avatars[g_selected_avatar].bmp : nullptr;
            cpos::ui::draw_profile_tile(s, cx + 16, 104, 64, 14, cur_bmp, false, false);

            cpos::ui::draw_label(s, font, cx + 96, 108, g_active_user[0] ? g_active_user : "User",
                                 pal.text_primary, 16.5f, 2);
            cpos::ui::draw_label(s, font, cx + 96, 132, g_home_dir, pal.text_secondary, 12.0f, 1);

            cpos::ui::draw_label(s, font, cx + 96, 173, "New Password:", pal.text_secondary, 12.5f, 1);
            draw_pill_input(s, font, pal, cx + 194, 166, 188, 30, g_pass_buf, "Leave blank to clear...",
                            g_focus == InputFocus::NewPassword, true);
            cpos::ui::draw_button(s, font, pal, cx + 390, 166, 122, 30, "Update Pass", false, false);

            cpos::ui::draw_card(s, font, pal, cx, 224, cw, 128, "Profile Picture (1:/cpos/profile_img)");
            int32_t tile_sz = 66;
            int32_t gap = 14;
            int32_t grid_w = MAX_AVATARS * tile_sz + (MAX_AVATARS - 1) * gap;
            int32_t gx = cx + (cw - grid_w) / 2;
            int32_t gy = 272;
            for (int i = 0; i < g_avatar_count; i++) {
                int32_t tx = gx + i * (tile_sz + gap);
                cpos::ui::draw_profile_tile(s, tx, gy, tile_sz, 14, &g_avatars[i].bmp,
                                            i == g_selected_avatar, false);
            }

            cpos::ui::draw_card(s, font, pal, cx, 364, cw, 134, "Create Local Account");
            cpos::ui::draw_label(s, font, cx + 16, 417, "Username:", pal.text_secondary, 13.0f, 1);
            draw_pill_input(s, font, pal, cx + 124, 410, 230, 30, g_newuser_buf, "e.g. guest",
                            g_focus == InputFocus::NewUsername, false);
            cpos::ui::draw_button(s, font, pal, cx + 364, 410, 148, 30, "Create User", false, true);
            cpos::ui::draw_label(s, font, cx + 16, 454, "Provisions 1:/users/<name> with default password 'cpos'.",
                                 pal.text_secondary, 12.0f, 1);
        } else if (g_tab == Tab::StorageSystem) {
            cpos::ui::draw_label(s, font, cx, 14, "Storage & System", pal.text_primary, 18.0f, 2);
            cpos::ui::draw_label(s, font, cx, 37, "Mounted numeric volumes and hardware specifications.",
                                 pal.text_secondary, 12.0f, 1);

            cpos::ui::draw_card(s, font, pal, cx, 60, cw, 224, "Mounted Volumes");
            int shown = 0;
            for (int v = 1; v <= 8 && shown < 4; v++) {
                char root[4] = { static_cast<char>('0' + v), ':', '/', '\0' };
                cpos::sys::FsStats st{};
                if (cpos::sys::statfs(root, &st) != 0 || st.total_blocks == 0) continue;

                uint64_t used_b = st.used_blocks * st.block_size;
                uint64_t free_b = st.free_blocks * st.block_size;
                uint64_t total_b = st.total_blocks * st.block_size;

                int32_t vy = 102 + shown * 43;
                char vtitle[36] = {};
                int vp = 0;
                append_str(vtitle, vp, sizeof(vtitle), (v == 1) ? "ComputiOS (" : "Data Volume (");
                append_str(vtitle, vp, sizeof(vtitle), root);
                append_str(vtitle, vp, sizeof(vtitle), ")");
                cpos::ui::draw_label(s, font, cx + 16, vy, vtitle, pal.text_primary, 13.0f, 1);

                char cap_line[72] = {};
                int cp = 0;
                format_bytes(free_b, cap_line, cp, sizeof(cap_line));
                append_str(cap_line, cp, sizeof(cap_line), " free / ");
                format_bytes(total_b, cap_line, cp, sizeof(cap_line));
                int32_t clw = cpos::ui::measure_label(font, cap_line, 12.0f, 1);
                cpos::ui::draw_label(s, font, cx + cw - clw - 16, vy + 1, cap_line, pal.text_secondary, 12.0f, 1);

                int32_t bx = cx + 16, by = vy + 20, bw = cw - 32, bh = 12;
                uint32_t trk = dark ? 0x09111Cu : 0xD8E3F0u;
                cpos::ui::draw_aero_pill(s, bx, by, bw, bh, trk, trk, trk, pal.border, 225, 6);
                int32_t fw = static_cast<int32_t>((used_b * static_cast<uint64_t>(bw - 2)) / total_b);
                if (fw < 6 && used_b > 0) fw = 6;
                if (fw > bw - 2) fw = bw - 2;
                uint32_t fc = (used_b * 10ULL >= total_b * 9ULL) ? pal.danger : pal.accent_primary;
                cpos::ui::draw_aero_pill(s, bx + 1, by + 1, fw, bh - 2,
                                         cpos::ui::blend_rgb(0xFFFFFFu, fc, 115), fc,
                                         cpos::ui::blend_rgb(0x000000u, fc, 60), fc, 250, 5);
                shown++;
            }
            if (shown == 0) {
                cpos::ui::draw_label(s, font, cx + 16, 110, "No volumes reported by statfs.",
                                     pal.text_secondary, 13.0f, 1);
            }

            cpos::ui::draw_card(s, font, pal, cx, 296, cw, 168, "Hardware Specifications");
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

            cpos::ui::draw_label(s, font, cx + 16, 340, "Processor:", pal.text_secondary, 13.0f, 1);
            cpos::ui::draw_label(s, font, cx + 118, 340, g_cpu_brand, pal.text_primary, 13.0f, 1);

            cpos::ui::draw_label(s, font, cx + 16, 368, "Installed RAM:", pal.text_secondary, 13.0f, 1);
            cpos::ui::draw_label(s, font, cx + 118, 368, ram_str, pal.text_primary, 13.0f, 1);

            cpos::ui::draw_label(s, font, cx + 16, 396, "Display Mode:", pal.text_secondary, 13.0f, 1);
            cpos::ui::draw_label(s, font, cx + 118, 396, disp_str, pal.text_primary, 13.0f, 1);

            cpos::ui::draw_button(s, font, pal, cx + cw - 144, 422, 128, 30, "About ComputiOS...", false, false);
        } else if (g_tab == Tab::PowerAudio) {
            cpos::ui::draw_label(s, font, cx, 14, "Audio & Power", pal.text_primary, 18.0f, 2);
            cpos::ui::draw_label(s, font, cx, 37, "Configure system audio output and machine power state.",
                                 pal.text_secondary, 12.0f, 1);

            cpos::ui::draw_card(s, font, pal, cx, 60, cw, 114, "System Audio");
            const char* st_lbl = g_audio_enabled ? "Audio Output Enabled" : "Audio Output Muted";
            uint32_t st_col = g_audio_enabled ? 0x10B981u : 0xF59E0Bu;
            cpos::ui::draw_aero_pill(s, cx + 16, 118, 10, 10, st_col, st_col, st_col, st_col, 255, 5);
            cpos::ui::draw_label(s, font, cx + 34, 115, st_lbl, pal.text_primary, 14.0f, 1);
            cpos::ui::draw_button(s, font, pal, cx + cw - 156, 112, 140, 32,
                                  g_audio_enabled ? "Mute Audio" : "Enable Audio",
                                  false, !g_audio_enabled);

            cpos::ui::draw_card(s, font, pal, cx, 188, cw, 132, "Machine Power Actions");
            cpos::ui::draw_label(s, font, cx + 16, 232,
                                 "Save open documents in Text Editor or Terminal before restarting.",
                                 pal.text_secondary, 12.5f, 1);
            cpos::ui::draw_button(s, font, pal, cx + 16, 266, 140, 34, "Restart System", false, false);

            cpos::ui::draw_aero_pill(s, cx + 168, 266, 140, 34, 0xF87171u, 0xDC2626u, 0x991B1Bu, 0xFECACAu, 245, 7);
            int32_t sdw = cpos::ui::measure_label(font, "Shut Down", 14.0f, 2);
            cpos::ui::draw_shadow_label(s, font, cx + 168 + (140 - sdw) / 2, 275, "Shut Down", 0xFFFFFFu, 14.0f, 2);
        }

        // Bottom status bar
        int32_t sy = WIN_H - STATUS_H;
        s.fill_rect(0, sy, WIN_W, STATUS_H, pal.bar_bg);
        s.fill_rect(0, sy, WIN_W, 1, pal.bar_border);
        cpos::ui::draw_label(s, font, 14, sy + 8, g_status, pal.text_secondary, 12.0f, 1);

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
    load_avatar_options();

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
            uint32_t code = static_cast<uint32_t>(msg.a0);
            bool pressed = (msg.a1 == 1);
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
            int32_t lx = static_cast<int32_t>(msg.a0);
            int32_t ly = static_cast<int32_t>(msg.a1);
            int32_t cx = PANE_X;
            int32_t cw = PANE_W;

            if (lx < SIDEBAR_W) {
                for (int i = 0; i < 4; i++) {
                    int32_t ny = 76 + i * 38;
                    if (hit(lx, ly, 10, ny, SIDEBAR_W - 20, 32)) {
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
                } else if (hit(lx, ly, cx + 198, MODE_BTN_Y, MODE_BTN_W, MODE_BTN_H)) {
                    apply_theme(cpos::ui::ThemeMode::Light, g_accent);
                } else if (hit(lx, ly, cx + 14, WALL_TAB_Y, 112, 28)) {
                    g_wall_tab = WallTab::Pictures;
                } else if (hit(lx, ly, cx + 134, WALL_TAB_Y, 112, 28)) {
                    g_wall_tab = WallTab::Gradients;
                } else {
                    bool handled = false;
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

                    if (!handled && ly >= WALL_GRID_Y) {
                        if (g_wall_tab == WallTab::Pictures) {
                            if (g_pic_count <= 2) {
                                int32_t gap = 12;
                                int32_t tile_w = (cw - 28 - gap) / 2;
                                int32_t tile_h = 120;
                                for (int i = 0; i < g_pic_count; i++) {
                                    int32_t wx = cx + 14 + i * (tile_w + gap);
                                    if (hit(lx, ly, wx, WALL_GRID_Y, tile_w, tile_h)) {
                                        apply_wallpaper(g_pictures[i].value, false);
                                        break;
                                    }
                                }
                            } else {
                                int32_t gap = 10;
                                int32_t tile_w = (cw - 28 - gap * 2) / 3;
                                int32_t tile_h = 56;
                                for (int i = 0; i < g_pic_count; i++) {
                                    int r = i / 3;
                                    int c = i % 3;
                                    int32_t wx = cx + 14 + c * (tile_w + gap);
                                    int32_t wy = WALL_GRID_Y + r * (tile_h + 8);
                                    if (hit(lx, ly, wx, wy, tile_w, tile_h)) {
                                        apply_wallpaper(g_pictures[i].value, false);
                                        break;
                                    }
                                }
                            }
                        } else {
                            int32_t gap = 10;
                            int32_t tile_w = (cw - 28 - gap * 2) / 3;
                            int32_t tile_h = 56;
                            for (int i = 0; i < GRAD_COUNT; i++) {
                                int r = i / 3;
                                int c = i % 3;
                                int32_t wx = cx + 14 + c * (tile_w + gap);
                                int32_t wy = WALL_GRID_Y + r * (tile_h + 8);
                                if (hit(lx, ly, wx, wy, tile_w, tile_h)) {
                                    apply_wallpaper(GRAD_OPTS[i].value, GRAD_OPTS[i].uses_accent);
                                    break;
                                }
                            }
                        }
                    }
                }
                render(win, font);
            } else if (g_tab == Tab::Accounts) {
                int32_t tile_sz = 66;
                int32_t gap = 14;
                int32_t grid_w = MAX_AVATARS * tile_sz + (MAX_AVATARS - 1) * gap;
                int32_t gx = cx + (cw - grid_w) / 2;
                int32_t gy = 272;
                bool picked_av = false;
                for (int i = 0; i < g_avatar_count; i++) {
                    if (hit(lx, ly, gx + i * (tile_sz + gap), gy, tile_sz, tile_sz)) {
                        g_selected_avatar = i;
                        cpos::ui::save_user_avatar(g_active_user, g_avatars[i].path);
                        int sp = 0;
                        g_status[0] = '\0';
                        append_str(g_status, sp, sizeof(g_status), "Updated profile picture: ");
                        append_str(g_status, sp, sizeof(g_status), g_avatars[i].path);
                        picked_av = true;
                        break;
                    }
                }

                if (!picked_av) {
                    if (hit(lx, ly, cx + 194, 166, 188, 30)) {
                        g_focus = InputFocus::NewPassword;
                    } else if (hit(lx, ly, cx + 390, 166, 122, 30)) {
                        save_password();
                    } else if (hit(lx, ly, cx + 124, 410, 230, 30)) {
                        g_focus = InputFocus::NewUsername;
                    } else if (hit(lx, ly, cx + 364, 410, 148, 30)) {
                        create_user_account();
                    } else {
                        g_focus = InputFocus::None;
                    }
                }
                render(win, font);
            } else if (g_tab == Tab::StorageSystem) {
                if (hit(lx, ly, cx + cw - 144, 422, 128, 30)) {
                    cpos::sys::spawn("1:/cpos/system/about.elf");
                }
            } else if (g_tab == Tab::PowerAudio) {
                if (hit(lx, ly, cx + cw - 156, 112, 140, 32)) {
                    g_audio_enabled = !g_audio_enabled;
                    save_audio_cfg();
                    cpos::gui::str_copy(g_status,
                                        g_audio_enabled ? "System audio enabled." : "System audio muted.",
                                        sizeof(g_status));
                    render(win, font);
                } else if (hit(lx, ly, cx + 16, 266, 140, 34)) {
                    cpos::sys::power(cpos::sys::POWER_RESTART);
                } else if (hit(lx, ly, cx + 168, 266, 140, 34)) {
                    cpos::sys::power(cpos::sys::POWER_SHUTDOWN);
                }
            }
        }
    }

    return 0;
}