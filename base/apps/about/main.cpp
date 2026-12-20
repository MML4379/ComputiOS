#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr const char* OS_NAME = "ComputiOS";
    constexpr const char* OS_VERSION = "Version 0.3.1 (x86_64)";
    constexpr const char* LICENSE_STR = "MIT License";
    constexpr const char* GITHUB_URL = "https://github.com/MML4379/ComputiOS";

    constexpr int32_t WIN_W = 500;
    constexpr int32_t WIN_H = 340;

    void append_str(char* buf, int& pos, int max_len, const char* s) {
        for (int i = 0; s[i] && pos < max_len - 1; i++) buf[pos++] = s[i];
        buf[pos] = '\0';
    }

    void append_u64(char* buf, int& pos, int max_len, uint64_t v) {
        char tmp[24];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; } }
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

    char user[32] = {};
    cpos::gui::get_active_user(user, sizeof(user));

    char cpu[49] = {};
    get_cpu_brand(cpu);

    char mem_str[64] = {};
    {
        int p = 0;
        uint64_t total_mb = si.total_ram / (1024ULL * 1024ULL);
        append_u64(mem_str, p, sizeof(mem_str), total_mb);
        append_str(mem_str, p, sizeof(mem_str), " MiB");
    }

    char res_str[48] = {};
    {
        int p = 0;
        append_u64(res_str, p, sizeof(res_str), fb.width);
        append_str(res_str, p, sizeof(res_str), "x");
        append_u64(res_str, p, sizeof(res_str), fb.height);
        append_str(res_str, p, sizeof(res_str), " (32-bit)");
    }

    auto render = [&]() {
        auto& cv = win.surface;
        cv.clear(pal.win_bg);

        cv.fill_rect(0, 0, WIN_W, 74, pal.accent_primary);
        cpos::ui::draw_label(cv, font, 20, 14, OS_NAME, pal.accent_text, 20.0f, 2);
        cpos::ui::draw_label(cv, font, 20, 44, OS_VERSION, pal.accent_text, 13.0f, 1);

        cpos::ui::draw_card(cv, font, pal, 16, 88, WIN_W - 32, 142, "System Specifications");

        auto spec_row = [&](int32_t y, const char* label, const char* val, bool link = false) {
            cpos::ui::draw_label(cv, font, 28, y, label, pal.text_secondary, 13.0f, 1);
            uint32_t col = link ? pal.accent_primary : pal.text_primary;
            cpos::ui::draw_label(cv, font, 124, y, val, col, 13.0f, 1);
        };

        spec_row(128, "CPU:", cpu);
        spec_row(148, "Memory:", mem_str);
        spec_row(168, "Display:", res_str);
        spec_row(188, "File System:", "CPFS v2");
        spec_row(208, "User:", user);

        cpos::ui::draw_card(cv, font, pal, 16, 242, WIN_W - 32, 82, "Project & License");
        spec_row(282, "License:", LICENSE_STR);
        spec_row(302, "GitHub:", GITHUB_URL, true);

        win.present();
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
        }
    }
    return 0;
}