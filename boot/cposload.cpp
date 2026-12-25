#include <stdint.h>
#include <stddef.h>
#include <common/stop_codes.hpp>
#include <common/font8x16.hpp>
#include <common/boot_info.hpp>

extern "C" uint32_t bios_read_block(uint32_t lba_lo, uint32_t lba_hi);
extern "C" [[noreturn]] void enter_long_mode(uint32_t p4_phys, uint32_t kernel_entry, uint32_t fb_info_phys);

namespace {
    constexpr uint64_t CPFS_START_LBA = 2048;
    constexpr uint32_t BLOCK_SIZE = 4096;
    constexpr uint32_t BOUNCE_ADDR = 0x00020000;
    constexpr uint32_t P4_PHYS = 0x00030000;
    constexpr uint32_t P3_PHYS = 0x00031000;
    constexpr uint32_t P2_PHYS = 0x00032000;
    constexpr uint32_t FB_INFO_PHYS = 0x0008F000;
    constexpr uint32_t KERNEL_PHYS = 0x00100000;
    constexpr uint32_t BOOTDRV_PHYS = 0x00600000;
    constexpr uint32_t BOOTDRV_MAX = 0x00200000;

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

    void serial_dec(uint32_t v) {
        char buf[12];
        int i = 0;
        if (v == 0) { serial_putc('0'); return; }
        while (v > 0) { buf[i++] = (char)('0' + (v % 10)); v /= 10; }
        while (i--) serial_putc(buf[i]);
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

    bool read_cpfs_block(uint64_t blk, void* dst) {
        uint64_t lba = CPFS_START_LBA + blk * 8ULL;
        if (bios_read_block((uint32_t)(lba & 0xFFFFFFFFULL), (uint32_t)(lba >> 32)) != 0) {
            return false;
        }
        copy_bytes(dst, reinterpret_cast<const void*>(BOUNCE_ADDR), BLOCK_SIZE);
        return true;
    }

    CpfsSuperblock g_sb;
    uint8_t g_blk_buf[BLOCK_SIZE];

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

    bool load_cpfs_file(const char* path, uint32_t dst_phys, uint32_t max_bytes, uint64_t* out_size) {
        CpfsInode ino{};
        if (!resolve_path(path, &ino) || ino.type != 1 || ino.size_bytes == 0 || ino.size_bytes > max_bytes) {
            return false;
        }

        uint8_t* dst = reinterpret_cast<uint8_t*>(dst_phys);
        uint64_t remaining = ino.size_bytes;
        uint32_t ext_cnt = ino.extent_count > 12 ? 12 : ino.extent_count;

        for (uint32_t e = 0; e < ext_cnt && remaining > 0; e++) {
            for (uint32_t b = 0; b < ino.direct[e].block_count && remaining > 0; b++) {
                if (!read_cpfs_block(ino.direct[e].start_block + b, g_blk_buf)) {
                    return false;
                }
                uint32_t chunk = remaining < BLOCK_SIZE ? (uint32_t)remaining : BLOCK_SIZE;
                copy_bytes(dst, g_blk_buf, chunk);
                dst += chunk;
                remaining -= chunk;
            }
        }

        if (remaining != 0) return false;
        if (out_size) *out_size = ino.size_bytes;
        return true;
    }

    void setup_page_tables() {
        auto* p4 = reinterpret_cast<uint64_t*>(P4_PHYS);
        auto* p3 = reinterpret_cast<uint64_t*>(P3_PHYS);
        auto* p2 = reinterpret_cast<uint64_t*>(P2_PHYS);

        zero_bytes(p4, BLOCK_SIZE);
        zero_bytes(p3, BLOCK_SIZE);
        zero_bytes(p2, BLOCK_SIZE);

        p4[0] = (uint64_t)P3_PHYS | 0x03ULL;
        p3[0] = (uint64_t)P2_PHYS | 0x03ULL;
        for (uint64_t i = 0; i < 16; i++) {
            p2[i] = (i * 0x200000ULL) | 0x83ULL;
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
    serial_puts("cposload: mounting CPFS v2...\n");

    if (!read_cpfs_block(0, g_blk_buf)) fail(stop::BOOT_DISK_READ, "Disk read failed while reading CPFS superblock");
    copy_bytes(&g_sb, g_blk_buf, sizeof(CpfsSuperblock));

    const char expected[8] = {'C','P','F','S','0','0','0','2'};
    for (int i = 0; i < 8; i++) {
        if (g_sb.magic[i] != expected[i]) fail(stop::BOOT_INVALID_CPFS, "Invalid CPFS0002 volume signature");
    }

    uint64_t krnl_size = 0;
    if (!load_cpfs_file("cpos/system/cposkrnl.bin", KERNEL_PHYS, 4u * 1024u * 1024u, &krnl_size)) {
        fail(stop::BOOT_KERNEL_NOT_FOUND, "1:/cpos/system/cposkrnl.bin not found or unreadable");
    }

    serial_puts("cposload: loaded 1:/cpos/system/cposkrnl.bin (");
    serial_dec((uint32_t)krnl_size);
    serial_puts(" bytes)\n");

    auto* bi = reinterpret_cast<boot::BootInfo*>(FB_INFO_PHYS);
    bi->magic = boot::BOOT_INFO_MAGIC;
    bi->flags = 0;
    bi->acpi_rsdp_phys = 0;
    bi->cpfs_start_lba = boot::CPFS_BIOS_START_LBA;
    bi->bootdrv_phys = 0;
    bi->bootdrv_size = 0;
    bi->ramdisk_phys = 0;
    bi->ramdisk_size = 0;

    uint64_t pak_size = 0;
    if (load_cpfs_file("cpos/system/bootdrv.pak", BOOTDRV_PHYS, BOOTDRV_MAX, &pak_size)) {
        bi->bootdrv_phys = BOOTDRV_PHYS;
        bi->bootdrv_size = pak_size;
        serial_puts("cposload: preloaded bootdrv.pak (");
        serial_dec((uint32_t)pak_size);
        serial_puts(" bytes)\n");
    }

    serial_puts("cposload: entering 64-bit long mode...\n");
    setup_page_tables();
    enter_long_mode(P4_PHYS, KERNEL_PHYS, FB_INFO_PHYS);
}