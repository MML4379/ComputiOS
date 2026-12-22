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
#include <drivers/pci.hpp>
#include <drivers/input/ps2.hpp>
#include <drivers/input/ps2_register.hpp>
#include <drivers/storage/ahci/ahci_register.hpp>
#include <drivers/storage/ahci/ahci.hpp>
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
    kputs(is_uefi ? "CPOSKRNL: Boot firmware: UEFI" : "CPOSKRNL: Boot firmware: Legacy BIOS");
    kprintf("CPOSKRNL: CPFS LBA=0x%x ACPI RSDP=0x%x\n", (uint32_t)cpfs_start_lba, (uint32_t)acpi_rsdp_phys);

    // 3. Memory
    pmm::init();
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
    boot_splash::set_progress(65);

    uint8_t sector0[512] = {};
    if (ahci::read_sectors(0, 0, 1, sector0)) {
        kprintf("AHCI LBA0 read OK! sig=%x %x first4=%x %x %x %x\n",
                sector0[510], sector0[511],
                sector0[0], sector0[1], sector0[2], sector0[3]);
    } else {
        kputs("AHCI LBA0 read FAILED!");
    }

    // 8. Filesystems
    vfs::init();
    if (!cpfs::mount(0, cpfs_start_lba, "1:/")) {
        kputs("CPOSKRNL: Failed to mount root volume '1:/'!");
    }
    if (!fat32::mount(1, 0, "2:/")) {
        kputs("CPOSKRNL: No FAT32 volume found on disk 1");
    }
    boot_splash::set_progress(85);

    // Userspace drivers + Login handoff
    kdm::kdm_bind_udm_drivers();
    boot_splash::set_progress(95);

    elf::spawn("1:/cpos/system/login.elf");
    boot_splash::set_progress(100);

    // 9. Interrupts on
    asm volatile("sti");
    kputs("CPOSKRNL: Ready.");

    // 10. Main Event Loop
    for (;;) {
        scheduler::reap();
        asm volatile("hlt");
    }
}