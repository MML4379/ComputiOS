#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr int MAX_USERS = 8;

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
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
        if (len > 0) cpos::sys::write(static_cast<uint64_t>(fd), text, static_cast<uint64_t>(len));
        cpos::sys::close(static_cast<uint64_t>(fd));
        return true;
    }

    void read_user_pass_hash(const char* user, char* out, int max_len) {
        out[0] = '\0';
        char path[128];
        build_path(path, sizeof(path), "1:/users/", user, "/.pass");
        int64_t fd = cpos::sys::open(path, cpos::sys::O_READ);
        if (fd < 0) return;
        int64_t n = cpos::sys::read(static_cast<uint64_t>(fd), out, static_cast<uint64_t>(max_len - 1));
        cpos::sys::close(static_cast<uint64_t>(fd));
        if (n > 0) out[n] = '\0';
        else out[0] = '\0';
    }

    bool start_session(const char* user) {
        if (!write_text_file("1:/cpos/system/session.txt", user)) return false;
        return cpos::sys::spawn("1:/cpos/system/desktop.elf") > 0;
    }
}

int main() {
    // Check if any users exist; if not, hand off immediately to OOBE
    char users[MAX_USERS][32] = {};
    int user_count = 0;
    {
        auto* ents = static_cast<cpos::sys::DirEntry*>(
            cpos::sys::mmap(16 * sizeof(cpos::sys::DirEntry))
        );
        if (ents) {
            int64_t n = cpos::sys::readdir("1:/users", ents, 16);
            for (int64_t i = 0; i < n && user_count < MAX_USERS; i++) {
                if (ents[i].type == cpos::sys::TYPE_DIR && ents[i].name[0] != '.') {
                    cpos::gui::str_copy(users[user_count++], ents[i].name, 32);
                }
            }
            cpos::sys::munmap(ents, 16 * sizeof(cpos::sys::DirEntry));
        }
    }

    if (user_count == 0) {
        if (cpos::sys::spawn("1:/cpos/system/oobe.elf") > 0) return 0;
    }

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

    cpos::ui::Bitmap wall_bmp{};
    char wall_path[128] = {};
    cpos::ui::load_wallpaper_config(wall_path, sizeof(wall_path));
    if (wall_path[0] && wall_path[1] == ':' && wall_path[2] == '/') {
        cpos::ui::load_bmp(wall_path, &wall_bmp);
    }
    cpos::ui::build_wallpaper(clear_wall, cv.w, cv.h, cv.stride, mode, pal, wall_path, wall_bmp);
    cpos::ui::build_blurred_wallpaper(blur_wall, clear_wall, cv.w, cv.h, cv.stride, blur, 72);

    int32_t tz_minutes = -300;
    bool use_24h = false;
    cpos::ui::load_time_config(&tz_minutes, &use_24h);

    // Pre-select the last active user if available
    int selected_user = 0;
    {
        char last_user[32] = {};
        cpos::gui::get_active_user(last_user, sizeof(last_user));
        if (last_user[0]) {
            for (int i = 0; i < user_count; i++) {
                if (cpos::gui::str_eq(users[i], last_user)) {
                    selected_user = i;
                    break;
                }
            }
        }
    }

    char expected_hash[16] = {};
    char password[25] = {};
    int pass_len = 0;
    char error_msg[64] = {};
    cpos::ui::Bitmap user_avatar{};

    auto load_selected_user = [&]() {
        pass_len = 0;
        password[0] = '\0';
        error_msg[0] = '\0';
        cpos::ui::free_bmp(&user_avatar);
        if (user_count > 0) {
            read_user_pass_hash(users[selected_user], expected_hash, sizeof(expected_hash));
            char av_path[128] = {};
            cpos::ui::load_user_avatar(users[selected_user], av_path, sizeof(av_path));
            cpos::ui::load_bmp(av_path, &user_avatar);
        }
    };
    load_selected_user();

    auto try_login = [&]() -> bool {
        if (user_count == 0) return false;
        if (expected_hash[0] != '\0') {
            char entered[16] = {};
            hash_password(password, entered);
            if (!cpos::gui::str_eq(entered, expected_hash)) {
                cpos::gui::str_copy(error_msg, "Incorrect password. Try again.", sizeof(error_msg));
                pass_len = 0;
                password[0] = '\0';
                return false;
            }
        }
        return start_session(users[selected_user]);
    };

    cpos::ui::CursorImage cursor{};
    cpos::ui::load_cursor_bmp("1:/cpos/system/cursors/arrow.bmp", &cursor);

    cpos::sys::RtcTime rtc{};
    cpos::sys::get_time(&rtc);
    uint8_t last_minute = rtc.minute;
    uint64_t last_tick = cpos::sys::uptime_ms();

    // Start on the Lock Curtain screen (time, date, "Click anywhere to sign in")
    bool lock_screen = true;

    int32_t mx = cv.w / 2, my = cv.h / 2;
    bool prev_left = false;
    bool shift = false;
    bool dirty = true;

    // Sign-in screen vertical layout anchors
    constexpr int32_t AV_SZ = 104;
    constexpr int32_t PILL_W = 304;
    constexpr int32_t PILL_H = 44;

    for (;;) {
        cpos::sys::InputEvent ev{};
        while (cpos::sys::input_poll(&ev) > 0) {
            if (ev.type == cpos::sys::INPUT_KEY) {
                uint32_t code = ev.code;
                bool pressed = (ev.dx != 0);
                if (code == 0x2A || code == 0x36) { shift = pressed; continue; }
                if (!pressed) continue;

                dirty = true;

                if (lock_screen) {
                    // Any key dismisses the lock curtain into the sign-in screen
                    lock_screen = false;
                    continue;
                }

                // Esc clears typed password, or returns to lock screen if already empty
                if (code == 0x01) {
                    if (pass_len > 0) {
                        pass_len = 0;
                        password[0] = '\0';
                        error_msg[0] = '\0';
                    } else {
                        lock_screen = true;
                        error_msg[0] = '\0';
                    }
                    continue;
                }

                char ch = cpos::gui::scancode_to_ascii(code, shift);
                if (ch == '\n') {
                    if (try_login()) return 0;
                } else if (ch == '\b') {
                    if (pass_len > 0) password[--pass_len] = '\0';
                } else if (ch >= 32 && expected_hash[0] != '\0') {
                    if (pass_len < 24) {
                        password[pass_len++] = ch;
                        password[pass_len] = '\0';
                        error_msg[0] = '\0';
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
                    if (lock_screen) {
                        lock_screen = false;
                        continue;
                    }

                    int32_t cy = cv.h / 2;
                    int32_t av_y = cy - 118;
                    int32_t pill_x = (cv.w - PILL_W) / 2;
                    int32_t pill_y = cy + 56;

                    // Submit arrow button (or whole pill when no password is set)
                    if (hit(mx, my, pill_x + PILL_W - 40, pill_y + 4, 36, 36) ||
                        (expected_hash[0] == '\0' && hit(mx, my, pill_x, pill_y, PILL_W, PILL_H))) {
                        if (try_login()) return 0;
                    }

                    // User switcher arrows when multiple users exist
                    if (user_count > 1) {
                        int32_t arr_y = av_y + (AV_SZ - 34) / 2;
                        if (hit(mx, my, cv.w / 2 - 104, arr_y, 34, 34)) {
                            selected_user = (selected_user == 0) ? (user_count - 1) : (selected_user - 1);
                            load_selected_user();
                        } else if (hit(mx, my, cv.w / 2 + 70, arr_y, 34, 34)) {
                            selected_user = (selected_user + 1) % user_count;
                            load_selected_user();
                        }
                    }

                    // Bottom-right corner pills: + New User | Restart | Shut Down
                    int32_t by = cv.h - 52;
                    if (hit(mx, my, cv.w - 346, by, 112, 34)) {
                        cpos::sys::spawn("1:/cpos/system/oobe.elf");
                        return 0;
                    } else if (hit(mx, my, cv.w - 224, by, 96, 34)) {
                        cpos::sys::power(cpos::sys::POWER_RESTART);
                    } else if (hit(mx, my, cv.w - 118, by, 100, 34)) {
                        cpos::sys::power(cpos::sys::POWER_SHUTDOWN);
                    }
                }
            }
        }

        uint64_t now = cpos::sys::uptime_ms();
        if (now - last_tick >= 1000) {
            last_tick = now;
            cpos::sys::get_time(&rtc);
            if (rtc.minute != last_minute) {
                last_minute = rtc.minute;
                dirty = true;
            }
        }

        if (!dirty) {
            cpos::sys::yield();
            continue;
        }
        dirty = false;

        int32_t cy = cv.h / 2;

        if (lock_screen) {
            // --- Stage 1: Lock Curtain Screen ---
            cpos::ui::blit_wallpaper(cv, clear_wall);
            cpos::ui::fill_alpha(cv, 0, 0, cv.w, cv.h, 0x050B16u, 52);

            cpos::sys::RtcTime loc = rtc;
            cpos::ui::apply_tz_offset(&loc, tz_minutes);
            char time_str[24] = {};
            char date_str[64] = {};
            cpos::ui::format_time_only(loc, use_24h, false, time_str, sizeof(time_str));
            cpos::ui::format_long_date(loc, date_str, sizeof(date_str));

            // Large centered Time & Date
            int32_t big_w = cpos::ui::measure_label(font, time_str, 74.0f, 4);
            cpos::ui::draw_shadow_label(cv, font, (cv.w - big_w) / 2, cy - 78, time_str, 0xFFFFFFu, 74.0f, 4);

            int32_t dt_w = cpos::ui::measure_label(font, date_str, 19.0f, 2);
            cpos::ui::draw_shadow_label(cv, font, (cv.w - dt_w) / 2, cy + 12, date_str, 0xE2E8F0u, 19.0f, 2);

            // Subtle bottom hint
            const char* hint = "Click anywhere to sign in";
            int32_t hw = cpos::ui::measure_label(font, hint, 14.0f, 1);
            cpos::ui::draw_shadow_label(cv, font, (cv.w - hw) / 2, cv.h - 54, hint, 0xCBD5E1u, 14.0f, 1);
        } else {
            // --- Stage 2: Sign-In Screen ---
            cpos::ui::blit_wallpaper(cv, blur_wall);

            // Centered 104x104 Glossy Profile Tile
            int32_t av_x = (cv.w - AV_SZ) / 2;
            int32_t av_y = cy - 118;
            cpos::ui::draw_profile_tile(cv, av_x, av_y, AV_SZ, 22, &user_avatar, false, false);

            if (user_count > 1) {
                int32_t arr_y = av_y + (AV_SZ - 34) / 2;
                bool lhov = hit(mx, my, cv.w / 2 - 104, arr_y, 34, 34);
                bool rhov = hit(mx, my, cv.w / 2 + 70, arr_y, 34, 34);
                cpos::ui::draw_aero_pill(cv, cv.w / 2 - 104, arr_y, 34, 34,
                                         lhov ? 0x38BDF8u : 0x1E293Bu, 0x0F172Au, 0x090E17u,
                                         lhov ? 0xBAE6FDu : 0x64748Bu, 195, 17);
                cpos::ui::draw_shadow_label(cv, font, cv.w / 2 - 91, arr_y + 9, "<", 0xFFFFFFu, 14.5f, 2);
                cpos::ui::draw_aero_pill(cv, cv.w / 2 + 70, arr_y, 34, 34,
                                         rhov ? 0x38BDF8u : 0x1E293Bu, 0x0F172Au, 0x090E17u,
                                         rhov ? 0xBAE6FDu : 0x64748Bu, 195, 17);
                cpos::ui::draw_shadow_label(cv, font, cv.w / 2 + 83, arr_y + 9, ">", 0xFFFFFFu, 14.5f, 2);
            }

            // Account Name spaced cleanly beneath profile tile
            const char* uname = (user_count > 0) ? users[selected_user] : "User";
            int32_t un_w = cpos::ui::measure_label(font, uname, 24.0f, 2);
            int32_t un_y = av_y + AV_SZ + 20;
            cpos::ui::draw_shadow_label(cv, font, (cv.w - un_w) / 2, un_y, uname, 0xFFFFFFu, 24.0f, 2);

            // Frosted Password / Sign-In Pill spaced generously below account name
            int32_t pill_x = (cv.w - PILL_W) / 2;
            int32_t pill_y = cy + 56;
            cpos::ui::draw_soft_shadow(cv, pill_x, pill_y, PILL_W, PILL_H, true, 22);
            cpos::ui::draw_aero_pill(cv, pill_x, pill_y, PILL_W, PILL_H,
                                     0x162235u, 0x0F1726u, 0x090F1Au, 0x7DD3FCu, 205, 22);

            if (expected_hash[0] != '\0') {
                char disp[32] = {};
                if (pass_len > 0) {
                    for (int i = 0; i < pass_len && i < 24; i++) disp[i] = '*';
                    disp[pass_len < 24 ? pass_len : 24] = '_';
                    cpos::ui::draw_label(cv, font, pill_x + 20, pill_y + 14, disp, 0xFFFFFFu, 15.0f, 2);
                } else {
                    cpos::ui::draw_label(cv, font, pill_x + 20, pill_y + 14, "Password", 0x94A3B8u, 14.0f, 1);
                }
            } else {
                cpos::ui::draw_label(cv, font, pill_x + 20, pill_y + 14, "Sign in", 0xCBD5E1u, 14.0f, 1);
            }

            // Circular blue submit arrow button
            int32_t sbx = pill_x + PILL_W - 40;
            int32_t sby = pill_y + 4;
            bool sbh = hit(mx, my, sbx, sby, 36, 36);
            cpos::ui::draw_aero_pill(cv, sbx, sby, 36, 36,
                                     sbh ? 0x7DD3FCu : 0x38BDF8u,
                                     0x0284C7u, 0x0369A1u, 0xBAE6FDu, 245, 18);
            cpos::ui::draw_shadow_label(cv, font, sbx + 13, sby + 9, ">", 0xFFFFFFu, 15.0f, 2);

            if (error_msg[0]) {
                int32_t ew = cpos::ui::measure_label(font, error_msg, 13.5f, 1);
                cpos::ui::draw_shadow_label(cv, font, (cv.w - ew) / 2, pill_y + PILL_H + 16, error_msg, 0xFCA5A5u, 13.5f, 1);
            }

            // Bottom-right corner pills
            auto draw_corner_pill = [&](int32_t bx, int32_t bw, const char* lbl) {
                int32_t by = cv.h - 52;
                bool hov = hit(mx, my, bx, by, bw, 34);
                cpos::ui::draw_aero_pill(cv, bx, by, bw, 34,
                                         hov ? 0x243B55u : 0x131D2Eu,
                                         0x0D1524u, 0x080D18u,
                                         hov ? 0x7DD3FCu : 0x64748Bu, 195, 17);
                int32_t lw = cpos::ui::measure_label(font, lbl, 12.5f, 1);
                cpos::ui::draw_shadow_label(cv, font, bx + (bw - lw) / 2, by + 10, lbl, 0xF1F5F9u, 12.5f, 1);
            };
            draw_corner_pill(cv.w - 346, 112, "+ New User");
            draw_corner_pill(cv.w - 224, 96, "Restart");
            draw_corner_pill(cv.w - 118, 100, "Shut Down");
        }

        cpos::ui::draw_cursor_image(cv, cursor, mx, my);
        present_all(lfb, back, cv.stride, cv.h);
    }
}