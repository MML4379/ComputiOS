#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr int32_t TOP_BAR_H    = 32;
    constexpr int32_t BOTTOM_BAR_H = 46;
    constexpr int32_t TITLE_H      = 30;
    constexpr int32_t MAX_WINDOWS  = 16;

    struct ClientWin {
        bool used;
        uint64_t id;
        uint32_t owner_pid;
        int32_t x, y, w, h;
        uint32_t* pixels;
        char title[32];
    };

    struct DockEntry {
        const char* label;
        const char* launch_path;
        int32_t x;
        int32_t w;
        int count;
        bool any_focused;
        int first_slot;
        int next_cycle_slot;
    };

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    int build_dock_entries(const ClientWin wins[], int max_wins,
                           const int z_order[], int z_count,
                           DockEntry* out, int max_out) {
        int n = 0;
        int32_t cur_x = 12;

        auto add_entry = [&](const char* label, const char* launch_path) {
            if (n >= max_out) return;
            DockEntry& e = out[n];
            e.label = label;
            e.launch_path = launch_path;
            e.x = cur_x;
            e.w = 158;
            e.count = 0;
            e.any_focused = false;
            e.first_slot = -1;
            e.next_cycle_slot = -1;

            int top_slot = (z_count > 0) ? z_order[z_count - 1] : -1;
            bool found_top = false;

            for (int i = 0; i < max_wins; i++) {
                if (!wins[i].used) continue;
                if (!cpos::gui::str_eq(wins[i].title, label)) continue;
                if (e.first_slot < 0) e.first_slot = i;
                e.count++;
                if (i == top_slot) e.any_focused = true;
            }

            for (int zi = z_count - 1; zi >= 0; zi--) {
                int s = z_order[zi];
                if (wins[s].used && cpos::gui::str_eq(wins[s].title, label)) {
                    if (found_top) {
                        e.next_cycle_slot = s;
                        break;
                    }
                    if (s == top_slot) found_top = true;
                }
            }
            if (e.next_cycle_slot < 0) e.next_cycle_slot = e.first_slot;

            cur_x += e.w + 8;
            n++;
        };

        add_entry("File Manager", "1:/apps/ComputiOS/FileManager/fm.elf");
        add_entry("Terminal", "1:/apps/ComputiOS/Terminal/terminal.elf");
        add_entry("Settings", "1:/apps/ComputiOS/Settings/settings.elf");

        for (int i = 0; i < max_wins; i++) {
            if (!wins[i].used) continue;
            if (cpos::gui::str_eq(wins[i].title, "File Manager") ||
                cpos::gui::str_eq(wins[i].title, "Terminal") ||
                cpos::gui::str_eq(wins[i].title, "Settings")) {
                continue;
            }
            bool already = false;
            for (int k = 0; k < n; k++) {
                if (cpos::gui::str_eq(out[k].label, wins[i].title)) {
                    already = true;
                    break;
                }
            }
            if (!already) {
                add_entry(wins[i].title, nullptr);
            }
        }

        return n;
    }

    void draw_wallpaper(cpos::gui::Surface& cv, const cpos::ui::Palette& pal) {
        int32_t y0 = (TOP_BAR_H < cv.clip_y0) ? cv.clip_y0 : TOP_BAR_H;
        int32_t y1 = cv.h - BOTTOM_BAR_H;
        if (cv.clip_y1 > 0 && y1 > cv.clip_y1) y1 = cv.clip_y1;
        if (y1 > cv.h) y1 = cv.h;
        int32_t x0 = (0 < cv.clip_x0) ? cv.clip_x0 : 0;
        int32_t x1 = (cv.clip_x1 > 0 && cv.clip_x1 < cv.w) ? cv.clip_x1 : cv.w;
        if (x0 >= x1 || y0 >= y1) return;

        int32_t full_y0 = TOP_BAR_H;
        int32_t full_y1 = cv.h - BOTTOM_BAR_H;
        int32_t span = (full_y1 - full_y0 > 1) ? (full_y1 - full_y0) : 1;

        for (int32_t y = y0; y < y1; y++) {
            int32_t rel = y - full_y0;
            if (rel < 0) rel = 0;
            if (rel > span) rel = span;
            uint8_t t = (uint8_t)((rel * 255) / span);
            uint32_t col = cpos::ui::blend_rgb(pal.wall_bot, pal.wall_top, t);
            uint32_t* row = cv.pixels + (uint64_t)y * cv.stride;
            for (int32_t x = x0; x < x1; x++) {
                row[x] = col;
            }
        }
    }

    void blit_surface(cpos::gui::Surface& dst, const uint32_t* src,
                      int32_t dx, int32_t dy, int32_t sw, int32_t sh) {
        int32_t min_x = (dst.clip_x0 > 0) ? dst.clip_x0 : 0;
        int32_t max_x = (dst.clip_x1 > 0 && dst.clip_x1 < dst.w) ? dst.clip_x1 : dst.w;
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

    void present_rect(uint32_t* lfb, const uint32_t* back, int32_t w, int32_t h, int32_t stride,
                      int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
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

    int32_t stride = (info.pitch >= info.width * 4) ? (int32_t)(info.pitch / 4) : (int32_t)info.width;
    uint64_t back_bytes = (uint64_t)stride * info.height * 4ULL;
    auto* back = static_cast<uint32_t*>(cpos::sys::mmap(back_bytes));
    if (!back) return 1;

    cpos::gui::Surface cv{ back, (int32_t)info.width, (int32_t)info.height, stride };

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font_ptr = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    int32_t tz_minutes = -300;
    bool use_24h = false;
    cpos::ui::load_time_config(&tz_minutes, &use_24h);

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

    cpos::ui::CursorImage cursor{};
    cpos::ui::load_cursor_bmp("1:/cpos/system/cursors/arrow.bmp", &cursor);
    int32_t cur_dirty_w = (cursor.valid() ? cursor.width : 16) + 8;
    int32_t cur_dirty_h = (cursor.valid() ? cursor.height : 16) + 8;

    for (;;) {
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

        cpos::sys::InputEvent ev{};
        while (cpos::sys::input_poll(&ev) > 0) {
            if (ev.type == cpos::sys::INPUT_KEY) {
                if (ev.dx == 1 && (ev.code == cpos::sys::KEY_LWIN || ev.code == cpos::sys::KEY_RWIN)) {
                    menu_open = !menu_open;
                    if (!menu_open) power_open = false;
                    mark_dirty(0, TOP_BAR_H, 290, 350);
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

                mark_dirty(old_mx - cursor.hot_x - 2, old_my - cursor.hot_y - 2, cur_dirty_w, cur_dirty_h);
                mark_dirty(mx - cursor.hot_x - 2, my - cursor.hot_y - 2, cur_dirty_w, cur_dirty_h);
                if (menu_open) mark_dirty(0, TOP_BAR_H, 290, 350);

                bool left = (ev.buttons & 1u) != 0;
                bool clicked = left && !prev_left;
                prev_left = left;

                if (!left) dragging = -1;
                if (dragging >= 0 && left && wins[dragging].used) {
                    ClientWin& w = wins[dragging];
                    mark_dirty(w.x - 8, w.y - 8, w.w + 16, w.h + TITLE_H + 16);
                    w.x = mx - drag_ox;
                    w.y = my - drag_oy;
                    if (w.y < TOP_BAR_H) w.y = TOP_BAR_H;
                    mark_dirty(w.x - 8, w.y - 8, w.w + 16, w.h + TITLE_H + 16);
                }

                if (clicked) {
                    if (hit(mx, my, 0, 0, 140, TOP_BAR_H)) {
                        menu_open = !menu_open;
                        if (!menu_open) power_open = false;
                        mark_dirty(0, TOP_BAR_H, 290, 350);
                        continue;
                    }

                    if (menu_open) {
                        int32_t my0 = TOP_BAR_H, mw = 280, mh = 340;
                        if (hit(mx, my, 0, my0, mw, mh)) {
                            if (hit(mx, my, 12, my0 + 48, 56, 56)) {
                                cpos::sys::spawn("1:/apps/ComputiOS/FileManager/fm.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, 76, my0 + 48, 56, 56)) {
                                cpos::sys::spawn("1:/apps/ComputiOS/Terminal/terminal.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, 140, my0 + 48, 56, 56)) {
                                cpos::sys::spawn("1:/apps/ComputiOS/Settings/settings.elf");
                                menu_open = power_open = false;
                            } else if (hit(mx, my, 204, my0 + 48, 56, 56)) {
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
                            mark_dirty(0, my0, mw + 8, mh + 8);
                            continue;
                        } else {
                            menu_open = power_open = false;
                            mark_dirty(0, my0, mw + 8, mh + 8);
                        }
                    }

                    int32_t bar_y = cv.h - BOTTOM_BAR_H;
                    int32_t btn_y = bar_y + 7;
                    int32_t btn_h = BOTTOM_BAR_H - 14;
                    if (my >= bar_y) {
                        DockEntry entries[MAX_WINDOWS + 4]{};
                        int count = build_dock_entries(wins, MAX_WINDOWS, z_order, z_count,
                                                       entries, MAX_WINDOWS + 4);
                        for (int i = 0; i < count; i++) {
                            if (!hit(mx, my, entries[i].x, btn_y, entries[i].w, btn_h)) continue;

                            if (entries[i].count == 0) {
                                if (entries[i].launch_path) {
                                    cpos::sys::spawn(entries[i].launch_path);
                                }
                            } else if (entries[i].count == 1) {
                                bring_to_front(entries[i].first_slot);
                                mark_all();
                            } else {
                                bring_to_front(entries[i].next_cycle_slot);
                                mark_all();
                            }
                            break;
                        }
                        continue;
                    }

                    for (int zi = z_count - 1; zi >= 0; zi--) {
                        int slot = z_order[zi];
                        ClientWin& w = wins[slot];
                        if (!hit(mx, my, w.x, w.y, w.w, w.h + TITLE_H)) continue;

                        bring_to_front(slot);
                        if (hit(mx, my, w.x + w.w - 30, w.y + 5, 24, 20)) {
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

            cpos::ui::ThemeMode new_mode = mode;
            cpos::ui::AccentColor new_accent = accent;
            cpos::ui::load_appearance(&new_mode, &new_accent);
            if (new_mode != mode || new_accent != accent) {
                mode = new_mode;
                accent = new_accent;
                pal = cpos::ui::make_palette(mode, accent);
                mark_all();
            }

            int32_t new_tz = tz_minutes;
            bool new_24h = use_24h;
            cpos::ui::load_time_config(&new_tz, &new_24h);
            if (new_tz != tz_minutes || new_24h != use_24h || rtc.minute != last_minute) {
                tz_minutes = new_tz;
                use_24h = new_24h;
                last_minute = rtc.minute;
                mark_dirty(cv.w - 260, 0, 260, TOP_BAR_H);
            }

            cpos::sys::FbInfo cur_fb{};
            if (cpos::sys::fb_info(&cur_fb) == 0 &&
                ((int32_t)cur_fb.width != cv.w || (int32_t)cur_fb.height != cv.h)) {
                int32_t new_stride = (cur_fb.pitch >= cur_fb.width * 4)
                                     ? (int32_t)(cur_fb.pitch / 4) : (int32_t)cur_fb.width;
                uint64_t new_bytes = (uint64_t)new_stride * cur_fb.height * 4ULL;
                auto* new_back = static_cast<uint32_t*>(cpos::sys::mmap(new_bytes));
                if (new_back) {
                    cpos::sys::munmap(back, back_bytes);
                    back = new_back;
                    back_bytes = new_bytes;
                    cv = { back, (int32_t)cur_fb.width, (int32_t)cur_fb.height, new_stride };
                    if (mx >= cv.w) mx = cv.w - 1;
                    if (my >= cv.h) my = cv.h - 1;
                    mark_all();
                }
            }
        }

        if (!dirty) {
            cpos::sys::yield();
            continue;
        }

        cv.set_clip(dx0, dy0, dx1, dy1);
        draw_wallpaper(cv, pal);

        // Desktop shortcuts
        for (int64_t i = 0; i < desk_count; i++) {
            int32_t ix = 28, iy = TOP_BAR_H + 24 + (int32_t)i * 88;
            bool is_dir = (desk_ents[i].type == cpos::sys::TYPE_DIR);
            cpos::ui::fill_alpha(cv, ix + 3, iy + 3, 48, 48, 0x000000, 90);
            cv.fill_rect(ix, iy, 48, 48, is_dir ? pal.accent_primary : pal.card_bg);
            cv.draw_rect(ix, iy, 48, 48, pal.border);
            cpos::ui::draw_label(cv, font_ptr, ix, iy + 54, desk_ents[i].name,
                                 pal.text_primary, 13.0f, 1);
        }

        // Client windows in Z-order
        for (int zi = 0; zi < z_count; zi++) {
            const ClientWin& w = wins[z_order[zi]];
            bool focused = (zi == z_count - 1);
            int32_t total_h = w.h + TITLE_H;

            cpos::ui::fill_alpha(cv, w.x + 5, w.y + 6, w.w, total_h, 0x000000, focused ? 110 : 65);

            cv.fill_rect(w.x, w.y, w.w, TITLE_H, focused ? pal.accent_primary : pal.sidebar_bg);
            cpos::ui::draw_label(cv, font_ptr, w.x + 12, w.y + 7, w.title,
                                 focused ? pal.accent_text : pal.text_primary, 15.0f, 2);

            cv.fill_rect(w.x + w.w - 30, w.y + 5, 24, 20, pal.danger);
            cpos::ui::draw_label(cv, font_ptr, w.x + w.w - 22, w.y + 7, "x", 0xFFFFFF, 15.0f, 2);

            blit_surface(cv, w.pixels, w.x, w.y + TITLE_H, w.w, w.h);
            cv.draw_rect(w.x - 1, w.y - 1, w.w + 2, total_h + 2, pal.border);
        }

        // Top bar
        cv.set_clip(0, 0, cv.w, cv.h);
        cv.fill_rect(0, 0, cv.w, TOP_BAR_H, pal.bar_bg);
        cv.fill_rect(0, TOP_BAR_H - 1, cv.w, 1, pal.bar_border);
        cpos::ui::draw_label(cv, font_ptr, 14, 8, "ComputiOS", pal.text_primary, 15.0f, 2);

        char clock_str[32];
        cpos::ui::format_clock_str(rtc, tz_minutes, use_24h, clock_str);
        int32_t clk_w = cpos::ui::measure_label(font_ptr, clock_str, 14.0f, 2);
        cpos::ui::draw_label(cv, font_ptr, cv.w - clk_w - 16, 9, clock_str,
                             pal.text_secondary, 14.0f, 2);

        // Launcher menu
        if (menu_open) {
            int32_t my0 = TOP_BAR_H, mw = 280, mh = 340;
            cpos::ui::fill_alpha(cv, 6, my0 + 6, mw, mh, 0x000000, 120);
            cv.fill_rect(0, my0, mw, mh, pal.win_bg);
            cv.draw_rect(0, my0, mw, mh, pal.border);
            cpos::ui::draw_label(cv, font_ptr, 16, my0 + 14, active_user,
                                 pal.text_primary, 15.0f, 2);

            struct Tile { int32_t x; const char* tag; };
            Tile tiles[4] = {
                { 12, "FM" },
                { 76, "TERM" },
                { 140, "SET" },
                { 204, "INFO" }
            };
            for (int t = 0; t < 4; t++) {
                bool hov = hit(mx, my, tiles[t].x, my0 + 48, 56, 56);
                cv.fill_rect(tiles[t].x, my0 + 48, 56, 56, hov ? pal.row_hover : pal.card_bg);
                cv.draw_rect(tiles[t].x, my0 + 48, 56, 56, hov ? pal.accent_primary : pal.border);
                int32_t tw = cpos::ui::measure_label(font_ptr, tiles[t].tag, 13.0f, 1);
                cpos::ui::draw_label(cv, font_ptr, tiles[t].x + (56 - tw) / 2, my0 + 69,
                                     tiles[t].tag, pal.text_primary, 13.0f, 1);
            }

            if (power_open) {
                int32_t py = my0 + mh - 40 - 96;
                cv.fill_rect(0, py, mw, 96, pal.sidebar_bg);
                cv.draw_rect(0, py, mw, 96, pal.border);
                cpos::ui::draw_label(cv, font_ptr, 16, py + 9, "Shut Down", pal.text_primary, 14.0f, 2);
                cpos::ui::draw_label(cv, font_ptr, 16, py + 41, "Restart", pal.text_primary, 14.0f, 2);
                cpos::ui::draw_label(cv, font_ptr, 16, py + 73, "Log Out", pal.text_primary, 14.0f, 2);
            }
            cv.fill_rect(0, my0 + mh - 40, mw, 40, pal.sidebar_bg);
            cv.draw_rect(0, my0 + mh - 40, mw, 40, pal.border);
            cpos::ui::draw_label(cv, font_ptr, 16, my0 + mh - 28, "Power Options",
                                 pal.text_primary, 14.0f, 2);
        }

        // Bottom taskbar (grouped by app title)
        int32_t bar_y = cv.h - BOTTOM_BAR_H;
        int32_t btn_y = bar_y + 7;
        int32_t btn_h = BOTTOM_BAR_H - 14;
        cv.fill_rect(0, bar_y, cv.w, BOTTOM_BAR_H, pal.bar_bg);
        cv.fill_rect(0, bar_y, cv.w, 1, pal.bar_border);

        DockEntry entries[MAX_WINDOWS + 4]{};
        int entry_count = build_dock_entries(wins, MAX_WINDOWS, z_order, z_count,
                                             entries, MAX_WINDOWS + 4);
        for (int i = 0; i < entry_count; i++) {
            bool hov = hit(mx, my, entries[i].x, btn_y, entries[i].w, btn_h);
            char btn_label[40];
            cpos::gui::str_copy(btn_label, entries[i].label, sizeof(btn_label));
            if (entries[i].count > 1) {
                int len = cpos::gui::str_len(btn_label);
                if (len + 4 < (int)sizeof(btn_label)) {
                    btn_label[len++] = ' ';
                    btn_label[len++] = '(';
                    btn_label[len++] = (char)('0' + (entries[i].count % 10));
                    btn_label[len++] = ')';
                    btn_label[len] = '\0';
                }
            }
            cpos::ui::draw_button(cv, font_ptr, pal, entries[i].x, btn_y,
                                 entries[i].w, btn_h, btn_label, hov, entries[i].any_focused);
            if (entries[i].count > 0) {
                cv.fill_rect(entries[i].x + 8, btn_y + btn_h - 3, entries[i].w - 16, 2,
                             entries[i].any_focused ? pal.accent_text : pal.accent_primary);
            }
        }

        cpos::ui::draw_cursor_image(cv, cursor, mx, my);
        present_rect(lfb, back, cv.w, cv.h, cv.stride, dx0, dy0, dx1, dy1);
        dirty = false;
    }
}