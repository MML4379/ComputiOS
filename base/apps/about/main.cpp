#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr const char* OS_NAME = "ComputiOS";
    constexpr const char* OS_VERSION = "Version 0.5.0 (x86_64)";
    constexpr const char* LICENSE_LINE = "Open-source software distributed under the MIT License.";
    constexpr const char* GITHUB_URL = "https://github.com/MML4379/ComputiOS";

    constexpr int32_t WIN_W = 500;
    constexpr int32_t WIN_H = 424;
    constexpr int32_t FOOTER_H = 52;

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
    int32_t url_x = 24, url_y = 336, url_w = 240;

    auto render = [&]() {
        auto& cv = win.surface;
        bool light = (pal.mode == cpos::ui::ThemeMode::Light);
        cv.clear(pal.win_bg);

        // Soft luminous Aero top header wash
        constexpr int32_t HERO_H = 112;
        for (int32_t y = 0; y < HERO_H; y++) {
            uint8_t a = static_cast<uint8_t>(((HERO_H - y) * (light ? 38 : 64)) / HERO_H);
            uint32_t col = cpos::ui::blend_rgb(pal.accent_primary, pal.win_bg, a);
            cv.fill_rect(0, y, WIN_W, 1, col);
        }

        // Centered brand lockup using the unified ComputiOS Orb
        constexpr int32_t ORB_R = 28;
        int32_t title_w = cpos::ui::measure_label(font, OS_NAME, 28.0f, 3);
        int32_t ver_w = cpos::ui::measure_label(font, OS_VERSION, 13.5f, 1);
        int32_t text_col_w = (title_w > ver_w) ? title_w : ver_w;
        int32_t lockup_w = (ORB_R * 2) + 18 + text_col_w;
        int32_t lockup_x = (WIN_W - lockup_w) / 2;
        int32_t orb_cy = 56;

        cpos::ui::draw_c_orb(cv, lockup_x + ORB_R, orb_cy, ORB_R, true, 30, 255);

        int32_t tx = lockup_x + (ORB_R * 2) + 18;
        if (!light) {
            cpos::ui::draw_shadow_label(cv, font, tx, 28, OS_NAME, pal.text_primary, 28.0f, 3);
        } else {
            cpos::ui::draw_label(cv, font, tx, 28, OS_NAME, pal.text_primary, 28.0f, 3);
        }

        // Subtle version pill badge under wordmark
        int32_t vp_w = ver_w + 18;
        uint32_t vp_bg = light ? 0xDCE8F6u : 0x152338u;
        uint32_t vp_bdr = light ? 0x94B6D8u : 0x325075u;
        cpos::ui::draw_aero_pill(cv, tx, 64, vp_w, 22, vp_bg, vp_bg, vp_bg, vp_bdr, 210, 11);
        cpos::ui::draw_label(cv, font, tx + 9, 68, OS_VERSION, pal.text_secondary, 12.5f, 1);

        // Rounded System Specifications card
        constexpr int32_t CARD_X = 20;
        constexpr int32_t CARD_Y = 116;
        constexpr int32_t CARD_W = WIN_W - 40;
        constexpr int32_t CARD_H = 186;
        cpos::ui::draw_card(cv, font, pal, CARD_X, CARD_Y, CARD_W, CARD_H, "System Specifications");

        constexpr int32_t AXIS_X = 148;
        const char* labels[6] = {
            "Processor", "Memory", "Display", "File System", "Kernel", "Signed in as"
        };
        const char* vals[6] = {
            cpu, mem_str, res_str, "CPFS v2 (1:/)", kern_str, user[0] ? user : "User"
        };

        int32_t ry = CARD_Y + 40;
        for (int i = 0; i < 6; i++) {
            if ((i & 1) == 1) {
                cpos::ui::fill_alpha(cv, CARD_X + 8, ry - 2, CARD_W - 16, 22,
                                     light ? 0x000000u : 0xFFFFFFu, light ? 8 : 10);
            }
            int32_t lw = cpos::ui::measure_label(font, labels[i], 12.5f, 1);
            cpos::ui::draw_label(cv, font, AXIS_X - 14 - lw, ry + 1, labels[i], pal.text_secondary, 12.5f, 1);
            cpos::ui::draw_label(cv, font, AXIS_X, ry + 1, vals[i], pal.text_primary, 12.5f, 1);
            ry += 23;
        }

        // License & clickable GitHub URL
        int32_t lic_w = cpos::ui::measure_label(font, LICENSE_LINE, 12.0f, 1);
        cpos::ui::draw_label(cv, font, (WIN_W - lic_w) / 2, 314,
                             LICENSE_LINE, pal.text_secondary, 12.0f, 1);

        const char* link_txt = copied_url ? "Copied GitHub URL to clipboard!" : GITHUB_URL;
        url_w = cpos::ui::measure_label(font, link_txt, 12.5f, 1);
        url_x = (WIN_W - url_w) / 2;
        url_y = 335;
        cpos::ui::draw_label(cv, font, url_x, url_y, link_txt, pal.accent_primary, 12.5f, 1);
        if (!copied_url) {
            cv.fill_rect(url_x, url_y + 15, url_w, 1, pal.accent_primary);
        }

        // Bottom Aero action bar
        int32_t fy = WIN_H - FOOTER_H;
        cv.fill_rect(0, fy, WIN_W, FOOTER_H, pal.bar_bg);
        cv.fill_rect(0, fy, WIN_W, 1, pal.bar_border);
        cpos::ui::fill_alpha(cv, 0, fy + 1, WIN_W, 1, 0xFFFFFFu, light ? 120 : 28);

        cpos::ui::draw_button(cv, font, pal, 18, fy + 11, 138, 30, "System Monitor...", false, false);
        cpos::ui::draw_button(cv, font, pal, 164, fy + 11, 98, 30,
                              copied_specs ? "Copied!" : "Copy Info", false, copied_specs);
        cpos::ui::draw_button(cv, font, pal, WIN_W - 102, fy + 11, 84, 30, "OK", false, true);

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

            if (hit(mx, my, WIN_W - 102, fy + 11, 84, 30)) {
                close_self();
                break;
            } else if (hit(mx, my, 18, fy + 11, 138, 30)) {
                cpos::sys::spawn("1:/cpos/system/sysmon.elf");
            } else if (hit(mx, my, 164, fy + 11, 98, 30)) {
                char clip[320] = {};
                int p = 0;
                append_str(clip, p, sizeof(clip), "ComputiOS 0.5.0 (x86_64)\n");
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