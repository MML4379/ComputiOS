#include "vfs.hpp"
#include "cpfs.hpp"
#include "fat32.hpp"
#include <common/boot_info.hpp>
#include <drivers/storage/block.hpp>
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <libk/spinlock.hpp>

namespace vfs {
    static constexpr int MAX_MOUNTS = 16;

    struct Mount {
        bool used;
        char prefix[16];
        uint32_t disk_id;
        uint64_t disk_gen;
        FsOps ops;
        void* ctx;
    };

    struct MbrPart {
        uint8_t status;
        uint8_t chs_first[3];
        uint8_t type;
        uint8_t chs_last[3];
        uint32_t lba_start;
        uint32_t sector_count;
    } __attribute__((packed));

    static Spinlock g_vfs_lock;
    static Mount g_mounts[MAX_MOUNTS];

    static bool str_eq(const char* a, const char* b) {
        if (!a || !b) return false;
        while (*a && *b) {
            if (*a != *b) return false;
            a++;
            b++;
        }
        return *a == *b;
    }

    static size_t match_prefix(const char* path, const char* prefix) {
        size_t i = 0;
        while (prefix[i] != '\0') {
            if (path[i] != prefix[i]) return 0;
            i++;
        }
        return i;
    }

    static Mount* resolve_locked(const char* path, const char** out_rel) {
        if (!path) return nullptr;
        Mount* best = nullptr;
        size_t best_len = 0;
        for (int i = 0; i < MAX_MOUNTS; i++) {
            if (!g_mounts[i].used) continue;
            size_t len = match_prefix(path, g_mounts[i].prefix);
            if (len > best_len) {
                best = &g_mounts[i];
                best_len = len;
            }
        }
        if (best) {
            *out_rel = path + best_len;
        }
        return best;
    }

    static void format_volume_prefix(uint32_t vol_num, char out[16]) {
        char digits[12];
        int d = 0;
        uint32_t n = vol_num;
        if (n == 0) {
            digits[d++] = '0';
        } else {
            while (n > 0 && d < 10) {
                digits[d++] = (char)('0' + (n % 10));
                n /= 10;
            }
        }
        int p = 0;
        while (d > 0) {
            out[p++] = digits[--d];
        }
        out[p++] = ':';
        out[p++] = '/';
        out[p] = '\0';
    }

    static bool alloc_free_prefix(char out[16]) {
        ScopedIrqLock guard(g_vfs_lock);
        for (uint32_t vol = 2; vol <= (uint32_t)MAX_MOUNTS; vol++) {
            char cand[16];
            format_volume_prefix(vol, cand);
            bool taken = false;
            for (int i = 0; i < MAX_MOUNTS; i++) {
                if (g_mounts[i].used && str_eq(g_mounts[i].prefix, cand)) {
                    taken = true;
                    break;
                }
            }
            if (!taken) {
                memcpy(out, cand, 16);
                return true;
            }
        }
        return false;
    }

    static bool is_disk_mounted(uint32_t disk_id) {
        ScopedIrqLock guard(g_vfs_lock);
        for (int i = 0; i < MAX_MOUNTS; i++) {
            if (g_mounts[i].used && g_mounts[i].disk_id == disk_id) {
                return true;
            }
        }
        return false;
    }

    static bool has_cpfs_magic(uint32_t disk_id, uint64_t lba) {
        uint8_t sec[512];
        if (!blk::read_sectors(disk_id, lba, 1, sec)) return false;
        return memcmp(sec, "CPFS0002", 8) == 0;
    }

    static bool probe_cpfs_lba(uint32_t disk_id, const blk::DiskInfo& info, uint64_t* out_lba) {
        uint8_t sec0[512];
        if (!blk::read_sectors(disk_id, 0, 1, sec0)) return false;

        if (memcmp(sec0, "CPFS0002", 8) == 0) {
            *out_lba = 0;
            return true;
        }

        bool has_mbr_sig = (sec0[510] == 0x55 && sec0[511] == 0xAA);
        bool is_gpt = false;
        bool has_any_mbr_part = false;

        if (has_mbr_sig) {
            for (int i = 0; i < 4; i++) {
                MbrPart p{};
                memcpy(&p, sec0 + 446 + i * 16, sizeof(p));
                if (p.type == 0xEE) is_gpt = true;
                if (p.type != 0 && p.lba_start > 0) has_any_mbr_part = true;
            }
        }

        if (is_gpt) {
            // ComputiOS CPFS GPT partition type GUID: 43504653-3032-4F53-8000-434F4D505554
            static constexpr uint8_t CPFS_GUID[16] = {
                0x53, 0x46, 0x50, 0x43, 0x32, 0x30, 0x53, 0x4F,
                0x80, 0x00, 0x43, 0x4F, 0x4D, 0x50, 0x55, 0x54
            };
            uint8_t hdr[512];
            if (blk::read_sectors(disk_id, 1, 1, hdr) && memcmp(hdr, "EFI PART", 8) == 0) {
                uint64_t ent_lba = 0;
                uint32_t num_ents = 0;
                uint32_t ent_sz = 0;
                memcpy(&ent_lba, hdr + 72, sizeof(ent_lba));
                memcpy(&num_ents, hdr + 80, sizeof(num_ents));
                memcpy(&ent_sz, hdr + 84, sizeof(ent_sz));

                if (num_ents > 128) num_ents = 128;
                if (ent_lba >= 2 && ent_sz >= 128 && ent_sz <= 512 && (512u % ent_sz) == 0) {
                    uint32_t per_sec = 512u / ent_sz;
                    uint8_t esec[512];
                    for (uint32_t i = 0; i < num_ents; i++) {
                        if ((i % per_sec) == 0) {
                            if (!blk::read_sectors(disk_id, ent_lba + (i / per_sec), 1, esec)) break;
                        }
                        const uint8_t* ent = esec + (i % per_sec) * ent_sz;
                        if (memcmp(ent, CPFS_GUID, 16) == 0) {
                            uint64_t first_lba = 0;
                            memcpy(&first_lba, ent + 32, sizeof(first_lba));
                            if (first_lba > 0 && has_cpfs_magic(disk_id, first_lba)) {
                                *out_lba = first_lba;
                                return true;
                            }
                        }
                    }
                }
            }
            return false;
        }

        if (!has_any_mbr_part && (info.sector_count == 0 || info.sector_count > boot::CPFS_BIOS_START_LBA)) {
            if (has_cpfs_magic(disk_id, boot::CPFS_BIOS_START_LBA)) {
                *out_lba = boot::CPFS_BIOS_START_LBA;
                return true;
            }
        }

        return false;
    }

    void init() {
        ScopedIrqLock guard(g_vfs_lock);
        for (int i = 0; i < MAX_MOUNTS; i++) {
            g_mounts[i] = {};
            g_mounts[i].disk_id = INVALID_DISK_ID;
        }
    }

    bool mount(const char* prefix, FsOps ops, void* ctx, uint32_t disk_id, uint64_t disk_gen) {
        if (!prefix || !prefix[0]) return false;
        size_t len = 0;
        while (prefix[len] && len < 15) len++;
        if (prefix[len] != '\0') return false;

        ScopedIrqLock guard(g_vfs_lock);
        for (int i = 0; i < MAX_MOUNTS; i++) {
            if (g_mounts[i].used && str_eq(g_mounts[i].prefix, prefix)) {
                return false;
            }
        }
        for (int i = 0; i < MAX_MOUNTS; i++) {
            if (!g_mounts[i].used) {
                g_mounts[i] = {};
                g_mounts[i].used = true;
                memcpy(g_mounts[i].prefix, prefix, len + 1);
                g_mounts[i].disk_id = disk_id;
                g_mounts[i].disk_gen = disk_gen;
                g_mounts[i].ops = ops;
                g_mounts[i].ctx = ctx;
                kprintf("VFS: mounted '%s'\n", g_mounts[i].prefix);
                return true;
            }
        }
        return false;
    }

    bool unmount(const char* prefix) {
        if (!prefix) return false;
        void (*unmount_fn)(void*) = nullptr;
        void* ctx = nullptr;
        char removed[16] = {};

        {
            ScopedIrqLock guard(g_vfs_lock);
            for (int i = 0; i < MAX_MOUNTS; i++) {
                if (g_mounts[i].used && str_eq(g_mounts[i].prefix, prefix)) {
                    memcpy(removed, g_mounts[i].prefix, sizeof(removed));
                    unmount_fn = g_mounts[i].ops.unmount;
                    ctx = g_mounts[i].ctx;
                    g_mounts[i] = {};
                    g_mounts[i].disk_id = INVALID_DISK_ID;
                    break;
                }
            }
        }

        if (!removed[0]) return false;
        if (unmount_fn) unmount_fn(ctx);
        kprintf("VFS: unmounted '%s'\n", removed);
        return true;
    }

    bool unmount_disk(uint32_t disk_id, uint64_t disk_gen) {
        if (disk_id == INVALID_DISK_ID) return false;
        bool removed_any = false;

        for (;;) {
            void (*unmount_fn)(void*) = nullptr;
            void* ctx = nullptr;
            char removed[16] = {};

            {
                ScopedIrqLock guard(g_vfs_lock);
                for (int i = 0; i < MAX_MOUNTS; i++) {
                    if (!g_mounts[i].used || g_mounts[i].disk_id != disk_id) continue;
                    if (disk_gen != 0 && g_mounts[i].disk_gen != 0 && g_mounts[i].disk_gen != disk_gen) continue;
                    memcpy(removed, g_mounts[i].prefix, sizeof(removed));
                    unmount_fn = g_mounts[i].ops.unmount;
                    ctx = g_mounts[i].ctx;
                    g_mounts[i] = {};
                    g_mounts[i].disk_id = INVALID_DISK_ID;
                    break;
                }
            }

            if (!removed[0]) break;
            if (unmount_fn) unmount_fn(ctx);
            kprintf("VFS: auto-unmounted '%s' (disk %u removed)\n", removed, disk_id);
            removed_any = true;
        }
        return removed_any;
    }

    bool bind_mount_disk(const char* prefix, uint32_t disk_id, uint64_t disk_gen) {
        if (!prefix) return false;
        ScopedIrqLock guard(g_vfs_lock);
        for (int i = 0; i < MAX_MOUNTS; i++) {
            if (g_mounts[i].used && str_eq(g_mounts[i].prefix, prefix)) {
                g_mounts[i].disk_id = disk_id;
                g_mounts[i].disk_gen = disk_gen;
                return true;
            }
        }
        return false;
    }

    bool is_mounted(const char* prefix) {
        if (!prefix) return false;
        ScopedIrqLock guard(g_vfs_lock);
        for (int i = 0; i < MAX_MOUNTS; i++) {
            if (g_mounts[i].used && str_eq(g_mounts[i].prefix, prefix)) {
                return true;
            }
        }
        return false;
    }

    size_t list_mounts(MountInfo* out, size_t max_entries) {
        if (!out || max_entries == 0) return 0;
        ScopedIrqLock guard(g_vfs_lock);
        size_t count = 0;
        for (int i = 0; i < MAX_MOUNTS && count < max_entries; i++) {
            if (!g_mounts[i].used) continue;
            memcpy(out[count].prefix, g_mounts[i].prefix, sizeof(out[count].prefix));
            out[count].disk_id = g_mounts[i].disk_id;
            count++;
        }
        return count;
    }

    bool automount_disk(uint32_t disk_id) {
        blk::DiskInfo info{};
        if (!blk::get_info(disk_id, &info)) return false;
        if (is_disk_mounted(disk_id)) return true;

        uint64_t gen = blk::get_generation(disk_id);
        if (gen == 0) return false;

        char prefix[16];
        if (!alloc_free_prefix(prefix)) {
            kputs("VFS: no free numeric volume slots left for automount");
            return false;
        }

        uint64_t cpfs_lba = 0;
        if (probe_cpfs_lba(disk_id, info, &cpfs_lba)) {
            if (cpfs::mount(disk_id, cpfs_lba, prefix)) {
                bind_mount_disk(prefix, disk_id, gen);
                kprintf("VFS: auto-mounted CPFS disk %u (%s) at '%s'\n", disk_id, info.name, prefix);
                return true;
            }
        }

        if (fat32::mount(disk_id, 0, prefix)) {
            bind_mount_disk(prefix, disk_id, gen);
            kprintf("VFS: auto-mounted FAT32 disk %u (%s) at '%s'\n", disk_id, info.name, prefix);
            return true;
        }

        return false;
    }

    void automount_all() {
        blk::clear_hotplug_events();
        uint32_t count = blk::disk_count();
        for (uint32_t i = 0; i < count; i++) {
            automount_disk(i);
        }
    }

    void poll_hotplug() {
        blk::HotplugEvent ev{};
        while (blk::pop_hotplug_event(&ev)) {
            if (ev.added) {
                if (blk::get_generation(ev.disk_id) == ev.generation) {
                    automount_disk(ev.disk_id);
                }
            } else {
                unmount_disk(ev.disk_id, ev.generation);
            }
        }
    }

    bool stat(const char* path, FileInfo* out) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.stat) return false;
        return m->ops.stat(m->ctx, rel, out);
    }

    bool read_file(const char* path, void* buf, size_t max_bytes, size_t* out_read) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.read_file) return false;
        return m->ops.read_file(m->ctx, rel, buf, max_bytes, out_read);
    }

    bool write_file(const char* path, const void* buf, size_t bytes) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.write_file) return false;
        return m->ops.write_file(m->ctx, rel, buf, bytes);
    }

    bool mkdir(const char* path) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.mkdir) return false;
        return m->ops.mkdir(m->ctx, rel);
    }

    bool list_dir(const char* path, DirEntry* out, size_t max_entries, size_t* out_count) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.list_dir) return false;
        return m->ops.list_dir(m->ctx, rel, out, max_entries, out_count);
    }

    bool unlink(const char* path) {
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        Mount* m = resolve_locked(path, &rel);
        if (!m || !m->ops.unlink) return false;
        return m->ops.unlink(m->ctx, rel);
    }

    bool statfs(const char* path, FsStats* out) {
        if (!path || !out) return false;
        ScopedIrqLock guard(g_vfs_lock);
        const char* rel = nullptr;
        auto* m = resolve_locked(path, &rel);
        if (!m || !m->ops.statfs) return false;
        return m->ops.statfs(m->ctx, out);
    }
}