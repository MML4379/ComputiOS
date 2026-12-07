#include <kernel/libk/types.hpp>
#include <kernel/libk/memory.hpp>
#include <kernel/gfx/graphics.hpp>
#include <kernel/drivers/input/ps2.hpp>
#include <kernel/mm/vmm.hpp>
#include <kernel/ipc/sys_ipc.hpp>
#include <kernel/proc/scheduler.hpp>

namespace {
    constexpr uint64 PAGE_SIZE = 4096;
    constexpr uint64 FB_USER_BASE = 0x0000018000000000ULL; // pml4[3]
    constexpr uint64 USER_ADDR_LIMIT = 0x0000800000000000ULL;

    struct UserFbInfo {
        uint32 width;
        uint32 height;
        uint32 pitch;
        uint32 bpp;
    };

    enum : uint32 {
        INPUT_NONE = 0,
        INPUT_KEY = 1,
        INPUT_MOUSE = 2
    };

    struct InputEvent {
        uint32 type; // INPUT_KEY or INPUT_MOUSE
        uint32 code; // scancode (bit 8 set if 0xE0 extended, e.g. 0x15B = Left Win)
        int32  dx; // mouse delta X (or 1=press / 0=release for INPUT_KEY)
        int32  dy; // mouse delta Y
        uint32 buttons; // mouse buttons bitmask (bit0=L, bit1=R, bit2=M)
    };

    struct RtcTime {
        uint16 year;
        uint8 month;
        uint8 day;
        uint8 hour;
        uint8 minute;
        uint8 second;
    };

    bool is_user_range(uint64 addr, size_t len) {
        if (addr == 0 || addr >= USER_ADDR_LIMIT) return false;
        if (addr + len < addr || addr + len > USER_ADDR_LIMIT) return false;
        return true;
    }

    inline uint8 port_inb(uint16 port) {
        uint8 val;
        asm volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
        return val;
    }

    inline void port_outb(uint16 port, uint8 val) {
        asm volatile("outb %0, %1" :: "a"(val), "Nd"(port));
    }

    inline void port_outw(uint16 port, uint16 val) {
        asm volatile("outw %0, %1" :: "a"(val), "Nd"(port));
    }

    uint8 cmos_read(uint8 reg) {
        port_outb(0x70, reg);
        return port_inb(0x71);
    }

    uint8 bcd_to_bin(uint8 v) {
        return (uint8)((v & 0x0F) + ((v >> 4) * 10));
    }

    // Persistent parser state for extended scancodes & 3-byte mouse packets
    bool g_kb_e0 = false;
    uint8 g_mouse_pkt[3] = {};
    int g_mouse_idx = 0;
}

extern "C" int64 sys_fb_info(uint64 out_ptr, uint64, uint64, uint64, uint64) {
    if (!gfx::ready() || !is_user_range(out_ptr, sizeof(UserFbInfo))) return -1;

    UserFbInfo info{};
    info.width = gfx::width();
    info.height = gfx::height();
    info.pitch = gfx::pitch();
    info.bpp = gfx::bpp();

    memcpy(reinterpret_cast<void*>(out_ptr), &info, sizeof(info));
    return 0;
}

extern "C" int64 sys_fb_map(uint64, uint64, uint64, uint64, uint64) {
    if (!gfx::ready()) return -1;

    // Idempotent: if already mapped in this process, return the existing base
    if (vmm::translate(FB_USER_BASE) != 0) {
        return (int64)FB_USER_BASE;
    }

    uint64 phys  = gfx::phys_base() & ~0xFFFULL;
    uint64 bytes = (uint64)gfx::pitch() * (uint64)gfx::height();
    uint64 pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    if (!phys || pages == 0) return -1;

    uint64 flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
    for (uint64 i = 0; i < pages; i++) {
        if (!vmm::map_page(FB_USER_BASE + i * PAGE_SIZE, phys + i * PAGE_SIZE, flags)) {
            return -1;
        }
    }

    if (auto* p = scheduler::current()) {
        ipc::set_compositor_pid(p->pid);
    }

    return (int64)FB_USER_BASE;
}

extern "C" int64 sys_input_poll(uint64 out_ptr, uint64, uint64, uint64, uint64) {
    if (!is_user_range(out_ptr, sizeof(InputEvent))) return -1;

    InputEvent ev{};

    // Check keyboard queue first
    uint8 sc = 0;
    while (ps2::kb_try_read(&sc)) {
        if (sc == 0xE0) {
            g_kb_e0 = true;
            continue;
        }
        bool released = (sc & 0x80) != 0;
        uint32 code = (uint32)(sc & 0x7F) | (g_kb_e0 ? 0x100u : 0u);
        g_kb_e0 = false;

        ev.type = INPUT_KEY;
        ev.code = code; // 0x15B = Left Super/Win, 0x15C = Right Super/Win
        ev.dx = released ? 0 : 1;
        memcpy(reinterpret_cast<void*>(out_ptr), &ev, sizeof(ev));
        return 1;
    }

    // Check mouse queue (assemble 3-byte PS/2 packets)
    uint8 b = 0;
    while (ps2::mouse_try_read(&b)) {
        if (g_mouse_idx == 0 && !(b & 0x08)) continue; // sync to byte 0
        g_mouse_pkt[g_mouse_idx++] = b;

        if (g_mouse_idx == 3) {
            g_mouse_idx = 0;
            uint8 flags = g_mouse_pkt[0];
            int32 dx = (int32)(int8)g_mouse_pkt[1];
            int32 dy = -(int32)(int8)g_mouse_pkt[2]; // invert Y to screen coords

            ev.type = INPUT_MOUSE;
            ev.dx = dx;
            ev.dy = dy;
            ev.buttons = flags & 0x07u;
            memcpy(reinterpret_cast<void*>(out_ptr), &ev, sizeof(ev));
            return 1;
        }
    }

    return 0; // no pending events
}

extern "C" int64 sys_get_time(uint64 out_ptr, uint64, uint64, uint64, uint64) {
    if (!is_user_range(out_ptr, sizeof(RtcTime))) return -1;

    // Wait until CMOS Update-In-Progress bit clears
    while (cmos_read(0x0A) & 0x80) {}

    uint8 sec = cmos_read(0x00);
    uint8 min = cmos_read(0x02);
    uint8 hour = cmos_read(0x04);
    uint8 day = cmos_read(0x07);
    uint8 month = cmos_read(0x08);
    uint8 year = cmos_read(0x09);
    uint8 reg_b = cmos_read(0x0B);

    if (!(reg_b & 0x04)) {
        sec = bcd_to_bin(sec);
        min = bcd_to_bin(min);
        hour = (uint8)(bcd_to_bin(hour & 0x7F) | (hour & 0x80));
        day = bcd_to_bin(day);
        month = bcd_to_bin(month);
        year = bcd_to_bin(year);
    }

    if (!(reg_b & 0x02) && (hour & 0x80)) {
        hour = (uint8)(((hour & 0x7F) + 12) % 24);
    }

    RtcTime t{};
    t.year = (uint16)(2000 + year);
    t.month = month;
    t.day = day;
    t.hour = hour;
    t.minute = min;
    t.second = sec;

    memcpy(reinterpret_cast<void*>(out_ptr), &t, sizeof(t));
    return 0;
}

extern "C" int64 sys_power(uint64 cmd, uint64, uint64, uint64, uint64) {
    if (cmd == 1) {
        // Shutdown (QEMU / Bochs ACPI)
        port_outw(0x604, 0x2000);
        port_outw(0xB004, 0x2000);
        asm volatile("cli");
        for (;;) asm volatile("hlt");
    } else if (cmd == 2) {
        // Restart (8042 keyboard controller pulse reset)
        asm volatile("cli");
        while (port_inb(0x64) & 0x02) {}
        port_outb(0x64, 0xFE);
        for (;;) asm volatile("hlt");
    }
    return -1;
}