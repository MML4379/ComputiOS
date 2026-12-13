#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr int32_t TOP_BAR_H = 32;
    constexpr int MAX_USERS = 8;

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    void draw_wallpaper(cpos::gui::Surface& cv, const cpos::ui::Palette& pal) {
        int32_t full_y0 = TOP_BAR_H;
        int32_t full_y1 = cv.h;
        int32_t span = (full_y1 - full_y0 > 1) ? (full_y1 - full_y0) : 1;

        for (int32_t y = full_y0; y < full_y1; y++) {
            uint8_t t = (uint8_t)(((y - full_y0) * 255) / span);
            uint32_t col = cpos::ui::blend_rgb(pal.wall_bot, pal.wall_top, t);
            uint32_t* row = cv.pixels + (uint64_t)y * cv.stride;
            for (int32_t x = 0; x < cv.w; x++) {
                row[x] = col;
            }
        }
    }

    void draw_textbox(cpos::gui::Surface& cv, cpos::TrueTypeFont* font,
                      const cpos::ui::Palette& pal, int32_t x, int32_t y,
                      int32_t w, int32_t h, const char* text,
                      const char* placeholder, bool focused, bool masked) {
        cv.fill_rect(x, y, w, h, pal.win_bg);
        cv.draw_rect(x, y, w, h, focused ? pal.accent_primary : pal.border);

        char disp[32] = {};
        int len = cpos::gui::str_len(text);
        int32_t th = (font && font->valid()) ? font->line_height(14.0f) : 14;
        int32_t ty = y + (h - th) / 2;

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
                if (dl + 1 < (int)sizeof(disp)) {
                    disp[dl] = '_';
                    disp[dl + 1] = '\0';
                }
            }
            cpos::ui::draw_label(cv, font, x + 10, ty, disp, pal.text_primary, 14.0f, 2);
        } else if (focused) {
            cpos::ui::draw_label(cv, font, x + 10, ty, "_", pal.text_primary, 14.0f, 2);
        } else if (placeholder && placeholder[0]) {
            cpos::ui::draw_label(cv, font, x + 10, ty, placeholder, pal.text_secondary, 14.0f, 1);
        }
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
            out_hex[i] = HEX[h & 0xF];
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
        int64_t fd = cpos::sys::open(
            path, cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC
        );
        if (fd < 0) return false;
        int len = cpos::gui::str_len(text);
        if (len > 0) cpos::sys::write(fd, text, (uint64_t)len);
        cpos::sys::close(fd);
        return true;
    }

    void read_user_pass_hash(const char* user, char* out, int max_len) {
        out[0] = '\0';
        char path[128];
        build_path(path, sizeof(path), "1:/users/", user, "/.pass");
        int64_t fd = cpos::sys::open(path, cpos::sys::O_READ);
        if (fd < 0) return;
        int64_t n = cpos::sys::read(fd, out, (uint64_t)(max_len - 1));
        cpos::sys::close(fd);
        if (n > 0) out[n] = '\0';
        else out[0] = '\0';
    }

    bool create_user_profile(const char* user, const char* password) {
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
        return true;
    }

    bool start_session(const char* user) {
        if (!write_text_file("1:/cpos/system/session.txt", user)) return false;
        return cpos::sys::spawn("1:/cpos/system/desktop.elf") > 0;
    }

    bool is_valid_user_char(char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
               (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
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
    if (!back) return 1;

    cpos::gui::Surface cv{ back, (int32_t)info.width, (int32_t)info.height, stride };
    cv.set_clip(0, 0, cv.w, cv.h);

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    char users[MAX_USERS][32] = {};
    int user_count = 0;

    auto scan_users = [&]() {
        user_count = 0;
        auto* ents = static_cast<cpos::sys::DirEntry*>(
            cpos::sys::mmap(16 * sizeof(cpos::sys::DirEntry))
        );
        if (!ents) return;
        int64_t n = cpos::sys::readdir("1:/users", ents, 16);
        for (int64_t i = 0; i < n && user_count < MAX_USERS; i++) {
            if (ents[i].type == cpos::sys::TYPE_DIR && ents[i].name[0] != '.') {
                cpos::gui::str_copy(users[user_count++], ents[i].name, 32);
            }
        }
        cpos::sys::munmap(ents, 16 * sizeof(cpos::sys::DirEntry));
    };

    scan_users();

    bool setup_mode = (user_count == 0);
    int selected_user = 0;
    int focus_field = 0;

    char username[25] = {};
    int user_len = 0;
    char password[25] = {};
    int pass_len = 0;
    char error_msg[64] = {};

    char expected_hash[16] = {};
    if (!setup_mode && user_count > 0) {
        read_user_pass_hash(users[selected_user], expected_hash, sizeof(expected_hash));
        focus_field = 1;
    }

    int32_t mx = cv.w / 2, my = cv.h / 2;
    bool prev_left = false;
    bool shift = false;
    bool dirty = true;

    const int32_t card_w = 500;
    const int32_t card_h = 360;
    const int32_t card_x = (cv.w - card_w) / 2;
    const int32_t card_y = (cv.h - card_h) / 2;

    auto submit = [&]() -> bool {
        error_msg[0] = '\0';
        if (setup_mode) {
            if (user_len == 0) {
                cpos::gui::str_copy(error_msg, "Please enter a username.", sizeof(error_msg));
                return false;
            }
            if (!create_user_profile(username, password)) {
                cpos::gui::str_copy(error_msg, "Profile already exists or disk error.", sizeof(error_msg));
                return false;
            }
            return start_session(username);
        } else {
            if (expected_hash[0] != '\0') {
                char entered_hash[16] = {};
                hash_password(password, entered_hash);
                if (!cpos::gui::str_eq(entered_hash, expected_hash)) {
                    cpos::gui::str_copy(error_msg, "Incorrect password.", sizeof(error_msg));
                    pass_len = 0;
                    password[0] = '\0';
                    return false;
                }
            }
            return start_session(users[selected_user]);
        }
    };

    cpos::ui::CursorImage cursor{};
    cpos::ui::load_cursor_bmp("1:/cpos/system/cursors/arrow.bmp", &cursor);

    for (;;) {
        cpos::sys::InputEvent ev{};
        while (cpos::sys::input_poll(&ev) > 0) {
            if (ev.type == cpos::sys::INPUT_KEY) {
                uint32_t code = ev.code;
                bool pressed = (ev.dx != 0);
                if (code == 0x2A || code == 0x36) { shift = pressed; continue; }
                if (!pressed) continue;

                dirty = true;
                if (code == 0x0F && setup_mode) {
                    focus_field = 1 - focus_field;
                    continue;
                }

                char ch = cpos::gui::scancode_to_ascii(code, shift);
                if (ch == '\n') {
                    if (submit()) return 0;
                } else if (ch == '\b') {
                    if (setup_mode && focus_field == 0) {
                        if (user_len > 0) username[--user_len] = '\0';
                    } else {
                        if (pass_len > 0) password[--pass_len] = '\0';
                    }
                } else if (ch >= 32) {
                    if (setup_mode && focus_field == 0) {
                        if (user_len < 24 && is_valid_user_char(ch)) {
                            username[user_len++] = ch;
                            username[user_len] = '\0';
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
                    if (hit(mx, my, 16, cv.h - 46, 130, 32)) cpos::sys::power(cpos::sys::POWER_SHUTDOWN);
                    if (hit(mx, my, 158, cv.h - 46, 110, 32)) cpos::sys::power(cpos::sys::POWER_RESTART);

                    if (setup_mode) {
                        if (hit(mx, my, card_x + 30, card_y + 106, card_w - 60, 34)) focus_field = 0;
                        else if (hit(mx, my, card_x + 30, card_y + 186, card_w - 60, 34)) focus_field = 1;
                        else if (hit(mx, my, card_x + 30, card_y + 270, 210, 40)) {
                            if (submit()) return 0;
                        } else if (user_count > 0 && hit(mx, my, card_x + 256, card_y + 270, 120, 40)) {
                            setup_mode = false;
                            error_msg[0] = '\0';
                            pass_len = 0;
                            password[0] = '\0';
                            read_user_pass_hash(users[selected_user], expected_hash, sizeof(expected_hash));
                        }
                    } else {
                        for (int i = 0; i < user_count; i++) {
                            int32_t ux = card_x + 30 + (i % 3) * 150;
                            int32_t uy = card_y + 64 + (i / 3) * 44;
                            if (hit(mx, my, ux, uy, 140, 36)) {
                                selected_user = i;
                                pass_len = 0;
                                password[0] = '\0';
                                error_msg[0] = '\0';
                                read_user_pass_hash(users[selected_user], expected_hash, sizeof(expected_hash));
                            }
                        }
                        if (hit(mx, my, card_x + 30, card_y + 270, 160, 40)) {
                            if (submit()) return 0;
                        } else if (hit(mx, my, card_x + 206, card_y + 270, 180, 40)) {
                            setup_mode = true;
                            focus_field = 0;
                            user_len = 0;
                            username[0] = '\0';
                            pass_len = 0;
                            password[0] = '\0';
                            error_msg[0] = '\0';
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

        draw_wallpaper(cv, pal);

        cv.fill_rect(0, 0, cv.w, TOP_BAR_H, pal.bar_bg);
        cv.fill_rect(0, TOP_BAR_H - 1, cv.w, 1, pal.bar_border);
        cpos::ui::draw_label(cv, font, 14, 8, "ComputiOS", pal.text_primary, 15.0f, 2);

        cpos::ui::fill_alpha(cv, card_x + 6, card_y + 7, card_w, card_h, 0x000000, 110);
        cv.fill_rect(card_x, card_y, card_w, card_h, pal.card_bg);
        cv.fill_rect(card_x, card_y, card_w, 42, pal.accent_primary);
        cv.draw_rect(card_x, card_y, card_w, card_h, pal.border);

        if (setup_mode) {
            cpos::ui::draw_label(cv, font, card_x + 18, card_y + 12,
                                 user_count == 0 ? "First-Boot Setup" : "Create New Profile",
                                 pal.accent_text, 16.0f, 2);

            cpos::ui::draw_label(cv, font, card_x + 30, card_y + 56,
                                 "Create a user profile to get started.",
                                 pal.text_secondary, 13.0f, 1);

            cpos::ui::draw_label(cv, font, card_x + 30, card_y + 84,
                                 "Username:", pal.text_primary, 14.0f, 2);
            draw_textbox(cv, font, pal, card_x + 30, card_y + 106, card_w - 60, 34,
                         username, "Enter username...", focus_field == 0, false);

            cpos::ui::draw_label(cv, font, card_x + 30, card_y + 162,
                                 "Password (optional):", pal.text_primary, 14.0f, 2);
            draw_textbox(cv, font, pal, card_x + 30, card_y + 186, card_w - 60, 34,
                         password, "Leave blank for no password", focus_field == 1, true);

            cpos::ui::draw_button(cv, font, pal, card_x + 30, card_y + 270, 210, 40,
                                  "Create Profile",
                                  hit(mx, my, card_x + 30, card_y + 270, 210, 40), true);

            if (user_count > 0) {
                cpos::ui::draw_button(cv, font, pal, card_x + 256, card_y + 270, 120, 40,
                                      "Back",
                                      hit(mx, my, card_x + 256, card_y + 270, 120, 40), false);
            }
        } else {
            cpos::ui::draw_label(cv, font, card_x + 18, card_y + 12,
                                 "ComputiOS Login", pal.accent_text, 16.0f, 2);

            for (int i = 0; i < user_count; i++) {
                int32_t ux = card_x + 30 + (i % 3) * 150;
                int32_t uy = card_y + 64 + (i / 3) * 44;
                bool sel = (i == selected_user);
                bool hov = hit(mx, my, ux, uy, 140, 36);
                cpos::ui::draw_button(cv, font, pal, ux, uy, 140, 36, users[i], hov, sel);
            }

            if (expected_hash[0] != '\0') {
                cpos::ui::draw_label(cv, font, card_x + 30, card_y + 166,
                                     "Password:", pal.text_primary, 14.0f, 2);
                draw_textbox(cv, font, pal, card_x + 30, card_y + 190, card_w - 60, 34,
                             password, "Enter password...", true, true);
            } else {
                cpos::ui::draw_label(cv, font, card_x + 30, card_y + 194,
                                     "No password set - click Log In or press Enter.",
                                     pal.text_secondary, 13.0f, 1);
            }

            cpos::ui::draw_button(cv, font, pal, card_x + 30, card_y + 270, 160, 40,
                                  "Log In",
                                  hit(mx, my, card_x + 30, card_y + 270, 160, 40), true);

            cpos::ui::draw_button(cv, font, pal, card_x + 206, card_y + 270, 180, 40,
                                  "+ New User",
                                  hit(mx, my, card_x + 206, card_y + 270, 180, 40), false);
        }

        if (error_msg[0]) {
            cpos::ui::draw_label(cv, font, card_x + 30, card_y + 236,
                                 error_msg, pal.danger, 13.0f, 1);
        }

        cpos::ui::draw_button(cv, font, pal, 16, cv.h - 46, 130, 32,
                              "Shut Down", hit(mx, my, 16, cv.h - 46, 130, 32), false);
        cpos::ui::draw_button(cv, font, pal, 158, cv.h - 46, 110, 32,
                              "Restart", hit(mx, my, 158, cv.h - 46, 110, 32), false);

        cpos::ui::draw_cursor_image(cv, cursor, mx, my);
        present_all(lfb, back, cv.stride, cv.h);
    }
}