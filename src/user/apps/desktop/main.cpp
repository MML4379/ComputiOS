#include <cpos/api.hpp>
#include <cpos/syscall.hpp>
#include <cpos/window.hpp>
#include <stdint.h>

namespace {
    constexpr uint32_t COL_DESKTOP = 0x2A32C6;
    constexpr uint32_t COL_BAR = 0xC6C6C6;
    constexpr uint32_t COL_MENU_BG = 0xC8C8C8;
    constexpr uint32_t COL_MENU_DARK = 0x868686;
    constexpr uint32_t COL_TILE = 0x8C8C8C;
    constexpr uint32_t COL_TILE_HOVER = 0x767676;
    constexpr uint32_t COL_BTN = 0xFFFFFF;
    constexpr uint32_t COL_BTN_ACTIVE = 0xDCE6FF;
    constexpr uint32_t COL_BORDER = 0x404040;
    constexpr uint32_t COL_TEXT = 0x101010;
    constexpr uint32_t COL_WHITE = 0xFFFFFF;
    constexpr uint32_t COL_TITLE_ACT = 0x204A87;
    constexpr uint32_t COL_TITLE_INAC = 0x6A6A6A;

    constexpr int32_t TOP_BAR_H = 32;
    constexpr int32_t BOTTOM_BAR_H = 44;
    constexpr int32_t TITLE_H = 28;
    constexpr int MAX_WINDOWS = 16;

    struct ClientWin {
        bool used;
        uint64_t id;
        uint32_t owner_pid;
        int32_t x, y, w, h;
        uint32_t* pixels;
        char title[32];
    };

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    void append_uint(char* buf, int& pos, uint32_t v, bool pad2 = false) {
        char tmp[12];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; } }
        if (pad2 && len < 2) buf[pos++] = '0';
        for (int i = len - 1; i >= 0; i--) buf[pos++] = tmp[i];
    }

    void format_clock(const cpos::sys::RtcTime& t, char* out) {
        int p = 0;
        uint32_t hr = t.hour % 12;
        if (hr == 0) hr = 12;
        append_uint(out, p, hr, false);
        out[p++] = ':';
        append_uint(out, p, t.minute, true);
        out[p++] = ' ';
        out[p++] = (t.hour >= 12) ? 'P' : 'A';
        out[p++] = 'M';
        out[p++] = ' ';
        out[p++] = ' ';
        append_uint(out, p, t.month, false);
        out[p++] = '/';
        append_uint(out, p, t.day, false);
        out[p++] = '/';
        append_uint(out, p, t.year, false);
        out[p] = '\0';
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

    void blit_surface(cpos::gui::Surface& dst, const uint32_t* src,
                    int32_t dx, int32_t dy, int32_t sw, int32_t sh) {
        int32_t min_x = dst.clip_x0;
        int32_t max_x = (dst.clip_x1 > 0) ? dst.clip_x1 : dst.w;
        int32_t min_y = (dst.clip_y0 > TOP_BAR_H) ? dst.clip_y0 : TOP_BAR_H;
        int32_t max_y = (dst.clip_y1 > 0 && dst.clip_y1 < dst.h - BOTTOM_BAR_H)
                        ? dst.clip_y1 : (dst.h - BOTTOM_BAR_H);

        int32_t sy0 = (dy < min_y) ? (min_y - dy) : 0;
        int32_t sy1 = (dy + sh > max_y) ? (max_y - dy) : sh;
        int32_t sx0 = (dx < min_x) ? (min_x - dx) : 0;
        int32_t sx1 = (dx + sw > max_x) ? (max_x - dx) : sw;
        int32_t count = sx1 - sx0;
        if (count <= 0 || sy0 >= sy1) return;

        for (int32_t sy = sy0; sy < sy1; sy++) {
            uint32_t* drow = dst.pixels + (uint64_t)(dy + sy) * dst.stride + (dx + sx0);
            const uint32_t* srow = src + (uint64_t)sy * sw + sx0;
            uint64_t n = (uint64_t)count;
            asm volatile("rep movsl" : "+D"(drow), "+S"(srow), "+c"(n) :: "memory");
        }
    }

    void present_rect(uint32_t* lfb, const uint32_t* back, int32_t stride,
                    int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
        int32_t count = x1 - x0;
        if (count <= 0 || y0 >= y1) return;
        for (int32_t y = y0; y < y1; y++) {
            uint64_t off = (uint64_t)y * stride + x0;
            uint32_t* dst = lfb + off;
            const uint32_t* src = back + off;
            uint64_t n = (uint64_t)count;
            asm volatile("rep movsl" : "+D"(dst), "+S"(src), "+c"(n) :: "memory");
        }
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

    char active_user[32];
    cpos::gui::get_active_user(active_user, sizeof(active_user));

    char desktop_dir[128];
    cpos::gui::get_user_home(desktop_dir, sizeof(desktop_dir));
    int dlen = cpos::gui::str_len(desktop_dir);
    cpos::gui::str_copy(desktop_dir + dlen, "/desktop", (int)sizeof(desktop_dir) - dlen);

    auto* desk_ents = static_cast<cpos::sys::DirEntry*>(
        cpos::sys::mmap(16 * sizeof(cpos::sys::DirEntry))
    );
    int64_t desk_count = 0;
    if (desk_ents) {
        desk_count = cpos::sys::readdir(desktop_dir, desk_ents, 16);
        if (desk_count < 0) desk_count = 0;
    }

    ClientWin wins[MAX_WINDOWS] = {};
    int z_order[MAX_WINDOWS] = {};
    int z_count = 0;
    uint64_t next_win_id = 1;
    int32_t cascade = 0;

    auto bring_to_front = [&](int slot) {
        int pos = -1;
        for (int i = 0; i < z_count; i++) if (z_order[i] == slot) { pos = i; break; }
        if (pos < 0) return;
        for (int i = pos; i < z_count - 1; i++) z_order[i] = z_order[i + 1];
        z_order[z_count - 1] = slot;
    };

    auto close_window = [&](int slot, bool notify_client) {
        if (!wins[slot].used) return;
        if (notify_client) {
            cpos::sys::IpcMessage m{};
            m.type = cpos::sys::MSG_WIN_CLOSE;
            m.a0   = wins[slot].id;
            cpos::sys::ipc_send(wins[slot].owner_pid, &m);
        }
        wins[slot].used = false;
        for (int i = 0; i < z_count; i++) {
            if (z_order[i] == slot) {
                for (int j = i; j < z_count - 1; j++) z_order[j] = z_order[j + 1];
                z_count--;
                break;
            }
        }
    };

    int32_t mx = cv.w / 2, my = cv.h / 2;
    bool prev_left = false;
    bool menu_open = false, power_open = false;
    int dragging = -1;
    int32_t drag_ox = 0, drag_oy = 0;

    cpos::sys::RtcTime rtc{};
    cpos::sys::get_time(&rtc);
    uint8_t last_minute = rtc.minute;
    uint32_t poll_ticks = 0;
    bool dirty = false;
    int32_t dx0 = 0, dy0 = 0, dx1 = 0, dy1 = 0;

    auto mark_dirty = [&](int32_t x, int32_t y, int32_t w, int32_t h) {
        int32_t x0 = x < 0 ? 0 : x;
        int32_t y0 = y < 0 ? 0 : y;
        int32_t x1 = (x + w > cv.w) ? cv.w : (x + w);
        int32_t y1 = (y + h > cv.h) ? cv.h : (y + h);
        if (x0 >= x1 || y0 >= y1) return;
        if (!dirty) {
            dx0 = x0; dy0 = y0; dx1 = x1; dy1 = y1;
            dirty = true;
        } else {
            if (x0 < dx0) dx0 = x0;
            if (y0 < dy0) dy0 = y0;
            if (x1 > dx1) dx1 = x1;
            if (y1 > dy1) dy1 = y1;
        }
    };
    auto mark_all = [&]() { mark_dirty(0, 0, cv.w, cv.h); };
    mark_all();

    cpos::print("desktop: Ring 3 Compositor ready\n");

    for (;;) {
        // 1. Process incoming IPC messages from Ring 3 apps
        cpos::sys::IpcMessage msg{};
        while (cpos::sys::ipc_recv(&msg, false) > 0) {
            if (msg.type == cpos::sys::MSG_WIN_CREATE) {
                int slot = -1;
                for (int i = 0; i < MAX_WINDOWS; i++) if (!wins[i].used) { slot = i; break; }
                if (slot < 0) continue;

                auto* px = static_cast<uint32_t*>(cpos::sys::shm_map((int64_t)msg.a2));
                if (!px) continue;

                ClientWin& w = wins[slot];
                w.used = true;
                w.id = next_win_id++;
                w.owner_pid = msg.sender_pid;
                w.w = (int32_t)msg.a0;
                w.h = (int32_t)msg.a1;
                w.x = 220 + (cascade % 6) * 40;
                w.y = TOP_BAR_H + 50 + (cascade % 6) * 32;
                w.pixels = px;
                cpos::gui::str_copy(w.title, msg.text, sizeof(w.title));
                cascade++;

                z_order[z_count++] = slot;

                cpos::sys::IpcMessage rep{};
                rep.type = cpos::sys::MSG_WIN_CREATED;
                rep.a0 = w.id;
                cpos::sys::ipc_send(w.owner_pid, &rep);
                mark_all();
            } else if (msg.type == cpos::sys::MSG_WIN_PRESENT) {
                for (int i = 0; i < MAX_WINDOWS; i++) {
                    if (wins[i].used && wins[i].id == msg.a0 && wins[i].owner_pid == msg.sender_pid) {
                        mark_dirty(wins[i].x, wins[i].y + TITLE_H, wins[i].w, wins[i].h);
                        break;
                    }
                }
            } else if (msg.type == cpos::sys::MSG_WIN_CLOSE) {
                for (int i = 0; i < MAX_WINDOWS; i++) {
                    if (wins[i].used && wins[i].id == msg.a0 && wins[i].owner_pid == msg.sender_pid) {
                        close_window(i, false);
                        mark_all();
                        break;
                    }
                }
            }
        }

        // 2. Poll keyboard & mouse
        cpos::sys::InputEvent ev{};
        while (cpos::sys::input_poll(&ev) > 0) {
            if (ev.type == cpos::sys::INPUT_KEY) {
                if (ev.dx == 1 && (ev.code == cpos::sys::KEY_LWIN || ev.code == cpos::sys::KEY_RWIN)) {
                    menu_open = !menu_open;
                    if (!menu_open) power_open = false;
                    mark_dirty(0, TOP_BAR_H, 280, 340);
                } else if (z_count > 0) {
                    ClientWin& top = wins[z_order[z_count - 1]];
                    cpos::sys::IpcMessage km{};
                    km.type = cpos::sys::MSG_KEY_EVENT;
                    km.a0   = ev.code;
                    km.a1   = (uint64_t)ev.dx;
                    cpos::sys::ipc_send(top.owner_pid, &km);
                }
            } else if (ev.type == cpos::sys::INPUT_MOUSE) {
                int32_t old_mx = mx, old_my = my;
                mx += ev.dx;
                my += ev.dy;
                if (mx < 0) mx = 0;
                if (my < 0) my = 0;
                if (mx >= cv.w) mx = cv.w - 1;
                if (my >= cv.h) my = cv.h - 1;

                mark_dirty(old_mx, old_my, 12, 12);
                mark_dirty(mx, my, 12, 12);
                if (menu_open) mark_dirty(0, TOP_BAR_H, 280, 340);

                bool left = (ev.buttons & 1u) != 0;
                bool clicked = left && !prev_left;
                prev_left = left;

                if (!left) dragging = -1;
                if (dragging >= 0 && left && wins[dragging].used) {
                    ClientWin& w = wins[dragging];
                    mark_dirty(w.x - 1, w.y - 1, w.w + 2, w.h + TITLE_H + 2);
                    w.x = mx - drag_ox;
                    w.y = my - drag_oy;
                    if (w.y < TOP_BAR_H) w.y = TOP_BAR_H;
                    mark_dirty(w.x - 1, w.y - 1, w.w + 2, w.h + TITLE_H + 2);
                }

                if (clicked) {
                    if (hit(mx, my, 0, 0, 140, TOP_BAR_H)) {
                        menu_open = !menu_open;
                        if (!menu_open) power_open = false;
                        mark_dirty(0, TOP_BAR_H, 280, 340);
                        continue;
                    }

                    if (menu_open) {
                        int32_t my0 = TOP_BAR_H, mw = 280, mh = 340;
                        if (hit(mx, my, 0, my0, mw, mh)) {
                            if (hit(mx, my, 16, my0 + 44, 56, 56)) {
                                cpos::sys::spawn("1:/apps/ComputiOS/FileManager/fm.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, 84, my0 + 44, 56, 56)) {
                                cpos::sys::spawn("1:/apps/ComputiOS/Terminal/terminal.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, 152, my0 + 44, 56, 56)) {
                                cpos::sys::spawn("1:/apps/ComputiOS/About/about.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, 0, my0 + mh - 40, mw, 40)) {
                                power_open = !power_open;
                            } else if (power_open) {
                                int32_t py = my0 + mh - 40 - 96;
                                if (hit(mx, my, 0, py, mw, 32)) cpos::sys::power(cpos::sys::POWER_SHUTDOWN);
                                else if (hit(mx, my, 0, py + 32, mw, 32)) cpos::sys::power(cpos::sys::POWER_RESTART);
                                else if (hit(mx, my, 0, py + 64, mw, 32)) {
                                    for (int i = 0; i < MAX_WINDOWS; i++) {
                                        if (wins[i].used) close_window(i, true);
                                    }
                                    cpos::sys::spawn("1:/cpos/system/login.elf");
                                    return 0;
                                }
                            }
                            mark_dirty(0, my0, mw, mh);
                            continue;
                        } else {
                            menu_open = power_open = false;
                            mark_dirty(0, my0, mw, mh);
                        }
                    }

                    // Bottom taskbar
                    int32_t bar_y = cv.h - BOTTOM_BAR_H;
                    if (my >= bar_y) {
                        if (hit(mx, my, 12, bar_y + 6, 170, BOTTOM_BAR_H - 12)) {
                            cpos::sys::spawn("1:/apps/ComputiOS/FileManager/fm.elf");
                        } else if (hit(mx, my, 196, bar_y + 6, 170, BOTTOM_BAR_H - 12)) {
                            cpos::sys::spawn("1:/apps/ComputiOS/Terminal/terminal.elf");
                        } else {
                            int32_t bx = 388;
                            for (int i = 0; i < MAX_WINDOWS; i++) {
                                if (!wins[i].used) continue;
                                if (hit(mx, my, bx, bar_y + 6, 160, BOTTOM_BAR_H - 12)) {
                                    bring_to_front(i);
                                    mark_all();
                                    break;
                                }
                                bx += 170;
                            }
                        }
                        continue;
                    }

                    // Hit-test client windows top-to-bottom
                    for (int zi = z_count - 1; zi >= 0; zi--) {
                        int slot = z_order[zi];
                        ClientWin& w = wins[slot];
                        if (!hit(mx, my, w.x, w.y, w.w, w.h + TITLE_H)) continue;

                        bring_to_front(slot);
                        if (hit(mx, my, w.x + w.w - 28, w.y + 4, 24, 20)) {
                            close_window(slot, true);
                            mark_all();
                        } else if (hit(mx, my, w.x, w.y, w.w, TITLE_H)) {
                            dragging = slot;
                            drag_ox = mx - w.x;
                            drag_oy = my - w.y;
                            mark_all();
                        } else {
                            mark_all();
                            cpos::sys::IpcMessage mm{};
                            mm.type = cpos::sys::MSG_MOUSE_EVENT;
                            mm.a0 = (uint64_t)(mx - w.x);
                            mm.a1 = (uint64_t)(my - (w.y + TITLE_H));
                            mm.a2 = ev.buttons;
                            mm.a3 = 1;
                            cpos::sys::ipc_send(w.owner_pid, &mm);
                        }
                        break;
                    }
                }
            }
        }

        if (++poll_ticks >= 200) {
            poll_ticks = 0;
            cpos::sys::get_time(&rtc);
            if (rtc.minute != last_minute) {
                last_minute = rtc.minute;
                mark_dirty(cv.w - 260, 0, 260, TOP_BAR_H);
            }
        }

        if (!dirty) {
            cpos::sys::yield();
            continue;
        }

        // --- Composite dirty region only ---
        cv.set_clip(dx0, dy0, dx1, dy1);
        cv.fill_rect(0, TOP_BAR_H, cv.w, cv.h - TOP_BAR_H - BOTTOM_BAR_H, COL_DESKTOP);

        // Desktop icons
        for (int64_t i = 0; i < desk_count; i++) {
            int32_t ix = 28, iy = TOP_BAR_H + 24 + (int32_t)i * 88;
            cv.fill_rect(ix, iy, 48, 48, desk_ents[i].type == cpos::sys::TYPE_DIR ? 0xE5C05C : 0xEAEAEA);
            cv.draw_rect(ix, iy, 48, 48, COL_BORDER);
            cv.draw_text(ix, iy + 54, desk_ents[i].name, COL_WHITE, 1);
        }

        // Client windows in Z-order
        for (int zi = 0; zi < z_count; zi++) {
            const ClientWin& w = wins[z_order[zi]];
            bool focused = (zi == z_count - 1);
            cv.fill_rect(w.x, w.y, w.w, TITLE_H, focused ? COL_TITLE_ACT : COL_TITLE_INAC);
            cv.draw_text(w.x + 10, w.y + 7, w.title, COL_WHITE, 2);
            cv.fill_rect(w.x + w.w - 28, w.y + 4, 24, 20, 0xCC4444);
            cv.draw_text(w.x + w.w - 21, w.y + 7, "X", COL_WHITE, 2);

            blit_surface(cv, w.pixels, w.x, w.y + TITLE_H, w.w, w.h);
            cv.draw_rect(w.x - 1, w.y - 1, w.w + 2, w.h + TITLE_H + 2, COL_BORDER);
        }

        // Top bar
        cv.fill_rect(0, 0, cv.w, TOP_BAR_H, COL_BAR);
        cv.draw_text(12, 9, "ComputiOS", COL_TEXT, 2);
        char clock_str[32];
        format_clock(rtc, clock_str);
        cv.draw_text(cv.w - cpos::gui::str_len(clock_str) * 12 - 14, 9, clock_str, COL_TEXT, 2);

        // Launcher menu
        if (menu_open) {
            int32_t my0 = TOP_BAR_H, mw = 280, mh = 340;
            cv.fill_rect(0, my0, mw, mh, COL_MENU_BG);
            cv.draw_rect(0, my0, mw, mh, COL_BORDER);
            cv.draw_text(16, my0 + 14, active_user, COL_TEXT, 2);

            cv.fill_rect(16, my0 + 44, 56, 56, hit(mx, my, 16, my0 + 44, 56, 56) ? COL_TILE_HOVER : COL_TILE);
            cv.fill_rect(84, my0 + 44, 56, 56, hit(mx, my, 84, my0 + 44, 56, 56) ? COL_TILE_HOVER : COL_TILE);
            cv.fill_rect(152, my0 + 44, 56, 56, hit(mx, my, 152, my0 + 44, 56, 56) ? COL_TILE_HOVER : COL_TILE);
            cv.draw_text(30, my0 + 64, "FM", COL_TEXT, 2);
            cv.draw_text(106, my0 + 64, "T", COL_TEXT, 2);
            cv.draw_text(174, my0 + 64, "i", COL_TEXT, 2);

            if (power_open) {
                int32_t py = my0 + mh - 40 - 96;
                cv.fill_rect(0, py, mw, 96, COL_MENU_DARK);
                cv.draw_rect(0, py, mw, 96, COL_BORDER);
                cv.draw_text(16, py + 9,  "Shut Down", COL_TEXT, 2);
                cv.draw_text(16, py + 41, "Restart",   COL_TEXT, 2);
                cv.draw_text(16, py + 73, "Log Out",   COL_TEXT, 2);
            }
            cv.fill_rect(0, my0 + mh - 40, mw, 40, COL_MENU_DARK);
            cv.draw_text(16, my0 + mh - 28, "Power Options", COL_TEXT, 2);
        }

        // Bottom taskbar
        int32_t bar_y = cv.h - BOTTOM_BAR_H;
        cv.fill_rect(0, bar_y, cv.w, BOTTOM_BAR_H, COL_BAR);

        cv.fill_rect(12, bar_y + 6, 170, BOTTOM_BAR_H - 12, COL_BTN);
        cv.draw_rect(12, bar_y + 6, 170, BOTTOM_BAR_H - 12, COL_BORDER);
        cv.draw_text(24, bar_y + 15, "File Manager", COL_TEXT, 2);

        cv.fill_rect(196, bar_y + 6, 170, BOTTOM_BAR_H - 12, COL_BTN);
        cv.draw_rect(196, bar_y + 6, 170, BOTTOM_BAR_H - 12, COL_BORDER);
        cv.draw_text(233, bar_y + 15, "Terminal", COL_TEXT, 2);

        int32_t bx = 388;
        for (int i = 0; i < MAX_WINDOWS; i++) {
            if (!wins[i].used) continue;
            bool focused = (z_count > 0 && z_order[z_count - 1] == i);
            cv.fill_rect(bx, bar_y + 6, 160, BOTTOM_BAR_H - 12, focused ? COL_BTN_ACTIVE : COL_BTN);
            cv.draw_rect(bx, bar_y + 6, 160, BOTTOM_BAR_H - 12, COL_BORDER);
            cv.draw_text(bx + 10, bar_y + 15, wins[i].title, COL_TEXT, 2);
            bx += 170;
        }

        draw_cursor(cv, mx, my);
        present_rect(lfb, back, cv.stride, dx0, dy0, dx1, dy1);
        dirty = false;
    }
}