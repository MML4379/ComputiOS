// ComputiOS Kernel
// https://github.com/MML4379/ComputiOS

#include "kernel.hpp"
#include "panic.hpp"
#include <common/boot_info.hpp>
#include <arch/x86_64/gdt.hpp>
#include <arch/x86_64/tss.hpp>
#include <libk/kprint.hpp>
#include <stdint.h>
#include <stddef.h>
#include <arch/x86_64/idt.hpp>
#include <arch/x86_64/pic.hpp>
#include <arch/x86_64/serial.hpp>
#include <arch/x86_64/io.hpp>
#include <mm/memory_manager.hpp>
#include <mm/vmm.hpp>
#include <mm/heap.hpp>
#include <drivers/kdm.hpp>
#include <drivers/kdrv_loader.hpp>
#include <drivers/pci.hpp>
#include <drivers/input/ps2.hpp>
#include <drivers/input/ps2_register.hpp>
#include <drivers/storage/block.hpp>
#include <gfx/graphics.hpp>
#include <gfx/boot_splash.hpp>
#include <libk/memory.hpp>
#include <proc/scheduler.hpp>
#include <fs/vfs.hpp>
#include <fs/cpfs.hpp>
#include <proc/elf.hpp>
#include <arch/x86_64/acpi.hpp>
#include <arch/x86_64/apic.hpp>
#include <obmgr/object.hpp>
#include <obmgr/namespace.hpp>
#include <fs/fat32.hpp>
#include <arch/x86_64/smp.hpp>

#define FB_INFO_PHYS 0x0008F000

extern "C" {
    void ps2_register();
    void ps2_kb_register();
    void ps2_mouse_register();
    void syscall_init();
    void tss_flush();
}

extern "C" void enter_usermode(uint64_t rip, uint64_t rsp);

static void enable_sse() {
    uint64_t cr0, cr4;
    asm volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1ULL << 2); // clear EM
    cr0 |= (1ULL << 1); // set MP
    asm volatile("mov %0, %%cr0" :: "r"(cr0) : "memory");

    asm volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ULL << 9) | (1ULL << 10); // OSFXSR | OSXMMEXCPT
    asm volatile("mov %0, %%cr4" :: "r"(cr4) : "memory");

    asm volatile("fninit");
}

static void dump_klog_on_screen(const char* header) {
    if (!gfx::ready()) return;
    gfx::clear(gfx::Color::hex(0x0B1018));
    gfx::draw_text(12, 12, header, gfx::Color::hex(0xFF6B6B));

    const char* log = serial_get_klog();
    size_t len = serial_get_klog_len();
    int32_t max_lines = ((int32_t)gfx::height() - 48) / 16;
    if (max_lines < 10) max_lines = 10;

    size_t start = len;
    int32_t lines = 0;
    while (start > 0 && lines < max_lines) {
        start--;
        if (log[start] == '\n') lines++;
    }
    if (start > 0 && log[start] == '\n') start++;

    int32_t max_cols = ((int32_t)gfx::width() - 24) / 8;
    if (max_cols > 220) max_cols = 220;

    int32_t y = 36;
    size_t pos = start;
    char line[224];
    while (pos < len && y + 16 <= (int32_t)gfx::height()) {
        int32_t col = 0;
        while (pos < len && log[pos] != '\n') {
            if (col < max_cols) line[col++] = log[pos];
            pos++;
        }
        if (pos < len && log[pos] == '\n') pos++;
        line[col] = '\0';
        gfx::draw_text(12, y, line, gfx::Color::hex(0xD8E2EE));
        y += 16;
    }
}

extern "C" void kernel_main() {
    // 0. Enable SSE
    enable_sse();

    // Snapshot boot handoff info before any early memory init
    boot::BootInfo bi = *reinterpret_cast<const boot::BootInfo*>(FB_INFO_PHYS);
    bool has_ext = (bi.magic == boot::BOOT_INFO_MAGIC);
    bool is_uefi = has_ext && ((bi.flags & boot::BOOT_FLAG_UEFI) != 0);
    uint64_t cpfs_start_lba = (has_ext && bi.cpfs_start_lba != 0) ? bi.cpfs_start_lba : boot::CPFS_BIOS_START_LBA;
    uint64_t acpi_rsdp_phys = has_ext ? bi.acpi_rsdp_phys : 0;

    // 1. CPU state
    gdt_init();
    idt_init();

    // 2. Early logging
    serial_init();
    kputs("CPOSKRNL: Getting Ready...");
    kputs("CPOSKRNL: GDT, TSS & IDT initialized.");
    kputs("CPOSKRNL: Logging to Serial Port COM1.");
    kputs(is_uefi ? "CPOSKRNL: Boot firmware is UEFI" : "CPOSKRNL: Boot firmware is Legacy BIOS");
    kprintf("CPOSKRNL: CPFS LBA=%x ACPI RSDP=%x\n", cpfs_start_lba, acpi_rsdp_phys);

    // 3. Memory
    pmm::init();
    if (has_ext && bi.bootdrv_phys && bi.bootdrv_size) {
        pmm::reserve_range(bi.bootdrv_phys, bi.bootdrv_size);
    }
    if (has_ext && bi.ramdisk_phys && bi.ramdisk_size) {
        pmm::reserve_range(bi.ramdisk_phys, bi.ramdisk_size);
    }
    vmm::init();
    heap_init();
    kputs("CPOSKRNL: Memory Management System initialized.");

    // 3b. Early Graphics + Boot Splash
    if (!gfx::init(reinterpret_cast<gfx::FramebufferInfo*>(FB_INFO_PHYS))) {
        kputs("CPOS_GFX: Initialization failed!");
        while (1) asm volatile("hlt");
    }
    boot_splash::init(gfx::get_lfb(), bi.width, bi.height, bi.pitch);
    boot_splash::set_progress(15);

    // Object Manager Initialization
    obmgr::ob_init_namespace();

    // 4. Interrupt routing
    acpi::set_rsdp_hint(acpi_rsdp_phys);
    pic_remap();
    if (!apic::init(1000)) {
        // fallback to PIC if APIC bring up fails
        outb(0x21, 0xF8);
        outb(0xA1, 0xEF);
    }
    boot_splash::set_progress(30);

    // 5. Syscalls
    syscall_init();
    kputs("CPOSKRNL: Syscall interface initialized.");

    // 6. Scheduler Init
    scheduler::init();
    kputs("CPOSKRNL: Scheduler Initialized.");
    boot_splash::set_progress(45);

    // 6b. SMP Multi-Core Bring up
    smp::init();
    boot_splash::set_progress(55);

    // 7. Driver model
    kdm::kdm_init();
    serial_register_device();
    gfx::register_device();
    kputs("CPOSKRNL: KDM initialized.");

    // INPUT DRIVER REGISTRATION
    ps2_register();
    ps2_kb_register();
    ps2_mouse_register();

    // BLOCK LAYER & MODULAR BOOT-START KERNEL DRIVERS (.drv)
    blk::init();
    kdrv::init();
    if (has_ext && bi.bootdrv_phys && bi.bootdrv_size) {
        uint32_t loaded = kdrv::load_pack(bi.bootdrv_phys, bi.bootdrv_size);
        kprintf("CPOSKRNL: Loaded %u boot-start kernel driver(s) from BOOTDRV.PAK\n", loaded);
    }

    pci_init();
    kputs("CPOSKRNL: PCI initialized.");

    kdm::Device d{};

    d = {}; d.name = "ps2"; d.bus = kdm::BusType::PLATFORM; kdm::kdm_register_device(d);
    d = {}; d.name = "ps2-kb"; d.bus = kdm::BusType::PLATFORM; kdm::kdm_register_device(d);
    d = {}; d.name = "ps2-mouse"; d.bus = kdm::BusType::PLATFORM; kdm::kdm_register_device(d);

    kdm::kdm_bind_all();
    kputs("CPOSKRNL: KDM device/driver bind complete.");
    boot_splash::set_progress(65);

    uint8_t sector0[512] = {};
    if (blk::disk_count() > 0 && blk::read_sectors(0, 0, 1, sector0)) {
        kprintf("BLK0 LBA0 read OK! sig=%x %x first4=%x %x %x %x\n",
                sector0[510], sector0[511],
                sector0[0], sector0[1], sector0[2], sector0[3]);
    } else {
        kputs("BLK0 LBA0 read skipped or FAILED!");
    }

    // 8. Filesystems
    vfs::init();
    int32_t root_disk = -1;
    uint32_t ndisks = blk::disk_count();
    for (uint32_t idx = 0; idx < ndisks; idx++) {
        if (cpfs::mount(idx, cpfs_start_lba, "1:/")) {
            root_disk = (int32_t)idx;
            break;
        }
        if (cpfs_start_lba != boot::CPFS_BIOS_START_LBA &&
            cpfs::mount(idx, boot::CPFS_BIOS_START_LBA, "1:/")) {
            root_disk = (int32_t)idx;
            break;
        }
    }
    if (root_disk < 0) {
        kputs("CPOSKRNL: Failed to mount root volume '1:/'!");
        dump_klog_on_screen("FATAL: Failed to mount 1:/ (no CPFS volume found) - Boot Log:");
        for (;;) asm volatile("cli; hlt");
    }

    bool fat_mounted = false;
    for (uint32_t idx = 0; idx < ndisks; idx++) {
        if ((int32_t)idx == root_disk) continue;
        if (fat32::mount(idx, 0, "2:/")) {
            fat_mounted = true;
            break;
        }
    }
    if (!fat_mounted) {
        kputs("CPOSKRNL: No secondary FAT32 volume mounted on '2:/'");
    }
    boot_splash::set_progress(85);

    // Remaining Ring 0 drivers (.drv) + Ring 3 UDM drivers (.elf) + Login handoff
    kdm::kdm_load_kernel_drivers("1:/cpos/system/drivers");
    kdm::kdm_bind_udm_drivers("1:/cpos/drivers");
    boot_splash::set_progress(95);

    if (!elf::spawn("1:/cpos/system/login.elf")) {
        kputs("CPOSKRNL: Failed to spawn 1:/cpos/system/login.elf!");
        gfx::boot_status("FATAL: Failed to spawn 1:/cpos/system/login.elf");
    }
    boot_splash::set_progress(100);

    // 9. Interrupts on
    asm volatile("sti");
    kputs("CPOSKRNL: Ready.");

    // 10. Main Event Loop
    for (;;) {
        scheduler::reap();
        kdrv::poll_loop_hooks();
        asm volatile("hlt");
    }
}