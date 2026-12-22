#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr const char* OS_NAME = "ComputiOS";
    constexpr const char* OS_VERSION = "Version 0.4.0 (x86_64)";
    constexpr const char* LICENSE_LINE = "Open-source software distributed under the MIT License.";
    constexpr const char* GITHUB_URL = "https://github.com/MML4379/ComputiOS";

    constexpr int32_t WIN_W = 480;
    constexpr int32_t WIN_H = 396;
    constexpr int32_t FOOTER_H = 48;

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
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

    void get_cpu_brand(char out[49]) {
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

    // 2x2 supersampled glossy ComputiOS Aero "C" orb
    void draw_brand_orb(cpos::gui::Surface& cv, int32_t dx, int32_t dy, int32_t size) {
        int32_t r2_max = (size - 2) * (size - 2);          // outer orb radius^2 in 2x space
        int32_t r2_rim = (size - 5) * (size - 5);          // inner specular rim
        int32_t r2_c_out = (size * 60 / 100) * (size * 60 / 100);
        int32_t r2_c_in  = (size * 32 / 100) * (size * 32 / 100);

        for (int32_t py = 0; py < size; py++) {
            int32_t sy = dy + py;
            if (sy < 0 || sy >= cv.h) continue;
            uint32_t* drow = cv.pixels + static_cast<uint64_t>(sy) * cv.stride;

            for (int32_t px = 0; px < size; px++) {
                int32_t sx = dx + px;
                if (sx < 0 || sx >= cv.w) continue;

                uint32_t bg = drow[sx];
                uint32_t acc_r = 0, acc_g = 0, acc_b = 0, acc_a = 0;

                for (int32_t sub_y = 0; sub_y < 2; sub_y++) {
                    for (int32_t sub_x = 0; sub_x < 2; sub_x++) {
                        // Coordinates in [-size .. +size]
                        int32_t ox = (px * 2 + sub_x) - size + 1;
                        int32_t oy = (py * 2 + sub_y) - size + 1;
                        int32_t d2 = ox * ox + oy * oy;
                        if (d2 > r2_max) continue;

                        uint32_t t_rad = static_cast<uint32_t>((d2 * 220) / (r2_max > 0 ? r2_max : 1));
                        if (t_rad > 220) t_rad = 220;
                        uint32_t col = cpos::ui::blend_rgb(0x0B387Cu, 0x1E7AEBu, static_cast<uint8_t>(t_rad));

                        // Bottom cyan glow
                        int32_t gx = ox;
                        int32_t gy = oy - (size * 55 / 100);
                        int32_t gd2 = gx * gx + gy * gy;
                        int32_t gmax = (size * 88 / 100) * (size * 88 / 100);
                        if (gd2 < gmax) {
                            uint32_t ga = static_cast<uint32_t>(((gmax - gd2) * 205) / gmax);
                            col = cpos::ui::blend_rgb(0x62F4FFu, col, static_cast<uint8_t>(ga));
                        }

                        // Top-half curved Aero glass reflection
                        if (oy < -2) {
                            int32_t spec_y = -oy;
                            uint32_t sa = static_cast<uint32_t>((spec_y * 95) / size);
                            if (sa > 95) sa = 95;
                            col = cpos::ui::blend_rgb(0xFFFFFFu, col, static_cast<uint8_t>(sa));
                        }

                        // Subtle rim highlight
                        if (d2 >= r2_rim) {
                            uint8_t rim_a = (oy < 0) ? 140 : 65;
                            col = cpos::ui::blend_rgb(0xD8F2FFu, col, rim_a);
                        }

                        // Bold white "C" emblem
                        bool in_c = (d2 >= r2_c_in && d2 <= r2_c_out);
                        int32_t gap_h = size * 24 / 100;
                        bool in_gap = (ox > (size * 10 / 100) && oy >= -gap_h && oy <= gap_h);
                        if (in_c && !in_gap) {
                            col = 0xFFFFFFu;
                        }

                        acc_r += (col >> 16) & 0xFFu;
                        acc_g += (col >> 8) & 0xFFu;
                        acc_b += col & 0xFFu;
                        acc_a += 255u;
                    }
                }

                if (acc_a == 0) continue;
                uint32_t n = acc_a / 255u;
                uint32_t fg = ((acc_r / n) << 16) | ((acc_g / n) << 8) | (acc_b / n);
                uint8_t alpha = static_cast<uint8_t>((acc_a + 2u) / 4u);
                drow[sx] = cpos::ui::blend_rgb(fg, bg, alpha);
            }
        }
    }
}

int main() {
    cpos::gui::Window win;
    if (!win.create("About ComputiOS", WIN_W, WIN_H)) return 1;

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    cpos::sys::SysInfo si{};
    cpos::sys::sysinfo(&si);

    cpos::sys::FbInfo fb{};
    cpos::sys::fb_info(&fb);

    cpos::sys::CpuStat cpus[16]{};
    int64_t cpu_count = cpos::sys::cpu_stats(cpus, 16);
    if (cpu_count < 1) cpu_count = 1;

    char user[32] = {};
    cpos::gui::get_active_user(user, sizeof(user));

    char cpu[49] = {};
    get_cpu_brand(cpu);

    char mem_str[48] = {};
    {
        int p = 0;
        uint64_t total_mb = (si.total_ram + 512ULL * 1024ULL) / (1024ULL * 1024ULL);
        append_u64(mem_str, p, sizeof(mem_str), total_mb);
        append_str(mem_str, p, sizeof(mem_str), " MiB");
    }

    char res_str[48] = {};
    {
        int p = 0;
        append_u64(res_str, p, sizeof(res_str), fb.width);
        append_str(res_str, p, sizeof(res_str), " x ");
        append_u64(res_str, p, sizeof(res_str), fb.height);
        append_str(res_str, p, sizeof(res_str), " (32-bit)");
    }

    char kern_str[48] = {};
    {
        int p = 0;
        append_str(kern_str, p, sizeof(kern_str), "cposkrnl x86_64 (");
        append_u64(kern_str, p, sizeof(kern_str), static_cast<uint64_t>(cpu_count));
        append_str(kern_str, p, sizeof(kern_str), cpu_count == 1 ? " CPU)" : " CPUs)");
    }

    bool copied_specs = false;
    bool copied_url = false;

    int32_t url_x = 24, url_y = 308, url_w = 240;

    auto render = [&]() {
        auto& cv = win.surface;
        bool light = (pal.mode == cpos::ui::ThemeMode::Light);
        cv.clear(pal.win_bg);

        // Subtle accent-tinted top wash (blends cleanly into win_bg, no harsh solid block)
        constexpr int32_t HERO_H = 108;
        for (int32_t y = 0; y < HERO_H; y++) {
            uint8_t a = static_cast<uint8_t>(((HERO_H - y) * (light ? 34 : 52)) / HERO_H);
            uint32_t col = cpos::ui::blend_rgb(pal.accent_primary, pal.win_bg, a);
            cv.fill_rect(0, y, WIN_W, 1, col);
        }

        // Centered horizontal brand lockup (orb + ComputiOS wordmark + version)
        constexpr int32_t ORB_SZ = 54;
        int32_t title_w = cpos::ui::measure_label(font, OS_NAME, 28.0f, 3);
        int32_t ver_w = cpos::ui::measure_label(font, OS_VERSION, 13.5f, 1);
        int32_t text_col_w = (title_w > ver_w) ? title_w : ver_w;
        int32_t lockup_w = ORB_SZ + 16 + text_col_w;
        int32_t lockup_x = (WIN_W - lockup_w) / 2;
        int32_t orb_y = 26;

        draw_brand_orb(cv, lockup_x, orb_y, ORB_SZ);

        int32_t tx = lockup_x + ORB_SZ + 16;
        if (!light) {
            cpos::ui::draw_label(cv, font, tx, orb_y + 3, OS_NAME, 0x050A12u, 28.0f, 3);
        }
        cpos::ui::draw_label(cv, font, tx, orb_y + 2, OS_NAME, pal.text_primary, 28.0f, 3);
        cpos::ui::draw_label(cv, font, tx + 1, orb_y + 35, OS_VERSION, pal.text_secondary, 13.5f, 1);

        // Crisp winver-style horizontal divider
        cv.fill_rect(24, HERO_H, WIN_W - 48, 1, pal.border);

        // macOS-style centered two-column hardware & system specs (right-aligned labels)
        constexpr int32_t AXIS_X = 144;
        auto spec_row = [&](int32_t y, const char* label, const char* val) {
            int32_t lw = cpos::ui::measure_label(font, label, 13.0f, 1);
            cpos::ui::draw_label(cv, font, AXIS_X - 14 - lw, y, label, pal.text_secondary, 13.0f, 1);
            cpos::ui::draw_label(cv, font, AXIS_X, y, val, pal.text_primary, 13.0f, 1);
        };

        int32_t ry = 126;
        spec_row(ry, "Processor", cpu); ry += 23;
        spec_row(ry, "Memory", mem_str); ry += 23;
        spec_row(ry, "Display", res_str); ry += 23;
        spec_row(ry, "File System", "CPFS v2 (1:/)"); ry += 23;
        spec_row(ry, "Kernel", kern_str); ry += 23;
        spec_row(ry, "Signed in as", user);

        // Second subtle divider above license block
        cv.fill_rect(24, 272, WIN_W - 48, 1, pal.border);

        // winver-style license & project footer text
        int32_t lic_w = cpos::ui::measure_label(font, LICENSE_LINE, 12.5f, 1);
        cpos::ui::draw_label(cv, font, (WIN_W - lic_w) / 2, 286,
                             LICENSE_LINE, pal.text_secondary, 12.5f, 1);

        const char* link_txt = copied_url ? "Copied GitHub URL to clipboard!" : GITHUB_URL;
        url_w = cpos::ui::measure_label(font, link_txt, 12.5f, 1);
        url_x = (WIN_W - url_w) / 2;
        url_y = 307;
        cpos::ui::draw_label(cv, font, url_x, url_y, link_txt, pal.accent_primary, 12.5f, 1);
        if (!copied_url) {
            cv.fill_rect(url_x, url_y + 15, url_w, 1, pal.accent_primary);
        }

        // Bottom action bar (System Monitor + Copy Info on left, OK on right)
        int32_t fy = WIN_H - FOOTER_H;
        cv.fill_rect(0, fy, WIN_W, FOOTER_H, pal.bar_bg);
        cv.fill_rect(0, fy, WIN_W, 1, pal.bar_border);

        cpos::ui::draw_button(cv, font, pal, 16, fy + 10, 134, 28, "System Monitor...", false, false);
        cpos::ui::draw_button(cv, font, pal, 158, fy + 10, 96, 28,
                              copied_specs ? "Copied!" : "Copy Info", false, copied_specs);
        cpos::ui::draw_button(cv, font, pal, WIN_W - 96, fy + 10, 80, 28, "OK", false, true);

        win.present();
    };

    auto close_self = [&]() {
        cpos::sys::IpcMessage cm{};
        cm.type = cpos::sys::MSG_WIN_CLOSE;
        cm.a0 = win.win_id;
        cpos::sys::ipc_send(cpos::sys::IPC_COMPOSITOR, &cm);
    };

    render();

    cpos::sys::IpcMessage msg{};
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CLOSE && msg.a0 == win.win_id) {
            break;
        }
        if (msg.type == cpos::sys::MSG_THEME_CHANGED) {
            mode = static_cast<cpos::ui::ThemeMode>(msg.a0);
            accent = static_cast<cpos::ui::AccentColor>(msg.a1);
            pal = cpos::ui::make_palette(mode, accent);
            render();
            continue;
        }
        if (msg.type == cpos::sys::MSG_KEY_EVENT) {
            uint32_t code = static_cast<uint32_t>(msg.a0);
            bool pressed = (msg.a1 != 0);
            if (pressed && (code == 0x01 || code == 0x1C || code == 0x11C)) {
                close_self();
                break;
            }
            continue;
        }
        if (msg.type == cpos::sys::MSG_MOUSE_EVENT && msg.a3 == 1) {
            int32_t mx = static_cast<int32_t>(msg.a0);
            int32_t my = static_cast<int32_t>(msg.a1);
            int32_t fy = WIN_H - FOOTER_H;

            if (hit(mx, my, WIN_W - 96, fy + 10, 80, 28)) {
                close_self();
                break;
            } else if (hit(mx, my, 16, fy + 10, 134, 28)) {
                cpos::sys::spawn("1:/cpos/system/sysmon.elf");
            } else if (hit(mx, my, 158, fy + 10, 96, 28)) {
                char clip[320] = {};
                int p = 0;
                append_str(clip, p, sizeof(clip), "ComputiOS 0.4.0 (x86_64)\n");
                append_str(clip, p, sizeof(clip), "CPU: ");
                append_str(clip, p, sizeof(clip), cpu);
                append_str(clip, p, sizeof(clip), "\nMemory: ");
                append_str(clip, p, sizeof(clip), mem_str);
                append_str(clip, p, sizeof(clip), "\nDisplay: ");
                append_str(clip, p, sizeof(clip), res_str);
                append_str(clip, p, sizeof(clip), "\nKernel: ");
                append_str(clip, p, sizeof(clip), kern_str);
                append_str(clip, p, sizeof(clip), "\nUser: ");
                append_str(clip, p, sizeof(clip), user);
                cpos::sys::clipboard_set(clip, static_cast<uint64_t>(p));
                copied_specs = true;
                copied_url = false;
                render();
            } else if (hit(mx, my, url_x - 4, url_y - 2, url_w + 8, 22)) {
                cpos::sys::clipboard_set(GITHUB_URL, static_cast<uint64_t>(cpos::gui::str_len(GITHUB_URL)));
                copied_url = true;
                copied_specs = false;
                render();
            }
        }
    }
    return 0;
}