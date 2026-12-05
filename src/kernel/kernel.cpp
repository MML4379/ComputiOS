// ComputiOS Kernel
// https://github.com/MML4379/ComputiOS

#include "kernel.hpp"
#include "panic.hpp"
#include <arch/x86_64/gdt.hpp>
#include <arch/x86_64/tss.hpp>
#include <libk/kprint.hpp>
#include <libk/types.hpp>
#include <arch/x86_64/idt.hpp>
#include <arch/x86_64/pic.hpp>
#include <arch/x86_64/serial.hpp>
#include <arch/x86_64/io.hpp>
#include <mm/memory_manager.hpp>
#include <mm/vmm.hpp>
#include <mm/heap.hpp>
#include <drivers/kdm.hpp>
#include <drivers/pci.hpp>
#include <drivers/input/ps2.hpp>
#include <drivers/input/ps2_register.hpp>
#include <drivers/storage/ahci/ahci_register.hpp>
#include <drivers/storage/ahci/ahci.hpp>
#include <gfx/graphics.hpp>
#include <gfx/wm.hpp>
#include <libk/memory.hpp>
#include <proc/scheduler.hpp>
#include <fs/vfs.hpp>
#include <fs/cpfs.hpp>
#include <proc/elf.hpp>

#define FB_INFO_PHYS 0x0008F000

extern "C" {
    void ps2_register();
    void ps2_kb_register();
    void ps2_mouse_register();
    void syscall_init();
    void tss_flush();
}

struct BootFramebuffer {
    uint64 phys_base;
    uint32 width;
    uint32 height;
    uint32 pitch;
    uint32 bpp;
    uint32 format;
} __attribute__((packed));

BootFramebuffer boot_fb;

struct BootInfo {
    BootFramebuffer* fb;
};

BootInfo* bootinfo = (BootInfo*)FB_INFO_PHYS;

extern "C" void enter_usermode(uint64 rip, uint64 rsp);

extern "C" void kernel_main() {
    // 1. CPU state
    gdt_init();
    idt_init();

    // 2. Early logging
    serial_init();
    kputs("CPOSKRNL: Getting Ready...");
    kputs("CPOSKRNL: GDT, TSS & IDT initialized.");
    kputs("CPOSKRNL: Logging to Serial Port COM1.");

    // 3. Memory
    pmm::init();
    vmm::init();
    heap_init();
    kputs("CPOSKRNL: Memory Management System initialized.");

    // 4. Interrupt routing
    pic_remap();
    outb(0x21, 0xF8);
    outb(0xA1, 0xEF);

    // 5. Syscalls
    syscall_init();
    kputs("CPOSKRNL: Syscall interface initialized.");
    
    // 6. Scheduler Init
    scheduler::init();
    kputs("CPOSKRNL: Scheduler Initialized.");

    // 7. Driver model
    kdm::kdm_init();
    kputs("CPOSKRNL: KDM initialized.");

    // INPUT DRIVER REGISTRATION
    ps2_register();
    ps2_kb_register();
    ps2_mouse_register();

    // STORAGE DRIVER REGISTRATION
    ahci::register_driver();

    pci_init();
    kputs("CPOSKRNL: PCI initialized.");

    kdm::Device d{};

    d = {}; d.name = "ps2"; d.bus = kdm::BusType::PLATFORM; kdm::kdm_register_device(d);
    d = {}; d.name = "ps2-kb"; d.bus = kdm::BusType::PLATFORM; kdm::kdm_register_device(d);
    d = {}; d.name = "ps2-mouse"; d.bus = kdm::BusType::PLATFORM; kdm::kdm_register_device(d);

    kdm::kdm_bind_all();
    kputs("CPOSKRNL: KDM device/driver bind complete.");

    uint8 sector0[512] = {};
    if (ahci::read_sectors(0, 0, 1, sector0)) {
        kprintf("AHCI LBA0 read OK! sig=%x %x first4=%x %x %x %x\n",
                sector0[510], sector0[511],
                sector0[0], sector0[1], sector0[2], sector0[3]);
    } else {
        kputs("AHCI LBA0 read FAILED!");
    }

    vfs::init();
    if (cpfs::mount(0, 2048, "1:/")) {
        const char* msg = "CPFS WAL commit OK!";
        if (vfs::write_file("1:/etc/boot.txt", msg, 19)) {
            char readback[32] = {};
            size_t got = 0;
            if (vfs::read_file("1:/etc/boot.txt", readback, sizeof(readback) - 1, &got)) {
                kprintf("VFS: readback '1:/etc/boot.txt' (%u bytes): %s\n", (uint32)got, readback);
            }
        } else {
            kputs("VFS: write_file failed!");
        }

        elf::spawn("1:/bin/test_app.elf");
    }

    // 8. Graphics & Window Manager
    if (!gfx::init((gfx::FramebufferInfo*)FB_INFO_PHYS)) {
        kputs("CPOS_GFX: Initialization failed!");
        while (1) asm volatile("hlt");
    }
    gfx::enable_double_buffer(true);

    wm::init();

    wm::add_window({
        { 100, 90, 420, 240 },
        "Welcome to ComputiOS",
        gfx::Color::rgb(28, 32, 42),
        true,
        [](const gfx::Rect& c) {
            gfx::draw_text(c.x + 12, c.y + 12, "ComputiOS 1.00.0 (64-bit)", gfx::Color::rgb(130, 190, 255));
            gfx::draw_text(c.x + 12, c.y + 36, "Drag this titlebar with the mouse!", gfx::Color::rgb(220, 225, 235));
            gfx::draw_text(c.x + 12, c.y + 58, "Click [x] to close a window.", gfx::Color::rgb(170, 175, 190));
        }
    });

    wm::add_window({
        { 460, 180, 360, 200 },
        "System Info",
        gfx::Color::rgb(24, 28, 36),
        true,
        [](const gfx::Rect& c) {
            gfx::draw_text(c.x + 12, c.y + 12, "CPU: 64-bit Processor", gfx::Color::rgb(220, 225, 235));
            gfx::draw_text(c.x + 12, c.y + 32, "System Volume: 1:/", gfx::Color::rgb(220, 225, 235));
            gfx::draw_text(c.x + 12, c.y + 52, "Version: 1.00.0", gfx::Color::rgb(220, 225, 235));
        }
    });

    wm::render();
    gfx::present();

    // 9. Interrupts on
    asm volatile("sti");
    kputs("CPOSKRNL: Ready.");

    // 10. Main Event Loop
    for (;;) {
        if (wm::update()) {
            wm::render();
            gfx::present();
        }
        scheduler::reap();
        asm volatile("hlt");
    }
}