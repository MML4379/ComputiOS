#include <stdint.h>
#include <stddef.h>
#include <common/stop_codes.hpp>
#include <common/boot_info.hpp>
#include <common/boot_menu_ui.hpp>

struct Stage2Config {
    uint32_t magic;
    uint64_t cpfs_start_lba;
    uint64_t cpfs_sectors;
} __attribute__((packed));

extern "C" Stage2Config stage2_cfg;
extern "C" uint32_t bios_read_blocks(uint32_t lba512_lo, uint32_t lba512_hi, uint32_t count_4k);
extern "C" uint32_t bios_poll_key(uint32_t* out_ticks);
extern "C" [[noreturn]] void bios_reboot();
extern "C" [[noreturn]] void enter_long_mode(uint32_t p4_phys, uint32_t kernel_entry, uint32_t fb_info_phys);

namespace {
    constexpr uint32_t BLOCK_SIZE = 4096;
    constexpr uint32_t BOUNCE_ADDR = 0x00020000;
    constexpr uint32_t P4_PHYS = 0x00030000;
    constexpr uint32_t P3_PHYS = 0x00031000;
    constexpr uint32_t P2_PHYS = 0x00032000;
    constexpr uint32_t FB_INFO_PHYS = 0x0008F000;
    constexpr uint32_t E820_PHYS = 0x00090000;
    constexpr uint32_t KERNEL_PHYS = 0x00100000;
    constexpr uint32_t LOGO_PHYS = 0x00500000;
    constexpr uint32_t LOGO_MAX = 0x00080000;
    constexpr uint32_t BOOTDRV_PHYS = 0x00600000;
    constexpr uint32_t BOOTDRV_MAX = 0x00200000;

    struct E820Entry {
        uint64_t base;
        uint64_t length;
        uint32_t type;
    } __attribute__((packed));

    struct CpfsSuperblock {
        char magic[8];
        uint32_t version;
        uint32_t block_size;
        uint64_t total_blocks;
        uint64_t journal_start;
        uint64_t journal_blocks;
        uint64_t journal_seq;
        uint64_t bitmap_start;
        uint64_t bitmap_blocks;
        uint64_t inode_start;
        uint64_t inode_blocks;
        uint32_t inode_count;
        uint32_t root_inode;
        uint64_t data_start;
        uint32_t flags;
    } __attribute__((packed));

    struct CpfsExtent {
        uint64_t start_block;
        uint32_t block_count;
    } __attribute__((packed));

    struct CpfsInode {
        uint32_t id;
        uint16_t type;
        uint16_t flags;
        uint64_t size_bytes;
        uint8_t reserved[16];
        uint32_t parent_id;
        uint32_t extent_count;
        CpfsExtent direct[12];
    } __attribute__((packed));

    struct CpfsDirEntry {
        uint32_t id;
        uint16_t type;
        uint16_t name_len;
        char name[248];
    } __attribute__((packed));

    struct BootFramebuffer {
        uint64_t phys_base;
        uint32_t width;
        uint32_t height;
        uint32_t pitch;
        uint32_t bpp;
        uint32_t format;
    } __attribute__((packed));

    uint64_t g_cpfs_start_lba = boot::CPFS_BIOS_START_LBA;
    CpfsSuperblock g_sb;
    uint8_t g_blk_buf[BLOCK_SIZE];

    inline void outb(uint16_t p, uint8_t v) {
        asm volatile("outb %0, %1" :: "a"(v), "Nd"(p));
    }

    inline uint8_t inb(uint16_t p) {
        uint8_t v; asm volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v;
    }

    void serial_putc(char c) {
        if (inb(0x3F8 + 5) == 0xFF) return;
        for (uint32_t i = 0; i < 50000; i++) {
            if (inb(0x3F8 + 5) & 0x20) {
                outb(0x3F8, (uint8_t)c);
                return;
            }
        }
    }

    void serial_puts(const char* s) {
        while (*s) {
            if (*s == '\n') serial_putc('\r');
            serial_putc(*s++);
        }
    }

    void serial_dec(uint32_t v) {
        char buf[12];
        int i = 0;
        if (v == 0) { serial_putc('0'); return; }
        while (v > 0) { buf[i++] = (char)('0' + (v % 10)); v /= 10; }
        while (i--) serial_putc(buf[i]);
    }

    void fb_draw_char(const BootFramebuffer* fb, uint32_t x, uint32_t y, char c) {
        uint8_t idx = (uint8_t)c < 128 ? (uint8_t)c : (uint8_t)'?';
        uint8_t* base = reinterpret_cast<uint8_t*>((uint32_t)fb->phys_base);
        for (uint32_t row = 0; row < 16; row++) {
            if (y + row >= fb->height) break;
            uint8_t bits = font8x16[idx][row];
            uint32_t* dst = reinterpret_cast<uint32_t*>(base + (y + row) * fb->pitch);
            for (uint32_t col = 0; col < 8; col++) {
                if (x + col >= fb->width) break;
                if (bits & (0x80u >> col)) dst[x + col] = 0x00FFFFFFu;
            }
        }
    }

    void fb_draw_text(const BootFramebuffer* fb, uint32_t x, uint32_t y, const char* s) {
        while (*s) {
            fb_draw_char(fb, x, y, *s++);
            x += 8;
        }
    }

    void fmt_hex32(char* out, uint32_t v) {
        static constexpr char HEX[] = "0123456789ABCDEF";
        out[0] = '0';
        out[1] = 'x';
        for (int i = 0; i < 8; i++) {
            out[2 + i] = HEX[(v >> ((7 - i) * 4)) & 0xFu];
        }
        out[10] = '\0';
    }

    [[noreturn]] void fail(uint32_t code, const char* msg) {
        char hex[12];
        fmt_hex32(hex, code);

        serial_puts("cposload: STOP ");
        serial_puts(hex);
        serial_puts(" (");
        serial_puts(stop::name(code));
        serial_puts("): ");
        serial_puts(msg);
        serial_puts("\n");

        const auto* fb = reinterpret_cast<const BootFramebuffer*>(FB_INFO_PHYS);
        if (fb->phys_base != 0 && fb->phys_base < 0x100000000ULL && fb->bpp == 32 && fb->width > 0 && fb->height > 0) {
            fb_draw_text(fb, 12, 12, "CPOSLOAD STOP:");
            fb_draw_text(fb, 132, 12, hex);
            fb_draw_text(fb, 12, 32, stop::name(code));
            fb_draw_text(fb, 12, 52, msg);
        }

        for (;;) asm volatile("cli; hlt");
    }

    void copy_bytes(void* dst, const void* src, uint32_t n) {
        auto* d = reinterpret_cast<uint8_t*>(dst);
        const auto* s = reinterpret_cast<const uint8_t*>(src);
        for (uint32_t i = 0; i < n; i++) d[i] = s[i];
    }

    void zero_bytes(void* dst, uint32_t n) {
        auto* d = reinterpret_cast<uint8_t*>(dst);
        for (uint32_t i = 0; i < n; i++) d[i] = 0;
    }

    // PIT channel 2 ~10 ms hardware wait (also pumps BIOS IRQ0/IRQ1 once per ms)
    void bios_wait_10ms_cb(void*) {
        for (uint32_t m = 0; m < 10; m++) {
            uint8_t p61 = inb(0x61);
            outb(0x61, (uint8_t)((p61 & 0xFDu) | 0x01u));
            outb(0x43, 0xB0);
            uint16_t reload = 1193;
            outb(0x42, (uint8_t)(reload & 0xFFu));
            outb(0x42, (uint8_t)(reload >> 8));
            for (uint32_t guard = 0; guard < 150000; guard++) {
                if (inb(0x61) & 0x20u) break;
                asm volatile("pause");
            }
        }
    }

    boot_menu::Key bios_poll_key_cb(void*) {
        uint32_t ticks = 0;
        uint32_t ax = bios_poll_key(&ticks);
        if (ax == 0) return boot_menu::KEY_NONE;
        uint8_t al = (uint8_t)(ax & 0xFFu);
        uint8_t ah = (uint8_t)((ax >> 8) & 0xFFu);
        if (al == 0x1Bu || ah == 0x01u) return boot_menu::KEY_ESC;
        if (ah == 0x48u) return boot_menu::KEY_UP;
        if (ah == 0x50u) return boot_menu::KEY_DOWN;
        if (al == 0x0Du || al == 0x0Au) return boot_menu::KEY_ENTER;
        if (al >= '1' && al <= '5') {
            return static_cast<boot_menu::Key>(boot_menu::KEY_1 + (al - '1'));
        }
        return boot_menu::KEY_ANY;
    }

    void bios_reboot_cb(void*) {
        bios_reboot();
    }

    bool read_cpfs_block(uint64_t blk, void* dst) {
        uint64_t lba = g_cpfs_start_lba + blk * 8ULL;
        if (bios_read_blocks((uint32_t)(lba & 0xFFFFFFFFULL), (uint32_t)(lba >> 32), 1) != 0) {
            return false;
        }
        copy_bytes(dst, reinterpret_cast<const void*>(BOUNCE_ADDR), BLOCK_SIZE);
        return true;
    }

    bool read_inode(uint32_t id, CpfsInode* out) {
        uint64_t blk = g_sb.inode_start + (id / 16u);
        uint32_t off = (id % 16u) * 256u;
        if (!read_cpfs_block(blk, g_blk_buf)) return false;
        copy_bytes(out, g_blk_buf + off, sizeof(CpfsInode));
        return out->id == id;
    }

    bool find_child(const CpfsInode& dir, const char* name, uint32_t name_len, uint32_t* out_id) {
        if (dir.type != 2) return false;
        uint32_t ext_cnt = dir.extent_count > 12 ? 12 : dir.extent_count;

        for (uint32_t e = 0; e < ext_cnt; e++) {
            for (uint32_t b = 0; b < dir.direct[e].block_count; b++) {
                if (!read_cpfs_block(dir.direct[e].start_block + b, g_blk_buf)) return false;

                for (uint32_t i = 0; i < 16; i++) {
                    const auto* ent = reinterpret_cast<const CpfsDirEntry*>(g_blk_buf + i * 256u);
                    if (ent->id == 0 || ent->name_len != name_len) continue;
                    bool match = true;
                    for (uint32_t j = 0; j < name_len; j++) {
                        if (ent->name[j] != name[j]) { match = false; break; }
                    }
                    if (match) {
                        *out_id = ent->id;
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool resolve_path(const char* path, CpfsInode* out) {
        CpfsInode cur{};
        if (!read_inode(g_sb.root_inode, &cur)) return false;

        while (*path) {
            while (*path == '/') path++;
            if (!*path) break;

            const char* start = path;
            while (*path && *path != '/') path++;
            uint32_t len = (uint32_t)(path - start);

            uint32_t child_id = 0;
            if (!find_child(cur, start, len, &child_id)) return false;
            if (!read_inode(child_id, &cur)) return false;
        }
        *out = cur;
        return true;
    }

    bool load_cpfs_file(const char* path, uint32_t dst_phys, uint32_t max_bytes, uint32_t* out_size) {
        CpfsInode ino{};
        if (!resolve_path(path, &ino) || ino.type != 1 || ino.size_bytes == 0 || ino.size_bytes > max_bytes) {
            return false;
        }

        uint8_t* dst = reinterpret_cast<uint8_t*>(dst_phys);
        uint32_t remaining = (uint32_t)ino.size_bytes;
        uint32_t ext_cnt = ino.extent_count > 12 ? 12 : ino.extent_count;
        bool multi_ok = true;

        for (uint32_t e = 0; e < ext_cnt && remaining > 0; e++) {
            uint32_t b = 0;
            while (b < ino.direct[e].block_count && remaining > 0) {
                uint32_t avail = ino.direct[e].block_count - b;
                uint32_t run = multi_ok ? avail : 1u;
                if (run > 8u) run = 8u;

                uint64_t lba = g_cpfs_start_lba + (ino.direct[e].start_block + b) * 8ULL;
                if (bios_read_blocks((uint32_t)(lba & 0xFFFFFFFFULL), (uint32_t)(lba >> 32), run) != 0) {
                    if (run > 1u) {
                        multi_ok = false;
                        continue;
                    }
                    return false;
                }

                uint32_t got_bytes = run * BLOCK_SIZE;
                uint32_t chunk = (remaining < got_bytes) ? remaining : got_bytes;
                copy_bytes(dst, reinterpret_cast<const void*>(BOUNCE_ADDR), chunk);
                dst += chunk;
                remaining -= chunk;
                b += run;
            }
        }

        if (remaining != 0) return false;
        if (out_size) *out_size = (uint32_t)ino.size_bytes;
        return true;
    }

    uint32_t find_ramdisk_phys(uint32_t bytes) {
        uint32_t count = *reinterpret_cast<const uint32_t*>(E820_PHYS);
        const auto* entries = reinterpret_cast<const E820Entry*>(E820_PHYS + 0x10u);

        for (uint32_t i = 0; i < count; i++) {
            if (entries[i].type != 1 || entries[i].length == 0) continue;
            uint64_t start = (entries[i].base + 0xFFFULL) & ~0xFFFULL;
            uint64_t end = (entries[i].base + entries[i].length) & ~0xFFFULL;
            if (start < 0x02000000ULL) start = 0x02000000ULL;
            if (end > 0x7F000000ULL) end = 0x7F000000ULL;
            if (end > start && (end - start) >= bytes) {
                return (uint32_t)start;
            }
        }
        return 0;
    }

    bool load_ramdisk(uint32_t dst_phys, uint32_t total_blocks) {
        uint8_t* dst = reinterpret_cast<uint8_t*>(dst_phys);
        uint32_t done = 0;
        bool multi_ok = true;

        while (done < total_blocks) {
            uint32_t run = multi_ok ? (total_blocks - done) : 1u;
            if (run > 8u) run = 8u;

            uint64_t lba = g_cpfs_start_lba + (uint64_t)done * 8ULL;
            if (bios_read_blocks((uint32_t)(lba & 0xFFFFFFFFULL), (uint32_t)(lba >> 32), run) != 0) {
                if (run > 1u) {
                    multi_ok = false;
                    continue;
                }
                return false;
            }
            copy_bytes(dst + (done * BLOCK_SIZE), reinterpret_cast<const void*>(BOUNCE_ADDR), run * BLOCK_SIZE);
            done += run;
        }
        return true;
    }

    void setup_page_tables() {
        auto* p4 = reinterpret_cast<uint64_t*>(P4_PHYS);
        auto* p3 = reinterpret_cast<uint64_t*>(P3_PHYS);

        zero_bytes(p4, BLOCK_SIZE);
        zero_bytes(p3, BLOCK_SIZE);
        zero_bytes(reinterpret_cast<void*>(P2_PHYS), 4 * BLOCK_SIZE);

        p4[0] = (uint64_t)P3_PHYS | 0x03ULL;
        for (uint32_t g = 0; g < 4; g++) {
            uint32_t p2_addr = P2_PHYS + g * BLOCK_SIZE;
            p3[g] = (uint64_t)p2_addr | 0x03ULL;
            auto* p2 = reinterpret_cast<uint64_t*>(p2_addr);
            for (uint64_t i = 0; i < 512; i++) {
                uint64_t phys = ((uint64_t)g * 0x40000000ULL) + (i * 0x200000ULL);
                p2[i] = phys | 0x83ULL;
            }
        }
    }
}

extern "C" void* memset(void* dst, int c, size_t n) {
    auto* d = reinterpret_cast<volatile uint8_t*>(dst);
    for (size_t i = 0; i < n; i++) d[i] = (uint8_t)c;
    return dst;
}

extern "C" void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = reinterpret_cast<volatile uint8_t*>(dst);
    const auto* s = reinterpret_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

extern "C" void cposload_main() {
    if (stage2_cfg.magic == 0x47464343u && stage2_cfg.cpfs_start_lba != 0) {
        g_cpfs_start_lba = stage2_cfg.cpfs_start_lba;
    }

    serial_puts("cposload: mounting CPFS v2...\n");

    if (!read_cpfs_block(0, g_blk_buf)) fail(stop::BOOT_DISK_READ, "Disk read failed while reading CPFS superblock");
    copy_bytes(&g_sb, g_blk_buf, sizeof(CpfsSuperblock));

    const char expected[8] = {'C','P','F','S','0','0','0','2'};
    for (int i = 0; i < 8; i++) {
        if (g_sb.magic[i] != expected[i]) fail(stop::BOOT_INVALID_CPFS, "Invalid CPFS0002 volume signature");
    }

    auto* bi = reinterpret_cast<boot::BootInfo*>(FB_INFO_PHYS);
    bi->magic = boot::BOOT_INFO_MAGIC;
    bi->flags = 0;
    bi->acpi_rsdp_phys = 0;
    bi->cpfs_start_lba = g_cpfs_start_lba;
    bi->bootdrv_phys = 0;
    bi->bootdrv_size = 0;
    bi->ramdisk_phys = 0;
    bi->ramdisk_size = 0;

    // Load ComputiOS logo for pre-boot splash + graphical Boot Manager
    uint32_t logo_size = 0;
    const uint8_t* logo_ptr = nullptr;
    if (load_cpfs_file("cpos/system/logo.bmp", LOGO_PHYS, LOGO_MAX, &logo_size)) {
        logo_ptr = reinterpret_cast<const uint8_t*>(LOGO_PHYS);
    }

    boot_menu::Callbacks menu_cb{ nullptr, bios_poll_key_cb, bios_wait_10ms_cb, bios_reboot_cb };
    bi->flags |= boot_menu::run(bi, false, logo_ptr, logo_size, menu_cb);

    uint32_t krnl_size = 0;
    if (!load_cpfs_file("cpos/system/cposkrnl.bin", KERNEL_PHYS, 4u * 1024u * 1024u, &krnl_size)) {
        fail(stop::BOOT_KERNEL_NOT_FOUND, "1:/cpos/system/cposkrnl.bin not found or unreadable");
    }
    serial_puts("cposload: loaded kernel (");
    serial_dec(krnl_size);
    serial_puts(" bytes)\n");

    uint32_t pak_size = 0;
    if (load_cpfs_file("cpos/system/bootdrv.pak", BOOTDRV_PHYS, BOOTDRV_MAX, &pak_size)) {
        bi->bootdrv_phys = BOOTDRV_PHYS;
        bi->bootdrv_size = pak_size;
        serial_puts("cposload: preloaded bootdrv.pak (");
        serial_dec(pak_size);
        serial_puts(" bytes)\n");
    }

    if (stage2_cfg.magic == 0x47464343u && stage2_cfg.cpfs_sectors > 0) {
        uint32_t rd_blocks = (uint32_t)(stage2_cfg.cpfs_sectors / 8ULL);
        uint32_t rd_bytes = rd_blocks * BLOCK_SIZE;
        uint32_t rd_phys = find_ramdisk_phys(rd_bytes);
        if (rd_phys != 0) {
            serial_puts("cposload: loading live RAM disk (");
            serial_dec(rd_bytes / (1024 * 1024));
            serial_puts(" MiB)...\n");
            if (load_ramdisk(rd_phys, rd_blocks)) {
                bi->ramdisk_phys = rd_phys;
                bi->ramdisk_size = rd_bytes;
                bi->flags |= boot::BOOT_FLAG_RAMDISK;
            }
        }
    }

    serial_puts("cposload: entering 64-bit long mode...\n");
    setup_page_tables();
    enter_long_mode(P4_PHYS, KERNEL_PHYS, FB_INFO_PHYS);
}