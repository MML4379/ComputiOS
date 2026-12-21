#pragma once
#include <cpos/syscall.hpp>
#include <stdint.h>

namespace cpos::gui {
    struct Glyph { char c; uint8_t rows[7]; };

    inline constexpr Glyph FONT[] = {
        {' ', {0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
        {'!', {0x04,0x04,0x04,0x04,0x04,0x00,0x04}},
        {'/', {0x01,0x02,0x02,0x04,0x08,0x08,0x10}},
        {':', {0x00,0x04,0x04,0x00,0x04,0x04,0x00}},
        {'.', {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}},
        {',', {0x00,0x00,0x00,0x00,0x04,0x04,0x08}},
        {'-', {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}},
        {'_', {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}},
        {'[', {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}},
        {']', {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}},
        {'>', {0x10,0x08,0x04,0x02,0x04,0x08,0x10}},
        {'<', {0x02,0x04,0x08,0x10,0x08,0x04,0x02}},
        {'=', {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}},
        {'(', {0x02,0x04,0x08,0x08,0x08,0x04,0x02}},
        {')', {0x08,0x04,0x02,0x02,0x02,0x04,0x08}},
        {'0', {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}},
        {'1', {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
        {'2', {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}},
        {'3', {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}},
        {'4', {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}},
        {'5', {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
        {'6', {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}},
        {'7', {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
        {'8', {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}},
        {'9', {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
        {'A', {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}},
        {'B', {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
        {'C', {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}},
        {'D', {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}},
        {'E', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}},
        {'F', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
        {'G', {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}},
        {'H', {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
        {'I', {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}},
        {'J', {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}},
        {'K', {0x11,0x12,0x14,0x18,0x14,0x12,0x11}},
        {'L', {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
        {'M', {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}},
        {'N', {0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
        {'O', {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}},
        {'P', {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
        {'Q', {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}},
        {'R', {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
        {'S', {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}},
        {'T', {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
        {'U', {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}},
        {'V', {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
        {'W', {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}},
        {'X', {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
        {'Y', {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}},
        {'Z', {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
        {'a', {0x00,0x00,0x0E,0x01,0x0F,0x11,0x0F}},
        {'b', {0x10,0x10,0x1E,0x11,0x11,0x11,0x1E}},
        {'c', {0x00,0x00,0x0E,0x10,0x10,0x11,0x0E}},
        {'d', {0x01,0x01,0x0F,0x11,0x11,0x11,0x0F}},
        {'e', {0x00,0x00,0x0E,0x11,0x1F,0x10,0x0E}},
        {'f', {0x06,0x08,0x1E,0x08,0x08,0x08,0x08}},
        {'g', {0x00,0x0F,0x11,0x11,0x0F,0x01,0x0E}},
        {'h', {0x10,0x10,0x1E,0x11,0x11,0x11,0x11}},
        {'i', {0x04,0x00,0x0C,0x04,0x04,0x04,0x0E}},
        {'j', {0x02,0x00,0x06,0x02,0x02,0x12,0x0C}},
        {'k', {0x10,0x10,0x12,0x14,0x18,0x14,0x12}},
        {'l', {0x0C,0x04,0x04,0x04,0x04,0x04,0x0E}},
        {'m', {0x00,0x00,0x1A,0x15,0x15,0x11,0x11}},
        {'n', {0x00,0x00,0x1E,0x11,0x11,0x11,0x11}},
        {'o', {0x00,0x00,0x0E,0x11,0x11,0x11,0x0E}},
        {'p', {0x00,0x00,0x1E,0x11,0x1E,0x10,0x10}},
        {'q', {0x00,0x00,0x0F,0x11,0x0F,0x01,0x01}},
        {'r', {0x00,0x00,0x16,0x19,0x10,0x10,0x10}},
        {'s', {0x00,0x00,0x0F,0x10,0x0E,0x01,0x1E}},
        {'t', {0x08,0x08,0x1E,0x08,0x08,0x09,0x06}},
        {'u', {0x00,0x00,0x11,0x11,0x11,0x13,0x0D}},
        {'v', {0x00,0x00,0x11,0x11,0x11,0x0A,0x04}},
        {'w', {0x00,0x00,0x11,0x11,0x15,0x15,0x0A}},
        {'x', {0x00,0x00,0x11,0x0A,0x04,0x0A,0x11}},
        {'y', {0x00,0x00,0x11,0x11,0x0F,0x01,0x0E}},
        {'z', {0x00,0x00,0x1F,0x02,0x04,0x08,0x1F}},
        {'+', {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}},
        {'*', {0x00,0x15,0x0E,0x1F,0x0E,0x15,0x00}},
    };

    inline const uint8_t* find_glyph(char ch) {
        for (const auto& g : FONT) {
            if (g.c == ch) return g.rows;
        }
        return FONT[0].rows;
    }

    inline int str_len(const char* s) {
        int n = 0;
        while (s && s[n]) n++;
        return n;
    }

    inline bool str_eq(const char* a, const char* b) {
        while (*a && *b) {
            if (*a != *b) return false;
            a++; b++;
        }
        return *a == *b;
    }

    inline void str_copy(char* dst, const char* src, int max_len) {
        int i = 0;
        for (; i < max_len - 1 && src[i]; i++) dst[i] = src[i];
        dst[i] = '\0';
    }

    inline char scancode_to_ascii(uint32_t code, bool shift) {
        if (code == 0x0E) return '\b';
        if (code == 0x1C) return '\n';
        if (code == 0x39) return ' ';

        static constexpr char LOWER[58] = {
            0, 0, '1','2','3','4','5','6','7','8','9','0','-','=', 0, 0,
            'q','w','e','r','t','y','u','i','o','p','[',']', 0, 0,
            'a','s','d','f','g','h','j','k','l',';','\'','`', 0, '\\',
            'z','x','c','v','b','n','m',',','.','/', 0, 0, 0, ' '
        };
        static constexpr char UPPER[58] = {
            0, 0, '!','@','#','$','%','^','&','*','(',')','_','+', 0, 0,
            'Q','W','E','R','T','Y','U','I','O','P','{','}', 0, 0,
            'A','S','D','F','G','H','J','K','L',':','"','~', 0, '|',
            'Z','X','C','V','B','N','M','<','>','?', 0, 0, 0, ' '
        };
        if (code < 58) return shift ? UPPER[code] : LOWER[code];
        return 0;
    }

    inline void get_active_user(char* out, int max_len) {
        int64_t fd = cpos::sys::open("1:/cpos/system/session.txt", cpos::sys::O_READ);
        if (fd >= 0) {
            char buf[64] = {};
            int64_t n = cpos::sys::read(fd, buf, sizeof(buf) - 1);
            cpos::sys::close(fd);
            if (n > 0) {
                while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) n--;
                buf[n] = '\0';
                if (buf[0]) {
                    str_copy(out, buf, max_len);
                    return;
                }
            }
        }
        str_copy(out, "default", max_len);
    }

    inline void get_user_home(char* out, int max_len) {
        char user[32] = {};
        get_active_user(user, sizeof(user));
        const char* prefix = "1:/users/";
        int p = 0;
        for (int i = 0; prefix[i] && p < max_len - 1; i++) out[p++] = prefix[i];
        for (int i = 0; user[i] && p < max_len - 1; i++) out[p++] = user[i];
        out[p] = '\0';
    }

    struct Surface {
        uint32_t* pixels;
        int32_t w;
        int32_t h;
        int32_t stride;
        int32_t clip_x0 = 0;
        int32_t clip_y0 = 0;
        int32_t clip_x1 = 0;
        int32_t clip_y1 = 0;

        void set_clip(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
            clip_x0 = x0 < 0 ? 0 : x0;
            clip_y0 = y0 < 0 ? 0 : y0;
            clip_x1 = x1 > w ? w : x1;
            clip_y1 = y1 > h ? h : y1;
        }

        void clear(uint32_t col) {
            fill_rect(0, 0, w, h, col);
        }

        void fill_rect(int32_t x, int32_t y, int32_t rw, int32_t rh, uint32_t col) {
            if (rw <= 0 || rh <= 0) return;
            int32_t cx0 = clip_x0;
            int32_t cy0 = clip_y0;
            int32_t cx1 = (clip_x1 > 0) ? clip_x1 : w;
            int32_t cy1 = (clip_y1 > 0) ? clip_y1 : h;
            int32_t x0 = x < cx0 ? cx0 : x;
            int32_t y0 = y < cy0 ? cy0 : y;
            int32_t x1 = (x + rw > cx1) ? cx1 : (x + rw);
            int32_t y1 = (y + rh > cy1) ? cy1 : (y + rh);
            if (x0 >= x1 || y0 >= y1) return;
            for (int32_t py = y0; py < y1; py++) {
                uint32_t* row = pixels + (uint64_t)py * stride;
                for (int32_t px = x0; px < x1; px++) row[px] = col;
            }
        }

        void draw_rect(int32_t x, int32_t y, int32_t rw, int32_t rh, uint32_t col) {
            fill_rect(x, y, rw, 1, col);
            fill_rect(x, y + rh - 1, rw, 1, col);
            fill_rect(x, y, 1, rh, col);
            fill_rect(x + rw - 1, y, 1, rh, col);
        }

        void draw_text(int32_t x, int32_t y, const char* s, uint32_t col, int32_t scale = 2) {
            int32_t cx = x;
            while (s && *s) {
                const uint8_t* rows = find_glyph(*s++);
                for (int r = 0; r < 7; r++) {
                    for (int c = 0; c < 5; c++) {
                        if (rows[r] & (1u << (4 - c))) {
                            fill_rect(cx + c * scale, y + r * scale, scale, scale, col);
                        }
                    }
                }
                cx += 6 * scale;
            }
        }
    };

    class Window {
    public:
        Surface  surface{};
        uint64_t win_id = 0;
        int64_t  shm_id = -1;

        bool create(const char* title, int32_t w, int32_t h) {
            shm_id = cpos::sys::shm_create((uint64_t)w * (uint64_t)h * 4);
            if (shm_id < 0) return false;

            auto* px = static_cast<uint32_t*>(cpos::sys::shm_map(shm_id));
            if (!px) return false;

            surface = { px, w, h, w };

            cpos::sys::IpcMessage req{};
            req.type = cpos::sys::MSG_WIN_CREATE;
            req.a0 = (uint64_t)w;
            req.a1 = (uint64_t)h;
            req.a2 = (uint64_t)shm_id;
            str_copy(req.text, title, sizeof(req.text));

            if (cpos::sys::ipc_send(cpos::sys::IPC_COMPOSITOR, &req) != 0) return false;

            cpos::sys::IpcMessage rep{};
            while (cpos::sys::ipc_recv(&rep, true) > 0) {
                if (rep.type == cpos::sys::MSG_WIN_CREATED) {
                    win_id = rep.a0;
                    return true;
                }
            }
            return false;
        }

        void present() {
            cpos::sys::IpcMessage msg{};
            msg.type = cpos::sys::MSG_WIN_PRESENT;
            msg.a0   = win_id;
            cpos::sys::ipc_send(cpos::sys::IPC_COMPOSITOR, &msg);
        }

        bool resize(int32_t new_w, int32_t new_h) {
            if (new_w < 120) new_w = 120;
            if (new_h < 80) new_h = 80;
            if (new_w == surface.w && new_h == surface.h) return true;

            int64_t new_shm = cpos::sys::shm_create(static_cast<uint64_t>(new_w) * static_cast<uint64_t>(new_h) * 4ULL);
            if (new_shm < 0) return false;

            auto* new_px = static_cast<uint32_t*>(cpos::sys::shm_map(new_shm));
            if (!new_px) return false;

            int64_t old_shm = shm_id;
            uint32_t* old_px = surface.pixels;

            shm_id = new_shm;
            surface = { new_px, new_w, new_h, new_w };

            cpos::sys::IpcMessage msg{};
            msg.type = cpos::sys::MSG_WIN_SURFACE;
            msg.a0 = win_id;
            msg.a1 = static_cast<uint64_t>(new_w);
            msg.a2 = static_cast<uint64_t>(new_h);
            msg.a3 = static_cast<uint64_t>(new_shm);
            cpos::sys::ipc_send(cpos::sys::IPC_COMPOSITOR, &msg);

            if (old_shm > 0 && old_px) {
                cpos::sys::shm_unmap(old_shm, old_px);
            }
            return true;
        }
    };
}