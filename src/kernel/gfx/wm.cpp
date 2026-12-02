#include "wm.hpp"
#include <kernel/drivers/input/ps2.hpp>

namespace wm {
    static constexpr int MAX_WINDOWS = 16;
    static constexpr int TITLEBAR_H  = 24;
    static constexpr int TASKBAR_H   = 28;

    static Window g_windows[MAX_WINDOWS];
    static int    g_win_count = 0;

    // Mouse state
    static int32 g_mx = 640;
    static int32 g_my = 360;
    static bool g_left_down = false;
    static bool g_prev_left = false;

    // PS/2 3-byte packet assembly
    static uint8 g_pkt[3];
    static int g_pkt_idx = 0;

    // Dragging state
    static int g_drag_idx = -1;
    static int32 g_drag_off_x = 0;
    static int32 g_drag_off_y = 0;

    // 12x18 arrow cursor: # = black outline, . = white fill, space = transparent
    static const char* CURSOR_SPRITE[18] = {
        "#           ",
        "##          ",
        "#.#         ",
        "#..#        ",
        "#...#       ",
        "#....#      ",
        "#.....#     ",
        "#......#    ",
        "#.......#   ",
        "#........#  ",
        "#.........# ",
        "#......#####",
        "#...#..#    ",
        "#..# #..#   ",
        "#.#  #..#   ",
        "##    #..#  ",
        "#     #..#  ",
        "       ##   "
    };

    static bool pt_in_rect(int32 x, int32 y, const gfx::Rect& r) {
        return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
    }

    static void bring_to_front(int idx) {
        if (idx < 0 || idx >= g_win_count - 1) return;
        Window tmp = g_windows[idx];
        for (int i = idx; i < g_win_count - 1; i++) {
            g_windows[i] = g_windows[i + 1];
        }
        g_windows[g_win_count - 1] = tmp;
    }

    static gfx::Rect close_button_rect(const Window& w) {
        return { w.bounds.x + w.bounds.w - 20, w.bounds.y + 4, 16, 16 };
    }

    static gfx::Rect titlebar_rect(const Window& w) {
        return { w.bounds.x + 2, w.bounds.y + 2, w.bounds.w - 4, TITLEBAR_H };
    }

    static gfx::Rect client_rect(const Window& w) {
        return {
            w.bounds.x + 2,
            w.bounds.y + 2 + TITLEBAR_H,
            w.bounds.w - 4,
            w.bounds.h - 4 - TITLEBAR_H
        };
    }

    void init() {
        g_win_count = 0;
        g_mx = (int32)(gfx::width() / 2);
        g_my = (int32)(gfx::height() / 2);
        g_left_down = false;
        g_prev_left = false;
        g_pkt_idx = 0;
        g_drag_idx = -1;
    }

    int add_window(const Window& w) {
        if (g_win_count >= MAX_WINDOWS) return -1;
        g_windows[g_win_count] = w;
        return g_win_count++;
    }

    bool update() {
        bool dirty = false;
        uint8 b = 0;

        while (ps2::mouse_try_read(&b)) {
            // Sync on byte 0
            if (g_pkt_idx == 0 && !(b & 0x08)) continue;

            g_pkt[g_pkt_idx++] = b;
            if (g_pkt_idx < 3) continue;
            g_pkt_idx = 0;

            uint8 flags = g_pkt[0];
            if (flags & 0xC0) continue; // discard overflowed packets

            int32 dx = (int32)(int8)g_pkt[1];
            int32 dy = (int32)(int8)g_pkt[2];

            g_mx += dx;
            g_my -= dy;

            int32 max_x = (int32)gfx::width() - 1;
            int32 max_y = (int32)gfx::height() - 1;
            if (g_mx < 0) g_mx = 0;
            if (g_my < 0) g_my = 0;
            if (g_mx > max_x) g_mx = max_x;
            if (g_my > max_y) g_my = max_y;

            g_prev_left = g_left_down;
            g_left_down = (flags & 0x01) != 0;
            dirty = true;

            if (g_left_down && !g_prev_left) {
                g_drag_idx = -1;
                for (int i = g_win_count - 1; i >= 0; i--) {
                    if (!g_windows[i].visible) continue;
                    if (!pt_in_rect(g_mx, g_my, g_windows[i].bounds)) continue;

                    bring_to_front(i);
                    int top = g_win_count - 1;

                    if (pt_in_rect(g_mx, g_my, close_button_rect(g_windows[top]))) {
                        g_windows[top].visible = false;
                    } else if (pt_in_rect(g_mx, g_my, titlebar_rect(g_windows[top]))) {
                        g_drag_idx   = top;
                        g_drag_off_x = g_mx - g_windows[top].bounds.x;
                        g_drag_off_y = g_my - g_windows[top].bounds.y;
                    }
                    break;
                }
            }

            if (!g_left_down) {
                g_drag_idx = -1;
            }

            if (g_drag_idx >= 0 && g_left_down) {
                Window& w = g_windows[g_drag_idx];
                w.bounds.x = g_mx - g_drag_off_x;
                w.bounds.y = g_my - g_drag_off_y;

                if (w.bounds.y < 0) w.bounds.y = 0;
                int32 max_top = (int32)gfx::height() - TASKBAR_H - TITLEBAR_H;
                if (w.bounds.y > max_top) w.bounds.y = max_top;
            }
        }

        return dirty;
    }

    static void draw_window(const Window& w, bool focused) {
        if (!w.visible) return;

        gfx::Color frame_col = focused ? gfx::Color::rgb(95, 140, 220) : gfx::Color::rgb(70, 72, 82);
        gfx::Color title_bg  = focused ? gfx::Color::rgb(42, 62, 98)   : gfx::Color::rgb(38, 40, 48);
        gfx::Color title_fg  = focused ? gfx::Color::rgb(240, 244, 255): gfx::Color::rgb(160, 165, 175);

        gfx::fill_rect(w.bounds, frame_col);
        gfx::rect(w.bounds, gfx::Color::rgb(130, 140, 160));

        gfx::Rect tb = titlebar_rect(w);
        gfx::fill_rect(tb, title_bg);
        gfx::draw_text(tb.x + 8, tb.y + 4, w.title ? w.title : "Window", title_fg);

        gfx::Rect cb = close_button_rect(w);
        gfx::fill_rect(cb, gfx::Color::rgb(185, 55, 65));
        gfx::draw_text(cb.x + 4, cb.y, "x", gfx::Color::rgb(255, 255, 255));

        gfx::Rect client = client_rect(w);
        gfx::fill_rect(client, w.body_bg);

        if (w.on_paint) {
            w.on_paint(client);
        }
    }

    static void draw_cursor() {
        for (int row = 0; row < 18; row++) {
            const char* line = CURSOR_SPRITE[row];
            for (int col = 0; col < 12; col++) {
                char c = line[col];
                if (c == '#') {
                    gfx::put_pixel(g_mx + col, g_my + row, gfx::Color::rgb(12, 12, 16));
                } else if (c == '.') {
                    gfx::put_pixel(g_mx + col, g_my + row, gfx::Color::rgb(250, 250, 255));
                }
            }
        }
    }

    void render() {
        if (!gfx::ready()) return;

        gfx::clear(gfx::Color::rgb(22, 26, 36));

        int top_visible = -1;
        for (int i = g_win_count - 1; i >= 0; i--) {
            if (g_windows[i].visible) { top_visible = i; break; }
        }
        for (int i = 0; i < g_win_count; i++) {
            draw_window(g_windows[i], i == top_visible);
        }

        gfx::Rect bar{ 0, (int32)gfx::height() - TASKBAR_H, (int32)gfx::width(), TASKBAR_H };
        gfx::fill_rect(bar, gfx::Color::rgb(16, 18, 26));
        gfx::hline(0, bar.y, (int32)gfx::width(), gfx::Color::rgb(55, 65, 85));
        gfx::draw_text(10, bar.y + 6, "ComputiOS", gfx::Color::rgb(220, 230, 250));
        gfx::draw_text((int32)gfx::width() - 78, bar.y + 6, "1280x720", gfx::Color::rgb(160, 170, 190));

        draw_cursor();
    }
}