#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr int MAX_AVATARS = 6;
    constexpr int WALL_COUNT = 3;

    struct AvatarChoice {
        char path[96];
        char name[32];
        cpos::ui::Bitmap bmp;
    };

    struct WallChoice {
        const char* id;
        const char* label;
        uint32_t c0;
        uint32_t c1;
    };

    static constexpr WallChoice WALL_CHOICES[WALL_COUNT] = {
        { "1:/cpos/wallpapers/lake.bmp", "Lake Sunset", 0x364152u, 0xF4BA6Au },
        { "preset:aurora", "Aurora Night", 0x061322u, 0x2CE6B8u },
        { "preset:sunset", "Alpine Dusk", 0x1C1838u, 0xE68A4Au },
    };

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    bool ends_with_bmp(const char* s) {
        int n = cpos::gui::str_len(s);
        if (n < 4) return false;
        char a = s[n - 3], b = s[n - 2], c = s[n - 1];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return s[n - 4] == '.' && a == 'b' && b == 'm' && c == 'p';
    }

    void present_all(uint32_t* lfb, const uint32_t* back, int32_t stride, int32_t h) {
        uint64_t n = (uint64_t)stride * (uint64_t)h;
        asm volatile("rep movsl" : "+D"(lfb), "+S"(back), "+c"(n) :: "memory");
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
            out_hex[i] = HEX[h & 0xFu];
            h >>= 4;
        }
        out_hex[8] = '\0';
    }

    void build_path(char* out, int max_len, const char* a, const char* b, const char* c = "") {
        int p = 0;
        for (int i = 0; a[i] && p < max_len - 1; i++) out[p++] = a[i];
        for (int i = 0; b[i] && p < max_len - 1; i++) out[p++] = b[i];
        for (int i = 0; c[i] && p < max_len - 1; i++) out[p++] = c[i];
        out[p] = '\0';
    }

    bool write_text_file(const char* path, const char* text) {
        int64_t fd = cpos::sys::open(path, cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd < 0) return false;
        int len = cpos::gui::str_len(text);
        if (len > 0) cpos::sys::write((uint64_t)fd, text, (uint64_t)len);
        cpos::sys::close((uint64_t)fd);
        return true;
    }

    bool is_valid_user_char(char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
               (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
    }

    bool create_user_profile(const char* user, const char* password, const char* avatar_path) {
        cpos::sys::mkdir("1:/users");

        char dir[128];
        build_path(dir, sizeof(dir), "1:/users/", user);
        if (cpos::sys::mkdir(dir) != 0) return false;

        static constexpr const char* SUBDIRS[] = {
            "/desktop", "/documents", "/downloads", "/images", "/videos", "/music"
        };
        for (const char* sub : SUBDIRS) {
            char sub_path[128];
            build_path(sub_path, sizeof(sub_path), "1:/users/", user, sub);
            cpos::sys::mkdir(sub_path);
        }

        char hash[16] = {};
        hash_password(password, hash);
        char pass_path[128];
        build_path(pass_path, sizeof(pass_path), "1:/users/", user, "/.pass");
        write_text_file(pass_path, hash);

        if (avatar_path && avatar_path[0]) {
            cpos::ui::save_user_avatar(user, avatar_path);
        }
        return true;
    }

    int count_existing_users() {
        auto* ents = static_cast<cpos::sys::DirEntry*>(
            cpos::sys::mmap(16 * sizeof(cpos::sys::DirEntry))
        );
        if (!ents) return 0;
        int count = 0;
        int64_t n = cpos::sys::readdir("1:/users", ents, 16);
        for (int64_t i = 0; i < n; i++) {
            if (ents[i].type == cpos::sys::TYPE_DIR && ents[i].name[0] != '.') count++;
        }
        cpos::sys::munmap(ents, 16 * sizeof(cpos::sys::DirEntry));
        return count;
    }

    void draw_glass_field(cpos::gui::Surface& cv, cpos::TrueTypeFont* font, bool light,
                          int32_t x, int32_t y, int32_t w, int32_t h,
                          const char* text, const char* placeholder,
                          bool focused, bool masked) {
        uint32_t bg = light ? 0xE2E8F0u : 0x060A12u;
        uint32_t bdr = focused ? 0x38BDF8u : (light ? 0x94A3B8u : 0x475569u);
        cpos::ui::draw_aero_pill(cv, x, y, w, h, bg, bg, bg, bdr, light ? 215 : 185, 10);

        char disp[36] = {};
        int len = cpos::gui::str_len(text);
        int32_t th = (font && font->valid()) ? font->line_height(14.5f) : 14;
        int32_t ty = y + (h - th) / 2;
        uint32_t fg = light ? 0x0F172Au : 0xF1F5F9u;
        uint32_t ph = light ? 0x64748Bu : 0x94A3B8u;

        if (len > 0) {
            if (masked) {
                int m = (len < 28) ? len : 28;
                for (int i = 0; i < m; i++) disp[i] = '*';
                disp[m] = '\0';
            } else {
                cpos::gui::str_copy(disp, text, sizeof(disp));
            }
            if (focused) {
                int dl = cpos::gui::str_len(disp);
                if (dl + 1 < (int)sizeof(disp)) { disp[dl] = '_'; disp[dl + 1] = '\0'; }
            }
            cpos::ui::draw_label(cv, font, x + 14, ty, disp, fg, 14.5f, 2);
        } else if (focused) {
            cpos::ui::draw_label(cv, font, x + 14, ty, "_", fg, 14.5f, 2);
        } else if (placeholder && placeholder[0]) {
            cpos::ui::draw_label(cv, font, x + 14, ty, placeholder, ph, 14.0f, 1);
        }
    }

    void play_welcome_transition(cpos::gui::Surface& cv, uint32_t* lfb,
                                 const uint32_t* clear_wall, const uint32_t* blur_wall,
                                 cpos::TrueTypeFont* font) {
        uint64_t start_ms = cpos::sys::uptime_ms();
        uint64_t last_frame = start_ms;

        // ~4.3s sequence: fade in -> hold -> text fades -> Orb glows -> fade to clear desktop wallpaper
        constexpr uint64_t TOTAL_MS = 4300;
        for (;;) {
            uint64_t now = cpos::sys::uptime_ms();
            uint64_t elapsed = now - start_ms;
            if (elapsed >= TOTAL_MS) break;

            // Keep ~30-50 FPS without burning CPU
            if (now - last_frame < 20) {
                cpos::sys::yield();
                continue;
            }
            last_frame = now;

            // Compute overlay opacity, text opacity, orb radius, and bloom glow
            uint8_t ov_alpha = 255;
            if (elapsed < 600) {
                ov_alpha = (uint8_t)((elapsed * 255ULL) / 600ULL);
            } else if (elapsed >= 3450) {
                uint64_t rem = (elapsed >= TOTAL_MS) ? 0 : (TOTAL_MS - elapsed);
                ov_alpha = (uint8_t)((rem * 255ULL) / (TOTAL_MS - 3450ULL));
            }

            uint8_t text_alpha = ov_alpha;
            if (elapsed >= 2150 && elapsed < 2750) {
                uint64_t rem = 2750ULL - elapsed;
                text_alpha = (uint8_t)((rem * 255ULL) / 600ULL);
            } else if (elapsed >= 2750) {
                text_alpha = 0;
            }

            uint8_t glow_boost = 0;
            int32_t orb_r = 66;
            if (elapsed < 650) {
                orb_r = 58 + (int32_t)((elapsed * 8ULL) / 650ULL);
            } else if (elapsed >= 2550 && elapsed < 3450) {
                uint64_t gt = elapsed - 2550ULL;
                glow_boost = (uint8_t)((gt * 255ULL) / 900ULL);
                orb_r = 66 + (int32_t)((gt * 8ULL) / 900ULL);
            } else if (elapsed >= 3450) {
                uint64_t ft = elapsed - 3450ULL;
                glow_boost = 255;
                orb_r = 74 + (int32_t)((ft * 6ULL) / 850ULL);
            }

            // Blend between clear wallpaper (destination) and blurred dark backdrop
            if (elapsed >= 3450) {
                cpos::ui::blit_wallpaper(cv, clear_wall);
                cpos::ui::fill_alpha(cv, 0, 0, cv.w, cv.h, 0x060D1Cu, (uint8_t)((ov_alpha * 195u) / 255u));
            } else {
                cpos::ui::blit_wallpaper(cv, blur_wall);
                cpos::ui::fill_alpha(cv, 0, 0, cv.w, cv.h, 0x060D1Cu, (uint8_t)((ov_alpha * 165u) / 255u));
            }

            int32_t ocx = cv.w / 2;
            int32_t ocy = cv.h / 2 - 22;
            cpos::ui::draw_c_orb(cv, ocx, ocy, orb_r, glow_boost > 60, glow_boost, ov_alpha);

            if (text_alpha > 4) {
                const char* msg = "Welcome to ComputiOS";
                int32_t tw = cpos::ui::measure_label(font, msg, 30.0f, 3);
                int32_t tx = (cv.w - tw) / 2;
                int32_t ty = ocy + 86;
                cpos::ui::draw_label_alpha(cv, font, tx, ty + 2, msg, 0x040812u, text_alpha, 30.0f, 3);
                cpos::ui::draw_label_alpha(cv, font, tx, ty, msg, 0xF8FAFCu, text_alpha, 30.0f, 3);
            }

            present_all(lfb, cv.pixels, cv.stride, cv.h);
        }

        // Final wallpaper frame before handing off to desktop
        cpos::ui::blit_wallpaper(cv, clear_wall);
        present_all(lfb, cv.pixels, cv.stride, cv.h);
    }
}

int main() {
    cpos::sys::FbInfo info{};
    if (cpos::sys::fb_info(&info) != 0) return 1;

    uint32_t* lfb = cpos::sys::fb_map();
    if (!lfb) return 1;

    int32_t stride = (info.pitch >= info.width * 4) ? (int32_t)(info.pitch / 4) : (int32_t)info.width;
    uint64_t fb_bytes = (uint64_t)stride * info.height * 4ULL;
    auto* back = static_cast<uint32_t*>(cpos::sys::mmap(fb_bytes));
    auto* clear_wall = static_cast<uint32_t*>(cpos::sys::mmap(fb_bytes));
    auto* blur_wall = static_cast<uint32_t*>(cpos::sys::mmap(fb_bytes));
    if (!back || !clear_wall || !blur_wall) return 1;

    cpos::ui::BlurBuffers blur{};
    cpos::ui::alloc_blur_buffers(blur, (int32_t)info.width, (int32_t)info.height);

    cpos::gui::Surface cv{ back, (int32_t)info.width, (int32_t)info.height, stride };
    cv.set_clip(0, 0, cv.w, cv.h);

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    bool has_existing_users = (count_existing_users() > 0);

    // Load up to 6 built-in profile images from 1:/cpos/profile_img/
    AvatarChoice avatars[MAX_AVATARS] = {};
    int avatar_count = 0;
    {
        static constexpr const char* DEFAULT_FILES[MAX_AVATARS] = {
            "orb.bmp", "lake.bmp", "aurora.bmp", "botanical.bmp", "cat.bmp", "compass.bmp"
        };
        auto* ents = static_cast<cpos::sys::DirEntry*>(
            cpos::sys::mmap(16 * sizeof(cpos::sys::DirEntry))
        );
        if (ents) {
            int64_t n = cpos::sys::readdir("1:/cpos/profile_img", ents, 16);
            for (int64_t i = 0; i < n && avatar_count < MAX_AVATARS; i++) {
                if (ents[i].type == cpos::sys::TYPE_DIR || !ends_with_bmp(ents[i].name)) continue;
                AvatarChoice& av = avatars[avatar_count];
                build_path(av.path, sizeof(av.path), "1:/cpos/profile_img/", ents[i].name);
                cpos::gui::str_copy(av.name, ents[i].name, sizeof(av.name));
                cpos::ui::load_bmp(av.path, &av.bmp);
                avatar_count++;
            }
            cpos::sys::munmap(ents, 16 * sizeof(cpos::sys::DirEntry));
        }
        if (avatar_count == 0) {
            for (int i = 0; i < MAX_AVATARS; i++) {
                build_path(avatars[i].path, sizeof(avatars[i].path), "1:/cpos/profile_img/", DEFAULT_FILES[i]);
                cpos::gui::str_copy(avatars[i].name, DEFAULT_FILES[i], sizeof(avatars[i].name));
                cpos::ui::load_bmp(avatars[i].path, &avatars[i].bmp);
                avatar_count++;
            }
        }
    }

    int selected_avatar = 0;
    int selected_wall = 0;
    cpos::ui::Bitmap wall_bmp{};

    auto rebuild_backdrop = [&]() {
        pal = cpos::ui::make_palette(mode, accent);
        cpos::ui::free_bmp(&wall_bmp);
        const char* wid = WALL_CHOICES[selected_wall].id;
        if (wid[0] && wid[1] == ':' && wid[2] == '/') {
            cpos::ui::load_bmp(wid, &wall_bmp);
        }
        cpos::ui::build_wallpaper(clear_wall, cv.w, cv.h, cv.stride, mode, pal, wid, wall_bmp);
        cpos::ui::build_blurred_wallpaper(blur_wall, clear_wall, cv.w, cv.h, cv.stride, blur, 58);
    };
    rebuild_backdrop();

    cpos::ui::CursorImage cursor{};
    cpos::ui::load_cursor_bmp("1:/cpos/system/cursors/arrow.bmp", &cursor);

    int step = 1; // 1 = Welcome, 2 = Account + Profile Picture, 3 = Personalize
    int focus_field = 0; // 0 = username, 1 = password
    char username[25] = "User";
    int user_len = 4;
    char password[25] = {};
    int pass_len = 0;
    char error_msg[64] = {};

    int32_t mx = cv.w / 2, my = cv.h / 2;
    bool prev_left = false;
    bool shift = false;
    bool dirty = true;

    const int32_t card_w = 540;
    const int32_t card_h = 440;
    const int32_t card_x = (cv.w - card_w) / 2;
    const int32_t card_y = (cv.h - card_h) / 2;

    auto finish_oobe = [&]() -> bool {
        error_msg[0] = '\0';
        if (user_len == 0) {
            cpos::gui::str_copy(error_msg, "Please enter a username.", sizeof(error_msg));
            step = 2;
            focus_field = 0;
            return false;
        }
        const char* av_path = (avatar_count > 0) ? avatars[selected_avatar].path : "1:/cpos/profile_img/orb.bmp";
        if (!create_user_profile(username, password, av_path)) {
            cpos::gui::str_copy(error_msg, "That username already exists.", sizeof(error_msg));
            step = 2;
            focus_field = 0;
            return false;
        }
        cpos::ui::save_appearance(mode, accent);
        cpos::ui::save_wallpaper_config(WALL_CHOICES[selected_wall].id);
        write_text_file("1:/cpos/system/session.txt", username);

        play_welcome_transition(cv, lfb, clear_wall, blur_wall, font);
        cpos::sys::spawn("1:/cpos/system/desktop.elf");
        return true;
    };

    for (;;) {
        cpos::sys::InputEvent ev{};
        while (cpos::sys::input_poll(&ev) > 0) {
            if (ev.type == cpos::sys::INPUT_KEY) {
                uint32_t code = ev.code;
                bool pressed = (ev.dx != 0);
                if (code == 0x2A || code == 0x36) { shift = pressed; continue; }
                if (!pressed) continue;

                dirty = true;
                if (step == 2 && code == 0x0F) {
                    focus_field = 1 - focus_field;
                    continue;
                }

                char ch = cpos::gui::scancode_to_ascii(code, shift);
                if (ch == '\n') {
                    if (step == 1) {
                        step = 2;
                        focus_field = 0;
                    } else if (step == 2) {
                        if (user_len == 0) {
                            cpos::gui::str_copy(error_msg, "Please enter a username.", sizeof(error_msg));
                        } else {
                            error_msg[0] = '\0';
                            step = 3;
                        }
                    } else if (step == 3) {
                        if (finish_oobe()) return 0;
                    }
                } else if (step == 2 && ch == '\b') {
                    if (focus_field == 0) {
                        if (user_len > 0) username[--user_len] = '\0';
                    } else {
                        if (pass_len > 0) password[--pass_len] = '\0';
                    }
                } else if (step == 2 && ch >= 32) {
                    if (focus_field == 0) {
                        if (user_len < 24 && is_valid_user_char(ch)) {
                            username[user_len++] = ch;
                            username[user_len] = '\0';
                            error_msg[0] = '\0';
                        }
                    } else if (pass_len < 24) {
                        password[pass_len++] = ch;
                        password[pass_len] = '\0';
                    }
                }
            } else if (ev.type == cpos::sys::INPUT_MOUSE) {
                mx += ev.dx;
                my += ev.dy;
                if (mx < 0) mx = 0;
                if (my < 0) my = 0;
                if (mx >= cv.w) mx = cv.w - 1;
                if (my >= cv.h) my = cv.h - 1;

                bool left = (ev.buttons & 1u) != 0;
                bool clicked = left && !prev_left;
                prev_left = left;
                dirty = true;

                if (clicked) {
                    if (step == 1) {
                        if (has_existing_users) {
                            int32_t bx0 = card_x + card_w / 2 - 146;
                            int32_t bx1 = card_x + card_w / 2 + 8;
                            if (hit(mx, my, bx0, card_y + 320, 138, 40)) {
                                cpos::sys::spawn("1:/cpos/system/login.elf");
                                return 0;
                            }
                            if (hit(mx, my, bx1, card_y + 320, 138, 40)) {
                                step = 2;
                                focus_field = 0;
                            }
                        } else {
                            if (hit(mx, my, card_x + (card_w - 168) / 2, card_y + 320, 168, 40)) {
                                step = 2;
                                focus_field = 0;
                            }
                        }
                    } else if (step == 2) {
                        if (hit(mx, my, card_x + 36, card_y + 170, card_w - 72, 36)) focus_field = 0;
                        else if (hit(mx, my, card_x + 36, card_y + 218, card_w - 72, 36)) focus_field = 1;

                        // 6-tile profile image picker
                        int32_t tile_sz = 66;
                        int32_t gap = 14;
                        int32_t grid_w = MAX_AVATARS * tile_sz + (MAX_AVATARS - 1) * gap;
                        int32_t gx = card_x + (card_w - grid_w) / 2;
                        int32_t gy = card_y + 290;
                        for (int i = 0; i < avatar_count; i++) {
                            int32_t tx = gx + i * (tile_sz + gap);
                            if (hit(mx, my, tx, gy, tile_sz, tile_sz)) {
                                selected_avatar = i;
                            }
                        }

                        int32_t back_x = card_x + card_w / 2 - 144;
                        int32_t next_x = card_x + card_w / 2 + 6;
                        if (hit(mx, my, back_x, card_y + 382, 134, 38)) {
                            step = 1;
                            error_msg[0] = '\0';
                        } else if (hit(mx, my, next_x, card_y + 382, 138, 38)) {
                            if (user_len == 0) {
                                cpos::gui::str_copy(error_msg, "Please enter a username.", sizeof(error_msg));
                            } else {
                                error_msg[0] = '\0';
                                step = 3;
                            }
                        }
                    } else if (step == 3) {
                        // Wallpaper cards (3 columns)
                        int32_t cw = 146, ch = 96, cgap = 15;
                        int32_t wx0 = card_x + (card_w - (3 * cw + 2 * cgap)) / 2;
                        int32_t wy = card_y + 186;
                        for (int i = 0; i < WALL_COUNT; i++) {
                            if (hit(mx, my, wx0 + i * (cw + cgap), wy, cw, ch)) {
                                if (selected_wall != i) {
                                    selected_wall = i;
                                    rebuild_backdrop();
                                }
                            }
                        }

                        // Glass material choices (Dark / Light)
                        int32_t tw = 224, th = 44, tgap = 20;
                        int32_t tx0 = card_x + (card_w - (2 * tw + tgap)) / 2;
                        int32_t ty = card_y + 302;
                        if (hit(mx, my, tx0, ty, tw, th) && mode != cpos::ui::ThemeMode::Dark) {
                            mode = cpos::ui::ThemeMode::Dark;
                            rebuild_backdrop();
                        } else if (hit(mx, my, tx0 + tw + tgap, ty, tw, th) && mode != cpos::ui::ThemeMode::Light) {
                            mode = cpos::ui::ThemeMode::Light;
                            rebuild_backdrop();
                        }

                        int32_t back_x = card_x + card_w / 2 - 156;
                        int32_t go_x = card_x + card_w / 2 - 6;
                        if (hit(mx, my, back_x, card_y + 378, 136, 40)) {
                            step = 2;
                        } else if (hit(mx, my, go_x, card_y + 378, 162, 40)) {
                            if (finish_oobe()) return 0;
                        }
                    }
                }
            }
        }

        if (!dirty) {
            cpos::sys::yield();
            continue;
        }
        dirty = false;

        cpos::ui::blit_wallpaper(cv, blur_wall);

        bool light = (mode == cpos::ui::ThemeMode::Light);
        uint32_t card_tint = light ? 0xEEF4FCu : 0x0C1320u;
        uint8_t card_a = light ? 195u : 198u;
        uint32_t fg = light ? 0x0F172Au : 0xF1F5F9u;
        uint32_t sub = light ? 0x475569u : 0xCBD5E1u;
        uint32_t muted = light ? 0x64748Bu : 0x94A3B8u;

        cpos::ui::draw_soft_shadow(cv, card_x, card_y, card_w, card_h, true, 20);
        cpos::ui::draw_aero_glass(cv, blur, card_x, card_y, card_w, card_h,
                                  card_tint, card_a, 20, true, true, false, true, true);

        // Top Orb + 3 Step Progress Bars
        cpos::ui::draw_c_orb(cv, card_x + card_w / 2, card_y + 52, 30, true, 30, 255);
        for (int s = 1; s <= 3; s++) {
            int32_t dx = card_x + card_w / 2 - 52 + (s - 1) * 38;
            int32_t dy = card_y + 98;
            if (s <= step) {
                cpos::ui::draw_aero_pill(cv, dx, dy, 28, 4, 0x7DD3FCu, 0x38BDF8u, 0x0284C7u, 0xBAE6FDu, 245, 2);
            } else {
                cpos::ui::fill_alpha(cv, dx, dy, 28, 4, light ? 0x0F172Au : 0xFFFFFFu, 42);
            }
        }

        auto draw_centered = [&](int32_t y, const char* txt, uint32_t col, float sz, int32_t fb) {
            int32_t w = cpos::ui::measure_label(font, txt, sz, fb);
            if (!light) cpos::ui::draw_shadow_label(cv, font, card_x + (card_w - w) / 2, y, txt, col, sz, fb);
            else cpos::ui::draw_label(cv, font, card_x + (card_w - w) / 2, y, txt, col, sz, fb);
        };

        auto draw_pill_btn = [&](int32_t bx, int32_t by, int32_t bw, int32_t bh,
                                 const char* lbl, bool primary) {
            bool hov = hit(mx, my, bx, by, bw, bh);
            if (primary) {
                cpos::ui::draw_aero_pill(cv, bx, by, bw, bh,
                                         hov ? 0x7DD3FCu : 0x38BDF8u,
                                         hov ? 0x0EA5E9u : 0x0284C7u,
                                         0x0369A1u, 0xBAE6FDu, 240, bh / 2);
            } else {
                uint32_t t = light ? (hov ? 0xFFFFFFu : 0xE2E8F0u) : (hov ? 0x334155u : 0x1E293Bu);
                uint32_t b = light ? 0xCBD5E1u : 0x0F172Au;
                cpos::ui::draw_aero_pill(cv, bx, by, bw, bh, t, t, b, light ? 0x94A3B8u : 0x64748Bu, 200, bh / 2);
            }
            int32_t lw = cpos::ui::measure_label(font, lbl, 14.0f, 2);
            int32_t lh = (font && font->valid()) ? font->line_height(14.0f) : 14;
            uint32_t lcol = primary ? 0xFFFFFFu : fg;
            if (primary || !light) {
                cpos::ui::draw_shadow_label(cv, font, bx + (bw - lw) / 2, by + (bh - lh) / 2, lbl, lcol, 14.0f, 2);
            } else {
                cpos::ui::draw_label(cv, font, bx + (bw - lw) / 2, by + (bh - lh) / 2, lbl, lcol, 14.0f, 2);
            }
        };

        if (step == 1) {
            draw_centered(card_y + 128, "Welcome to ComputiOS!", fg, 22.0f, 2);
            draw_centered(card_y + 174, "Thank you for installing ComputiOS.", sub, 14.5f, 1);
            draw_centered(card_y + 198, "Let's create your user account and personalize", sub, 14.5f, 1);
            draw_centered(card_y + 220, "your desktop before you get started.", sub, 14.5f, 1);

            if (has_existing_users) {
                draw_pill_btn(card_x + card_w / 2 - 146, card_y + 320, 138, 40, "Cancel", false);
                draw_pill_btn(card_x + card_w / 2 + 8, card_y + 320, 138, 40, "Get Started", true);
            } else {
                draw_pill_btn(card_x + (card_w - 168) / 2, card_y + 320, 168, 40, "Get Started", true);
            }
        } else if (step == 2) {
            draw_centered(card_y + 114, "Create Your Account", fg, 21.0f, 2);
            draw_centered(card_y + 144, "Choose your username, optional password, and profile picture.", sub, 13.0f, 1);

            draw_glass_field(cv, font, light, card_x + 36, card_y + 170, card_w - 72, 36,
                             username, "Username", focus_field == 0, false);
            draw_glass_field(cv, font, light, card_x + 36, card_y + 218, card_w - 72, 36,
                             password, "Password (optional)", focus_field == 1, true);

            cpos::ui::draw_label(cv, font, card_x + 38, card_y + 266, "Profile Picture", muted, 12.0f, 1);
            if (avatar_count > 0) {
                const char* cur_p = avatars[selected_avatar].path;
                int32_t pw = cpos::ui::measure_label(font, cur_p, 11.5f, 1);
                cpos::ui::draw_label(cv, font, card_x + card_w - 38 - pw, card_y + 266, cur_p, muted, 11.5f, 1);
            }

            int32_t tile_sz = 66;
            int32_t gap = 14;
            int32_t grid_w = MAX_AVATARS * tile_sz + (MAX_AVATARS - 1) * gap;
            int32_t gx = card_x + (card_w - grid_w) / 2;
            int32_t gy = card_y + 290;
            for (int i = 0; i < avatar_count; i++) {
                int32_t tx = gx + i * (tile_sz + gap);
                bool sel = (i == selected_avatar);
                bool hov = hit(mx, my, tx, gy, tile_sz, tile_sz);
                cpos::ui::draw_profile_tile(cv, tx, gy, tile_sz, 14, &avatars[i].bmp, sel, hov);
            }

            if (error_msg[0]) {
                draw_centered(card_y + 361, error_msg, 0xF87171u, 12.5f, 1);
            }

            draw_pill_btn(card_x + card_w / 2 - 144, card_y + 382, 134, 38, "Back", false);
            draw_pill_btn(card_x + card_w / 2 + 6, card_y + 382, 138, 38, "Continue", true);
        } else if (step == 3) {
            draw_centered(card_y + 114, "Personalize Your Desktop", fg, 21.0f, 2);
            draw_centered(card_y + 144, "Pick a wallpaper and glass material. Changes preview live.", sub, 13.0f, 1);

            int32_t cw = 146, ch = 96, cgap = 15;
            int32_t wx0 = card_x + (card_w - (3 * cw + 2 * cgap)) / 2;
            int32_t wy = card_y + 186;
            for (int i = 0; i < WALL_COUNT; i++) {
                int32_t cx = wx0 + i * (cw + cgap);
                bool sel = (i == selected_wall);
                bool hov = hit(mx, my, cx, wy, cw, ch);
                uint32_t bdr = sel ? 0x38BDF8u : (hov ? 0xBAE6FDu : (light ? 0x94A3B8u : 0x334155u));
                uint32_t cbg = light ? 0xF8FAFCu : 0x111A2Au;
                cpos::ui::draw_aero_pill(cv, cx, wy, cw, ch, cbg, cbg, cbg, bdr, 215, 11);
                cpos::ui::draw_aero_pill(cv, cx + 4, wy + 4, cw - 8, 62,
                                         WALL_CHOICES[i].c0, WALL_CHOICES[i].c0, WALL_CHOICES[i].c1,
                                         WALL_CHOICES[i].c1, 255, 8);
                int32_t lw = cpos::ui::measure_label(font, WALL_CHOICES[i].label, 12.5f, 1);
                cpos::ui::draw_label(cv, font, cx + (cw - lw) / 2, wy + 73, WALL_CHOICES[i].label, fg, 12.5f, 1);
            }

            int32_t tw = 224, th = 44, tgap = 20;
            int32_t tx0 = card_x + (card_w - (2 * tw + tgap)) / 2;
            int32_t ty = card_y + 302;
            for (int i = 0; i < 2; i++) {
                bool is_dark = (i == 0);
                bool sel = (is_dark && mode == cpos::ui::ThemeMode::Dark) ||
                           (!is_dark && mode == cpos::ui::ThemeMode::Light);
                int32_t bx = tx0 + i * (tw + tgap);
                bool hov = hit(mx, my, bx, ty, tw, th);
                uint32_t bg = sel ? 0x0EA5E9u : (light ? 0xE2E8F0u : 0x162235u);
                uint32_t bdr = sel ? 0x7DD3FCu : (hov ? 0x38BDF8u : (light ? 0x94A3B8u : 0x334155u));
                cpos::ui::draw_aero_pill(cv, bx, ty, tw, th, bg, bg, bg, bdr, sel ? 185 : 175, 11);
                const char* lbl = is_dark ? "Smoked Dark Glass" : "Frosted Light Glass";
                int32_t lw = cpos::ui::measure_label(font, lbl, 13.5f, 1);
                int32_t lh = (font && font->valid()) ? font->line_height(13.5f) : 14;
                cpos::ui::draw_label(cv, font, bx + (tw - lw) / 2, ty + (th - lh) / 2,
                                     lbl, sel ? 0xFFFFFFu : fg, 13.5f, 1);
            }

            draw_pill_btn(card_x + card_w / 2 - 156, card_y + 378, 136, 40, "Back", false);
            draw_pill_btn(card_x + card_w / 2 - 6, card_y + 378, 162, 40, "Start ComputiOS", true);
        }

        cpos::ui::draw_cursor_image(cv, cursor, mx, my);
        present_all(lfb, back, cv.stride, cv.h);
    }
}