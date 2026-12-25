#include "fat32.hpp"
#include "vfs.hpp"

#include <drivers/storage/block.hpp>
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <mm/heap.hpp>

namespace fat32 {
    static constexpr uint32_t SECTOR_SIZE = 512;
    static constexpr uint32_t FAT_MASK = 0x0FFFFFFFu;
    static constexpr uint32_t FAT_FREE = 0x00000000u;
    static constexpr uint32_t FAT_BAD = 0x0FFFFFF7u;
    static constexpr uint32_t FAT_EOC_MIN = 0x0FFFFFF8u;
    static constexpr uint32_t FAT_EOC = 0x0FFFFFFFu;

    static constexpr uint8_t ATTR_READ_ONLY = 0x01;
    static constexpr uint8_t ATTR_HIDDEN = 0x02;
    static constexpr uint8_t ATTR_SYSTEM = 0x04;
    static constexpr uint8_t ATTR_VOLUME_ID = 0x08;
    static constexpr uint8_t ATTR_DIRECTORY = 0x10;
    static constexpr uint8_t ATTR_ARCHIVE = 0x20;
    static constexpr uint8_t ATTR_LFN = 0x0F;

    struct Bpb32 {
        uint8_t jmp_boot[3];
        char oem_name[8];
        uint16_t bytes_per_sector;
        uint8_t sectors_per_cluster;
        uint16_t reserved_sectors;
        uint8_t num_fats;
        uint16_t root_entry_count;
        uint16_t total_sectors_16;
        uint8_t media;
        uint16_t fat_size_16;
        uint16_t sectors_per_track;
        uint16_t num_heads;
        uint32_t hidden_sectors;
        uint32_t total_sectors_32;
        uint32_t fat_size_32;
        uint16_t ext_flags;
        uint16_t fs_version;
        uint32_t root_cluster;
        uint16_t fs_info_sector;
        uint16_t backup_boot_sector;
        uint8_t reserved[12];
        uint8_t drive_num;
        uint8_t reserved1;
        uint8_t boot_sig;
        uint32_t volume_id;
        char volume_label[11];
        char fs_type[8];
    } __attribute__((packed));

    struct DirEntry83 {
        uint8_t name[11];
        uint8_t attr;
        uint8_t nt_res;
        uint8_t crt_time_tenth;
        uint16_t crt_time;
        uint16_t crt_date;
        uint16_t lst_acc_date;
        uint16_t fst_clus_hi;
        uint16_t wrt_time;
        uint16_t wrt_date;
        uint16_t fst_clus_lo;
        uint32_t file_size;
    } __attribute__((packed));

    struct LfnEntry {
        uint8_t order;
        uint16_t name1[5];
        uint8_t attr;
        uint8_t type;
        uint8_t checksum;
        uint16_t name2[6];
        uint16_t fst_clus_lo;
        uint16_t name3[2];
    } __attribute__((packed));

    struct MbrPart {
        uint8_t status;
        uint8_t chs_first[3];
        uint8_t type;
        uint8_t chs_last[3];
        uint32_t lba_start;
        uint32_t sector_count;
    } __attribute__((packed));

    static_assert(sizeof(DirEntry83) == 32, "FAT32 DirEntry83 must be 32 bytes");
    static_assert(sizeof(LfnEntry) == 32, "FAT32 LfnEntry must be 32 bytes");

    struct Volume {
        uint32_t disk_idx;
        uint64_t part_lba;
        uint32_t sectors_per_cluster;
        uint32_t cluster_bytes;
        uint32_t entries_per_cluster;
        uint32_t num_fats;
        uint32_t fat_size;
        uint64_t fat_start_lba;
        uint64_t data_start_lba;
        uint32_t root_cluster;
        uint32_t total_clusters;
        uint16_t fs_info_sector;
        uint32_t free_clusters;
        uint32_t next_free_hint;

        uint64_t cached_fat_sec;
        bool fat_cache_valid;
        uint8_t fat_cache[SECTOR_SIZE];
    };

    struct ParsedEntry {
        char name[248];
        DirEntry83 raw;
        uint32_t start_slot;
        uint32_t sfn_slot;
    };

    static char to_upper(char c) {
        if (c >= 'a' && c <= 'z') return (char)(c - ('a' - 'A'));
        return c;
    }

    static char to_lower(char c) {
        if (c >= 'A' && c <= 'Z') return (char)(c + ('a' - 'A'));
        return c;
    }

    static size_t str_len(const char* s) {
        size_t n = 0;
        while (s && s[n] != '\0') n++;
        return n;
    }

    static bool str_ieq(const char* a, const char* b) {
        if (!a || !b) return false;
        while (*a && *b) {
            if (to_upper(*a) != to_upper(*b)) return false;
            a++;
            b++;
        }
        return *a == *b;
    }

    static bool is_valid_sfn_char(char c) {
        if (c >= 'A' && c <= 'Z') return true;
        if (c >= '0' && c <= '9') return true;
        switch (c) {
            case '$': case '%': case '\'': case '-': case '_': case '@':
            case '~': case '`': case '!': case '(': case ')': case '{':
            case '}': case '^': case '#': case '&':
                return true;
            default:
                return false;
        }
    }

    static bool is_valid_filename(const char* name) {
        size_t len = str_len(name);
        if (len == 0 || len >= 248) return false;
        if (str_ieq(name, ".") || str_ieq(name, "..")) return false;
        if (name[len - 1] == ' ' || name[len - 1] == '.') return false;

        for (size_t i = 0; i < len; i++) {
            uint8_t c = (uint8_t)name[i];
            if (c < 0x20) return false;
            switch (c) {
                case '"': case '*': case '/': case ':': case '<':
                case '>': case '?': case '\\': case '|':
                    return false;
                default:
                    break;
            }
        }
        return true;
    }

    static uint32_t entry_cluster(const DirEntry83& e) {
        return (((uint32_t)e.fst_clus_hi << 16) | (uint32_t)e.fst_clus_lo) & FAT_MASK;
    }

    static void set_entry_cluster(DirEntry83& e, uint32_t clus) {
        e.fst_clus_hi = (uint16_t)((clus >> 16) & 0x0FFFu);
        e.fst_clus_lo = (uint16_t)(clus & 0xFFFFu);
    }

    static uint8_t lfn_checksum(const uint8_t name11[11]) {
        uint8_t sum = 0;
        for (int i = 0; i < 11; i++) {
            sum = (uint8_t)(((sum & 1u) ? 0x80u : 0u) + (sum >> 1) + name11[i]);
        }
        return sum;
    }

    static uint64_t cluster_to_lba(const Volume* vol, uint32_t clus) {
        return vol->data_start_lba + (uint64_t)(clus - 2) * vol->sectors_per_cluster;
    }

    static bool is_valid_cluster(const Volume* vol, uint32_t clus) {
        return clus >= 2 && clus < vol->total_clusters + 2;
    }

    static bool read_sector(const Volume* vol, uint64_t lba, void* buf) {
        return blk::read_sectors(vol->disk_idx, lba, 1, buf);
    }

    static bool write_sector(const Volume* vol, uint64_t lba, const void* buf) {
        return blk::write_sectors(vol->disk_idx, lba, 1, buf);
    }

    static bool zero_cluster(const Volume* vol, uint32_t clus) {
        uint8_t zero[SECTOR_SIZE];
        memset(zero, 0, sizeof(zero));
        uint64_t lba = cluster_to_lba(vol, clus);
        for (uint32_t s = 0; s < vol->sectors_per_cluster; s++) {
            if (!write_sector(vol, lba + s, zero)) return false;
        }
        return true;
    }

    static bool read_fat_sector(Volume* vol, uint64_t fat_sec) {
        if (vol->fat_cache_valid && vol->cached_fat_sec == fat_sec) return true;
        if (!read_sector(vol, vol->fat_start_lba + fat_sec, vol->fat_cache)) return false;
        vol->cached_fat_sec = fat_sec;
        vol->fat_cache_valid = true;
        return true;
    }

    static bool read_fat_entry(Volume* vol, uint32_t clus, uint32_t* out) {
        if (!is_valid_cluster(vol, clus)) return false;
        uint64_t fat_sec = (uint64_t)(clus * 4u) / SECTOR_SIZE;
        uint32_t off = (clus * 4u) % SECTOR_SIZE;
        if (!read_fat_sector(vol, fat_sec)) return false;

        uint32_t val = 0;
        memcpy(&val, vol->fat_cache + off, sizeof(val));
        *out = val & FAT_MASK;
        return true;
    }

    static bool write_fat_entry(Volume* vol, uint32_t clus, uint32_t val) {
        if (!is_valid_cluster(vol, clus)) return false;
        uint64_t fat_sec = (uint64_t)(clus * 4u) / SECTOR_SIZE;
        uint32_t off = (clus * 4u) % SECTOR_SIZE;
        if (!read_fat_sector(vol, fat_sec)) return false;

        uint32_t cur = 0;
        memcpy(&cur, vol->fat_cache + off, sizeof(cur));
        uint32_t updated = (cur & 0xF0000000u) | (val & FAT_MASK);
        memcpy(vol->fat_cache + off, &updated, sizeof(updated));

        for (uint32_t f = 0; f < vol->num_fats; f++) {
            uint64_t lba = vol->fat_start_lba + (uint64_t)f * vol->fat_size + fat_sec;
            if (!write_sector(vol, lba, vol->fat_cache)) return false;
        }
        return true;
    }

    static void sync_fsinfo(Volume* vol) {
        if (vol->fs_info_sector == 0 || vol->fs_info_sector == 0xFFFF) return;

        uint8_t sec[SECTOR_SIZE];
        uint64_t lba = vol->part_lba + vol->fs_info_sector;
        if (!read_sector(vol, lba, sec)) return;

        uint32_t lead = 0, struc = 0, trail = 0;
        memcpy(&lead, sec + 0, 4);
        memcpy(&struc, sec + 484, 4);
        memcpy(&trail, sec + 508, 4);
        if (lead != 0x41615252u || struc != 0x61417272u || trail != 0xAA550000u) return;

        memcpy(sec + 488, &vol->free_clusters, 4);
        memcpy(sec + 492, &vol->next_free_hint, 4);
        write_sector(vol, lba, sec);
    }

    static uint32_t alloc_cluster(Volume* vol, uint32_t prev_clus) {
        uint32_t start = vol->next_free_hint;
        if (!is_valid_cluster(vol, start)) start = 2;

        uint32_t found = 0;
        for (uint32_t pass = 0; pass < 2 && found == 0; pass++) {
            uint32_t begin = (pass == 0) ? start : 2;
            uint32_t end = (pass == 0) ? (vol->total_clusters + 2) : start;
            for (uint32_t c = begin; c < end; c++) {
                uint32_t val = 0;
                if (!read_fat_entry(vol, c, &val)) return 0;
                if (val == FAT_FREE) {
                    found = c;
                    break;
                }
            }
        }

        if (found == 0) return 0;
        if (!write_fat_entry(vol, found, FAT_EOC)) return 0;

        if (prev_clus >= 2 && !write_fat_entry(vol, prev_clus, found)) {
            write_fat_entry(vol, found, FAT_FREE);
            return 0;
        }

        vol->next_free_hint = (found + 1 < vol->total_clusters + 2) ? (found + 1) : 2;
        if (vol->free_clusters != 0xFFFFFFFFu && vol->free_clusters > 0) {
            vol->free_clusters--;
        }
        sync_fsinfo(vol);
        return found;
    }

    static bool free_chain(Volume* vol, uint32_t start_clus) {
        if (start_clus < 2) return true;

        uint32_t cur = start_clus;
        uint32_t steps = 0;
        while (is_valid_cluster(vol, cur) && steps < vol->total_clusters) {
            uint32_t next = 0;
            if (!read_fat_entry(vol, cur, &next)) return false;
            if (!write_fat_entry(vol, cur, FAT_FREE)) return false;

            if (vol->free_clusters != 0xFFFFFFFFu) vol->free_clusters++;
            if (cur < vol->next_free_hint || !is_valid_cluster(vol, vol->next_free_hint)) {
                vol->next_free_hint = cur;
            }

            if (next >= FAT_EOC_MIN || next == FAT_FREE || next == FAT_BAD) break;
            cur = next;
            steps++;
        }

        sync_fsinfo(vol);
        return true;
    }

    static bool locate_dir_slot(Volume* vol, uint32_t dir_clus, uint32_t slot, uint64_t* out_lba, uint32_t* out_off) {
        uint32_t cl_steps = slot / vol->entries_per_cluster;
        uint32_t in_cl = slot % vol->entries_per_cluster;

        uint32_t cur = dir_clus;
        for (uint32_t i = 0; i < cl_steps; i++) {
            uint32_t next = 0;
            if (!read_fat_entry(vol, cur, &next)) return false;
            if (next >= FAT_EOC_MIN || !is_valid_cluster(vol, next)) return false;
            cur = next;
        }

        uint32_t byte_off = in_cl * 32u;
        *out_lba = cluster_to_lba(vol, cur) + (byte_off / SECTOR_SIZE);
        *out_off = byte_off % SECTOR_SIZE;
        return true;
    }

    static bool read_dir_slot(Volume* vol, uint32_t dir_clus, uint32_t slot, void* out32) {
        uint64_t lba = 0;
        uint32_t off = 0;
        if (!locate_dir_slot(vol, dir_clus, slot, &lba, &off)) return false;

        uint8_t sec[SECTOR_SIZE];
        if (!read_sector(vol, lba, sec)) return false;
        memcpy(out32, sec + off, 32);
        return true;
    }

    static bool write_dir_slot(Volume* vol, uint32_t dir_clus, uint32_t slot, const void* in32) {
        uint64_t lba = 0;
        uint32_t off = 0;
        if (!locate_dir_slot(vol, dir_clus, slot, &lba, &off)) return false;

        uint8_t sec[SECTOR_SIZE];
        if (!read_sector(vol, lba, sec)) return false;
        memcpy(sec + off, in32, 32);
        return write_sector(vol, lba, sec);
    }

    static void format_sfn_name(const DirEntry83& e, char* out, size_t out_cap) {
        int base_len = 8;
        while (base_len > 0 && e.name[base_len - 1] == ' ') base_len--;
        int ext_len = 3;
        while (ext_len > 0 && e.name[8 + ext_len - 1] == ' ') ext_len--;

        bool lower_base = (e.nt_res & 0x08u) != 0;
        bool lower_ext = (e.nt_res & 0x10u) != 0;

        size_t pos = 0;
        for (int i = 0; i < base_len && pos + 1 < out_cap; i++) {
            char c = (char)e.name[i];
            out[pos++] = lower_base ? to_lower(c) : c;
        }
        if (ext_len > 0 && pos + 1 < out_cap) {
            out[pos++] = '.';
            for (int i = 0; i < ext_len && pos + 1 < out_cap; i++) {
                char c = (char)e.name[8 + i];
                out[pos++] = lower_ext ? to_lower(c) : c;
            }
        }
        out[pos] = '\0';
    }

    using DirCallback = bool(*)(const ParsedEntry& ent, void* user);

    static bool iterate_dir(Volume* vol, uint32_t dir_clus, DirCallback cb, void* user) {
        uint8_t sec[SECTOR_SIZE];
        uint32_t cur = dir_clus;
        uint32_t linear_slot = 0;
        uint32_t chain_steps = 0;

        bool lfn_active = false;
        uint8_t lfn_expected = 0;
        uint8_t lfn_chksum = 0;
        uint32_t lfn_start_slot = 0;
        char lfn_buf[261];
        memset(lfn_buf, 0, sizeof(lfn_buf));

        while (is_valid_cluster(vol, cur) && chain_steps < vol->total_clusters) {
            uint64_t base_lba = cluster_to_lba(vol, cur);
            for (uint32_t s = 0; s < vol->sectors_per_cluster; s++) {
                if (!read_sector(vol, base_lba + s, sec)) return false;

                for (uint32_t i = 0; i < SECTOR_SIZE / 32u; i++) {
                    uint32_t slot = linear_slot++;
                    const uint8_t* raw = sec + i * 32u;

                    if (raw[0] == 0x00) return true;
                    if (raw[0] == 0xE5) {
                        lfn_active = false;
                        continue;
                    }

                    uint8_t attr = raw[11];
                    if (attr == ATTR_LFN) {
                        LfnEntry lfn{};
                        memcpy(&lfn, raw, sizeof(lfn));
                        uint8_t seq = lfn.order & 0x1Fu;
                        bool is_last = (lfn.order & 0x40u) != 0;

                        if (is_last) {
                            memset(lfn_buf, 0, sizeof(lfn_buf));
                            lfn_active = (seq >= 1 && seq <= 20);
                            lfn_expected = seq;
                            lfn_chksum = lfn.checksum;
                            lfn_start_slot = slot;
                        } else if (!lfn_active || seq != lfn_expected || lfn.checksum != lfn_chksum) {
                            lfn_active = false;
                            continue;
                        }

                        if (lfn_active) {
                            uint16_t chars[13];
                            memcpy(chars + 0, lfn.name1, 10);
                            memcpy(chars + 5, lfn.name2, 12);
                            memcpy(chars + 11, lfn.name3, 4);

                            size_t base_idx = (size_t)(seq - 1) * 13u;
                            for (size_t k = 0; k < 13 && base_idx + k < 260; k++) {
                                uint16_t ch = chars[k];
                                if (ch == 0x0000 || ch == 0xFFFF) {
                                    lfn_buf[base_idx + k] = '\0';
                                    break;
                                }
                                lfn_buf[base_idx + k] = (ch < 0x80) ? (char)ch : '?';
                            }
                            lfn_expected--;
                        }
                        continue;
                    }

                    if (attr & ATTR_VOLUME_ID) {
                        lfn_active = false;
                        continue;
                    }

                    DirEntry83 ent83{};
                    memcpy(&ent83, raw, sizeof(ent83));

                    ParsedEntry parsed{};
                    parsed.raw = ent83;
                    parsed.sfn_slot = slot;

                    if (lfn_active && lfn_expected == 0 && lfn_checksum(ent83.name) == lfn_chksum && lfn_buf[0] != '\0') {
                        parsed.start_slot = lfn_start_slot;
                        size_t j = 0;
                        for (; j < sizeof(parsed.name) - 1 && lfn_buf[j]; j++) {
                            parsed.name[j] = lfn_buf[j];
                        }
                        parsed.name[j] = '\0';
                    } else {
                        parsed.start_slot = slot;
                        format_sfn_name(ent83, parsed.name, sizeof(parsed.name));
                    }

                    lfn_active = false;
                    if (!cb(parsed, user)) return true;
                }
            }

            uint32_t next = 0;
            if (!read_fat_entry(vol, cur, &next)) return false;
            if (next >= FAT_EOC_MIN) break;
            cur = next;
            chain_steps++;
        }

        return true;
    }

    struct LookupCtx {
        const char* target;
        ParsedEntry* out;
        bool found;
    };

    static bool lookup_cb(const ParsedEntry& ent, void* user) {
        auto* ctx = reinterpret_cast<LookupCtx*>(user);
        if (str_ieq(ent.name, ctx->target)) {
            if (ctx->out) *ctx->out = ent;
            ctx->found = true;
            return false;
        }
        return true;
    }

    static bool dir_lookup(Volume* vol, uint32_t dir_clus, const char* name, ParsedEntry* out) {
        LookupCtx ctx{ name, out, false };
        if (!iterate_dir(vol, dir_clus, lookup_cb, &ctx)) return false;
        return ctx.found;
    }

    struct SfnCheckCtx {
        const uint8_t* sfn11;
        bool exists;
    };

    static bool sfn_exists_cb(const ParsedEntry& ent, void* user) {
        auto* ctx = reinterpret_cast<SfnCheckCtx*>(user);
        bool match = true;
        for (int i = 0; i < 11; i++) {
            if (ent.raw.name[i] != ctx->sfn11[i]) {
                match = false;
                break;
            }
        }
        if (match) {
            ctx->exists = true;
            return false;
        }
        return true;
    }

    static bool sfn_exists(Volume* vol, uint32_t dir_clus, const uint8_t sfn11[11]) {
        SfnCheckCtx ctx{ sfn11, false };
        iterate_dir(vol, dir_clus, sfn_exists_cb, &ctx);
        return ctx.exists;
    }

    static bool generate_short_name(Volume* vol, uint32_t dir_clus, const char* name, uint8_t out11[11], bool* out_needs_lfn) {
        memset(out11, ' ', 11);

        size_t len = str_len(name);
        int last_dot = -1;
        int dot_count = 0;
        for (size_t i = 0; i < len; i++) {
            if (name[i] == '.') {
                last_dot = (int)i;
                dot_count++;
            }
        }

        size_t base_end = (last_dot > 0) ? (size_t)last_dot : len;
        size_t ext_start = (last_dot > 0) ? (size_t)(last_dot + 1) : len;

        bool lossy = (dot_count > 1) || (last_dot == 0);
        bool has_lower = false;

        char base_clean[8];
        int base_len = 0;
        for (size_t i = 0; i < base_end; i++) {
            char c = name[i];
            if (c == ' ' || c == '.') {
                lossy = true;
                continue;
            }
            if (c >= 'a' && c <= 'z') has_lower = true;
            char u = to_upper(c);
            if (!is_valid_sfn_char(u)) {
                u = '_';
                lossy = true;
            }
            if (base_len < 8) base_clean[base_len++] = u;
            else lossy = true;
        }
        if (base_len == 0) {
            base_clean[0] = '_';
            base_len = 1;
            lossy = true;
        }

        char ext_clean[3];
        int ext_len = 0;
        for (size_t i = ext_start; i < len; i++) {
            char c = name[i];
            if (c == ' ' || c == '.') {
                lossy = true;
                continue;
            }
            if (c >= 'a' && c <= 'z') has_lower = true;
            char u = to_upper(c);
            if (!is_valid_sfn_char(u)) {
                u = '_';
                lossy = true;
            }
            if (ext_len < 3) ext_clean[ext_len++] = u;
            else lossy = true;
        }

        *out_needs_lfn = lossy || has_lower;

        if (!lossy) {
            for (int i = 0; i < base_len; i++) out11[i] = (uint8_t)base_clean[i];
            for (int i = 0; i < ext_len; i++) out11[8 + i] = (uint8_t)ext_clean[i];
            if (!sfn_exists(vol, dir_clus, out11)) return true;
            *out_needs_lfn = true;
        }

        for (uint32_t n = 1; n <= 999999; n++) {
            char tail[8];
            int tlen = 0;
            uint32_t tmp = n;
            char digits[8];
            int dlen = 0;
            while (tmp > 0 && dlen < 7) {
                digits[dlen++] = (char)('0' + (tmp % 10));
                tmp /= 10;
            }
            tail[tlen++] = '~';
            for (int i = dlen - 1; i >= 0; i--) tail[tlen++] = digits[i];

            int prefix_len = 8 - tlen;
            if (prefix_len > base_len) prefix_len = base_len;

            memset(out11, ' ', 11);
            for (int i = 0; i < prefix_len; i++) out11[i] = (uint8_t)base_clean[i];
            for (int i = 0; i < tlen; i++) out11[prefix_len + i] = (uint8_t)tail[i];
            for (int i = 0; i < ext_len; i++) out11[8 + i] = (uint8_t)ext_clean[i];

            if (!sfn_exists(vol, dir_clus, out11)) return true;
        }

        return false;
    }

    static bool dir_alloc_slots(Volume* vol, uint32_t dir_clus, uint32_t needed, uint32_t* out_start_slot) {
        uint8_t sec[SECTOR_SIZE];
        uint32_t cur = dir_clus;
        uint32_t last_clus = dir_clus;
        uint32_t linear_slot = 0;
        uint32_t run_start = 0;
        uint32_t run_len = 0;
        uint32_t chain_steps = 0;

        while (is_valid_cluster(vol, cur) && chain_steps < vol->total_clusters) {
            last_clus = cur;
            uint64_t base_lba = cluster_to_lba(vol, cur);
            for (uint32_t s = 0; s < vol->sectors_per_cluster; s++) {
                if (!read_sector(vol, base_lba + s, sec)) return false;

                for (uint32_t i = 0; i < SECTOR_SIZE / 32u; i++) {
                    uint32_t slot = linear_slot++;
                    uint8_t first = sec[i * 32u];
                    if (first == 0x00 || first == 0xE5) {
                        if (run_len == 0) run_start = slot;
                        run_len++;
                        if (run_len == needed) {
                            *out_start_slot = run_start;
                            return true;
                        }
                    } else {
                        run_len = 0;
                    }
                }
            }

            uint32_t next = 0;
            if (!read_fat_entry(vol, cur, &next)) return false;
            if (next >= FAT_EOC_MIN) break;
            cur = next;
            chain_steps++;
        }

        if (run_len == 0) run_start = linear_slot;
        while (run_len < needed) {
            uint32_t new_clus = alloc_cluster(vol, last_clus);
            if (new_clus == 0) return false;
            if (!zero_cluster(vol, new_clus)) return false;
            last_clus = new_clus;
            run_len += vol->entries_per_cluster;
        }

        *out_start_slot = run_start;
        return true;
    }

    static bool dir_add_entry(Volume* vol, uint32_t dir_clus, const char* name, uint8_t attr, uint32_t first_clus, uint32_t file_size) {
        if (!is_valid_filename(name)) return false;

        uint8_t sfn11[11];
        bool needs_lfn = false;
        if (!generate_short_name(vol, dir_clus, name, sfn11, &needs_lfn)) return false;

        size_t nlen = str_len(name);
        uint32_t lfn_count = needs_lfn ? (uint32_t)((nlen + 12) / 13) : 0;
        uint32_t total_slots = lfn_count + 1;

        uint32_t start_slot = 0;
        if (!dir_alloc_slots(vol, dir_clus, total_slots, &start_slot)) return false;

        uint8_t chksum = lfn_checksum(sfn11);
        for (uint32_t idx = 0; idx < lfn_count; idx++) {
            uint32_t seq = lfn_count - idx;
            LfnEntry lfn{};
            lfn.order = (uint8_t)(seq | ((idx == 0) ? 0x40u : 0u));
            lfn.attr = ATTR_LFN;
            lfn.type = 0;
            lfn.checksum = chksum;
            lfn.fst_clus_lo = 0;

            uint16_t chars[13];
            size_t base = (size_t)(seq - 1) * 13u;
            for (size_t k = 0; k < 13; k++) {
                size_t pos = base + k;
                if (pos < nlen) chars[k] = (uint8_t)name[pos];
                else if (pos == nlen) chars[k] = 0x0000;
                else chars[k] = 0xFFFF;
            }
            memcpy(lfn.name1, chars + 0, 10);
            memcpy(lfn.name2, chars + 5, 12);
            memcpy(lfn.name3, chars + 11, 4);

            if (!write_dir_slot(vol, dir_clus, start_slot + idx, &lfn)) return false;
        }

        DirEntry83 ent{};
        memcpy(ent.name, sfn11, 11);
        ent.attr = attr;
        set_entry_cluster(ent, first_clus);
        ent.file_size = file_size;

        return write_dir_slot(vol, dir_clus, start_slot + lfn_count, &ent);
    }

    static bool resolve_path(Volume* vol, const char* rel_path, ParsedEntry* out_ent, bool* out_is_root) {
        if (out_is_root) *out_is_root = false;

        if (!rel_path || rel_path[0] == '\0') {
            if (out_is_root) *out_is_root = true;
            return true;
        }

        const char* p = rel_path;
        while (*p == '/') p++;
        if (*p == '\0') {
            if (out_is_root) *out_is_root = true;
            return true;
        }

        uint32_t cur_dir = vol->root_cluster;
        ParsedEntry cur_ent{};
        char comp[248];

        while (*p) {
            while (*p == '/') p++;
            if (*p == '\0') break;

            size_t len = 0;
            while (p[len] && p[len] != '/') {
                if (len >= sizeof(comp) - 1) return false;
                comp[len] = p[len];
                len++;
            }
            comp[len] = '\0';
            p += len;

            if (!dir_lookup(vol, cur_dir, comp, &cur_ent)) return false;

            while (*p == '/') p++;
            if (*p != '\0') {
                if ((cur_ent.raw.attr & ATTR_DIRECTORY) == 0) return false;
                uint32_t next_dir = entry_cluster(cur_ent.raw);
                cur_dir = (next_dir == 0) ? vol->root_cluster : next_dir;
            }
        }

        if (out_ent) *out_ent = cur_ent;
        return true;
    }

    static bool split_parent_and_name(const char* rel_path, char* parent_out, size_t parent_max, char* name_out, size_t name_max) {
        if (!rel_path) return false;
        while (*rel_path == '/') rel_path++;
        size_t len = str_len(rel_path);
        while (len > 0 && rel_path[len - 1] == '/') len--;
        if (len == 0) return false;

        int last_slash = -1;
        for (size_t i = 0; i < len; i++) {
            if (rel_path[i] == '/') last_slash = (int)i;
        }

        if (last_slash < 0) {
            parent_out[0] = '\0';
            if (len >= name_max) return false;
            memcpy(name_out, rel_path, len);
            name_out[len] = '\0';
            return true;
        }

        size_t plen = (size_t)last_slash;
        size_t nlen = len - plen - 1;
        if (plen >= parent_max || nlen == 0 || nlen >= name_max) return false;

        memcpy(parent_out, rel_path, plen);
        parent_out[plen] = '\0';
        memcpy(name_out, rel_path + last_slash + 1, nlen);
        name_out[nlen] = '\0';
        return true;
    }

    static bool resolve_dir_cluster(Volume* vol, const char* rel_path, uint32_t* out_clus) {
        ParsedEntry ent{};
        bool is_root = false;
        if (!resolve_path(vol, rel_path, &ent, &is_root)) return false;
        if (is_root) {
            *out_clus = vol->root_cluster;
            return true;
        }
        if ((ent.raw.attr & ATTR_DIRECTORY) == 0) return false;
        uint32_t c = entry_cluster(ent.raw);
        *out_clus = (c == 0) ? vol->root_cluster : c;
        return true;
    }

    struct EmptyCheckCtx {
        bool empty;
    };

    static bool empty_cb(const ParsedEntry& ent, void* user) {
        if (str_ieq(ent.name, ".") || str_ieq(ent.name, "..")) return true;
        auto* ctx = reinterpret_cast<EmptyCheckCtx*>(user);
        ctx->empty = false;
        return false;
    }

    static bool dir_is_empty(Volume* vol, uint32_t dir_clus) {
        EmptyCheckCtx ctx{ true };
        if (!iterate_dir(vol, dir_clus, empty_cb, &ctx)) return false;
        return ctx.empty;
    }

    static bool fat32_stat(void* ctx, const char* rel_path, vfs::FileInfo* out) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        ParsedEntry ent{};
        bool is_root = false;
        if (!resolve_path(vol, rel_path, &ent, &is_root)) return false;

        if (out) {
            if (is_root) {
                out->size = 0;
                out->flags = vfs::TYPE_DIR;
            } else {
                bool is_dir = (ent.raw.attr & ATTR_DIRECTORY) != 0;
                out->size = is_dir ? 0 : ent.raw.file_size;
                out->flags = is_dir ? vfs::TYPE_DIR : vfs::TYPE_FILE;
            }
        }
        return true;
    }

    static bool fat32_read_file(void* ctx, const char* rel_path, void* buf, size_t max_bytes, size_t* out_read) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        ParsedEntry ent{};
        bool is_root = false;
        if (!resolve_path(vol, rel_path, &ent, &is_root) || is_root) return false;
        if (ent.raw.attr & ATTR_DIRECTORY) return false;

        size_t to_read = (ent.raw.file_size < max_bytes) ? (size_t)ent.raw.file_size : max_bytes;
        if (to_read == 0) {
            if (out_read) *out_read = 0;
            return true;
        }

        uint32_t cur = entry_cluster(ent.raw);
        if (!is_valid_cluster(vol, cur)) {
            if (out_read) *out_read = 0;
            return true;
        }

        uint8_t sec[SECTOR_SIZE];
        uint8_t* dst = reinterpret_cast<uint8_t*>(buf);
        size_t copied = 0;
        uint32_t steps = 0;

        while (copied < to_read && is_valid_cluster(vol, cur) && steps < vol->total_clusters) {
            uint64_t base_lba = cluster_to_lba(vol, cur);
            for (uint32_t s = 0; s < vol->sectors_per_cluster && copied < to_read; s++) {
                if (!read_sector(vol, base_lba + s, sec)) return false;
                size_t rem = to_read - copied;
                size_t chunk = (rem > SECTOR_SIZE) ? SECTOR_SIZE : rem;
                memcpy(dst + copied, sec, chunk);
                copied += chunk;
            }

            if (copied >= to_read) break;
            uint32_t next = 0;
            if (!read_fat_entry(vol, cur, &next)) return false;
            if (next >= FAT_EOC_MIN) break;
            cur = next;
            steps++;
        }

        if (out_read) *out_read = copied;
        return true;
    }

    static bool fat32_write_file(void* ctx, const char* rel_path, const void* buf, size_t bytes) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        if (bytes > 0 && !buf) return false;
        if (bytes > 0xFFFFFFFFULL) return false;

        char parent_path[256];
        char leaf_name[248];
        if (!split_parent_and_name(rel_path, parent_path, sizeof(parent_path), leaf_name, sizeof(leaf_name))) {
            return false;
        }
        if (!is_valid_filename(leaf_name)) return false;

        uint32_t parent_clus = 0;
        if (!resolve_dir_cluster(vol, parent_path, &parent_clus)) return false;

        ParsedEntry existing{};
        bool exists = dir_lookup(vol, parent_clus, leaf_name, &existing);
        if (exists && (existing.raw.attr & ATTR_DIRECTORY)) return false;

        uint32_t new_first = 0;
        uint32_t prev = 0;
        const uint8_t* src = reinterpret_cast<const uint8_t*>(buf);
        uint8_t sec[SECTOR_SIZE];
        size_t written = 0;

        while (written < bytes) {
            uint32_t clus = alloc_cluster(vol, prev);
            if (clus == 0) {
                if (new_first != 0) free_chain(vol, new_first);
                return false;
            }
            if (new_first == 0) new_first = clus;
            prev = clus;

            uint64_t base_lba = cluster_to_lba(vol, clus);
            for (uint32_t s = 0; s < vol->sectors_per_cluster; s++) {
                memset(sec, 0, sizeof(sec));
                if (written < bytes) {
                    size_t rem = bytes - written;
                    size_t chunk = (rem > SECTOR_SIZE) ? SECTOR_SIZE : rem;
                    memcpy(sec, src + written, chunk);
                    written += chunk;
                }
                if (!write_sector(vol, base_lba + s, sec)) {
                    free_chain(vol, new_first);
                    return false;
                }
            }
        }

        if (exists) {
            uint32_t old_first = entry_cluster(existing.raw);
            DirEntry83 updated = existing.raw;
            set_entry_cluster(updated, new_first);
            updated.file_size = (uint32_t)bytes;
            updated.attr |= ATTR_ARCHIVE;

            if (!write_dir_slot(vol, parent_clus, existing.sfn_slot, &updated)) {
                if (new_first != 0) free_chain(vol, new_first);
                return false;
            }
            if (old_first >= 2) free_chain(vol, old_first);
            return true;
        }

        if (!dir_add_entry(vol, parent_clus, leaf_name, ATTR_ARCHIVE, new_first, (uint32_t)bytes)) {
            if (new_first != 0) free_chain(vol, new_first);
            return false;
        }
        return true;
    }

    static bool fat32_mkdir(void* ctx, const char* rel_path) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        char parent_path[256];
        char leaf_name[248];
        if (!split_parent_and_name(rel_path, parent_path, sizeof(parent_path), leaf_name, sizeof(leaf_name))) {
            return false;
        }
        if (!is_valid_filename(leaf_name)) return false;

        uint32_t parent_clus = 0;
        if (!resolve_dir_cluster(vol, parent_path, &parent_clus)) return false;

        ParsedEntry existing{};
        if (dir_lookup(vol, parent_clus, leaf_name, &existing)) return false;

        uint32_t new_clus = alloc_cluster(vol, 0);
        if (new_clus == 0) return false;
        if (!zero_cluster(vol, new_clus)) {
            free_chain(vol, new_clus);
            return false;
        }

        DirEntry83 dot{};
        memset(dot.name, ' ', 11);
        dot.name[0] = '.';
        dot.attr = ATTR_DIRECTORY;
        set_entry_cluster(dot, new_clus);

        DirEntry83 dotdot{};
        memset(dotdot.name, ' ', 11);
        dotdot.name[0] = '.';
        dotdot.name[1] = '.';
        dotdot.attr = ATTR_DIRECTORY;
        set_entry_cluster(dotdot, (parent_clus == vol->root_cluster) ? 0 : parent_clus);

        if (!write_dir_slot(vol, new_clus, 0, &dot) ||
            !write_dir_slot(vol, new_clus, 1, &dotdot) ||
            !dir_add_entry(vol, parent_clus, leaf_name, ATTR_DIRECTORY, new_clus, 0)) {
            free_chain(vol, new_clus);
            return false;
        }

        return true;
    }

    struct ListCtx {
        vfs::DirEntry* out;
        size_t max_entries;
        size_t count;
    };

    static bool list_cb(const ParsedEntry& ent, void* user) {
        if (str_ieq(ent.name, ".") || str_ieq(ent.name, "..")) return true;
        auto* ctx = reinterpret_cast<ListCtx*>(user);
        if (ctx->count >= ctx->max_entries) return false;

        vfs::DirEntry& dst = ctx->out[ctx->count++];
        memset(&dst, 0, sizeof(dst));
        memcpy(dst.name, ent.name, sizeof(dst.name));
        bool is_dir = (ent.raw.attr & ATTR_DIRECTORY) != 0;
        dst.size = is_dir ? 0 : ent.raw.file_size;
        dst.type = is_dir ? vfs::TYPE_DIR : vfs::TYPE_FILE;
        return true;
    }

    static bool fat32_list_dir(void* ctx, const char* rel_path, vfs::DirEntry* out, size_t max_entries, size_t* out_count) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        uint32_t dir_clus = 0;
        if (!resolve_dir_cluster(vol, rel_path, &dir_clus)) return false;

        ListCtx lctx{ out, max_entries, 0 };
        if (!iterate_dir(vol, dir_clus, list_cb, &lctx)) return false;
        if (out_count) *out_count = lctx.count;
        return true;
    }

    static bool fat32_unlink(void* ctx, const char* rel_path) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        char parent_path[256];
        char leaf_name[248];
        if (!split_parent_and_name(rel_path, parent_path, sizeof(parent_path), leaf_name, sizeof(leaf_name))) {
            return false;
        }
        if (!is_valid_filename(leaf_name)) return false;

        uint32_t parent_clus = 0;
        if (!resolve_dir_cluster(vol, parent_path, &parent_clus)) return false;

        ParsedEntry target{};
        if (!dir_lookup(vol, parent_clus, leaf_name, &target)) return false;

        uint32_t target_clus = entry_cluster(target.raw);
        if (target.raw.attr & ATTR_DIRECTORY) {
            if (target_clus >= 2 && !dir_is_empty(vol, target_clus)) return false;
        }

        for (uint32_t slot = target.start_slot; slot <= target.sfn_slot; slot++) {
            uint8_t raw[32];
            if (!read_dir_slot(vol, parent_clus, slot, raw)) return false;
            raw[0] = 0xE5;
            if (!write_dir_slot(vol, parent_clus, slot, raw)) return false;
        }

        if (target_clus >= 2) {
            if (!free_chain(vol, target_clus)) return false;
        }
        return true;
    }

    static bool fat32_statfs(void* ctx, vfs::FsStats* out) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        if (!vol || !out) return false;

        uint32_t free_cnt = vol->free_clusters;
        if (free_cnt == 0xFFFFFFFFu || free_cnt > vol->total_clusters) {
            free_cnt = 0;
            for (uint32_t c = 2; c < vol->total_clusters + 2; c++) {
                uint32_t val = 0;
                if (!read_fat_entry(vol, c, &val)) return false;
                if (val == FAT_FREE) free_cnt++;
            }
            vol->free_clusters = free_cnt;
            sync_fsinfo(vol);
        }

        out->block_size = vol->cluster_bytes;
        out->total_blocks = vol->total_clusters;
        out->free_blocks = free_cnt;
        out->used_blocks = (free_cnt <= vol->total_clusters) ? (vol->total_clusters - free_cnt) : 0;
        out->inode_count = 0;
        return true;
    }

    static void fat32_unmount(void* ctx) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        delete vol;
    }

    static bool parse_bpb(const uint8_t sec[SECTOR_SIZE], Bpb32* out) {
        if (sec[510] != 0x55 || sec[511] != 0xAA) return false;
        Bpb32 bpb{};
        memcpy(&bpb, sec, sizeof(bpb));

        if (bpb.bytes_per_sector != SECTOR_SIZE) return false;
        if (bpb.sectors_per_cluster == 0 || (bpb.sectors_per_cluster & (bpb.sectors_per_cluster - 1)) != 0) return false;
        if (bpb.reserved_sectors == 0 || bpb.num_fats == 0) return false;
        if (bpb.root_entry_count != 0 || bpb.fat_size_16 != 0 || bpb.fat_size_32 == 0) return false;
        if (bpb.total_sectors_32 == 0 || bpb.root_cluster < 2) return false;

        uint64_t meta_secs = (uint64_t)bpb.reserved_sectors + (uint64_t)bpb.num_fats * bpb.fat_size_32;
        if (meta_secs >= bpb.total_sectors_32) return false;

        *out = bpb;
        return true;
    }

    static bool find_gpt_fat32_part(uint32_t disk_idx, uint64_t* out_lba, Bpb32* out_bpb) {
        // Microsoft Basic Data GUID: EBD0A0A2-B9E5-4433-87C0-68B6B72699C7
        static constexpr uint8_t BASIC_DATA_GUID[16] = {
            0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44,
            0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7
        };

        uint8_t hdr[SECTOR_SIZE];
        if (!blk::read_sectors(disk_idx, 1, 1, hdr)) return false;
        if (memcmp(hdr, "EFI PART", 8) != 0) return false;

        uint64_t ent_lba = 0;
        uint32_t num_ents = 0;
        uint32_t ent_sz = 0;
        memcpy(&ent_lba, hdr + 72, sizeof(ent_lba));
        memcpy(&num_ents, hdr + 80, sizeof(num_ents));
        memcpy(&ent_sz, hdr + 84, sizeof(ent_sz));

        if (num_ents > 128) num_ents = 128;
        if (ent_lba < 2 || ent_sz < 128 || ent_sz > SECTOR_SIZE || (SECTOR_SIZE % ent_sz) != 0) return false;

        uint32_t per_sec = SECTOR_SIZE / ent_sz;
        uint8_t esec[SECTOR_SIZE];
        uint8_t psec[SECTOR_SIZE];

        for (uint32_t i = 0; i < num_ents; i++) {
            if ((i % per_sec) == 0) {
                if (!blk::read_sectors(disk_idx, ent_lba + (i / per_sec), 1, esec)) return false;
            }
            const uint8_t* ent = esec + (i % per_sec) * ent_sz;
            if (memcmp(ent, BASIC_DATA_GUID, 16) != 0) continue;

            uint64_t first_lba = 0;
            uint64_t last_lba = 0;
            memcpy(&first_lba, ent + 32, sizeof(first_lba));
            memcpy(&last_lba, ent + 40, sizeof(last_lba));
            if (first_lba == 0 || last_lba < first_lba) continue;

            if (blk::read_sectors(disk_idx, first_lba, 1, psec) && parse_bpb(psec, out_bpb)) {
                *out_lba = first_lba;
                return true;
            }
        }
        return false;
    }

    bool mount(uint32_t disk_idx, uint64_t start_lba, const char* mount_prefix) {
        uint8_t sec[SECTOR_SIZE];
        if (!blk::read_sectors(disk_idx, start_lba, 1, sec)) {
            return false;
        }

        uint64_t part_lba = start_lba;
        Bpb32 bpb{};
        if (!parse_bpb(sec, &bpb)) {
            bool found_part = false;
            if (start_lba == 0 && sec[510] == 0x55 && sec[511] == 0xAA) {
                bool is_gpt = false;
                for (int i = 0; i < 4; i++) {
                    MbrPart p{};
                    memcpy(&p, sec + 446 + i * 16, sizeof(p));
                    if (p.type == 0xEE) {
                        is_gpt = true;
                        break;
                    }
                    if ((p.type == 0x0B || p.type == 0x0C || p.type == 0x0E) && p.lba_start > 0) {
                        uint8_t psec[SECTOR_SIZE];
                        if (blk::read_sectors(disk_idx, p.lba_start, 1, psec) && parse_bpb(psec, &bpb)) {
                            part_lba = p.lba_start;
                            found_part = true;
                            break;
                        }
                    }
                }
                if (!found_part && is_gpt) {
                    found_part = find_gpt_fat32_part(disk_idx, &part_lba, &bpb);
                }
            }
            if (!found_part) {
                return false;
            }
        }

        uint64_t data_offset = (uint64_t)bpb.reserved_sectors + (uint64_t)bpb.num_fats * bpb.fat_size_32;
        uint32_t total_clusters = (uint32_t)((bpb.total_sectors_32 - data_offset) / bpb.sectors_per_cluster);
        if (total_clusters < 2) {
            return false;
        }

        auto* vol = new Volume{};
        if (!vol) return false;
        vol->disk_idx = disk_idx;
        vol->part_lba = part_lba;
        vol->sectors_per_cluster = bpb.sectors_per_cluster;
        vol->cluster_bytes = (uint32_t)bpb.sectors_per_cluster * SECTOR_SIZE;
        vol->entries_per_cluster = vol->cluster_bytes / 32u;
        vol->num_fats = bpb.num_fats;
        vol->fat_size = bpb.fat_size_32;
        vol->fat_start_lba = part_lba + bpb.reserved_sectors;
        vol->data_start_lba = part_lba + data_offset;
        vol->root_cluster = bpb.root_cluster;
        vol->total_clusters = total_clusters;
        vol->fs_info_sector = bpb.fs_info_sector;
        vol->free_clusters = 0xFFFFFFFFu;
        vol->next_free_hint = 2;
        vol->cached_fat_sec = 0;
        vol->fat_cache_valid = false;

        if (vol->fs_info_sector != 0 && vol->fs_info_sector != 0xFFFF) {
            uint8_t fsinfo[SECTOR_SIZE];
            if (read_sector(vol, part_lba + vol->fs_info_sector, fsinfo)) {
                uint32_t lead = 0, struc = 0, trail = 0;
                memcpy(&lead, fsinfo + 0, 4);
                memcpy(&struc, fsinfo + 484, 4);
                memcpy(&trail, fsinfo + 508, 4);
                if (lead == 0x41615252u && struc == 0x61417272u && trail == 0xAA550000u) {
                    memcpy(&vol->free_clusters, fsinfo + 488, 4);
                    memcpy(&vol->next_free_hint, fsinfo + 492, 4);
                    if (!is_valid_cluster(vol, vol->next_free_hint)) vol->next_free_hint = 2;
                }
            }
        }

        vfs::FsOps ops{};
        ops.stat = fat32_stat;
        ops.read_file = fat32_read_file;
        ops.write_file = fat32_write_file;
        ops.mkdir = fat32_mkdir;
        ops.list_dir = fat32_list_dir;
        ops.unlink = fat32_unlink;
        ops.statfs = fat32_statfs;
        ops.unmount = fat32_unmount;

        uint64_t disk_gen = blk::get_generation(disk_idx);
        if (!vfs::mount(mount_prefix, ops, vol, disk_idx, disk_gen)) {
            delete vol;
            return false;
        }

        kprintf("FAT32: mounted at '%s' (disk %u, LBA %u, %u clusters, %u B/cluster)\n",
                mount_prefix, disk_idx, (uint32_t)part_lba, vol->total_clusters, vol->cluster_bytes);
        return true;
    }
}