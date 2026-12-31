#include <cpos.h>
#include <stdint.h>
#include <cpos/audio.hpp>

namespace {
    constexpr int32_t TOP_PILL_Y = 10;
    constexpr int32_t TOP_PILL_H = 32;
    constexpr int32_t DOCK_H = 50;
    constexpr int32_t DOCK_MARGIN_B = 12;
    constexpr int32_t ORB_R = 25;
    constexpr int32_t TITLE_H = 32;
    constexpr int32_t MAX_WINDOWS = 16;

    constexpr int32_t DRAWER_W = 308;
    constexpr int32_t DRAWER_H = 436;

    constexpr int32_t HUB_W = 560;
    constexpr int32_t HUB_H = 404;

    constexpr uint64_t KEY_MOD_SHIFT = 1ULL << 0;
    constexpr uint64_t KEY_MOD_CAPS  = 1ULL << 1;
    constexpr uint64_t KEY_MOD_VALID = 1ULL << 7;

    struct AppDef {
        const char* title;
        const char* tag;
        const char* path;
        uint32_t top_col;
        uint32_t mid_col;
        uint32_t bot_col;
        uint32_t bdr_col;
        bool default_dock;
    };

    static constexpr int APP_COUNT = 7;
    static constexpr AppDef APP_CATALOG[APP_COUNT] = {
        { "File Manager", "FM", "1:/cpos/fm.elf", 0x6AC0FF, 0x2478CF, 0x18579E, 0xB8E2FF, true },
        { "Terminal", ">_", "1:/cpos/system/terminal.elf", 0xFFD87A, 0xD49428, 0xA86B14, 0xFFF0C2, true },
        { "Settings", "SET", "1:/cpos/system/settings.elf", 0x7DE38C, 0x2D9E4D, 0x1D7536, 0xC6F6CE, true },
        { "Text Editor", "ED",  "1:/cpos/system/editor.elf", 0xC8A8FF, 0x7A4CE0, 0x4E28A8, 0xEAD8FF, true },
        { "Calculator", "CAL", "1:/cpos/system/calc.elf", 0xFFB088, 0xE06830, 0xA84214, 0xFFE0CC, false },
        { "System Monitor", "MON", "1:/cpos/system/sysmon.elf", 0x7CF2E8, 0x1DA8A0, 0x106B68, 0xC8FFF8, false },
        { "About", "i", "1:/cpos/system/about.elf", 0xD8E4F0, 0x7A8E9E, 0x4A5B6B, 0xEEF5FC, false },
    };

    struct ClientWin {
        bool used;
        uint64_t id;
        uint32_t owner_pid;
        int64_t shm_id;
        int32_t x, y, w, h;
        int32_t saved_x, saved_y, saved_w, saved_h;
        bool minimized;
        uint8_t snap_state; // 0 = normal, 1 = left, 2 = right, 3 = maximized
        uint32_t* pixels;
        char title[32];
    };

    struct DockEntry {
        char label[32];
        char tag[6];
        const char* launch_path;
        int catalog_idx;
        bool pinned;
        uint32_t top_col, mid_col, bot_col, bdr_col;
        int32_t x;
        int32_t w;
        int count;
        bool any_focused;
        bool any_visible;
        int first_slot;
        int next_cycle_slot;
    };

    struct DockLayout {
        int32_t x, y, w, h;
        int32_t orb_cx, orb_cy;
        int32_t sep_x; // -1 if no separator
        int count;
        DockEntry entries[MAX_WINDOWS + APP_COUNT];
    };

    inline int32_t imin(int32_t a, int32_t b) { return a < b ? a : b; }
    inline int32_t imax(int32_t a, int32_t b) { return a > b ? a : b; }
    inline int32_t iclamp(int32_t v, int32_t lo, int32_t hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    char apply_caps_lock(char ch, bool caps) {
        if (!caps) return ch;
        if (ch >= 'a' && ch <= 'z') return static_cast<char>(ch - 'a' + 'A');
        if (ch >= 'A' && ch <= 'Z') return static_cast<char>(ch - 'A' + 'a');
        return ch;
    }

    inline uint32_t mix_rgb(uint32_t dst, uint32_t src, uint32_t a) {
        if (a == 0) return dst;
        if (a >= 255) return src & 0x00FFFFFFu;
        return cpos::ui::blend_rgb(src & 0x00FFFFFFu, dst & 0x00FFFFFFu, (uint8_t)a);
    }

    inline uint32_t add_white(uint32_t col, uint32_t a) {
        return mix_rgb(col, 0xFFFFFFu, a);
    }

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    bool hit_circle(int32_t mx, int32_t my, int32_t cx, int32_t cy, int32_t r) {
        int32_t dx = mx - cx, dy = my - cy;
        return (dx * dx + dy * dy) <= (r * r);
    }

    bool rects_overlap(int32_t ax0, int32_t ay0, int32_t ax1, int32_t ay1,
                       int32_t bx0, int32_t by0, int32_t bx1, int32_t by1) {
        return ax0 < bx1 && ax1 > bx0 && ay0 < by1 && ay1 > by0;
    }

    void get_clip_bounds(const cpos::gui::Surface& cv,
                         int32_t& cx0, int32_t& cy0, int32_t& cx1, int32_t& cy1) {
        cx0 = imax(0, cv.clip_x0);
        cy0 = imax(0, cv.clip_y0);
        cx1 = (cv.clip_x1 > 0 && cv.clip_x1 < cv.w) ? cv.clip_x1 : cv.w;
        cy1 = (cv.clip_y1 > 0 && cv.clip_y1 < cv.h) ? cv.clip_y1 : cv.h;
    }

    char to_lower_ch(char c) {
        return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }

    bool ends_with_ci(const char* s, const char* suf) {
        int sl = cpos::gui::str_len(s), fl = cpos::gui::str_len(suf);
        if (sl < fl) return false;
        for (int i = 0; i < fl; i++) {
            if (to_lower_ch(s[sl - fl + i]) != to_lower_ch(suf[i])) return false;
        }
        return true;
    }

    bool contains_ci(const char* hay, const char* needle) {
        if (!needle || !needle[0]) return true;
        if (!hay || !hay[0]) return false;
        int hl = cpos::gui::str_len(hay);
        int nl = cpos::gui::str_len(needle);
        if (nl > hl) return false;
        for (int i = 0; i <= hl - nl; i++) {
            bool ok = true;
            for (int j = 0; j < nl; j++) {
                if (to_lower_ch(hay[i + j]) != to_lower_ch(needle[j])) { ok = false; break; }
            }
            if (ok) return true;
        }
        return false;
    }

    void str_append(char* dst, int& p, int cap, const char* s) {
        while (*s && p < cap - 1) dst[p++] = *s++;
        dst[p] = '\0';
    }

    void u32_append(char* dst, int& p, int cap, uint32_t v, bool pad2) {
        char tmp[12];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; } }
        if (pad2 && len < 2 && p < cap - 1) dst[p++] = '0';
        for (int i = len - 1; i >= 0 && p < cap - 1; i--) dst[p++] = tmp[i];
        dst[p] = '\0';
    }

    void format_month_year(int year, int month, char* out, int cap) {
        static constexpr const char* MON[12] = {
            "January", "February", "March", "April", "May", "June",
            "July", "August", "September", "October", "November", "December"
        };
        int p = 0;
        out[0] = '\0';
        str_append(out, p, cap, MON[iclamp(month, 1, 12) - 1]);
        str_append(out, p, cap, " ");
        u32_append(out, p, cap, (uint32_t)year, false);
    }

    void launch_handoff(const char* handoff_file, const char* target, const char* app_elf) {
        int64_t fd = cpos::sys::open(handoff_file,
            cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd >= 0) {
            cpos::sys::write((uint64_t)fd, target, (uint64_t)cpos::gui::str_len(target));
            cpos::sys::close((uint64_t)fd);
        }
        cpos::sys::spawn(app_elf);
    }

    int find_catalog_by_title(const char* title) {
        for (int i = 0; i < APP_COUNT; i++) {
            if (cpos::gui::str_eq(APP_CATALOG[i].title, title)) return i;
        }
        return -1;
    }

    void build_dock_layout(const ClientWin wins[], int max_wins,
                           const int z_order[], int z_count,
                           const bool dock_pinned[APP_COUNT],
                           int32_t screen_w, int32_t screen_h,
                           DockLayout& dl) {
        dl.count = 0;
        dl.sep_x = -1;
        dl.h = DOCK_H;
        dl.y = screen_h - DOCK_H - DOCK_MARGIN_B;

        int top_slot = -1;
        for (int zi = z_count - 1; zi >= 0; zi--) {
            int s = z_order[zi];
            if (wins[s].used && !wins[s].minimized) {
                top_slot = s;
                break;
            }
        }

        auto populate_entry = [&](DockEntry& e, const char* label, const char* tag,
                                  const char* path, int cat_idx, bool pinned,
                                  uint32_t c0, uint32_t c1, uint32_t c2, uint32_t cb) {
            cpos::gui::str_copy(e.label, label, sizeof(e.label));
            cpos::gui::str_copy(e.tag, tag, sizeof(e.tag));
            e.launch_path = path;
            e.catalog_idx = cat_idx;
            e.pinned = pinned;
            e.top_col = c0; e.mid_col = c1; e.bot_col = c2; e.bdr_col = cb;
            e.w = 40;
            e.count = 0;
            e.any_focused = false;
            e.any_visible = false;
            e.first_slot = -1;
            e.next_cycle_slot = -1;

            bool found_top = false;
            for (int i = 0; i < max_wins; i++) {
                if (!wins[i].used || !cpos::gui::str_eq(wins[i].title, label)) continue;
                if (e.first_slot < 0) e.first_slot = i;
                e.count++;
                if (!wins[i].minimized) e.any_visible = true;
                if (i == top_slot) e.any_focused = true;
            }
            for (int zi = z_count - 1; zi >= 0; zi--) {
                int s = z_order[zi];
                if (wins[s].used && cpos::gui::str_eq(wins[s].title, label)) {
                    if (found_top) { e.next_cycle_slot = s; break; }
                    if (s == top_slot) found_top = true;
                }
            }
            if (e.next_cycle_slot < 0) e.next_cycle_slot = e.first_slot;
        };

        int pinned_count = 0;
        for (int i = 0; i < APP_COUNT; i++) {
            if (!dock_pinned[i]) continue;
            const AppDef& a = APP_CATALOG[i];
            populate_entry(dl.entries[dl.count++], a.title, a.tag, a.path, i, true,
                           a.top_col, a.mid_col, a.bot_col, a.bdr_col);
            pinned_count++;
        }

        int unpinned_count = 0;
        for (int i = 0; i < max_wins; i++) {
            if (!wins[i].used) continue;
            bool already = false;
            for (int k = 0; k < dl.count; k++) {
                if (cpos::gui::str_eq(dl.entries[k].label, wins[i].title)) {
                    already = true;
                    break;
                }
            }
            if (already) continue;

            int ci = find_catalog_by_title(wins[i].title);
            if (ci >= 0) {
                const AppDef& a = APP_CATALOG[ci];
                populate_entry(dl.entries[dl.count++], a.title, a.tag, a.path, ci, false,
                               a.top_col, a.mid_col, a.bot_col, a.bdr_col);
            } else {
                char tag[4] = { wins[i].title[0] ? wins[i].title[0] : 'A',
                                wins[i].title[1] ? wins[i].title[1] : '\0', '\0', '\0' };
                populate_entry(dl.entries[dl.count++], wins[i].title, tag, nullptr, -1, false,
                               0x93C5FD, 0x3B82F6, 0x1D4ED8, 0xDBEAFE);
            }
            unpinned_count++;
        }

        constexpr int32_t LEFT_PAD = 60;
        constexpr int32_t ITEM_W = 40;
        constexpr int32_t ITEM_GAP = 8;
        constexpr int32_t SEP_W = 14;
        constexpr int32_t RIGHT_PAD = 16;

        int32_t content_w = 0;
        if (dl.count > 0) {
            content_w = dl.count * ITEM_W + (dl.count - 1) * ITEM_GAP;
            if (pinned_count > 0 && unpinned_count > 0) content_w += SEP_W;
        }
        dl.w = imax(104, LEFT_PAD + content_w + RIGHT_PAD);
        dl.x = (screen_w - dl.w) / 2;
        dl.orb_cx = dl.x + ORB_R;
        dl.orb_cy = dl.y + ORB_R;

        int32_t cur_x = dl.x + LEFT_PAD;
        for (int i = 0; i < dl.count; i++) {
            if (i == pinned_count && pinned_count > 0 && unpinned_count > 0) {
                dl.sep_x = cur_x + 2;
                cur_x += SEP_W;
            }
            dl.entries[i].x = cur_x;
            cur_x += ITEM_W + ITEM_GAP;
        }
    }

    void blit_surface_rounded(cpos::gui::Surface& dst, const uint32_t* src,
                              int32_t dx, int32_t dy, int32_t sw, int32_t sh,
                              int32_t title_h, int32_t radius) {
        int32_t min_x, min_y, max_x, max_y;
        get_clip_bounds(dst, min_x, min_y, max_x, max_y);

        int32_t sy0 = (dy < min_y) ? (min_y - dy) : 0;
        int32_t sy1 = (dy + sh > max_y) ? (max_y - dy) : sh;
        int32_t sx0 = (dx < min_x) ? (min_x - dx) : 0;
        int32_t sx1 = (dx + sw > max_x) ? (max_x - dx) : sw;
        int32_t count = sx1 - sx0;
        if (count <= 0 || sy0 >= sy1) return;

        int32_t fw = sw + 4;
        int32_t fh = title_h + sh + 2;
        int32_t corner_start_sy = sh - radius;

        for (int32_t sy = sy0; sy < sy1; sy++) {
            uint32_t* drow = dst.pixels + (uint64_t)(dy + sy) * dst.stride + (dx + sx0);
            const uint32_t* srow = src + (uint64_t)sy * sw + sx0;

            if (sy < corner_start_sy) {
                uint64_t n = (uint64_t)count;
                asm volatile("rep movsl" : "+D"(drow), "+S"(srow), "+c"(n) :: "memory");
            } else {
                int32_t ly = title_h + sy;
                for (int32_t i = 0; i < count; i++) {
                    int32_t sx = sx0 + i;
                    if (sx >= radius && sx < sw - radius) {
                        drow[i] = srow[i];
                    } else if (cpos::ui::rounded_pixel_zone(sx + 2, ly, fw, fh, radius, true, true) >= 3) {
                        drow[i] = srow[i];
                    }
                }
            }
        }
    }

    void draw_window_frame_border(cpos::gui::Surface& cv,
                                  int32_t fx, int32_t fy, int32_t fw, int32_t fh,
                                  int32_t radius, bool focused, uint32_t accent_col) {
        int32_t cx0, cy0, cx1, cy1;
        get_clip_bounds(cv, cx0, cy0, cx1, cy1);
        int32_t rx0 = imax(fx, cx0), ry0 = imax(fy, cy0);
        int32_t rx1 = imin(fx + fw, cx1), ry1 = imin(fy + fh, cy1);
        if (rx0 >= rx1 || ry0 >= ry1) return;

        uint32_t inner_tint = focused ? mix_rgb(0xFFFFFFu, accent_col, 95u) : 0xD0DFEEu;
        uint32_t side_inner_a = focused ? 120u : 60u;

        auto paint_px = [&](uint32_t* drow, int32_t px, int32_t lx, int32_t ly) {
            int zone = cpos::ui::rounded_pixel_zone(lx, ly, fw, fh, radius, true, true);
            if (zone == 1) {
                drow[px] = mix_rgb(drow[px], 0x050A12u, 215u);
            } else if (zone == 2) {
                if (ly <= 2) {
                    drow[px] = add_white(drow[px], focused ? 140u : 85u);
                } else {
                    drow[px] = mix_rgb(drow[px], inner_tint, side_inner_a);
                }
            }
        };

        for (int32_t py = ry0; py < ry1; py++) {
            int32_t ly = py - fy;
            uint32_t* drow = cv.pixels + (uint64_t)py * cv.stride;

            if (ly < radius || ly >= fh - radius) {
                for (int32_t px = rx0; px < rx1; px++) {
                    paint_px(drow, px, px - fx, ly);
                }
            } else {
                int32_t edge_xs[4] = { fx, fx + 1, fx + fw - 2, fx + fw - 1 };
                for (int e = 0; e < 4; e++) {
                    int32_t px = edge_xs[e];
                    if (px >= rx0 && px < rx1) paint_px(drow, px, px - fx, ly);
                }
            }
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

    enum VolIconIdx : int {
        VOL_ICON_NONE = 0,
        VOL_ICON_MUTE = 1,
        VOL_ICON_LOW  = 2,
        VOL_ICON_MID  = 3,
        VOL_ICON_HIGH = 4,
        VOL_ICON_COUNT = 5
    };

    struct AudioState {
        bool online = false;
        bool muted = false;
        int32_t volume = 67;
        int64_t service_pid = -1;
        int missed_pings = 0;
    };

    int pick_vol_icon(const AudioState& a) {
        if (!a.online) return VOL_ICON_NONE;
        if (a.muted || a.volume <= 0) return VOL_ICON_MUTE;
        if (a.volume <= 30) return VOL_ICON_LOW;
        if (a.volume <= 60) return VOL_ICON_MID;
        return VOL_ICON_HIGH;
    }

    void draw_fallback_vol_icon(cpos::gui::Surface& cv, int idx, int32_t dx, int32_t dy, bool dark_glyph) {
        uint32_t spk = (idx == VOL_ICON_NONE) ? 0x8A99A8u : (dark_glyph ? 0x1E293Bu : 0xF2F7FCu);
        uint32_t wav = dark_glyph ? 0x0284C7u : 0xD8F2FFu;
        cv.fill_rect(dx + 2, dy + 7, 4, 6, spk);
        cv.fill_rect(dx + 6, dy + 5, 2, 10, spk);
        cv.fill_rect(dx + 8, dy + 3, 2, 14, spk);

        if (idx == VOL_ICON_NONE) {
            cv.fill_rect(dx + 12, dy + 5, 6, 10, 0xFFB830u);
            cv.fill_rect(dx + 14, dy + 7, 2, 4, 0x121822u);
            cv.fill_rect(dx + 14, dy + 12, 2, 2, 0x121822u);
        } else if (idx == VOL_ICON_MUTE) {
            for (int i = 0; i < 6; i++) {
                cv.fill_rect(dx + 12 + i, dy + 7 + i, 2, 2, 0xFF4D4Du);
                cv.fill_rect(dx + 17 - i, dy + 7 + i, 2, 2, 0xFF4D4Du);
            }
        } else {
            if (idx >= VOL_ICON_LOW)  cv.fill_rect(dx + 12, dy + 8, 2, 4, wav);
            if (idx >= VOL_ICON_MID)  cv.fill_rect(dx + 15, dy + 6, 2, 8, wav);
            if (idx >= VOL_ICON_HIGH) cv.fill_rect(dx + 18, dy + 4, 2, 12, wav);
        }
    }

    int64_t lookup_audio_pid() {
        return cpos::sys::service_find(audio::SERVICE_NAME);
    }

    bool audio_poll(AudioState& a) {
        bool prev_online = a.online;
        a.service_pid = lookup_audio_pid();
        if (a.service_pid <= 0) {
            a.online = false;
            a.missed_pings = 0;
            return prev_online != a.online;
        }

        cpos::sys::IpcMessage ping{};
        ping.type = audio::MSG_PING;
        if (cpos::sys::ipc_send((uint32_t)a.service_pid, &ping) < 0) {
            a.online = false;
            a.service_pid = -1;
            a.missed_pings = 0;
            return prev_online != a.online;
        }

        if (++a.missed_pings >= 4) {
            a.online = false;
        }
        return prev_online != a.online;
    }

    void audio_push_volume(AudioState& a) {
        if (a.service_pid <= 0) a.service_pid = lookup_audio_pid();
        if (a.service_pid <= 0) { a.online = false; return; }
        cpos::sys::IpcMessage m{};
        m.type = audio::MSG_SET_VOLUME;
        m.a0 = (uint64_t)iclamp(a.volume, 0, 100);
        if (cpos::sys::ipc_send((uint32_t)a.service_pid, &m) < 0) {
            a.online = false;
            a.service_pid = -1;
        }
    }

    void audio_push_mute(AudioState& a) {
        if (a.service_pid <= 0) a.service_pid = lookup_audio_pid();
        if (a.service_pid <= 0) { a.online = false; return; }
        cpos::sys::IpcMessage m{};
        m.type = audio::MSG_SET_MUTE;
        m.a0 = a.muted ? 1ULL : 0ULL;
        if (cpos::sys::ipc_send((uint32_t)a.service_pid, &m) < 0) {
            a.online = false;
            a.service_pid = -1;
        }
    }

    void audio_play_ding(AudioState& a) {
        if (!a.online || a.muted || a.volume <= 0) return;
        if (a.service_pid <= 0) a.service_pid = lookup_audio_pid();
        if (a.service_pid <= 0) { a.online = false; return; }

        cpos::sys::IpcMessage m1{};
        m1.type = audio::MSG_TONE;
        m1.a0 = 784;
        m1.a1 = 50;
        if (cpos::sys::ipc_send((uint32_t)a.service_pid, &m1) < 0) {
            a.online = false;
            a.service_pid = -1;
            return;
        }
        cpos::sys::IpcMessage m2{};
        m2.type = audio::MSG_TONE;
        m2.a0 = 1047;
        m2.a1 = 90;
        cpos::sys::ipc_send((uint32_t)a.service_pid, &m2);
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
    auto* wall_buf = static_cast<uint32_t*>(cpos::sys::mmap(back_bytes));
    if (!back || !wall_buf) return 1;

    cpos::ui::BlurBuffers blur{};
    cpos::ui::alloc_blur_buffers(blur, (int32_t)info.width, (int32_t)info.height);

    cpos::gui::Surface cv{ back, (int32_t)info.width, (int32_t)info.height, stride };

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font_ptr = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    static constexpr const char* VOL_ICON_PATHS[VOL_ICON_COUNT] = {
        "1:/cpos/icons/vol-none.bmp",
        "1:/cpos/icons/vol-mute.bmp",
        "1:/cpos/icons/vol-low.bmp",
        "1:/cpos/icons/vol-mid.bmp",
        "1:/cpos/icons/vol-high.bmp"
    };
    cpos::ui::Bitmap vol_icons[VOL_ICON_COUNT] = {};
    for (int i = 0; i < VOL_ICON_COUNT; i++) {
        cpos::ui::load_bmp(VOL_ICON_PATHS[i], &vol_icons[i]);
    }

    cpos::ui::Bitmap wall_bmp{};
    char wall_path[128] = {};
    cpos::ui::load_wallpaper_config(wall_path, sizeof(wall_path));

    auto load_current_wallpaper = [&]() {
        cpos::ui::free_bmp(&wall_bmp);
        if (wall_path[0] && wall_path[1] == ':' && wall_path[2] == '/') {
            cpos::ui::load_bmp(wall_path, &wall_bmp);
        }
        cpos::ui::build_wallpaper(wall_buf, cv.w, cv.h, cv.stride, mode, pal, wall_path, wall_bmp);
    };
    load_current_wallpaper();

    int32_t tz_minutes = -300;
    bool use_24h = false;
    cpos::ui::load_time_config(&tz_minutes, &use_24h);

    char active_user[32] = {};
    cpos::gui::get_active_user(active_user, sizeof(active_user));
    if (!active_user[0]) cpos::gui::str_copy(active_user, "User", sizeof(active_user));

    cpos::ui::Bitmap user_avatar{};
    {
        char av_path[128] = {};
        cpos::ui::load_user_avatar(active_user, av_path, sizeof(av_path));
        cpos::ui::load_bmp(av_path, &user_avatar);
    }

    char desktop_dir[128] = {};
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

    bool dock_pinned[APP_COUNT] = {};
    for (int i = 0; i < APP_COUNT; i++) dock_pinned[i] = APP_CATALOG[i].default_dock;

    int recents[5] = { 0, 1, 3, 2, 5 };
    int recent_count = 5;
    auto push_recent = [&](int cat_idx) {
        if (cat_idx < 0 || cat_idx >= APP_COUNT) return;
        int pos = -1;
        for (int i = 0; i < recent_count; i++) {
            if (recents[i] == cat_idx) { pos = i; break; }
        }
        if (pos == 0) return;
        if (pos > 0) {
            for (int i = pos; i > 0; i--) recents[i] = recents[i - 1];
            recents[0] = cat_idx;
        } else {
            int n = (recent_count < 5) ? recent_count : 4;
            for (int i = n; i > 0; i--) recents[i] = recents[i - 1];
            recents[0] = cat_idx;
            if (recent_count < 5) recent_count++;
        }
    };

    auto launch_catalog_app = [&](int cat_idx) {
        if (cat_idx < 0 || cat_idx >= APP_COUNT) return;
        push_recent(cat_idx);
        cpos::sys::spawn(APP_CATALOG[cat_idx].path);
    };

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

    auto top_visible_slot = [&]() -> int {
        for (int zi = z_count - 1; zi >= 0; zi--) {
            int s = z_order[zi];
            if (wins[s].used && !wins[s].minimized) return s;
        }
        return -1;
    };

    auto close_window = [&](int slot, bool notify_client) {
        if (!wins[slot].used) return;
        if (notify_client) {
            cpos::sys::IpcMessage m{};
            m.type = cpos::sys::MSG_WIN_CLOSE;
            m.a0 = wins[slot].id;
            cpos::sys::ipc_send(wins[slot].owner_pid, &m);
        }
        if (wins[slot].shm_id > 0 && wins[slot].pixels) {
            cpos::sys::shm_unmap(wins[slot].shm_id, wins[slot].pixels);
        }
        wins[slot] = {};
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
    bool prev_right = false;
    bool lshift = false;
    bool rshift = false;
    bool shift = false;
    bool caps_lock = false;

    bool hub_open = false;
    bool user_pop_open = false;
    bool power_pop_open = false;
    bool drawer_open = false;

    char hub_search[32] = {};
    int hub_search_len = 0;

    int dragging = -1;
    int32_t drag_ox = 0, drag_oy = 0;
    int32_t drag_start_mx = 0, drag_start_my = 0;
    uint8_t snap_preview = 0;

    bool prev_orb_hov = false;
    bool prev_top_hov = false;
    int prev_dock_hov = -1;
    int prev_close_hov = -1;
    int prev_title_btn_hov = -1;

    int selected_desk = -1;
    uint64_t last_desk_click_ms = 0;
    int last_desk_click_idx = -1;

    cpos::sys::RtcTime rtc{};
    cpos::sys::get_time(&rtc);
    uint8_t last_minute = rtc.minute;
    uint8_t last_second = rtc.second;
    int32_t cal_view_year = 2026;
    int32_t cal_view_month = 12;

    AudioState audio{};
    bool audio_en = true;
    cpos::ui::load_audio_config(&audio_en, &audio.volume);
    audio.muted = !audio_en;
    audio_poll(audio);
    bool vol_dragging = false;

    auto get_local_time = [&]() {
        cpos::sys::RtcTime loc = rtc;
        cpos::ui::apply_tz_offset(&loc, tz_minutes);
        return loc;
    };

    {
        cpos::sys::RtcTime loc = get_local_time();
        cal_view_year = loc.year;
        cal_view_month = loc.month;
    }

    int64_t inbox_h = cpos::sys::ipc_inbox_handle();
    int64_t input_h = cpos::sys::ob_open("\\Events\\Input", cpos::sys::OB_RIGHT_READ);
    uint32_t wait_handles[2] = {};
    uint32_t wait_count = 0;
    if (inbox_h > 0) wait_handles[wait_count++] = static_cast<uint32_t>(inbox_h);
    if (input_h > 0) wait_handles[wait_count++] = static_cast<uint32_t>(input_h);

    uint64_t last_poll_ms = cpos::sys::uptime_ms();
    uint64_t last_sec_ms = last_poll_ms;
    uint64_t last_win_check_ms = last_poll_ms;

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

    auto get_hub_rect = [&](int32_t& hx, int32_t& hy) {
        hx = (cv.w - HUB_W) / 2;
        int32_t avail_top = TOP_PILL_Y + TOP_PILL_H + 46;
        int32_t avail_bot = cv.h - DOCK_H - DOCK_MARGIN_B - 14;
        hy = avail_top + (avail_bot - avail_top - HUB_H) / 2;
        if (hy < avail_top) hy = avail_top;
    };

    auto get_top_pill_rect = [&](int32_t& px, int32_t& pw) {
        cpos::sys::RtcTime loc = get_local_time();
        char tstr[24];
        cpos::ui::format_time_only(loc, use_24h, false, tstr, sizeof(tstr));
        int32_t tw = cpos::ui::measure_label(font_ptr, tstr, 13.5f, 1);
        pw = 16 + 20 + 10 + 1 + 10 + tw + 16;
        px = (cv.w - pw) / 2;
    };

    auto get_drawer_rect = [&](int32_t& rx, int32_t& ry) {
        rx = (cv.w - DRAWER_W) / 2;
        ry = TOP_PILL_Y + TOP_PILL_H + 8;
    };

    auto apply_snap = [&](int slot, uint8_t target_snap) {
        if (slot < 0 || slot >= MAX_WINDOWS || !wins[slot].used) return;
        ClientWin& w = wins[slot];
        int32_t work_top = TOP_PILL_Y + TOP_PILL_H + 8;
        int32_t work_bot = cv.h - DOCK_H - DOCK_MARGIN_B - 8;
        int32_t work_h = imax(160, work_bot - work_top);

        if (target_snap == 0) {
            if (w.snap_state == 0) return;
            w.snap_state = 0;
            w.x = w.saved_x;
            w.y = w.saved_y;
            if (w.y < work_top) w.y = work_top;

            cpos::sys::IpcMessage rm{};
            rm.type = cpos::sys::MSG_WIN_RESIZE;
            rm.a0 = w.id;
            rm.a1 = static_cast<uint64_t>(w.saved_w);
            rm.a2 = static_cast<uint64_t>(w.saved_h);
            cpos::sys::ipc_send(w.owner_pid, &rm);
            mark_all();
            return;
        }

        if (w.snap_state == 0) {
            w.saved_x = w.x;
            w.saved_y = w.y;
            w.saved_w = w.w;
            w.saved_h = w.h;
        }
        w.snap_state = target_snap;
        w.minimized = false;

        int32_t req_w = w.w;
        int32_t req_h = imax(120, work_h - TITLE_H - 2);
        if (target_snap == 1) {
            req_w = imax(200, (cv.w / 2) - 8);
            w.x = 6;
            w.y = work_top;
        } else if (target_snap == 2) {
            req_w = imax(200, cv.w - (cv.w / 2) - 8);
            w.x = cv.w - w.w - 6;
            w.y = work_top;
        } else if (target_snap == 3) {
            req_w = imax(200, cv.w - 12);
            w.x = 6;
            w.y = work_top;
        }

        cpos::sys::IpcMessage rm{};
        rm.type = cpos::sys::MSG_WIN_RESIZE;
        rm.a0 = w.id;
        rm.a1 = static_cast<uint64_t>(req_w);
        rm.a2 = static_cast<uint64_t>(req_h);
        cpos::sys::ipc_send(w.owner_pid, &rm);
        mark_all();
    };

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
                w = {};
                w.used = true;
                w.id = next_win_id++;
                w.owner_pid = msg.sender_pid;
                w.shm_id = static_cast<int64_t>(msg.a2);
                w.w = (int32_t)msg.a0;
                w.h = (int32_t)msg.a1;
                w.x = 180 + (cascade % 6) * 38;
                w.y = 66 + (cascade % 6) * 30;
                w.saved_x = w.x;
                w.saved_y = w.y;
                w.saved_w = w.w;
                w.saved_h = w.h;
                w.minimized = false;
                w.snap_state = 0;
                w.pixels = px;
                cpos::gui::str_copy(w.title, msg.text, sizeof(w.title));
                cascade++;

                int ci = find_catalog_by_title(w.title);
                if (ci >= 0) push_recent(ci);

                z_order[z_count++] = slot;

                cpos::sys::IpcMessage rep{};
                rep.type = cpos::sys::MSG_WIN_CREATED;
                rep.a0 = w.id;
                cpos::sys::ipc_send(w.owner_pid, &rep);
                mark_all();
            } else if (msg.type == cpos::sys::MSG_WIN_PRESENT) {
                for (int i = 0; i < MAX_WINDOWS; i++) {
                    if (wins[i].used && wins[i].id == msg.a0 && wins[i].owner_pid == msg.sender_pid) {
                        if (!wins[i].minimized) {
                            mark_dirty(wins[i].x - 2, wins[i].y + TITLE_H, wins[i].w + 4, wins[i].h + 2);
                        }
                        break;
                    }
                }
            } else if (msg.type == cpos::sys::MSG_WIN_SURFACE) {
                for (int i = 0; i < MAX_WINDOWS; i++) {
                    if (wins[i].used && wins[i].id == msg.a0 && wins[i].owner_pid == msg.sender_pid) {
                        int64_t new_shm = static_cast<int64_t>(msg.a3);
                        auto* new_px = static_cast<uint32_t*>(cpos::sys::shm_map(new_shm));
                        if (!new_px) break;
                        if (wins[i].shm_id > 0 && wins[i].pixels) {
                            cpos::sys::shm_unmap(wins[i].shm_id, wins[i].pixels);
                        }
                        wins[i].shm_id = new_shm;
                        wins[i].pixels = new_px;
                        wins[i].w = static_cast<int32_t>(msg.a1);
                        wins[i].h = static_cast<int32_t>(msg.a2);
                        int32_t work_top = TOP_PILL_Y + TOP_PILL_H + 8;
                        if (wins[i].snap_state == 1) {
                            wins[i].x = 6;
                            wins[i].y = work_top;
                        } else if (wins[i].snap_state == 2) {
                            wins[i].x = cv.w - wins[i].w - 6;
                            wins[i].y = work_top;
                        } else if (wins[i].snap_state == 3) {
                            wins[i].x = (cv.w - wins[i].w) / 2;
                            if (wins[i].x < 6) wins[i].x = 6;
                            wins[i].y = work_top;
                        }
                        mark_all();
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
            } else if (msg.type == audio::MSG_PONG) {
                bool was_online = audio.online;
                int32_t new_vol = iclamp((int32_t)msg.a0, 0, 100);
                bool new_muted = (msg.a1 != 0);
                audio.online = true;
                audio.missed_pings = 0;

                bool changed = !was_online;
                if (!vol_dragging) {
                    if (audio.volume != new_vol) { audio.volume = new_vol; changed = true; }
                    if (audio.muted != new_muted) { audio.muted = new_muted; changed = true; }
                }
                if (changed) {
                    int32_t px, pw;
                    get_top_pill_rect(px, pw);
                    mark_dirty(px - 14, 0, pw + 28, TOP_PILL_Y + TOP_PILL_H + 14);
                    if (drawer_open) {
                        int32_t rx, ry;
                        get_drawer_rect(rx, ry);
                        mark_dirty(rx - 12, ry - 12, DRAWER_W + 24, DRAWER_H + 24);
                    }
                }
            } else if (msg.type == cpos::sys::MSG_THEME_CHANGED) {
                mode = (msg.a0 == static_cast<uint64_t>(cpos::ui::ThemeMode::Light))
                       ? cpos::ui::ThemeMode::Light : cpos::ui::ThemeMode::Dark;
                if (msg.a1 <= static_cast<uint64_t>(cpos::ui::AccentColor::Gold)) {
                    accent = static_cast<cpos::ui::AccentColor>(msg.a1);
                } else {
                    cpos::ui::load_appearance(&mode, &accent);
                }
                pal = cpos::ui::make_palette(mode, accent);

                char new_wall[128] = {};
                cpos::ui::load_wallpaper_config(new_wall, sizeof(new_wall));
                if (!cpos::gui::str_eq(new_wall, wall_path)) {
                    cpos::gui::str_copy(wall_path, new_wall, sizeof(wall_path));
                    load_current_wallpaper();
                } else if (!wall_bmp.valid()) {
                    cpos::ui::build_wallpaper(wall_buf, cv.w, cv.h, cv.stride, mode, pal, wall_path, wall_bmp);
                }
                mark_all();
            }
        }

        DockLayout dock{};
        build_dock_layout(wins, MAX_WINDOWS, z_order, z_count, dock_pinned, cv.w, cv.h, dock);

        cpos::sys::InputEvent ev{};
        while (cpos::sys::input_poll(&ev) > 0) {
            if (ev.type == cpos::sys::INPUT_KEY) {
                uint32_t code = ev.code;
                bool pressed = (ev.dx != 0);

                // Track global Shift & Caps Lock without swallowing the events from client apps
                if (code == 0x2A) lshift = pressed;
                else if (code == 0x36) rshift = pressed;
                shift = lshift || rshift;
                if (pressed && code == 0x3A) caps_lock = !caps_lock;

                if (pressed && (code == cpos::sys::KEY_LWIN || code == cpos::sys::KEY_RWIN)) {
                    hub_open = !hub_open;
                    user_pop_open = false;
                    power_pop_open = false;
                    hub_search[0] = '\0';
                    hub_search_len = 0;
                    if (hub_open) {
                        drawer_open = false;
                        vol_dragging = false;
                    }
                    mark_all();
                    continue;
                }

                if (pressed && code == 0x01 && (hub_open || drawer_open)) {
                    hub_open = false;
                    user_pop_open = false;
                    power_pop_open = false;
                    drawer_open = false;
                    vol_dragging = false;
                    hub_search[0] = '\0';
                    hub_search_len = 0;
                    mark_all();
                    continue;
                }

                if (hub_open) {
                    if (!pressed) continue;
                    char ch = apply_caps_lock(cpos::gui::scancode_to_ascii(code, shift), caps_lock);
                    if (ch == '\n') {
                        for (int i = 0; i < APP_COUNT; i++) {
                            if (contains_ci(APP_CATALOG[i].title, hub_search)) {
                                launch_catalog_app(i);
                                hub_open = user_pop_open = power_pop_open = false;
                                hub_search[0] = '\0';
                                hub_search_len = 0;
                                mark_all();
                                break;
                            }
                        }
                    } else if (ch == '\b') {
                        if (hub_search_len > 0) {
                            hub_search[--hub_search_len] = '\0';
                            mark_all();
                        }
                    } else if (ch >= 32 && hub_search_len < 28) {
                        hub_search[hub_search_len++] = ch;
                        hub_search[hub_search_len] = '\0';
                        mark_all();
                    }
                    continue;
                }

                int top_slot = top_visible_slot();
                if (top_slot >= 0) {
                    ClientWin& top = wins[top_slot];
                    cpos::sys::IpcMessage km{};
                    km.type = cpos::sys::MSG_KEY_EVENT;
                    km.a0 = ev.code;
                    km.a1 = static_cast<uint64_t>(ev.dx);
                    km.a2 = KEY_MOD_VALID
                          | (shift ? KEY_MOD_SHIFT : 0ULL)
                          | (caps_lock ? KEY_MOD_CAPS : 0ULL);
                    cpos::sys::ipc_send(top.owner_pid, &km);
                }
            } else if (ev.type == cpos::sys::INPUT_MOUSE) {
                int32_t old_mx = mx, old_my = my;
                mx = iclamp(mx + ev.dx, 0, cv.w - 1);
                my = iclamp(my + ev.dy, 0, cv.h - 1);

                mark_dirty(old_mx - cursor.hot_x - 2, old_my - cursor.hot_y - 2, cur_dirty_w, cur_dirty_h);
                mark_dirty(mx - cursor.hot_x - 2, my - cursor.hot_y - 2, cur_dirty_w, cur_dirty_h);

                int32_t tp_x, tp_w;
                get_top_pill_rect(tp_x, tp_w);
                int32_t dr_x, dr_y;
                get_drawer_rect(dr_x, dr_y);
                int32_t hub_x, hub_y;
                get_hub_rect(hub_x, hub_y);

                if (hub_open) mark_dirty(hub_x - 16, hub_y - 44, HUB_W + 32, HUB_H + 64);
                if (drawer_open) mark_dirty(dr_x - 12, dr_y - 12, DRAWER_W + 24, DRAWER_H + 24);

                bool top_hov = hit(mx, my, tp_x, TOP_PILL_Y, tp_w, TOP_PILL_H);
                if (top_hov != prev_top_hov) {
                    prev_top_hov = top_hov;
                    mark_dirty(tp_x - 14, 0, tp_w + 28, TOP_PILL_Y + TOP_PILL_H + 14);
                }

                bool orb_hov = hit_circle(mx, my, dock.orb_cx, dock.orb_cy, ORB_R + 3);
                if (orb_hov != prev_orb_hov) {
                    prev_orb_hov = orb_hov;
                    mark_dirty(dock.x - 24, dock.y - 38, dock.w + 48, dock.h + 56);
                }

                int dock_hov = -1;
                for (int i = 0; i < dock.count; i++) {
                    if (hit(mx, my, dock.entries[i].x, dock.y + 5, dock.entries[i].w, 40)) {
                        dock_hov = i;
                        break;
                    }
                }
                if (dock_hov != prev_dock_hov) {
                    prev_dock_hov = dock_hov;
                    mark_dirty(dock.x - 40, dock.y - 40, dock.w + 80, dock.h + 56);
                }

                int close_hov = -1;
                int btn_hov = -1;
                if (!hub_open && !drawer_open) {
                    for (int zi = z_count - 1; zi >= 0; zi--) {
                        int slot = z_order[zi];
                        const ClientWin& w = wins[slot];
                        if (w.minimized) continue;
                        if (hit(mx, my, w.x, w.y, w.w, w.h + TITLE_H)) {
                            if (hit(mx, my, w.x + w.w - 34, w.y + 6, 28, 20)) { close_hov = slot; btn_hov = 0; }
                            else if (hit(mx, my, w.x + w.w - 66, w.y + 6, 28, 20)) { close_hov = slot; btn_hov = 1; }
                            else if (hit(mx, my, w.x + w.w - 98, w.y + 6, 28, 20)) { close_hov = slot; btn_hov = 2; }
                            break;
                        }
                    }
                }
                if (close_hov != prev_close_hov || btn_hov != prev_title_btn_hov) {
                    if (prev_close_hov >= 0 && wins[prev_close_hov].used && !wins[prev_close_hov].minimized) {
                        mark_dirty(wins[prev_close_hov].x - 2, wins[prev_close_hov].y,
                                   wins[prev_close_hov].w + 4, TITLE_H);
                    }
                    if (close_hov >= 0 && wins[close_hov].used && !wins[close_hov].minimized) {
                        mark_dirty(wins[close_hov].x - 2, wins[close_hov].y,
                                   wins[close_hov].w + 4, TITLE_H);
                    }
                    prev_close_hov = close_hov;
                    prev_title_btn_hov = btn_hov;
                }

                bool left = (ev.buttons & 1u) != 0;
                bool right = (ev.buttons & 2u) != 0;
                bool clicked = left && !prev_left;
                bool right_clicked = right && !prev_right;
                prev_left = left;
                prev_right = right;

                if (right_clicked) {
                    for (int i = 0; i < dock.count; i++) {
                        if (hit(mx, my, dock.entries[i].x, dock.y + 5, dock.entries[i].w, 40)) {
                            int ci = dock.entries[i].catalog_idx;
                            if (ci >= 0 && ci < APP_COUNT) {
                                dock_pinned[ci] = !dock_pinned[ci];
                                mark_all();
                            }
                            break;
                        }
                    }
                }

                if (!left && dragging >= 0) {
                    int drop_slot = dragging;
                    uint8_t drop_snap = snap_preview;
                    dragging = -1;
                    snap_preview = 0;
                    if (drop_snap != 0 && wins[drop_slot].used) {
                        apply_snap(drop_slot, drop_snap);
                    } else {
                        mark_all();
                    }
                }
                if (dragging >= 0 && left && wins[dragging].used) {
                    ClientWin& w = wins[dragging];
                    if (w.snap_state != 0) {
                        int32_t ddx = mx - drag_start_mx;
                        int32_t ddy = my - drag_start_my;
                        if (ddx < 0) ddx = -ddx;
                        if (ddy < 0) ddy = -ddy;
                        if (ddx > 10 || ddy > 10) {
                            int32_t rel_x = (w.w > 0) ? ((drag_ox * w.saved_w) / w.w) : (w.saved_w / 2);
                            drag_ox = iclamp(rel_x, 40, imax(40, w.saved_w - 110));
                            w.snap_state = 0;
                            cpos::sys::IpcMessage rm{};
                            rm.type = cpos::sys::MSG_WIN_RESIZE;
                            rm.a0 = w.id;
                            rm.a1 = static_cast<uint64_t>(w.saved_w);
                            rm.a2 = static_cast<uint64_t>(w.saved_h);
                            cpos::sys::ipc_send(w.owner_pid, &rm);
                            mark_all();
                        }
                    }

                    if (w.snap_state == 0) {
                        mark_dirty(w.x - 14, w.y - 14, w.w + 32, w.h + TITLE_H + 32);
                        w.x = mx - drag_ox;
                        w.y = my - drag_oy;
                        if (w.y < 0) w.y = 0;
                        mark_dirty(w.x - 14, w.y - 14, w.w + 32, w.h + TITLE_H + 32);

                        uint8_t next_snap = 0;
                        if (mx <= 10) next_snap = 1;
                        else if (mx >= cv.w - 11) next_snap = 2;
                        else if (my <= 8) next_snap = 3;

                        if (next_snap != snap_preview) {
                            snap_preview = next_snap;
                            mark_all();
                        }
                    }
                }

                int32_t slider_x = dr_x + 58;
                int32_t slider_y = dr_y + 102;
                int32_t slider_w = DRAWER_W - 74;
                int32_t slider_h = 26;

                if (!left && vol_dragging) {
                    vol_dragging = false;
                    cpos::ui::save_audio_config(!audio.muted, audio.volume);
                    audio_play_ding(audio);
                }
                if (vol_dragging && left && drawer_open && audio.online) {
                    int32_t pct = iclamp(((mx - slider_x) * 100 + slider_w / 2) / slider_w, 0, 100);
                    if (pct != audio.volume || (pct > 0 && audio.muted)) {
                        audio.volume = pct;
                        if (pct > 0 && audio.muted) {
                            audio.muted = false;
                            audio_push_mute(audio);
                            cpos::ui::save_audio_config(!audio.muted, audio.volume);
                        }
                        audio_push_volume(audio);
                        mark_dirty(tp_x - 14, 0, tp_w + 28, TOP_PILL_Y + TOP_PILL_H + 14);
                        mark_dirty(dr_x - 12, dr_y - 12, DRAWER_W + 24, DRAWER_H + 24);
                    }
                }

                if (clicked) {
                    if (hit(mx, my, tp_x, TOP_PILL_Y, tp_w, TOP_PILL_H)) {
                        drawer_open = !drawer_open;
                        vol_dragging = false;
                        if (drawer_open) {
                            hub_open = user_pop_open = power_pop_open = false;
                            cpos::sys::get_time(&rtc);
                            last_second = rtc.second;
                            cpos::sys::RtcTime loc = get_local_time();
                            cal_view_year = loc.year;
                            cal_view_month = loc.month;
                            audio_poll(audio);
                        }
                        mark_all();
                        continue;
                    }

                    if (hit_circle(mx, my, dock.orb_cx, dock.orb_cy, ORB_R + 3)) {
                        hub_open = !hub_open;
                        user_pop_open = power_pop_open = false;
                        hub_search[0] = '\0';
                        hub_search_len = 0;
                        if (hub_open) {
                            drawer_open = false;
                            vol_dragging = false;
                        }
                        mark_all();
                        continue;
                    }

                    if (drawer_open) {
                        if (hit(mx, my, dr_x, dr_y, DRAWER_W, DRAWER_H)) {
                            if (audio.online) {
                                if (hit(mx, my, dr_x + 14, slider_y, 34, 26)) {
                                    audio.muted = !audio.muted;
                                    if (!audio.muted && audio.volume == 0) {
                                        audio.volume = 30;
                                        audio_push_volume(audio);
                                    }
                                    audio_push_mute(audio);
                                    cpos::ui::save_audio_config(!audio.muted, audio.volume);
                                } else if (hit(mx, my, slider_x - 6, slider_y, slider_w + 12, slider_h)) {
                                    vol_dragging = true;
                                    int32_t pct = iclamp(((mx - slider_x) * 100 + slider_w / 2) / slider_w, 0, 100);
                                    audio.volume = pct;
                                    if (pct > 0 && audio.muted) {
                                        audio.muted = false;
                                        audio_push_mute(audio);
                                    }
                                    audio_push_volume(audio);
                                }
                            } else if (hit(mx, my, dr_x + DRAWER_W - 84, dr_y + 102, 70, 26)) {
                                audio_poll(audio);
                            }

                            if (hit(mx, my, dr_x + 14, dr_y + 148, DRAWER_W - 28, 30)) {
                                mode = (mode == cpos::ui::ThemeMode::Dark)
                                       ? cpos::ui::ThemeMode::Light : cpos::ui::ThemeMode::Dark;
                                pal = cpos::ui::make_palette(mode, accent);
                                cpos::ui::save_appearance(mode, accent);
                                if (!wall_bmp.valid()) {
                                    cpos::ui::build_wallpaper(wall_buf, cv.w, cv.h, cv.stride,
                                                              mode, pal, wall_path, wall_bmp);
                                }
                                mark_all();
                                continue;
                            }

                            int32_t nav_y = dr_y + 198;
                            if (hit(mx, my, dr_x + 14, nav_y, 26, 24)) {
                                if (--cal_view_month < 1) { cal_view_month = 12; cal_view_year--; }
                            } else if (hit(mx, my, dr_x + DRAWER_W - 40, nav_y, 26, 24)) {
                                if (++cal_view_month > 12) { cal_view_month = 1; cal_view_year++; }
                            } else if (hit(mx, my, dr_x + 44, nav_y, DRAWER_W - 88, 24)) {
                                cpos::sys::RtcTime loc = get_local_time();
                                cal_view_year = loc.year;
                                cal_view_month = loc.month;
                            }

                            mark_dirty(tp_x - 14, 0, tp_w + 28, TOP_PILL_Y + TOP_PILL_H + 14);
                            mark_dirty(dr_x - 12, dr_y - 12, DRAWER_W + 24, DRAWER_H + 24);
                            continue;
                        } else {
                            drawer_open = false;
                            vol_dragging = false;
                            mark_all();
                        }
                    }

                    if (hub_open) {
                        int32_t footer_y = hub_y + HUB_H - 44;
                        int32_t ubtn_x = hub_x + 348;
                        int32_t pbtn_x = hub_x + 452;

                        if (user_pop_open && hit(mx, my, ubtn_x - 18, footer_y - 78, 132, 72)) {
                            for (int i = 0; i < MAX_WINDOWS; i++) {
                                if (wins[i].used) close_window(i, true);
                            }
                            cpos::sys::spawn("1:/cpos/system/login.elf");
                            return 0;
                        }
                        if (power_pop_open && hit(mx, my, pbtn_x - 42, footer_y - 78, 132, 72)) {
                            if (my < footer_y - 42) {
                                cpos::sys::power(cpos::sys::POWER_RESTART);
                            } else {
                                cpos::sys::power(cpos::sys::POWER_SHUTDOWN);
                            }
                            continue;
                        }

                        if (hit(mx, my, hub_x, hub_y - 34, HUB_W, HUB_H + 34)) {
                            if (hit(mx, my, ubtn_x, footer_y, 96, 32)) {
                                user_pop_open = !user_pop_open;
                                power_pop_open = false;
                                mark_all();
                                continue;
                            }
                            if (hit(mx, my, pbtn_x, footer_y, 90, 32)) {
                                power_pop_open = !power_pop_open;
                                user_pop_open = false;
                                mark_all();
                                continue;
                            }

                            user_pop_open = false;
                            power_pop_open = false;

                            int shown = 0;
                            bool launched = false;
                            for (int i = 0; i < APP_COUNT && shown < 8; i++) {
                                if (!contains_ci(APP_CATALOG[i].title, hub_search)) continue;
                                int col = shown % 2;
                                int row = shown / 2;
                                int32_t tx = hub_x + 18 + col * 128;
                                int32_t ty = hub_y + 100 + row * 56;
                                if (hit(mx, my, tx, ty, 120, 46)) {
                                    launch_catalog_app(i);
                                    hub_open = false;
                                    hub_search[0] = '\0';
                                    hub_search_len = 0;
                                    launched = true;
                                    break;
                                }
                                shown++;
                            }

                            if (!launched) {
                                int rshown = 0;
                                for (int r = 0; r < recent_count && rshown < 5; r++) {
                                    int ci = recents[r];
                                    if (!contains_ci(APP_CATALOG[ci].title, hub_search)) continue;
                                    int32_t rx = hub_x + 294;
                                    int32_t ry = hub_y + 100 + rshown * 46;
                                    if (hit(mx, my, rx, ry, 248, 40)) {
                                        launch_catalog_app(ci);
                                        hub_open = false;
                                        hub_search[0] = '\0';
                                        hub_search_len = 0;
                                        break;
                                    }
                                    rshown++;
                                }
                            }
                            mark_all();
                            continue;
                        } else {
                            hub_open = user_pop_open = power_pop_open = false;
                            hub_search[0] = '\0';
                            hub_search_len = 0;
                            mark_all();
                        }
                    }

                    if (hit(mx, my, dock.x, dock.y, dock.w, dock.h)) {
                        for (int i = 0; i < dock.count; i++) {
                            if (!hit(mx, my, dock.entries[i].x, dock.y + 5, dock.entries[i].w, 40)) continue;
                            if (dock.entries[i].count == 0) {
                                if (dock.entries[i].catalog_idx >= 0) {
                                    launch_catalog_app(dock.entries[i].catalog_idx);
                                } else if (dock.entries[i].launch_path) {
                                    cpos::sys::spawn(dock.entries[i].launch_path);
                                }
                            } else if (dock.entries[i].count == 1) {
                                int s = dock.entries[i].first_slot;
                                if (wins[s].minimized) {
                                    wins[s].minimized = false;
                                    bring_to_front(s);
                                } else if (dock.entries[i].any_focused) {
                                    wins[s].minimized = true;
                                } else {
                                    bring_to_front(s);
                                }
                                mark_all();
                            } else {
                                int s = dock.entries[i].any_visible
                                        ? dock.entries[i].next_cycle_slot
                                        : dock.entries[i].first_slot;
                                wins[s].minimized = false;
                                bring_to_front(s);
                                mark_all();
                            }
                            break;
                        }
                        continue;
                    }

                    bool hit_win = false;
                    for (int zi = z_count - 1; zi >= 0; zi--) {
                        int slot = z_order[zi];
                        ClientWin& w = wins[slot];
                        if (w.minimized) continue;
                        if (!hit(mx, my, w.x, w.y, w.w, w.h + TITLE_H)) continue;

                        hit_win = true;
                        selected_desk = -1;
                        bring_to_front(slot);
                        if (hit(mx, my, w.x + w.w - 34, w.y + 6, 28, 20)) {
                            close_window(slot, true);
                            mark_all();
                        } else if (hit(mx, my, w.x + w.w - 66, w.y + 6, 28, 20)) {
                            apply_snap(slot, (w.snap_state == 3) ? 0 : 3);
                        } else if (hit(mx, my, w.x + w.w - 98, w.y + 6, 28, 20)) {
                            w.minimized = true;
                            mark_all();
                        } else if (hit(mx, my, w.x, w.y, w.w, TITLE_H)) {
                            dragging = slot;
                            drag_ox = mx - w.x;
                            drag_oy = my - w.y;
                            drag_start_mx = mx;
                            drag_start_my = my;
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

                    if (!hit_win) {
                        int hit_d = -1;
                        for (int64_t i = 0; i < desk_count; i++) {
                            int32_t ix = 24, iy = 58 + (int32_t)i * 88;
                            if (hit(mx, my, ix - 4, iy - 4, 76, 76)) {
                                hit_d = (int)i;
                                break;
                            }
                        }
                        if (hit_d >= 0) {
                            uint64_t now = cpos::sys::uptime_ms();
                            if (hit_d == last_desk_click_idx && (now - last_desk_click_ms) < 500) {
                                char full[192] = {};
                                int p = 0;
                                str_append(full, p, sizeof(full), desktop_dir);
                                str_append(full, p, sizeof(full), "/");
                                str_append(full, p, sizeof(full), desk_ents[hit_d].name);
                                if (desk_ents[hit_d].type == cpos::sys::TYPE_DIR) {
                                    launch_handoff("1:/cpos/system/fm_open.txt", full, "1:/cpos/fm.elf");
                                } else if (ends_with_ci(desk_ents[hit_d].name, ".cmd")) {
                                    launch_handoff("1:/cpos/system/term_open.txt", full, "1:/cpos/system/terminal.elf");
                                } else {
                                    launch_handoff("1:/cpos/system/editor_open.txt", full, "1:/cpos/system/editor.elf");
                                }
                                last_desk_click_idx = -1;
                            } else {
                                selected_desk = hit_d;
                                last_desk_click_idx = hit_d;
                                last_desk_click_ms = now;
                            }
                            mark_all();
                        } else if (selected_desk >= 0) {
                            selected_desk = -1;
                            mark_all();
                        }
                    }
                }
            }
        }

        uint64_t now_ms = cpos::sys::uptime_ms();

        if (drawer_open && (now_ms - last_sec_ms >= 250)) {
            last_sec_ms = now_ms;
            cpos::sys::get_time(&rtc);
            if (rtc.second != last_second || rtc.minute != last_minute) {
                last_second = rtc.second;
                if (rtc.minute != last_minute) {
                    last_minute = rtc.minute;
                    int32_t tp_x, tp_w;
                    get_top_pill_rect(tp_x, tp_w);
                    mark_dirty(tp_x - 14, 0, tp_w + 28, TOP_PILL_Y + TOP_PILL_H + 14);
                }
                int32_t dr_x, dr_y;
                get_drawer_rect(dr_x, dr_y);
                mark_dirty(dr_x - 12, dr_y - 12, DRAWER_W + 24, DRAWER_H + 24);
            }
        }

        if (z_count > 0 && (now_ms - last_win_check_ms >= 500)) {
            last_win_check_ms = now_ms;
            cpos::sys::ProcInfo plist[32]{};
            int64_t pcnt = cpos::sys::proc_list(plist, 32);
            if (pcnt > 0) {
                bool closed_any = false;
                for (int i = 0; i < MAX_WINDOWS; i++) {
                    if (!wins[i].used) continue;
                    bool alive = false;
                    for (int64_t k = 0; k < pcnt; k++) {
                        if (plist[k].pid == wins[i].owner_pid) { alive = true; break; }
                    }
                    if (!alive) {
                        close_window(i, false);
                        closed_any = true;
                    }
                }
                if (closed_any) mark_all();
            }
        }

        if (now_ms - last_poll_ms >= 1000) {
            last_poll_ms = now_ms;
            cpos::sys::get_time(&rtc);

            int32_t new_tz = tz_minutes;
            bool new_24h = use_24h;
            cpos::ui::load_time_config(&new_tz, &new_24h);
            if (new_tz != tz_minutes || new_24h != use_24h || rtc.minute != last_minute) {
                tz_minutes = new_tz;
                use_24h = new_24h;
                last_minute = rtc.minute;
                last_second = rtc.second;
                int32_t tp_x, tp_w;
                get_top_pill_rect(tp_x, tp_w);
                mark_dirty(tp_x - 24, 0, tp_w + 48, TOP_PILL_Y + TOP_PILL_H + 16);
                if (drawer_open) {
                    int32_t dr_x, dr_y;
                    get_drawer_rect(dr_x, dr_y);
                    mark_dirty(dr_x - 12, dr_y - 12, DRAWER_W + 24, DRAWER_H + 24);
                }
            }

            cpos::sys::FbInfo cur_fb{};
            if (cpos::sys::fb_info(&cur_fb) == 0 &&
                ((int32_t)cur_fb.width != cv.w || (int32_t)cur_fb.height != cv.h)) {
                int32_t new_stride = (cur_fb.pitch >= cur_fb.width * 4)
                                     ? (int32_t)(cur_fb.pitch / 4) : (int32_t)cur_fb.width;
                uint64_t new_bytes = (uint64_t)new_stride * cur_fb.height * 4ULL;
                auto* new_back = static_cast<uint32_t*>(cpos::sys::mmap(new_bytes));
                auto* new_wall = static_cast<uint32_t*>(cpos::sys::mmap(new_bytes));
                if (new_back && new_wall) {
                    cpos::sys::munmap(back, back_bytes);
                    cpos::sys::munmap(wall_buf, back_bytes);
                    back = new_back;
                    wall_buf = new_wall;
                    back_bytes = new_bytes;
                    cv = { back, (int32_t)cur_fb.width, (int32_t)cur_fb.height, new_stride };
                    cpos::ui::alloc_blur_buffers(blur, cv.w, cv.h);
                    cpos::ui::build_wallpaper(wall_buf, cv.w, cv.h, cv.stride, mode, pal, wall_path, wall_bmp);
                    mx = iclamp(mx, 0, cv.w - 1);
                    my = iclamp(my, 0, cv.h - 1);
                    mark_all();
                } else {
                    if (new_back) cpos::sys::munmap(new_back, new_bytes);
                    if (new_wall) cpos::sys::munmap(new_wall, new_bytes);
                }
            }

            if (audio_poll(audio)) {
                int32_t tp_x, tp_w;
                get_top_pill_rect(tp_x, tp_w);
                mark_dirty(tp_x - 14, 0, tp_w + 28, TOP_PILL_Y + TOP_PILL_H + 14);
                if (drawer_open) {
                    int32_t dr_x, dr_y;
                    get_drawer_rect(dr_x, dr_y);
                    mark_dirty(dr_x - 12, dr_y - 12, DRAWER_W + 24, DRAWER_H + 24);
                }
            }

            if (desk_ents) {
                static cpos::sys::DirEntry tmp_desk[16];
                int64_t nc = cpos::sys::readdir(desktop_dir, tmp_desk, 16);
                if (nc < 0) nc = 0;
                bool desk_changed = (nc != desk_count);
                for (int64_t i = 0; !desk_changed && i < nc; i++) {
                    if (tmp_desk[i].type != desk_ents[i].type ||
                        !cpos::gui::str_eq(tmp_desk[i].name, desk_ents[i].name)) {
                        desk_changed = true;
                    }
                }
                if (desk_changed) {
                    for (int64_t i = 0; i < nc; i++) desk_ents[i] = tmp_desk[i];
                    desk_count = nc;
                    mark_all();
                }
            }
        }

        if (!dirty) {
            if (inbox_h > 0 && input_h > 0) {
                uint64_t timeout = drawer_open ? 200ULL : 500ULL;
                cpos::sys::wait_any(wait_handles, 2, timeout);
            } else {
                cpos::sys::yield();
            }
            continue;
        }

        build_dock_layout(wins, MAX_WINDOWS, z_order, z_count, dock_pinned, cv.w, cv.h, dock);

        int32_t tp_x, tp_w;
        get_top_pill_rect(tp_x, tp_w);
        int32_t dr_x, dr_y;
        get_drawer_rect(dr_x, dr_y);
        int32_t hub_x, hub_y;
        get_hub_rect(hub_x, hub_y);

        auto include_rect = [&](int32_t x, int32_t y, int32_t w, int32_t h) -> bool {
            int32_t x0 = imax(0, x), y0 = imax(0, y);
            int32_t x1 = imin(cv.w, x + w), y1 = imin(cv.h, y + h);
            if (x0 >= x1 || y0 >= y1) return false;
            bool ch = false;
            if (x0 < dx0) { dx0 = x0; ch = true; }
            if (y0 < dy0) { dy0 = y0; ch = true; }
            if (x1 > dx1) { dx1 = x1; ch = true; }
            if (y1 > dy1) { dy1 = y1; ch = true; }
            return ch;
        };

        for (int iter = 0; iter < 4; iter++) {
            bool ch = false;
            if (rects_overlap(dx0, dy0, dx1, dy1, tp_x - 14, TOP_PILL_Y - 8, tp_x + tp_w + 14, TOP_PILL_Y + TOP_PILL_H + 14)) {
                ch |= include_rect(tp_x - 14, TOP_PILL_Y - 8, tp_w + 28, TOP_PILL_H + 22);
            }
            if (rects_overlap(dx0, dy0, dx1, dy1, dock.x - 28, dock.y - 36, dock.x + dock.w + 28, cv.h)) {
                ch |= include_rect(dock.x - 28, dock.y - 36, dock.w + 56, cv.h - (dock.y - 36));
            }
            if (drawer_open && rects_overlap(dx0, dy0, dx1, dy1, dr_x - 12, dr_y - 12, dr_x + DRAWER_W + 12, dr_y + DRAWER_H + 12)) {
                ch |= include_rect(dr_x - 12, dr_y - 12, DRAWER_W + 24, DRAWER_H + 24);
            }
            if (hub_open && rects_overlap(dx0, dy0, dx1, dy1, hub_x - 14, hub_y - 44, hub_x + HUB_W + 14, hub_y + HUB_H + 18)) {
                ch |= include_rect(hub_x - 14, hub_y - 44, HUB_W + 28, HUB_H + 62);
            }
            for (int zi = 0; zi < z_count; zi++) {
                const ClientWin& w = wins[z_order[zi]];
                if (w.minimized) continue;
                if (rects_overlap(dx0, dy0, dx1, dy1, w.x - 2, w.y, w.x + w.w + 2, w.y + TITLE_H)) {
                    ch |= include_rect(w.x - 2, w.y, w.w + 4, TITLE_H);
                }
            }
            if (!ch) break;
        }

        cv.set_clip(dx0, dy0, dx1, dy1);
        cpos::ui::blit_wallpaper(cv, wall_buf);

        bool light_mode = (mode == cpos::ui::ThemeMode::Light);
        uint32_t glass_slate = light_mode ? 0xE2ECF7u : 0x0C1320u;
        uint32_t pill_tint   = mix_rgb(glass_slate, pal.accent_primary, light_mode ? 38u : 45u);
        uint8_t  pill_a      = light_mode ? 175u : 178u;
        uint32_t fly_tint    = mix_rgb(light_mode ? 0xEDF4FCu : 0x0B1220u, pal.accent_primary, light_mode ? 32u : 42u);
        uint8_t  fly_a       = light_mode ? 192u : 196u;

        uint32_t act_top = mix_rgb(pal.accent_primary, 0xFFFFFFu, 120u);
        uint32_t act_mid = pal.accent_primary;
        uint32_t act_bot = mix_rgb(pal.accent_primary, 0x000000u, 85u);
        uint32_t act_bdr = mix_rgb(pal.accent_primary, 0xFFFFFFu, 155u);

        uint32_t hov_top = mix_rgb(pal.accent_primary, 0xFFFFFFu, 145u);
        uint32_t hov_mid = mix_rgb(pal.accent_primary, light_mode ? 0xFFFFFFu : pill_tint, light_mode ? 55u : 75u);
        uint32_t hov_bot = mix_rgb(pal.accent_primary, 0x000000u, 95u);
        uint32_t hov_bdr = mix_rgb(pal.accent_primary, 0xFFFFFFu, 150u);

        uint32_t idle_top = mix_rgb(pill_tint, 0xFFFFFFu, light_mode ? 190u : 65u);
        uint32_t idle_mid = mix_rgb(pill_tint, light_mode ? 0xFFFFFFu : 0x000000u, light_mode ? 95u : 25u);
        uint32_t idle_bot = mix_rgb(pill_tint, 0x000000u, light_mode ? 35u : 90u);
        uint32_t idle_bdr = mix_rgb(pill_tint, light_mode ? 0x000000u : 0xFFFFFFu, light_mode ? 70u : 95u);

        uint32_t chrome_fg  = light_mode ? 0x0F1C2Bu : 0xF8FAFCu;
        uint32_t chrome_dim = light_mode ? 0x4A6075u : 0x9CB2C9u;
        uint32_t chrome_out = light_mode ? 0x8BA0B5u : 0x5A7088u;
        uint32_t accent_hi  = light_mode ? mix_rgb(pal.accent_primary, 0x000000u, 45u)
                                         : mix_rgb(pal.accent_primary, 0xFFFFFFu, 155u);
        uint32_t div_col    = light_mode ? 0x000000u : 0xFFFFFFu;
        uint8_t  div_a      = light_mode ? 32u : 45u;

        auto draw_chrome_label = [&](int32_t lx, int32_t ly, const char* txt,
                                     uint32_t col, float sz, int32_t fb, bool on_accent = false) {
            if (!light_mode || on_accent) {
                cpos::ui::draw_shadow_label(cv, font_ptr, lx, ly, txt, col, sz, fb);
            } else {
                cpos::ui::draw_label(cv, font_ptr, lx, ly, txt, col, sz, fb);
            }
        };

        // 1. Desktop Icons
        for (int64_t i = 0; i < desk_count; i++) {
            int32_t ix = 26, iy = 58 + (int32_t)i * 88;
            bool is_dir = (desk_ents[i].type == cpos::sys::TYPE_DIR);
            bool is_cmd = !is_dir && ends_with_ci(desk_ents[i].name, ".cmd");
            if (selected_desk == (int)i) {
                cpos::ui::draw_aero_pill(cv, ix - 8, iy - 6, 72, 76,
                                         hov_top, hov_mid, hov_bot, hov_bdr, 120, 10);
            }
            cpos::ui::draw_soft_shadow(cv, ix + 4, iy, 48, 48, false, 11);
            if (is_dir) {
                cpos::ui::draw_aero_pill(cv, ix + 4, iy, 48, 48, 0xFFD87A, 0xD49428, 0x9C6210, 0xFFF0C0, 235, 11);
            } else if (is_cmd) {
                cpos::ui::draw_aero_pill(cv, ix + 4, iy, 48, 48, 0x7CF2A8, 0x20A858, 0x106B38, 0xC8FFDC, 235, 11);
                cpos::ui::draw_shadow_label(cv, font_ptr, ix + 16, iy + 15, ">_", 0xFFFFFFu, 16.0f, 2);
            } else {
                cpos::ui::draw_aero_pill(cv, ix + 4, iy, 48, 48, 0x80C8FF, 0x2B7CD6, 0x164E94, 0xCFE8FF, 235, 11);
            }
            int32_t lw = cpos::ui::measure_label(font_ptr, desk_ents[i].name, 12.5f, 1);
            cpos::ui::draw_shadow_label(cv, font_ptr, ix + 28 - lw / 2, iy + 54,
                                        desk_ents[i].name, 0xF8FAFCu, 12.5f, 1);
        }

        // 2. Snap Live Preview Overlay
        if (dragging >= 0 && snap_preview != 0) {
            int32_t work_top = TOP_PILL_Y + TOP_PILL_H + 8;
            int32_t work_bot = cv.h - DOCK_H - DOCK_MARGIN_B - 8;
            int32_t work_h = imax(160, work_bot - work_top);
            int32_t px = 6, py = work_top, pw = cv.w - 12, ph = work_h;
            if (snap_preview == 1) {
                pw = (cv.w / 2) - 10;
            } else if (snap_preview == 2) {
                px = (cv.w / 2) + 4;
                pw = cv.w - (cv.w / 2) - 10;
            }
            cpos::ui::fill_alpha(cv, px, py, pw, ph, pal.accent_primary, 70);
            cpos::ui::fill_alpha(cv, px + 2, py + 2, pw - 4, ph - 4, 0xFFFFFFu, 30);
            cv.draw_rect(px, py, pw, ph, 0xFFFFFFu);
            cv.draw_rect(px + 1, py + 1, pw - 2, ph - 2, pal.accent_primary);
        }

        // 3. Client Windows in Z-order
        int focus_slot = top_visible_slot();
        for (int zi = 0; zi < z_count; zi++) {
            int slot = z_order[zi];
            const ClientWin& w = wins[slot];
            if (w.minimized) continue;
            bool focused = (slot == focus_slot);

            constexpr int32_t WIN_R = 9;
            int32_t fx = w.x - 2;
            int32_t fy = w.y;
            int32_t fw = w.w + 4;
            int32_t fh = TITLE_H + w.h + 2;

            cpos::ui::draw_soft_shadow(cv, fx, fy, fw, fh, focused, WIN_R);

            uint32_t tb_tint = focused ? mix_rgb(glass_slate, pal.accent_primary, 95u) : glass_slate;
            uint8_t tb_a = focused ? (light_mode ? 165u : 162u) : (light_mode ? 130u : 138u);
            cpos::ui::draw_aero_glass(cv, blur, fx, fy, fw, TITLE_H,
                                      tb_tint, tb_a, WIN_R, true, false, true, focused, false);

            cpos::ui::fill_alpha(cv, w.x, w.y + TITLE_H - 1, w.w, 1, 0x000000u, 115);

            uint32_t title_col = focused ? (light_mode ? 0x0F1C2Bu : 0xFFFFFFu)
                                         : (light_mode ? 0x4A6075u : 0xC8D6E6u);
            draw_chrome_label(w.x + 12, w.y + 8, w.title, title_col, 14.5f, 2, false);

            int32_t nbx = w.x + w.w - 98;
            int32_t mbx = w.x + w.w - 66;
            int32_t cbx = w.x + w.w - 34;
            int32_t bby = w.y + 6;
            bool n_hov = (prev_close_hov == slot && prev_title_btn_hov == 2);
            bool m_hov = (prev_close_hov == slot && prev_title_btn_hov == 1);
            bool c_hov = (prev_close_hov == slot && prev_title_btn_hov == 0);

            cpos::ui::draw_aero_pill(cv, nbx, bby, 28, 20,
                                     n_hov ? hov_top : idle_top,
                                     n_hov ? hov_mid : idle_mid,
                                     n_hov ? hov_bot : idle_bot,
                                     n_hov ? hov_bdr : idle_bdr,
                                     n_hov ? 225 : (focused ? 170 : 120), 5);
            cv.fill_rect(nbx + 9, bby + 13, 10, 2, 0xFFFFFFu);

            cpos::ui::draw_aero_pill(cv, mbx, bby, 28, 20,
                                     m_hov ? hov_top : idle_top,
                                     m_hov ? hov_mid : idle_mid,
                                     m_hov ? hov_bot : idle_bot,
                                     m_hov ? hov_bdr : idle_bdr,
                                     m_hov ? 225 : (focused ? 170 : 120), 5);
            if (w.snap_state == 3) {
                cv.draw_rect(mbx + 11, bby + 5, 8, 6, 0xFFFFFFu);
                cv.draw_rect(mbx + 8, bby + 8, 8, 6, 0xFFFFFFu);
            } else {
                cv.draw_rect(mbx + 9, bby + 6, 10, 8, 0xFFFFFFu);
                cv.fill_rect(mbx + 9, bby + 7, 10, 1, 0xFFFFFFu);
            }

            if (focused || c_hov) {
                cpos::ui::draw_aero_pill(cv, cbx, bby, 28, 20,
                                         c_hov ? 0xFF8A8A : 0xE66464,
                                         c_hov ? 0xE03030 : 0xB82828,
                                         c_hov ? 0xA81414 : 0x821414,
                                         0xFFCCCC, 235, 5);
            } else {
                cpos::ui::draw_aero_pill(cv, cbx, bby, 28, 20,
                                         0x7A8C9E, 0x4A5B6E, 0x2C3846, 0xA8BCD0, 170, 5);
            }
            cpos::ui::draw_shadow_label(cv, font_ptr, cbx + 10, bby + 2, "x", 0xFFFFFFu, 14.0f, 2);

            blit_surface_rounded(cv, w.pixels, w.x, w.y + TITLE_H, w.w, w.h, TITLE_H, WIN_R);
            draw_window_frame_border(cv, fx, fy, fw, fh, WIN_R, focused, pal.accent_primary);
        }

        // 4. Slim Floating Top Status Pill
        if (rects_overlap(dx0, dy0, dx1, dy1, tp_x - 14, TOP_PILL_Y - 8, tp_x + tp_w + 14, TOP_PILL_Y + TOP_PILL_H + 14)) {
            cpos::ui::draw_soft_shadow(cv, tp_x, TOP_PILL_Y, tp_w, TOP_PILL_H, drawer_open, 16);
            uint32_t tp_col = (drawer_open || prev_top_hov) ? mix_rgb(pill_tint, pal.accent_primary, 65u) : pill_tint;
            cpos::ui::draw_aero_glass(cv, blur, tp_x, TOP_PILL_Y, tp_w, TOP_PILL_H,
                                      tp_col, pill_a, 16, true, true, true, false, true);

            int vidx = pick_vol_icon(audio);
            int32_t ix = tp_x + 16;
            if (vol_icons[vidx].valid()) {
                int32_t iy = TOP_PILL_Y + (TOP_PILL_H - vol_icons[vidx].height) / 2;
                cpos::ui::draw_bitmap(cv, vol_icons[vidx], ix, iy);
            } else {
                draw_fallback_vol_icon(cv, vidx, ix, TOP_PILL_Y + 6, light_mode);
            }

            cpos::ui::fill_alpha(cv, tp_x + 46, TOP_PILL_Y + 9, 1, 14, div_col, div_a + 18);

            cpos::sys::RtcTime loc = get_local_time();
            char tstr[24];
            cpos::ui::format_time_only(loc, use_24h, false, tstr, sizeof(tstr));
            draw_chrome_label(tp_x + 57, TOP_PILL_Y + 8, tstr, chrome_fg, 13.5f, 1);
        }

        // 5. Control Center Drawer
        if (drawer_open && rects_overlap(dx0, dy0, dx1, dy1, dr_x - 12, dr_y - 12, dr_x + DRAWER_W + 12, dr_y + DRAWER_H + 12)) {
            cpos::ui::draw_soft_shadow(cv, dr_x, dr_y, DRAWER_W, DRAWER_H, true, 16);
            cpos::ui::draw_aero_glass(cv, blur, dr_x, dr_y, DRAWER_W, DRAWER_H,
                                      fly_tint, fly_a, 16, true, true, false, true, true);

            cpos::sys::RtcTime loc = get_local_time();
            char big_time[24];
            cpos::ui::format_time_only(loc, use_24h, true, big_time, sizeof(big_time));
            draw_chrome_label(dr_x + 16, dr_y + 12, big_time, chrome_fg, 25.0f, 3);

            char date_str[48];
            cpos::ui::format_long_date(loc, date_str, sizeof(date_str));
            draw_chrome_label(dr_x + 16, dr_y + 44, date_str, accent_hi, 12.5f, 1);

            cpos::ui::fill_alpha(cv, dr_x + 14, dr_y + 66, DRAWER_W - 28, 1, div_col, div_a);

            draw_chrome_label(dr_x + 16, dr_y + 76, "Volume", chrome_fg, 14.0f, 2);
            char status_str[16] = {};
            int sp = 0;
            uint32_t status_col = accent_hi;
            if (!audio.online) {
                str_append(status_str, sp, sizeof(status_str), "Offline");
                status_col = 0xFFC436u;
            } else if (audio.muted || audio.volume == 0) {
                str_append(status_str, sp, sizeof(status_str), "Muted");
                status_col = 0xF87171u;
            } else {
                u32_append(status_str, sp, sizeof(status_str), (uint32_t)audio.volume, false);
                str_append(status_str, sp, sizeof(status_str), "%");
            }
            int32_t sw_lbl = cpos::ui::measure_label(font_ptr, status_str, 13.5f, 1);
            draw_chrome_label(dr_x + DRAWER_W - sw_lbl - 16, dr_y + 76, status_str, status_col, 13.5f, 1);

            int32_t slider_x = dr_x + 58;
            int32_t slider_y = dr_y + 102;
            int32_t slider_w = DRAWER_W - 74;

            if (audio.online) {
                bool mute_hov = hit(mx, my, dr_x + 14, slider_y, 34, 26);
                if (audio.muted) {
                    cpos::ui::draw_aero_pill(cv, dr_x + 14, slider_y, 34, 26,
                                             0xE86868, 0xB82828, 0x821414, 0xFFCCCC, 210, 7);
                } else if (mute_hov) {
                    cpos::ui::draw_aero_pill(cv, dr_x + 14, slider_y, 34, 26,
                                             hov_top, hov_mid, hov_bot, hov_bdr, 185, 7);
                } else {
                    cpos::ui::draw_aero_pill(cv, dr_x + 14, slider_y, 34, 26,
                                             idle_top, idle_mid, idle_bot, idle_bdr, 130, 7);
                }
                int vidx = pick_vol_icon(audio);
                if (vol_icons[vidx].valid()) {
                    cpos::ui::draw_bitmap(cv, vol_icons[vidx],
                                          dr_x + 14 + (34 - vol_icons[vidx].width) / 2,
                                          slider_y + (26 - vol_icons[vidx].height) / 2);
                } else {
                    draw_fallback_vol_icon(cv, vidx, dr_x + 21, slider_y + 3, light_mode && !audio.muted);
                }

                int32_t track_y = slider_y + 9;
                cpos::ui::draw_aero_pill(cv, slider_x, track_y, slider_w, 8,
                                         light_mode ? 0x9CB0C4 : 0x0A121C,
                                         light_mode ? 0xB4C6D8 : 0x101C2A,
                                         light_mode ? 0xCFDCE8 : 0x1A2A3C,
                                         idle_bdr, 200, 4);
                int32_t eff_vol = audio.muted ? 0 : audio.volume;
                int32_t fill_w = (eff_vol * slider_w) / 100;
                if (fill_w >= 6) {
                    cpos::ui::draw_aero_pill(cv, slider_x, track_y, fill_w, 8,
                                             act_top, act_mid, act_bot, act_bdr, 235, 4);
                }
                int32_t knob_x = slider_x + (eff_vol * (slider_w - 14)) / 100;
                int32_t knob_y = slider_y + 3;
                bool khov = vol_dragging || hit(mx, my, knob_x - 3, knob_y - 2, 20, 24);
                cpos::ui::draw_aero_pill(cv, knob_x, knob_y, 14, 20,
                                         khov ? act_top : 0xF2F7FC,
                                         khov ? act_mid : 0xB8CCE0,
                                         khov ? act_bot : 0x7A94AE,
                                         khov ? act_bdr : 0xFFFFFF, 245, 5);
            } else {
                draw_chrome_label(dr_x + 16, dr_y + 107, "No audio driver loaded", chrome_dim, 12.5f, 1);
                bool rhov = hit(mx, my, dr_x + DRAWER_W - 84, dr_y + 102, 70, 26);
                cpos::ui::draw_aero_pill(cv, dr_x + DRAWER_W - 84, dr_y + 102, 70, 26,
                                         rhov ? act_top : idle_top, rhov ? act_mid : idle_mid,
                                         rhov ? act_bot : idle_bot, rhov ? act_bdr : idle_bdr,
                                         rhov ? 220 : 145, 6);
                int32_t rw = cpos::ui::measure_label(font_ptr, "Retry", 12.5f, 1);
                draw_chrome_label(dr_x + DRAWER_W - 84 + (70 - rw) / 2, dr_y + 108,
                                  "Retry", rhov ? 0xFFFFFFu : chrome_fg, 12.5f, 1, rhov);
            }

            cpos::ui::fill_alpha(cv, dr_x + 14, dr_y + 138, DRAWER_W - 28, 1, div_col, div_a);

            {
                int32_t tx = dr_x + 14, ty = dr_y + 148, tw = DRAWER_W - 28, th = 30;
                bool thov = hit(mx, my, tx, ty, tw, th);
                cpos::ui::draw_aero_pill(cv, tx, ty, tw, th,
                                         thov ? hov_top : idle_top, thov ? hov_mid : idle_mid,
                                         thov ? hov_bot : idle_bot, thov ? hov_bdr : idle_bdr,
                                         thov ? 200 : 140, 8);
                const char* tlbl = light_mode ? "Switch to Smoked Dark Glass" : "Switch to Frosted Light Glass";
                int32_t lw = cpos::ui::measure_label(font_ptr, tlbl, 12.5f, 1);
                draw_chrome_label(tx + (tw - lw) / 2, ty + 8, tlbl,
                                  thov ? 0xFFFFFFu : chrome_fg, 12.5f, 1, thov);
            }

            cpos::ui::fill_alpha(cv, dr_x + 14, dr_y + 188, DRAWER_W - 28, 1, div_col, div_a);

            int32_t nav_y = dr_y + 198;
            bool phov = hit(mx, my, dr_x + 14, nav_y, 26, 24);
            bool nhov = hit(mx, my, dr_x + DRAWER_W - 40, nav_y, 26, 24);
            cpos::ui::draw_aero_pill(cv, dr_x + 14, nav_y, 26, 24,
                                     phov ? act_top : idle_top, phov ? act_mid : idle_mid,
                                     phov ? act_bot : idle_bot, phov ? act_bdr : idle_bdr,
                                     phov ? 215 : 130, 5);
            draw_chrome_label(dr_x + 23, nav_y + 4, "<", phov ? 0xFFFFFFu : chrome_fg, 13.5f, 1, phov);

            cpos::ui::draw_aero_pill(cv, dr_x + DRAWER_W - 40, nav_y, 26, 24,
                                     nhov ? act_top : idle_top, nhov ? act_mid : idle_mid,
                                     nhov ? act_bot : idle_bot, nhov ? act_bdr : idle_bdr,
                                     nhov ? 215 : 130, 5);
            draw_chrome_label(dr_x + DRAWER_W - 31, nav_y + 4, ">", nhov ? 0xFFFFFFu : chrome_fg, 13.5f, 1, nhov);

            char my_str[32];
            format_month_year(cal_view_year, cal_view_month, my_str, sizeof(my_str));
            int32_t my_w = cpos::ui::measure_label(font_ptr, my_str, 14.0f, 2);
            bool mt_hov = hit(mx, my, dr_x + 44, nav_y, DRAWER_W - 88, 24);
            draw_chrome_label(dr_x + (DRAWER_W - my_w) / 2, nav_y + 4,
                              my_str, mt_hov ? accent_hi : chrome_fg, 14.0f, 2);

            static constexpr const char* WD[7] = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" };
            int32_t grid_x = dr_x + 14;
            int32_t col_w = 40;
            for (int c = 0; c < 7; c++) {
                int32_t ww = cpos::ui::measure_label(font_ptr, WD[c], 12.0f, 1);
                draw_chrome_label(grid_x + c * col_w + (col_w - ww) / 2, dr_y + 230, WD[c], chrome_dim, 12.0f, 1);
            }

            int first_dow = cpos::ui::cal_day_of_week(cal_view_year, cal_view_month, 1);
            int cur_days = cpos::ui::cal_days_in_month(cal_view_year, cal_view_month);
            int prev_m = (cal_view_month == 1) ? 12 : (cal_view_month - 1);
            int prev_y = (cal_view_month == 1) ? (cal_view_year - 1) : cal_view_year;
            int prev_days = cpos::ui::cal_days_in_month(prev_y, prev_m);

            int32_t grid_y = dr_y + 252;
            int32_t row_h = 28;
            for (int cell = 0; cell < 42; cell++) {
                int r = cell / 7;
                int c = cell % 7;
                int day_num = cell - first_dow + 1;
                bool in_month = true;
                if (day_num < 1) { day_num = prev_days + day_num; in_month = false; }
                else if (day_num > cur_days) { day_num -= cur_days; in_month = false; }

                int32_t cx = grid_x + c * col_w;
                int32_t cy = grid_y + r * row_h;
                bool is_today = in_month && cal_view_year == (int)loc.year &&
                                cal_view_month == (int)loc.month && day_num == (int)loc.day;
                bool cell_hov = hit(mx, my, cx + 2, cy + 1, col_w - 4, row_h - 3);
                bool cell_lit = is_today || (cell_hov && in_month);

                if (is_today) {
                    cpos::ui::draw_aero_pill(cv, cx + 2, cy + 1, col_w - 4, row_h - 3,
                                             act_top, act_mid, act_bot, act_bdr, 235, 6);
                } else if (cell_hov && in_month) {
                    cpos::ui::draw_aero_pill(cv, cx + 2, cy + 1, col_w - 4, row_h - 3,
                                             hov_top, hov_mid, hov_bot, hov_bdr, 150, 6);
                }
                char dstr[4] = {};
                int dp = 0;
                u32_append(dstr, dp, sizeof(dstr), (uint32_t)day_num, false);
                int32_t dw = cpos::ui::measure_label(font_ptr, dstr, 13.0f, 1);
                uint32_t dcol = cell_lit ? 0xFFFFFFu : (in_month ? chrome_fg : chrome_out);
                draw_chrome_label(cx + (col_w - dw) / 2, cy + 6, dstr, dcol, 13.0f, 1, cell_lit);
            }
        }

        // 6. Centered Two-Column Main Menu Hub
        if (hub_open && rects_overlap(dx0, dy0, dx1, dy1, hub_x - 14, hub_y - 44, hub_x + HUB_W + 14, hub_y + HUB_H + 18)) {
            cpos::ui::draw_soft_shadow(cv, hub_x, hub_y, HUB_W, HUB_H, true, 18);
            cpos::ui::draw_aero_glass(cv, blur, hub_x, hub_y, HUB_W, HUB_H,
                                      fly_tint, fly_a, 18, true, true, false, true, true);

            cpos::ui::draw_profile_tile(cv, hub_x + (HUB_W - 68) / 2, hub_y - 34, 68, 16,
                                        &user_avatar, false, false);
            int32_t uw = cpos::ui::measure_label(font_ptr, active_user, 15.5f, 2);
            draw_chrome_label(hub_x + (HUB_W - uw) / 2, hub_y + 40, active_user, chrome_fg, 15.5f, 2);

            cpos::ui::fill_alpha(cv, hub_x + 18, hub_y + 66, HUB_W - 36, 1, div_col, div_a);
            cpos::ui::fill_alpha(cv, hub_x + HUB_W / 2, hub_y + 78, 1, HUB_H - 144, div_col, div_a);

            draw_chrome_label(hub_x + 20, hub_y + 76, "PINNED APPS", chrome_dim, 11.5f, 1);
            int shown = 0;
            for (int i = 0; i < APP_COUNT && shown < 8; i++) {
                if (!contains_ci(APP_CATALOG[i].title, hub_search)) continue;
                const AppDef& a = APP_CATALOG[i];
                int col = shown % 2;
                int row = shown / 2;
                int32_t tx = hub_x + 18 + col * 128;
                int32_t ty = hub_y + 100 + row * 56;
                bool hov = !user_pop_open && !power_pop_open && hit(mx, my, tx, ty, 120, 46);
                cpos::ui::draw_aero_pill(cv, tx, ty, 120, 46,
                                         hov ? hov_top : idle_top, hov ? hov_mid : idle_mid,
                                         hov ? hov_bot : idle_bot, hov ? hov_bdr : idle_bdr,
                                         hov ? 205 : 115, 10);
                cpos::ui::draw_aero_pill(cv, tx + 8, ty + 8, 30, 30,
                                         a.top_col, a.mid_col, a.bot_col, a.bdr_col, 240, 7);
                int32_t tagw = cpos::ui::measure_label(font_ptr, a.tag, 11.0f, 1);
                cpos::ui::draw_shadow_label(cv, font_ptr, tx + 8 + (30 - tagw) / 2, ty + 16,
                                            a.tag, 0xFFFFFFu, 11.0f, 1);
                draw_chrome_label(tx + 44, ty + 16, a.title, hov ? 0xFFFFFFu : chrome_fg, 12.0f, 1, hov);
                shown++;
            }

            draw_chrome_label(hub_x + 296, hub_y + 76, "RECENTS", chrome_dim, 11.5f, 1);
            int rshown = 0;
            for (int r = 0; r < recent_count && rshown < 5; r++) {
                const AppDef& a = APP_CATALOG[recents[r]];
                if (!contains_ci(a.title, hub_search)) continue;
                int32_t rx = hub_x + 294;
                int32_t ry = hub_y + 100 + rshown * 46;
                bool hov = !user_pop_open && !power_pop_open && hit(mx, my, rx, ry, 248, 40);
                if (hov) {
                    cpos::ui::draw_aero_pill(cv, rx, ry, 248, 40,
                                             hov_top, hov_mid, hov_bot, hov_bdr, 195, 9);
                } else {
                    cpos::ui::draw_aero_pill(cv, rx, ry, 248, 40,
                                             idle_top, idle_mid, idle_bot, idle_bdr, 90, 9);
                }
                cpos::ui::draw_aero_pill(cv, rx + 8, ry + 7, 26, 26,
                                         a.top_col, a.mid_col, a.bot_col, a.bdr_col, 240, 6);
                int32_t tagw = cpos::ui::measure_label(font_ptr, a.tag, 10.5f, 1);
                cpos::ui::draw_shadow_label(cv, font_ptr, rx + 8 + (26 - tagw) / 2, ry + 13,
                                            a.tag, 0xFFFFFFu, 10.5f, 1);
                draw_chrome_label(rx + 42, ry + 13, a.title, hov ? 0xFFFFFFu : chrome_fg, 13.0f, 1, hov);
                rshown++;
            }

            int32_t footer_y = hub_y + HUB_H - 44;
            cpos::ui::fill_alpha(cv, hub_x + 18, hub_y + HUB_H - 56, HUB_W - 36, 1, div_col, div_a);

            uint32_t sbg = light_mode ? 0xDCE6F2u : 0x060A12u;
            uint32_t sbdr = hub_search_len > 0 ? act_bdr : idle_bdr;
            cpos::ui::draw_aero_pill(cv, hub_x + 18, footer_y, 316, 32, sbg, sbg, sbg, sbdr, 200, 16);
            if (hub_search_len > 0) {
                char sdisp[36] = {};
                cpos::gui::str_copy(sdisp, hub_search, sizeof(sdisp));
                if (hub_search_len + 1 < (int)sizeof(sdisp)) {
                    sdisp[hub_search_len] = '_';
                    sdisp[hub_search_len + 1] = '\0';
                }
                cpos::ui::draw_label(cv, font_ptr, hub_x + 32, footer_y + 9, sdisp, chrome_fg, 13.0f, 1);
            } else {
                cpos::ui::draw_label(cv, font_ptr, hub_x + 32, footer_y + 9,
                                     "Type to search apps...", chrome_dim, 13.0f, 1);
            }

            int32_t ubtn_x = hub_x + 348;
            bool uhov = hit(mx, my, ubtn_x, footer_y, 96, 32);
            bool ulit = user_pop_open || uhov;
            cpos::ui::draw_aero_pill(cv, ubtn_x, footer_y, 96, 32,
                                     user_pop_open ? act_top : (uhov ? hov_top : idle_top),
                                     user_pop_open ? act_mid : (uhov ? hov_mid : idle_mid),
                                     user_pop_open ? act_bot : (uhov ? hov_bot : idle_bot),
                                     user_pop_open ? act_bdr : (uhov ? hov_bdr : idle_bdr),
                                     ulit ? 215 : 145, 16);
            int32_t acw = cpos::ui::measure_label(font_ptr, "Account", 12.5f, 1);
            draw_chrome_label(ubtn_x + (96 - acw) / 2, footer_y + 9, "Account",
                              ulit ? 0xFFFFFFu : chrome_fg, 12.5f, 1, ulit);

            int32_t pbtn_x = hub_x + 452;
            bool pwhov = hit(mx, my, pbtn_x, footer_y, 90, 32);
            bool pwlit = power_pop_open || pwhov;
            cpos::ui::draw_aero_pill(cv, pbtn_x, footer_y, 90, 32,
                                     power_pop_open ? act_top : (pwhov ? hov_top : idle_top),
                                     power_pop_open ? act_mid : (pwhov ? hov_mid : idle_mid),
                                     power_pop_open ? act_bot : (pwhov ? hov_bot : idle_bot),
                                     power_pop_open ? act_bdr : (pwhov ? hov_bdr : idle_bdr),
                                     pwlit ? 215 : 145, 16);
            int32_t pww = cpos::ui::measure_label(font_ptr, "Power", 12.5f, 1);
            draw_chrome_label(pbtn_x + (90 - pww) / 2, footer_y + 9, "Power",
                              pwlit ? 0xFFFFFFu : chrome_fg, 12.5f, 1, pwlit);

            if (user_pop_open) {
                int32_t px = ubtn_x - 18, py = footer_y - 78;
                cpos::ui::draw_soft_shadow(cv, px, py, 132, 72, true, 10);
                cpos::ui::draw_aero_pill(cv, px, py, 132, 72,
                                         fly_tint, fly_tint, fly_tint, act_bdr, 235, 10);
                const char* uitems[2] = { "Lock", "Sign Out" };
                for (int k = 0; k < 2; k++) {
                    int32_t ry = py + 4 + k * 32;
                    bool kh = hit(mx, my, px + 4, ry, 124, 30);
                    if (kh) {
                        cpos::ui::draw_aero_pill(cv, px + 4, ry, 124, 30,
                                                 act_top, act_mid, act_bot, act_bdr, 225, 6);
                    }
                    draw_chrome_label(px + 14, ry + 8, uitems[k], kh ? 0xFFFFFFu : chrome_fg, 13.0f, 1, kh);
                }
            }

            if (power_pop_open) {
                int32_t px = pbtn_x - 42, py = footer_y - 78;
                cpos::ui::draw_soft_shadow(cv, px, py, 132, 72, true, 10);
                cpos::ui::draw_aero_pill(cv, px, py, 132, 72,
                                         fly_tint, fly_tint, fly_tint, act_bdr, 235, 10);
                const char* pitems[2] = { "Restart", "Shut Down" };
                for (int k = 0; k < 2; k++) {
                    int32_t ry = py + 4 + k * 32;
                    bool kh = hit(mx, my, px + 4, ry, 124, 30);
                    if (kh) {
                        cpos::ui::draw_aero_pill(cv, px + 4, ry, 124, 30,
                                                 act_top, act_mid, act_bot, act_bdr, 225, 6);
                    }
                    draw_chrome_label(px + 14, ry + 8, pitems[k], kh ? 0xFFFFFFu : chrome_fg, 13.0f, 1, kh);
                }
            }
        }

        // 7. Floating Bottom Dock Pill with Flush Glowing C Orb
        if (rects_overlap(dx0, dy0, dx1, dy1, dock.x - 28, dock.y - 36, dock.x + dock.w + 28, cv.h)) {
            cpos::ui::draw_soft_shadow(cv, dock.x, dock.y, dock.w, dock.h, true, 25);
            cpos::ui::draw_aero_glass(cv, blur, dock.x, dock.y, dock.w, dock.h,
                                      pill_tint, pill_a, 25, true, true, true, false, true);

            bool orb_glow = hub_open || prev_orb_hov;
            uint8_t orb_boost = hub_open ? 95u : (prev_orb_hov ? 45u : 0u);
            cpos::ui::draw_c_orb(cv, dock.orb_cx, dock.orb_cy, ORB_R, orb_glow, orb_boost, 255);

            if (dock.sep_x >= 0) {
                cpos::ui::fill_alpha(cv, dock.sep_x, dock.y + 11, 1, 28, div_col, div_a + 15);
            }

            for (int i = 0; i < dock.count; i++) {
                const DockEntry& e = dock.entries[i];
                bool hov = (prev_dock_hov == i);
                int32_t ix = e.x;
                int32_t iy = dock.y + (hov ? 3 : 5);
                int32_t isz = 38;

                if (hov || e.any_focused) {
                    cpos::ui::draw_aero_pill(cv, ix - 1, iy - 1, isz + 2, isz + 2,
                                             e.top_col, e.mid_col, e.bot_col, 0xFFFFFFu, 250, 11);
                } else {
                    cpos::ui::draw_aero_pill(cv, ix, iy, isz, isz,
                                             e.top_col, e.mid_col, e.bot_col, e.bdr_col, 232, 10);
                }

                int32_t tw = cpos::ui::measure_label(font_ptr, e.tag, 13.0f, 1);
                cpos::ui::draw_shadow_label(cv, font_ptr, ix + (isz - tw) / 2, iy + 11,
                                            e.tag, 0xFFFFFFu, 13.0f, 1);

                if (e.count > 0) {
                    int32_t iw = e.any_focused ? 16 : 6;
                    uint32_t ic = e.any_focused ? 0x67E8F9u : 0x93C5FDu;
                    cpos::ui::draw_aero_pill(cv, ix + (isz - iw) / 2, dock.y + dock.h - 6, iw, 3,
                                             ic, ic, ic, 0xFFFFFFu, 245, 2);
                }
            }

            if (prev_dock_hov >= 0 && prev_dock_hov < dock.count && !hub_open) {
                const DockEntry& e = dock.entries[prev_dock_hov];
                char tip[40];
                cpos::gui::str_copy(tip, e.label, sizeof(tip));
                if (e.count > 1) {
                    int len = cpos::gui::str_len(tip);
                    if (len + 4 < (int)sizeof(tip)) {
                        tip[len++] = ' '; tip[len++] = '(';
                        tip[len++] = (char)('0' + (e.count % 10));
                        tip[len++] = ')'; tip[len] = '\0';
                    }
                }
                int32_t lw = cpos::ui::measure_label(font_ptr, tip, 12.0f, 1);
                int32_t tw = lw + 20;
                int32_t tx = iclamp(e.x + 19 - tw / 2, 8, cv.w - tw - 8);
                int32_t ty = dock.y - 30;
                cpos::ui::draw_aero_pill(cv, tx, ty, tw, 24,
                                         fly_tint, fly_tint, fly_tint, idle_bdr, 225, 12);
                draw_chrome_label(tx + 10, ty + 5, tip, chrome_fg, 12.0f, 1);
            }
        }

        cpos::ui::draw_cursor_image(cv, cursor, mx, my);
        present_rect(lfb, back, cv.w, cv.h, cv.stride, dx0, dy0, dx1, dy1);
        dirty = false;
    }
}