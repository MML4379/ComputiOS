#include <stdint.h>
#include <stddef.h>
#include <libk/memory.hpp>
#include <gfx/graphics.hpp>
#include <drivers/input/ps2.hpp>
#include <mm/vmm.hpp>
#include <ipc/sys_ipc.hpp>
#include <proc/scheduler.hpp>
#include <arch/x86_64/apic.hpp>

namespace {
    constexpr uint64_t PAGE_SIZE = 4096;
    constexpr uint64_t FB_USER_BASE = 0x0000018000000000ULL; // pml4[3]
    constexpr uint64_t USER_ADDR_LIMIT = 0x0000800000000000ULL;

    struct UserFbInfo {
        uint32_t width;
        uint32_t height;
        uint32_t pitch;
        uint32_t bpp;
    };

    enum : uint32_t {
        INPUT_NONE = 0,
        INPUT_KEY = 1,
        INPUT_MOUSE = 2
    };

    struct InputEvent {
        uint32_t type;
        uint32_t code;
        int32_t  dx;
        int32_t  dy;
        uint32_t buttons;
    };

    struct RtcTime {
        uint16_t year;
        uint8_t month;
        uint8_t day;
        uint8_t hour;
        uint8_t minute;
        uint8_t second;
    };

    bool is_user_range(uint64_t addr, size_t len) {
        if (addr == 0 || addr >= USER_ADDR_LIMIT) return false;
        if (addr + len < addr || addr + len > USER_ADDR_LIMIT) return false;
        return true;
    }

    inline uint8_t port_inb(uint16_t port) {
        uint8_t val;
        asm volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
        return val;
    }

    inline void port_outb(uint16_t port, uint8_t val) {
        asm volatile("outb %0, %1" :: "a"(val), "Nd"(port));
    }

    inline void port_outw(uint16_t port, uint16_t val) {
        asm volatile("outw %0, %1" :: "a"(val), "Nd"(port));
    }

    uint8_t cmos_read(uint8_t reg) {
        port_outb(0x70, reg);
        return port_inb(0x71);
    }

    void cmos_write(uint8_t reg, uint8_t val) {
        port_outb(0x70, reg);
        port_outb(0x71, val);
    }

    uint8_t bcd_to_bin(uint8_t v) {
        return (uint8_t)((v & 0x0F) + ((v >> 4) * 10));
    }

    uint8_t bin_to_bcd(uint8_t v) {
        return (uint8_t)(((v / 10) << 4) | (v % 10));
    }

    bool g_kb_e0 = false;
    uint8_t g_mouse_pkt[3] = {};
    int g_mouse_idx = 0;
}

extern "C" int64_t sys_fb_info(uint64_t out_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (!gfx::ready() || !is_user_range(out_ptr, sizeof(UserFbInfo))) return -1;

    UserFbInfo info{};
    info.width = gfx::width();
    info.height = gfx::height();
    info.pitch = gfx::pitch();
    info.bpp = gfx::bpp();

    memcpy(reinterpret_cast<void*>(out_ptr), &info, sizeof(info));
    return 0;
}

extern "C" int64_t sys_fb_map(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (!gfx::ready()) return -1;

    uint64_t phys  = gfx::phys_base() & ~0xFFFULL;
    uint64_t bytes = (uint64_t)gfx::pitch() * (uint64_t)gfx::height();
    // Map at least 1920x1080x4 (8.3 MB) up-front so dynamic resolution increases never fault!
    constexpr uint64_t MIN_VRAM_MAP = 1920ULL * 1080ULL * 4ULL;
    if (bytes < MIN_VRAM_MAP) bytes = MIN_VRAM_MAP;

    uint64_t pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    if (!phys || pages == 0) return -1;

    uint64_t flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
    for (uint64_t i = 0; i < pages; i++) {
        uint64_t va = FB_USER_BASE + i * PAGE_SIZE;
        if (vmm::translate(va) == 0) {
            if (!vmm::map_page(va, phys + i * PAGE_SIZE, flags)) {
                return -1;
            }
        }
    }

    if (auto* p = scheduler::current()) {
        ipc::set_compositor_pid(p->pid);
    }

    return (int64_t)FB_USER_BASE;
}

extern "C" int64_t sys_fb_set_mode(uint64_t width, uint64_t height, uint64_t, uint64_t, uint64_t) {
    if (!gfx::ready()) return -1;
    return gfx::set_mode((uint32_t)width, (uint32_t)height) ? 0 : -1;
}

extern "C" int64_t sys_input_poll(uint64_t out_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (!is_user_range(out_ptr, sizeof(InputEvent))) return -1;

    InputEvent ev{};

    uint8_t sc = 0;
    while (ps2::kb_try_read(&sc)) {
        if (sc == 0xE0) {
            g_kb_e0 = true;
            continue;
        }
        bool released = (sc & 0x80) != 0;
        uint32_t code = (uint32_t)(sc & 0x7F) | (g_kb_e0 ? 0x100u : 0u);
        g_kb_e0 = false;

        ev.type = INPUT_KEY;
        ev.code = code;
        ev.dx = released ? 0 : 1;
        memcpy(reinterpret_cast<void*>(out_ptr), &ev, sizeof(ev));
        return 1;
    }

    uint8_t b = 0;
    while (ps2::mouse_try_read(&b)) {
        if (g_mouse_idx == 0 && !(b & 0x08)) continue;
        g_mouse_pkt[g_mouse_idx++] = b;

        if (g_mouse_idx == 3) {
            g_mouse_idx = 0;
            uint8_t flags = g_mouse_pkt[0];
            int32_t dx = (int32_t)(int8_t)g_mouse_pkt[1];
            int32_t dy = -(int32_t)(int8_t)g_mouse_pkt[2];

            ev.type = INPUT_MOUSE;
            ev.dx = dx;
            ev.dy = dy;
            ev.buttons = flags & 0x07u;
            memcpy(reinterpret_cast<void*>(out_ptr), &ev, sizeof(ev));
            return 1;
        }
    }

    return 0;
}

extern "C" int64_t sys_get_time(uint64_t out_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (!is_user_range(out_ptr, sizeof(RtcTime))) return -1;

    while (cmos_read(0x0A) & 0x80) {}

    uint8_t sec = cmos_read(0x00);
    uint8_t min = cmos_read(0x02);
    uint8_t hour = cmos_read(0x04);
    uint8_t day = cmos_read(0x07);
    uint8_t month = cmos_read(0x08);
    uint8_t year = cmos_read(0x09);
    uint8_t reg_b = cmos_read(0x0B);

    if (!(reg_b & 0x04)) {
        sec = bcd_to_bin(sec);
        min = bcd_to_bin(min);
        hour = (uint8_t)(bcd_to_bin(hour & 0x7F) | (hour & 0x80));
        day = bcd_to_bin(day);
        month = bcd_to_bin(month);
        year = bcd_to_bin(year);
    }

    if (!(reg_b & 0x02) && (hour & 0x80)) {
        hour = (uint8_t)(((hour & 0x7F) + 12) % 24);
    }

    RtcTime t{};
    t.year = (uint16_t)(2000 + year);
    t.month = month;
    t.day = day;
    t.hour = hour;
    t.minute = min;
    t.second = sec;

    memcpy(reinterpret_cast<void*>(out_ptr), &t, sizeof(t));
    return 0;
}

extern "C" int64_t sys_set_time(uint64_t in_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (!is_user_range(in_ptr, sizeof(RtcTime))) return -1;

    RtcTime t{};
    memcpy(&t, reinterpret_cast<const void*>(in_ptr), sizeof(t));

    if (t.month < 1 || t.month > 12 || t.day < 1 || t.day > 31) return -1;
    if (t.hour > 23 || t.minute > 59 || t.second > 59) return -1;

    while (cmos_read(0x0A) & 0x80) {}

    uint8_t reg_b = cmos_read(0x0B);
    bool is_binary = (reg_b & 0x04) != 0;
    bool is_24h    = (reg_b & 0x02) != 0;

    uint8_t sec = t.second;
    uint8_t min = t.minute;
    uint8_t hr  = t.hour;
    uint8_t day = t.day;
    uint8_t mon = t.month;
    uint8_t yr  = (uint8_t)(t.year % 100);

    uint8_t pm_bit = 0;
    if (!is_24h) {
        if (hr == 0) hr = 12;
        else if (hr == 12) pm_bit = 0x80;
        else if (hr > 12) { hr = (uint8_t)(hr - 12); pm_bit = 0x80; }
    }

    if (!is_binary) {
        sec = bin_to_bcd(sec);
        min = bin_to_bcd(min);
        hr  = (uint8_t)(bin_to_bcd(hr) | pm_bit);
        day = bin_to_bcd(day);
        mon = bin_to_bcd(mon);
        yr  = bin_to_bcd(yr);
    } else {
        hr = (uint8_t)(hr | pm_bit);
    }

    // Freeze RTC updates while writing CMOS registers
    cmos_write(0x0B, (uint8_t)(reg_b | 0x80));
    cmos_write(0x00, sec);
    cmos_write(0x02, min);
    cmos_write(0x04, hr);
    cmos_write(0x07, day);
    cmos_write(0x08, mon);
    cmos_write(0x09, yr);
    cmos_write(0x0B, (uint8_t)(reg_b & ~0x80));

    return 0;
}

extern "C" int64_t sys_power(uint64_t cmd, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (cmd == 1) {
        port_outw(0x604, 0x2000);
        port_outw(0xB004, 0x2000);
        asm volatile("cli");
        for (;;) asm volatile("hlt");
    } else if (cmd == 2) {
        asm volatile("cli");
        while (port_inb(0x64) & 0x02) {}
        port_outb(0x64, 0xFE);
        for (;;) asm volatile("hlt");
    }
    return -1;
}

extern "C" int64_t sys_uptime_ms(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    return static_cast<int64_t>(apic::uptime_ms());
}