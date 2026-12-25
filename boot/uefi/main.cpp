#include "efi.hpp"
#include <common/boot_info.hpp>
#include <common/boot_menu_ui.hpp>
#include <stddef.h>

namespace {
    constexpr uint64_t P4_PHYS = 0x00030000ULL;
    constexpr uint64_t P3_PHYS = 0x00031000ULL;
    constexpr uint64_t P2_PHYS = 0x00032000ULL;
    constexpr uint64_t P3_HI_PHYS = 0x00036000ULL;
    constexpr uint64_t P2_HI_PHYS = 0x00037000ULL;
    constexpr uint64_t GDT_PHYS = 0x00038000ULL;
    constexpr uint64_t FB_INFO_PHYS = 0x0008F000ULL;
    constexpr uint64_t E820_PHYS = 0x00090000ULL;
    constexpr uint64_t KERNEL_PHYS = 0x00100000ULL;

    struct E820Entry {
        uint64_t base;
        uint64_t length;
        uint32_t type;
    } __attribute__((packed));

    struct GdtDesc {
        uint16_t limit;
        uint64_t base;
    } __attribute__((packed));

    inline void port_outb(uint16_t p, uint8_t v) {
        asm volatile("outb %0, %1" :: "a"(v), "Nd"(p));
    }

    void copy_bytes(void* dst, const void* src, uint64_t n) {
        auto* d = reinterpret_cast<volatile uint8_t*>(dst);
        const auto* s = reinterpret_cast<const uint8_t*>(src);
        for (uint64_t i = 0; i < n; i++) d[i] = s[i];
    }

    void zero_bytes(void* dst, uint64_t n) {
        auto* d = reinterpret_cast<volatile uint8_t*>(dst);
        for (uint64_t i = 0; i < n; i++) d[i] = 0;
    }

    void con_puts(EFI_SYSTEM_TABLE* st, const char* s) {
        if (!st || !st->ConOut) return;
        uint16_t buf[128];
        int p = 0;
        while (*s) {
            if (*s == '\n') {
                if (p >= 125) { buf[p] = 0; st->ConOut->OutputString(st->ConOut, buf); p = 0; }
                buf[p++] = L'\r';
                buf[p++] = L'\n';
            } else {
                if (p >= 126) { buf[p] = 0; st->ConOut->OutputString(st->ConOut, buf); p = 0; }
                buf[p++] = static_cast<uint16_t>(static_cast<uint8_t>(*s));
            }
            s++;
        }
        if (p > 0) {
            buf[p] = 0;
            st->ConOut->OutputString(st->ConOut, buf);
        }
    }

    [[noreturn]] void halt_error(EFI_SYSTEM_TABLE* st, const char* msg) {
        con_puts(st, "cposload (UEFI) FATAL: ");
        con_puts(st, msg);
        con_puts(st, "\n");
        for (;;) asm volatile("cli; hlt");
    }

    boot_menu::Key uefi_poll_key_cb(void* ctx) {
        auto* st = reinterpret_cast<EFI_SYSTEM_TABLE*>(ctx);
        if (!st || !st->ConIn) return boot_menu::KEY_NONE;
        EFI_INPUT_KEY key{};
        if (st->ConIn->ReadKeyStroke(st->ConIn, &key) != EFI_SUCCESS) {
            return boot_menu::KEY_NONE;
        }
        if (key.ScanCode == 0x17 || key.UnicodeChar == 0x1B) return boot_menu::KEY_ESC;
        if (key.ScanCode == 0x01) return boot_menu::KEY_UP;
        if (key.ScanCode == 0x02) return boot_menu::KEY_DOWN;
        if (key.UnicodeChar == 0x0D || key.UnicodeChar == 0x0A) return boot_menu::KEY_ENTER;
        if (key.UnicodeChar >= '1' && key.UnicodeChar <= '5') {
            return static_cast<boot_menu::Key>(boot_menu::KEY_1 + (key.UnicodeChar - '1'));
        }
        return boot_menu::KEY_ANY;
    }

    void uefi_wait_10ms_cb(void* ctx) {
        auto* st = reinterpret_cast<EFI_SYSTEM_TABLE*>(ctx);
        if (st && st->BootServices && st->BootServices->Stall) {
            st->BootServices->Stall(10000);
        }
    }

    void uefi_reboot_cb(void* ctx) {
        auto* st = reinterpret_cast<EFI_SYSTEM_TABLE*>(ctx);
        if (st && st->RuntimeServices && st->RuntimeServices->ResetSystem) {
            st->RuntimeServices->ResetSystem(0, EFI_SUCCESS, 0, nullptr);
        }
        port_outb(0xCF9, 0x06);
        port_outb(0x64, 0xFE);
        for (;;) asm volatile("cli; hlt");
    }

    uint32_t rank_resolution(uint32_t w, uint32_t h) {
        if (w == 1920 && h == 1080) return 8;
        if (w == 1600 && h == 900) return 7;
        if (w == 1440 && h == 900) return 6;
        if (w == 1366 && h == 768) return 5;
        if (w == 1280 && (h == 1024 || h == 800)) return 4;
        if (w == 1280 && h == 720) return 3;
        if (w == 1024 && h == 768) return 2;
        if (w == 800 && h == 600) return 1;
        return 0;
    }

    bool setup_gop(EFI_SYSTEM_TABLE* st, boot::BootInfo* bi) {
        EFI_GRAPHICS_OUTPUT_PROTOCOL* gop = nullptr;
        if (st->BootServices->LocateProtocol(&EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID, nullptr,
                                             reinterpret_cast<void**>(&gop)) != EFI_SUCCESS || !gop) {
            return false;
        }

        uint32_t best_mode = gop->Mode->Mode;
        uint32_t best_rank = 0;

        for (uint32_t m = 0; m < gop->Mode->MaxMode; m++) {
            uint64_t info_sz = 0;
            EFI_GRAPHICS_OUTPUT_MODE_INFORMATION* info = nullptr;
            if (gop->QueryMode(gop, m, &info_sz, &info) != EFI_SUCCESS || !info) continue;
            if (info->PixelFormat != 0 && info->PixelFormat != 1) continue;

            uint32_t r = rank_resolution(info->HorizontalResolution, info->VerticalResolution);
            if (r > best_rank) {
                best_rank = r;
                best_mode = m;
            }
        }

        if (best_rank > 0 && best_mode != gop->Mode->Mode) {
            gop->SetMode(gop, best_mode);
        }

        const auto* info = gop->Mode->Info;
        bi->phys_base = gop->Mode->FrameBufferBase;
        bi->width = info->HorizontalResolution;
        bi->height = info->VerticalResolution;
        bi->pitch = info->PixelsPerScanLine * 4u;
        bi->bpp = 32u;
        bi->format = (info->PixelFormat == 0) ? boot::FB_FMT_RGBX : boot::FB_FMT_BGRX;
        return bi->phys_base != 0;
    }

    uint64_t find_acpi_rsdp(EFI_SYSTEM_TABLE* st) {
        uint64_t rsdp_v1 = 0;
        for (uint64_t i = 0; i < st->NumberOfTableEntries; i++) {
            const auto& ent = st->ConfigurationTable[i];
            if (guid_eq(ent.VendorGuid, EFI_ACPI_20_TABLE_GUID)) {
                return reinterpret_cast<uint64_t>(ent.VendorTable);
            }
            if (guid_eq(ent.VendorGuid, EFI_ACPI_10_TABLE_GUID)) {
                rsdp_v1 = reinterpret_cast<uint64_t>(ent.VendorTable);
            }
        }
        return rsdp_v1;
    }

    bool load_esp_file(EFI_HANDLE image, EFI_SYSTEM_TABLE* st, const char16_t* path,
                       uint64_t max_size, bool below_4g, uint8_t** out_buf, uint64_t* out_size) {
        EFI_LOADED_IMAGE_PROTOCOL* li = nullptr;
        if (st->BootServices->HandleProtocol(image, &EFI_LOADED_IMAGE_PROTOCOL_GUID,
                                             reinterpret_cast<void**>(&li)) != EFI_SUCCESS || !li) {
            return false;
        }

        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* fs = nullptr;
        if (st->BootServices->HandleProtocol(li->DeviceHandle, &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
                                             reinterpret_cast<void**>(&fs)) != EFI_SUCCESS || !fs) {
            return false;
        }

        EFI_FILE_PROTOCOL* root = nullptr;
        if (fs->OpenVolume(fs, &root) != EFI_SUCCESS || !root) return false;

        EFI_FILE_PROTOCOL* f = nullptr;
        EFI_STATUS rc = root->Open(root, &f, reinterpret_cast<const uint16_t*>(path), EFI_FILE_MODE_READ, 0);
        root->Close(root);
        if (rc != EFI_SUCCESS || !f) return false;

        uint8_t info_buf[256];
        uint64_t info_sz = sizeof(info_buf);
        if (f->GetInfo(f, &EFI_FILE_INFO_GUID, &info_sz, info_buf) != EFI_SUCCESS) {
            f->Close(f);
            return false;
        }
        const auto* fi = reinterpret_cast<const EFI_FILE_INFO*>(info_buf);
        uint64_t fsize = fi->FileSize;
        if (fsize == 0 || fsize > max_size) {
            f->Close(f);
            return false;
        }

        uint64_t pages = (fsize + 4095ULL) / 4096ULL;
        uint64_t phys = below_4g ? 0xFFFFFFFFULL : 0ULL;
        uint32_t alloc_type = below_4g ? 1u /* AllocateMaxAddress */ : 0u /* AllocateAnyPages */;
        if (st->BootServices->AllocatePages(alloc_type, EFI_LOADER_DATA, pages, &phys) != EFI_SUCCESS) {
            f->Close(f);
            return false;
        }

        auto* buf = reinterpret_cast<uint8_t*>(phys);
        uint64_t got = 0;
        while (got < fsize) {
            uint64_t chunk = fsize - got;
            if (f->Read(f, &chunk, buf + got) != EFI_SUCCESS || chunk == 0) {
                f->Close(f);
                return false;
            }
            got += chunk;
        }
        f->Close(f);

        *out_buf = buf;
        *out_size = fsize;
        return true;
    }

    uint32_t uefi_type_to_e820(uint32_t t) {
        switch (t) {
            case EFI_CONVENTIONAL_MEMORY:
            case EFI_BOOT_SERVICES_CODE:
            case EFI_BOOT_SERVICES_DATA:
            case EFI_LOADER_CODE:
            case EFI_LOADER_DATA:
                return 1;
            case EFI_ACPI_RECLAIM_MEMORY:
                return 3;
            case EFI_ACPI_MEMORY_NVS:
                return 4;
            default:
                return 2;
        }
    }

    void write_e820_table(const uint8_t* map_buf, uint64_t map_size, uint64_t desc_size) {
        auto* count_ptr = reinterpret_cast<uint32_t*>(E820_PHYS);
        auto* out = reinterpret_cast<E820Entry*>(E820_PHYS + 0x10ULL);
        uint32_t count = 0;
        constexpr uint32_t MAX_E820 = 256;

        for (uint64_t off = 0; off + desc_size <= map_size; off += desc_size) {
            const auto* d = reinterpret_cast<const EFI_MEMORY_DESCRIPTOR*>(map_buf + off);
            uint64_t base = d->PhysicalStart;
            uint64_t len = d->NumberOfPages * 4096ULL;
            if (len == 0) continue;
            uint32_t type = uefi_type_to_e820(d->Type);

            if (count > 0 && out[count - 1].type == type &&
                out[count - 1].base + out[count - 1].length == base) {
                out[count - 1].length += len;
            } else if (count < MAX_E820) {
                out[count].base = base;
                out[count].length = len;
                out[count].type = type;
                count++;
            }
        }
        *count_ptr = count;
    }

    void setup_page_tables(uint64_t self_rip) {
        auto* p4 = reinterpret_cast<uint64_t*>(P4_PHYS);
        auto* p3 = reinterpret_cast<uint64_t*>(P3_PHYS);

        zero_bytes(p4, 4096);
        zero_bytes(p3, 4096);
        zero_bytes(reinterpret_cast<void*>(P2_PHYS), 4 * 4096);

        p4[0] = P3_PHYS | 0x03ULL;
        for (uint64_t g = 0; g < 4; g++) {
            uint64_t p2_addr = P2_PHYS + g * 4096ULL;
            p3[g] = p2_addr | 0x03ULL;
            auto* p2 = reinterpret_cast<uint64_t*>(p2_addr);
            for (uint64_t i = 0; i < 512; i++) {
                uint64_t phys = (g * 0x40000000ULL) + (i * 0x200000ULL);
                p2[i] = phys | 0x83ULL;
            }
        }

        if (self_rip >= 0x100000000ULL) {
            uint64_t i4 = (self_rip >> 39) & 0x1FFULL;
            uint64_t i3 = (self_rip >> 30) & 0x1FFULL;
            uint64_t i2 = (self_rip >> 21) & 0x1FFULL;
            uint64_t* target_p3 = (i4 == 0) ? p3 : reinterpret_cast<uint64_t*>(P3_HI_PHYS);
            if (i4 != 0) {
                zero_bytes(target_p3, 4096);
                p4[i4] = P3_HI_PHYS | 0x03ULL;
            }
            auto* p2_hi = reinterpret_cast<uint64_t*>(P2_HI_PHYS);
            zero_bytes(p2_hi, 4096);
            target_p3[i3] = P2_HI_PHYS | 0x03ULL;
            p2_hi[i2] = (self_rip & ~0x1FFFFFULL) | 0x83ULL;
        }
    }

    void setup_gdt() {
        auto* gdt = reinterpret_cast<uint64_t*>(GDT_PHYS);
        gdt[0] = 0x0000000000000000ULL;
        gdt[1] = 0x00CF9A000000FFFFULL;
        gdt[2] = 0x00CF92000000FFFFULL;
        gdt[3] = 0x00209A0000000000ULL;

        auto* desc = reinterpret_cast<GdtDesc*>(GDT_PHYS + 64ULL);
        desc->limit = 4 * 8 - 1;
        desc->base = GDT_PHYS;
    }
}

extern "C" void* memset(void* dst, int c, size_t n) {
    auto* d = reinterpret_cast<volatile uint8_t*>(dst);
    for (size_t i = 0; i < n; i++) d[i] = static_cast<uint8_t>(c);
    return dst;
}

extern "C" void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = reinterpret_cast<volatile uint8_t*>(dst);
    const auto* s = reinterpret_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

extern "C" EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE* SystemTable) {
    SystemTable->BootServices->SetWatchdogTimer(0, 0, 0, nullptr);

    boot::BootInfo bi{};
    bi.magic = boot::BOOT_INFO_MAGIC;
    bi.flags = boot::BOOT_FLAG_UEFI;
    bi.acpi_rsdp_phys = find_acpi_rsdp(SystemTable);
    bi.cpfs_start_lba = boot::CPFS_UEFI_START_LBA;
    bi.bootdrv_phys = 0;
    bi.bootdrv_size = 0;
    bi.ramdisk_phys = 0;
    bi.ramdisk_size = 0;

    if (!setup_gop(SystemTable, &bi)) {
        halt_error(SystemTable, "Failed to initialize UEFI Graphics Output Protocol.");
    }

    uint8_t* logo_stage = nullptr;
    uint64_t logo_size = 0;
    static const char16_t LPATH[] = u"\\EFI\\CPOS\\LOGO.BMP";
    load_esp_file(ImageHandle, SystemTable, LPATH, 1024ULL * 1024ULL, false, &logo_stage, &logo_size);

    boot_menu::Callbacks menu_cb{ SystemTable, uefi_poll_key_cb, uefi_wait_10ms_cb, uefi_reboot_cb };
    bi.flags |= boot_menu::run(&bi, true, logo_stage, (uint32_t)logo_size, menu_cb);

    if (logo_stage && logo_size > 0) {
        SystemTable->BootServices->FreePages(reinterpret_cast<uint64_t>(logo_stage), (logo_size + 4095ULL) / 4096ULL);
    }

    uint8_t* krnl_stage = nullptr;
    uint64_t krnl_size = 0;
    static const char16_t KPATH[] = u"\\EFI\\CPOS\\CPOSKRNL.BIN";
    if (!load_esp_file(ImageHandle, SystemTable, KPATH, 16ULL * 1024ULL * 1024ULL, false, &krnl_stage, &krnl_size)) {
        halt_error(SystemTable, "Failed to load \\EFI\\CPOS\\CPOSKRNL.BIN.");
    }

    uint8_t* pak_stage = nullptr;
    uint64_t pak_size = 0;
    static const char16_t PPATH[] = u"\\EFI\\CPOS\\BOOTDRV.PAK";
    if (load_esp_file(ImageHandle, SystemTable, PPATH, 8ULL * 1024ULL * 1024ULL, true, &pak_stage, &pak_size)) {
        bi.bootdrv_phys = reinterpret_cast<uint64_t>(pak_stage);
        bi.bootdrv_size = pak_size;
    }

    uint8_t* rd_stage = nullptr;
    uint64_t rd_size = 0;
    static const char16_t RPATH[] = u"\\EFI\\CPOS\\CPFS.IMG";
    if (load_esp_file(ImageHandle, SystemTable, RPATH, 128ULL * 1024ULL * 1024ULL, true, &rd_stage, &rd_size)) {
        bi.ramdisk_phys = reinterpret_cast<uint64_t>(rd_stage);
        bi.ramdisk_size = rd_size;
        bi.flags |= boot::BOOT_FLAG_RAMDISK;
    }

    uint64_t map_cap = 32768;
    uint8_t* map_buf = nullptr;
    if (SystemTable->BootServices->AllocatePool(EFI_LOADER_DATA, map_cap,
                                                reinterpret_cast<void**>(&map_buf)) != EFI_SUCCESS) {
        halt_error(SystemTable, "AllocatePool failed for memory map.");
    }

    uint64_t map_size = 0, map_key = 0, desc_size = 0;
    uint32_t desc_ver = 0;
    for (int attempt = 0; attempt < 8; attempt++) {
        map_size = map_cap;
        EFI_STATUS rc = SystemTable->BootServices->GetMemoryMap(
            &map_size, reinterpret_cast<EFI_MEMORY_DESCRIPTOR*>(map_buf),
            &map_key, &desc_size, &desc_ver);
        if (rc == EFI_BUFFER_TOO_SMALL) {
            SystemTable->BootServices->FreePool(map_buf);
            map_cap = map_size + 8192;
            if (SystemTable->BootServices->AllocatePool(EFI_LOADER_DATA, map_cap,
                                                        reinterpret_cast<void**>(&map_buf)) != EFI_SUCCESS) {
                halt_error(SystemTable, "Failed to grow memory map buffer.");
            }
            continue;
        }
        if (rc != EFI_SUCCESS) halt_error(SystemTable, "GetMemoryMap failed.");
        if (SystemTable->BootServices->ExitBootServices(ImageHandle, map_key) == EFI_SUCCESS) break;
        if (attempt == 7) halt_error(SystemTable, "ExitBootServices failed.");
    }

    asm volatile("cli");

    write_e820_table(map_buf, map_size, desc_size);
    copy_bytes(reinterpret_cast<void*>(FB_INFO_PHYS), &bi, sizeof(bi));
    copy_bytes(reinterpret_cast<void*>(KERNEL_PHYS), krnl_stage, krnl_size);

    uint64_t cur_rip = reinterpret_cast<uint64_t>(&&handoff_jump);
    setup_page_tables(cur_rip);
    setup_gdt();

handoff_jump:
    register uint64_t r_cr3 asm("rax") = P4_PHYS;
    register uint64_t r_rdi asm("rdi") = FB_INFO_PHYS;
    register uint64_t r_jmp asm("rbx") = KERNEL_PHYS;
    register uint64_t r_gdtr asm("rdx") = GDT_PHYS + 64ULL;

    asm volatile(
        "mov %%rax, %%cr3\n"
        "lgdt (%%rdx)\n"
        "mov $0x10, %%cx\n"
        "mov %%cx, %%ds\n"
        "mov %%cx, %%es\n"
        "mov %%cx, %%ss\n"
        "mov %%cx, %%fs\n"
        "mov %%cx, %%gs\n"
        "mov $0x7E000, %%rsp\n"
        "xor %%rbp, %%rbp\n"
        "pushq $0x18\n"
        "pushq %%rbx\n"
        "lretq\n"
        :
        : "r"(r_cr3), "r"(r_rdi), "r"(r_jmp), "r"(r_gdtr)
        : "rcx", "memory"
    );

    __builtin_unreachable();
}