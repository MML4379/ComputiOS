#include <cpos/api.hpp>
#include <cpos/syscall.hpp>
#include <cpos/window.hpp>
#include <stdint.h>

namespace {
    constexpr const char* OS_NAME = "ComputiOS";
    constexpr const char* OS_VERSION = "Version 0.1.0 (x86_64)";
    constexpr const char* LICENSE_STR = "MIT License";
    constexpr const char* GITHUB_URL = "https://github.com/MML4379/ComputiOS";

    constexpr int32_t WIN_W = 480;
    constexpr int32_t WIN_H = 330;

    constexpr uint32_t COL_BG = 0xF0F0F0;
    constexpr uint32_t COL_HEADER = 0x204A87;
    constexpr uint32_t COL_CARD = 0xFFFFFF;
    constexpr uint32_t COL_BORDER = 0xB8B8B8;
    constexpr uint32_t COL_TEXT = 0x101010;
    constexpr uint32_t COL_MUTED = 0x555555;
    constexpr uint32_t COL_LINK = 0x1A4EA0;
    constexpr uint32_t COL_WHITE = 0xFFFFFF;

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

        // Trim leading spaces some CPUs include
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
    int64_t shm_id = cpos::sys::shm_create((uint64_t)WIN_W * WIN_H * 4);
    if (shm_id < 0) return 1;

    auto* px = static_cast<uint32_t*>(cpos::sys::shm_map(shm_id));
    if (!px) return 1;

    // Request window from compositor (PID 0 routes to g_compositor_pid)
    cpos::sys::IpcMessage req{};
    req.type = cpos::sys::MSG_WIN_CREATE;
    req.a0 = WIN_W;
    req.a1 = WIN_H;
    req.a2 = (uint64_t)shm_id;
    cpos::gui::str_copy(req.text, "About", sizeof(req.text));
    cpos::sys::ipc_send(0, &req);

    uint64_t win_id = 0;
    cpos::sys::IpcMessage msg{};
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CREATED) {
            win_id = msg.a0;
            break;
        }
    }
    if (!win_id) return 1;

    // Gather live system information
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

    // Render static About layout
    cpos::gui::Surface cv{ px, WIN_W, WIN_H, WIN_W };
    cv.clear(COL_BG);

    // Top banner
    cv.fill_rect(0, 0, WIN_W, 74, COL_HEADER);
    cv.draw_text(20, 16, OS_NAME, COL_WHITE, 2);
    cv.draw_text(20, 44, OS_VERSION, 0xDCE6FF, 1);

    // System info card
    cv.fill_rect(16, 90, WIN_W - 32, 138, COL_CARD);
    cv.draw_rect(16, 90, WIN_W - 32, 138, COL_BORDER);

    auto row = [&](int32_t y, const char* label, const char* val) {
        cv.draw_text(28, y, label, COL_MUTED, 1);
        cv.draw_text(112, y, val, COL_TEXT, 1);
    };

    row(106, "CPU:", cpu);
    row(130, "Memory:", mem_str);
    row(154, "Display:", res_str);
    row(178, "File System:", "CPFS v2");
    row(202, "User:", user);

    // License & GitHub card
    cv.fill_rect(16, 242, WIN_W - 32, 72, COL_CARD);
    cv.draw_rect(16, 242, WIN_W - 32, 72, COL_BORDER);

    cv.draw_text(28, 256, "License:", COL_MUTED, 1);
    cv.draw_text(112, 256, LICENSE_STR, COL_TEXT, 1);

    cv.draw_text(28, 282, "GitHub:", COL_MUTED, 1);
    cv.draw_text(112, 282, GITHUB_URL, COL_LINK, 1);

    // Present frame
    cpos::sys::IpcMessage pres{};
    pres.type = cpos::sys::MSG_WIN_PRESENT;
    pres.a0   = win_id;
    cpos::sys::ipc_send(0, &pres);

    // Block until compositor sends MSG_WIN_CLOSE
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CLOSE && msg.a0 == win_id) {
            break;
        }
    }
    return 0;
}