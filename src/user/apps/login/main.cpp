#include <cpos/api.hpp>
#include <cpos/syscall.hpp>
#include <cpos/window.hpp>
#include <stdint.h>

namespace {
    constexpr uint32_t COL_BG       = 0x2A32C6;
    constexpr uint32_t COL_BAR      = 0xC6C6C6;
    constexpr uint32_t COL_CARD     = 0xE6E6E6;
    constexpr uint32_t COL_TITLE    = 0x204A87;
    constexpr uint32_t COL_INPUT    = 0xFFFFFF;
    constexpr uint32_t COL_FOCUS    = 0x204A87;
    constexpr uint32_t COL_BORDER   = 0x505050;
    constexpr uint32_t COL_BTN      = 0x2E65B8;
    constexpr uint32_t COL_BTN_SEC  = 0xB8B8B8;
    constexpr uint32_t COL_TEXT     = 0x101010;
    constexpr uint32_t COL_WHITE    = 0xFFFFFF;
    constexpr uint32_t COL_ERR      = 0xB82020;

    constexpr int32_t TOP_BAR_H = 32;
    constexpr int     MAX_USERS = 8;

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    void draw_cursor(cpos::gui::Surface& cv, int32_t mx, int32_t my) {
        static constexpr const char* SHAPE[12] = {
            "X           ", "XX          ", "X.X         ", "X..X        ",
            "X...X       ", "X....X      ", "X.....X     ", "X......X    ",
            "X....XXX    ", "X..X..X     ", "X.X X..X    ", "XX   XX     "
        };
        for (int r = 0; r < 12; r++) {
            for (int c = 0; c < 12; c++) {
                char p = SHAPE[r][c];
                if (p == ' ') continue;
                int32_t px = mx + c, py = my + r;
                if (px >= 0 && py >= 0 && px < cv.w && py < cv.h) {
                    cv.pixels[(uint64_t)py * cv.stride + px] = (p == 'X') ? 0x000000 : 0xFFFFFF;
                }
            }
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
        // Ensure 1:/users exists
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

    uint64_t fb_bytes = (uint64_t)info.pitch * info.height;
    auto* back = static_cast<uint32_t*>(cpos::sys::mmap(fb_bytes));
    if (!back) return 1;

    cpos::gui::Surface cv{ back, (int32_t)info.width, (int32_t)info.height, (int32_t)(info.pitch / 4) };

    // Scan 1:/users for existing profiles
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
    int  selected_user = 0;
    int  focus_field   = 0; // 0 = username (setup), 1 = password

    char username[25] = {};
    int  user_len = 0;
    char password[25] = {};
    int  pass_len = 0;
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

    for (;;) {
        cpos::sys::InputEvent ev{};
        while (cpos::sys::input_poll(&ev) > 0) {
            if (ev.type == cpos::sys::INPUT_KEY) {
                uint32_t code = ev.code;
                bool pressed = (ev.dx != 0);
                if (code == 0x2A || code == 0x36) { shift = pressed; continue; }
                if (!pressed) continue;

                dirty = true;
                if (code == 0x0F && setup_mode) { // Tab switches fields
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
                            username[user_len]   = '\0';
                        }
                    } else if (pass_len < 24) {
                        password[pass_len++] = ch;
                        password[pass_len]   = '\0';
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
                    // Bottom-left power buttons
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
                            pass_len = 0; password[0] = '\0';
                            read_user_pass_hash(users[selected_user], expected_hash, sizeof(expected_hash));
                        }
                    } else {
                        // Clickable user tiles
                        for (int i = 0; i < user_count; i++) {
                            int32_t ux = card_x + 30 + (i % 3) * 150;
                            int32_t uy = card_y + 64 + (i / 3) * 44;
                            if (hit(mx, my, ux, uy, 140, 36)) {
                                selected_user = i;
                                pass_len = 0; password[0] = '\0';
                                error_msg[0] = '\0';
                                read_user_pass_hash(users[selected_user], expected_hash, sizeof(expected_hash));
                            }
                        }
                        if (hit(mx, my, card_x + 30, card_y + 270, 160, 40)) {
                            if (submit()) return 0;
                        } else if (hit(mx, my, card_x + 206, card_y + 270, 180, 40)) {
                            setup_mode = true;
                            focus_field = 0;
                            user_len = 0; username[0] = '\0';
                            pass_len = 0; password[0] = '\0';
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

        // Background & Top Bar
        cv.fill_rect(0, 0, cv.w, cv.h, COL_BG);
        cv.fill_rect(0, 0, cv.w, TOP_BAR_H, COL_BAR);
        cv.draw_text(12, 9, "ComputiOS", COL_TEXT, 2);

        // Centered Card
        cv.fill_rect(card_x, card_y, card_w, card_h, COL_CARD);
        cv.draw_rect(card_x, card_y, card_w, card_h, COL_BORDER);
        cv.fill_rect(card_x, card_y, card_w, 42, COL_TITLE);

        if (setup_mode) {
            cv.draw_text(card_x + 16, card_y + 14,
                         user_count == 0 ? "First-Boot Setup" : "Create New Profile",
                         COL_WHITE, 2);

            cv.draw_text(card_x + 30, card_y + 62, "Create a user profile to get started.", COL_TEXT, 1);

            cv.draw_text(card_x + 30, card_y + 84, "Username:", COL_TEXT, 2);
            cv.fill_rect(card_x + 30, card_y + 106, card_w - 60, 34, COL_INPUT);
            cv.draw_rect(card_x + 30, card_y + 106, card_w - 60, 34, focus_field == 0 ? COL_FOCUS : COL_BORDER);
            cv.draw_text(card_x + 40, card_y + 116, username, COL_TEXT, 2);

            cv.draw_text(card_x + 30, card_y + 164, "Password (optional):", COL_TEXT, 2);
            cv.fill_rect(card_x + 30, card_y + 186, card_w - 60, 34, COL_INPUT);
            cv.draw_rect(card_x + 30, card_y + 186, card_w - 60, 34, focus_field == 1 ? COL_FOCUS : COL_BORDER);

            char masked[26] = {};
            for (int i = 0; i < pass_len; i++) masked[i] = '*';
            cv.draw_text(card_x + 40, card_y + 196, masked, COL_TEXT, 2);

            cv.fill_rect(card_x + 30, card_y + 270, 210, 40, COL_BTN);
            cv.draw_text(card_x + 48, card_y + 283, "Create Profile", COL_WHITE, 2);

            if (user_count > 0) {
                cv.fill_rect(card_x + 256, card_y + 270, 120, 40, COL_BTN_SEC);
                cv.draw_text(card_x + 292, card_y + 283, "Back", COL_TEXT, 2);
            }
        } else {
            cv.draw_text(card_x + 16, card_y + 14, "ComputiOS Login", COL_WHITE, 2);

            for (int i = 0; i < user_count; i++) {
                int32_t ux = card_x + 30 + (i % 3) * 150;
                int32_t uy = card_y + 64 + (i / 3) * 44;
                bool sel = (i == selected_user);
                cv.fill_rect(ux, uy, 140, 36, sel ? COL_BTN : COL_INPUT);
                cv.draw_rect(ux, uy, 140, 36, COL_BORDER);
                cv.draw_text(ux + 12, uy + 11, users[i], sel ? COL_WHITE : COL_TEXT, 2);
            }

            if (expected_hash[0] != '\0') {
                cv.draw_text(card_x + 30, card_y + 168, "Password:", COL_TEXT, 2);
                cv.fill_rect(card_x + 30, card_y + 190, card_w - 60, 34, COL_INPUT);
                cv.draw_rect(card_x + 30, card_y + 190, card_w - 60, 34, COL_FOCUS);
                char masked[26] = {};
                for (int i = 0; i < pass_len; i++) masked[i] = '*';
                cv.draw_text(card_x + 40, card_y + 200, masked, COL_TEXT, 2);
            } else {
                cv.draw_text(card_x + 30, card_y + 194, "No password set - click Log In or press Enter.", COL_TEXT, 1);
            }

            cv.fill_rect(card_x + 30, card_y + 270, 160, 40, COL_BTN);
            cv.draw_text(card_x + 74, card_y + 283, "Log In", COL_WHITE, 2);

            cv.fill_rect(card_x + 206, card_y + 270, 180, 40, COL_BTN_SEC);
            cv.draw_text(card_x + 232, card_y + 283, "+ New User", COL_TEXT, 2);
        }

        if (error_msg[0]) {
            cv.draw_text(card_x + 30, card_y + 238, error_msg, COL_ERR, 1);
        }

        // Bottom-left Power controls
        cv.fill_rect(16, cv.h - 46, 130, 32, COL_BAR);
        cv.draw_rect(16, cv.h - 46, 130, 32, COL_BORDER);
        cv.draw_text(27, cv.h - 37, "Shut Down", COL_TEXT, 2);

        cv.fill_rect(158, cv.h - 46, 110, 32, COL_BAR);
        cv.draw_rect(158, cv.h - 46, 110, 32, COL_BORDER);
        cv.draw_text(171, cv.h - 37, "Restart", COL_TEXT, 2);

        draw_cursor(cv, mx, my);
        present_all(lfb, back, cv.stride, cv.h);
    }
}