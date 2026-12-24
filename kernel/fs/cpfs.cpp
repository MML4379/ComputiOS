#include "cpfs.hpp"
#include "vfs.hpp"

#include <drivers/storage/block.hpp>
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <mm/heap.hpp>

namespace cpfs {
    static constexpr uint32_t INODES_PER_BLK = BLOCK_SIZE / sizeof(Inode); // 16
    static constexpr uint32_t DIRENTS_PER_BLK = BLOCK_SIZE / sizeof(DirEntry); // 16
    static constexpr uint32_t EXTENTS_PER_BLK = BLOCK_SIZE / sizeof(Extent); // 256
    static constexpr uint32_t MAX_EXTENTS = 8 + EXTENTS_PER_BLK; // 264
    static constexpr uint32_t BITS_PER_BLK = BLOCK_SIZE * 8; // 32768

    struct Volume {
        uint32_t disk_idx;
        uint64_t start_lba;
        Superblock sb;
    };

    static bool str_eq(const char* a, const char* b) {
        while (*a && *b) {
            if (*a != *b) return false;
            a++; b++;
        }
        return *a == *b;
    }

    static size_t str_len(const char* s) {
        size_t n = 0;
        while (s && s[n] != '\0') n++;
        return n;
    }

    static uint32_t fnv1a_update(uint32_t hash, const void* data, size_t len) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(data);
        for (size_t i = 0; i < len; i++) {
            hash ^= p[i];
            hash *= 16777619u;
        }
        return hash;
    }

    static bool read_block(const Volume* vol, uint64_t block_idx, void* buf) {
        uint64_t lba = vol->start_lba + (block_idx * SECTORS_PER_BLK);
        return blk::read_sectors(vol->disk_idx, lba, SECTORS_PER_BLK, buf);
    }

    static bool write_block(const Volume* vol, uint64_t block_idx, const void* buf) {
        uint64_t lba = vol->start_lba + (block_idx * SECTORS_PER_BLK);
        return blk::write_sectors(vol->disk_idx, lba, SECTORS_PER_BLK, buf);
    }

    // Ordered Metadata WAL

    struct Txn {
        Volume* vol;
        uint8_t* hdr_blk;
        JournalHeader* hdr;
    };

    static bool apply_journal(const Volume* vol, const JournalHeader* hdr) {
        uint8_t* scratch = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!scratch) return false;

        for (uint32_t i = 0; i < hdr->block_count; i++) {
            if (!read_block(vol, vol->sb.journal_start + 1 + i, scratch) ||
                !write_block(vol, hdr->target_blocks[i], scratch)) {
                kfree(scratch);
                return false;
            }
        }

        kfree(scratch);
        return true;
    }

    static bool txn_begin(Txn& tx, Volume* vol) {
        tx.vol = vol;
        tx.hdr_blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!tx.hdr_blk) return false;

        memset(tx.hdr_blk, 0, BLOCK_SIZE);
        tx.hdr = reinterpret_cast<JournalHeader*>(tx.hdr_blk);
        tx.hdr->magic[0] = 'C';
        tx.hdr->magic[1] = 'P';
        tx.hdr->magic[2] = 'J';
        tx.hdr->magic[3] = 'L';
        tx.hdr->seq = vol->sb.journal_seq + 1;
        return true;
    }

    static int txn_find_slot(const Txn& tx, uint64_t target_block) {
        for (uint32_t i = 0; i < tx.hdr->block_count; i++) {
            if (tx.hdr->target_blocks[i] == target_block) return (int)i;
        }
        return -1;
    }

    static bool txn_read_block(const Txn& tx, uint64_t target_block, void* buf) {
        int slot = txn_find_slot(tx, target_block);
        if (slot >= 0) {
            return read_block(tx.vol, tx.vol->sb.journal_start + 1 + (uint64_t)slot, buf);
        }
        return read_block(tx.vol, target_block, buf);
    }

    static bool txn_write_block(Txn& tx, uint64_t target_block, const void* data) {
        int slot = txn_find_slot(tx, target_block);
        if (slot >= 0) {
            return write_block(tx.vol, tx.vol->sb.journal_start + 1 + (uint64_t)slot, data);
        }

        uint32_t max_slots = (uint32_t)(tx.vol->sb.journal_blocks - 1);
        if (max_slots > MAX_TXN_BLOCKS) max_slots = MAX_TXN_BLOCKS;
        if (tx.hdr->block_count >= max_slots) return false;

        uint32_t idx = tx.hdr->block_count;
        if (!write_block(tx.vol, tx.vol->sb.journal_start + 1 + idx, data)) {
            return false;
        }
        tx.hdr->target_blocks[idx] = target_block;
        tx.hdr->block_count++;
        return true;
    }

    static void txn_abort(Txn& tx) {
        if (tx.hdr_blk) {
            kfree(tx.hdr_blk);
            tx.hdr_blk = nullptr;
        }
    }

    static bool txn_commit(Txn& tx) {
        // Stage updated superblock (Block 0)
        Superblock new_sb = tx.vol->sb;
        new_sb.journal_seq = tx.hdr->seq;
        new_sb.flags &= ~FLAG_DIRTY;

        uint8_t* scratch = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!scratch) {
            txn_abort(tx);
            return false;
        }

        memset(scratch, 0, BLOCK_SIZE);
        memcpy(scratch, &new_sb, sizeof(Superblock));
        if (!txn_write_block(tx, 0, scratch)) {
            kfree(scratch);
            txn_abort(tx);
            return false;
        }

        // Compute FNV-1a checksum across all staged blocks
        uint32_t hash = 2166136261u;
        for (uint32_t i = 0; i < tx.hdr->block_count; i++) {
            if (!read_block(tx.vol, tx.vol->sb.journal_start + 1 + i, scratch)) {
                kfree(scratch);
                txn_abort(tx);
                return false;
            }
            hash = fnv1a_update(hash, &tx.hdr->target_blocks[i], sizeof(uint64_t));
            hash = fnv1a_update(hash, scratch, BLOCK_SIZE);
        }
        kfree(scratch);

        // Atomic commit point in WAL header
        tx.hdr->checksum  = hash;
        tx.hdr->committed = 1;
        if (!write_block(tx.vol, tx.vol->sb.journal_start, tx.hdr_blk)) {
            txn_abort(tx);
            return false;
        }

        // Checkpoint to real metadata blocks
        if (!apply_journal(tx.vol, tx.hdr)) {
            txn_abort(tx);
            return false;
        }

        // Clear committed flag
        tx.hdr->committed = 0;
        bool ok = write_block(tx.vol, tx.vol->sb.journal_start, tx.hdr_blk);
        txn_abort(tx);

        if (ok) tx.vol->sb = new_sb;
        return ok;
    }

    static void replay_journal_if_needed(Volume* vol) {
        uint8_t* hdr_blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!hdr_blk) return;

        if (!read_block(vol, vol->sb.journal_start, hdr_blk)) {
            kfree(hdr_blk);
            return;
        }

        auto* hdr = reinterpret_cast<JournalHeader*>(hdr_blk);
        bool magic_ok = (hdr->magic[0] == 'C' && hdr->magic[1] == 'P' &&
                         hdr->magic[2] == 'J' && hdr->magic[3] == 'L');

        if (!magic_ok || hdr->committed != 1 ||
            hdr->block_count == 0 || hdr->block_count > MAX_TXN_BLOCKS) {
            kfree(hdr_blk);
            return;
        }

        uint8_t* scratch = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!scratch) {
            kfree(hdr_blk);
            return;
        }

        uint32_t hash = 2166136261u;
        bool read_ok = true;
        for (uint32_t i = 0; i < hdr->block_count; i++) {
            if (!read_block(vol, vol->sb.journal_start + 1 + i, scratch)) {
                read_ok = false;
                break;
            }
            hash = fnv1a_update(hash, &hdr->target_blocks[i], sizeof(uint64_t));
            hash = fnv1a_update(hash, scratch, BLOCK_SIZE);
        }
        kfree(scratch);

        if (read_ok && hash == hdr->checksum) {
            kprintf("CPFS: replaying journal txn seq=%u (%u blocks)\n",
                    (uint32_t)hdr->seq, hdr->block_count);
            if (apply_journal(vol, hdr)) {
                uint8_t* sb_blk = (uint8_t*)kmalloc(BLOCK_SIZE);
                if (sb_blk) {
                    if (read_block(vol, 0, sb_blk)) {
                        memcpy(&vol->sb, sb_blk, sizeof(Superblock));
                    }
                    kfree(sb_blk);
                }
            }
        } else {
            kputs("CPFS: ignoring incomplete/corrupt journal header");
        }

        hdr->committed = 0;
        write_block(vol, vol->sb.journal_start, hdr_blk);
        kfree(hdr_blk);
    }

    // Block Bitmap Helpers

    static bool bitmap_set_range(Txn& tx, uint64_t start_blk, uint64_t count, bool used) {
        if (count == 0) return true;
        uint8_t* bmp = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!bmp) return false;

        uint64_t cur_bmp_blk = ~0ULL;
        for (uint64_t i = 0; i < count; i++) {
            uint64_t b = start_blk + i;
            if (b >= tx.vol->sb.total_blocks) {
                kfree(bmp);
                return false;
            }

            uint64_t bmp_blk = tx.vol->sb.bitmap_start + (b / BITS_PER_BLK);
            uint32_t bit     = (uint32_t)(b % BITS_PER_BLK);

            if (bmp_blk != cur_bmp_blk) {
                if (cur_bmp_blk != ~0ULL && !txn_write_block(tx, cur_bmp_blk, bmp)) {
                    kfree(bmp);
                    return false;
                }
                if (!txn_read_block(tx, bmp_blk, bmp)) {
                    kfree(bmp);
                    return false;
                }
                cur_bmp_blk = bmp_blk;
            }

            if (used) bmp[bit / 8] |=  (uint8_t)(1u << (bit % 8));
            else bmp[bit / 8] &= (uint8_t)~(1u << (bit % 8));
        }

        bool ok = (cur_bmp_blk == ~0ULL) ? true : txn_write_block(tx, cur_bmp_blk, bmp);
        kfree(bmp);
        return ok;
    }

    // Allocates up to `want` contiguous free blocks starting >= data_start
    static bool bitmap_alloc_run(Txn& tx, uint64_t want, uint64_t* out_start, uint64_t* out_got) {
        uint8_t* bmp = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!bmp) return false;

        uint64_t run_start = 0;
        uint64_t run_len = 0;
        uint64_t cur_bmp_blk = ~0ULL;

        for (uint64_t b = tx.vol->sb.data_start; b < tx.vol->sb.total_blocks; b++) {
            uint64_t bmp_blk = tx.vol->sb.bitmap_start + (b / BITS_PER_BLK);
            uint32_t bit = (uint32_t)(b % BITS_PER_BLK);

            if (bmp_blk != cur_bmp_blk) {
                if (!txn_read_block(tx, bmp_blk, bmp)) {
                    kfree(bmp);
                    return false;
                }
                cur_bmp_blk = bmp_blk;
            }

            bool is_used = (bmp[bit / 8] & (1u << (bit % 8))) != 0;
            if (!is_used) {
                if (run_len == 0) run_start = b;
                run_len++;
                if (run_len == want) break;
            } else if (run_len > 0) {
                // Stop at the first contiguous run we found
                break;
            }
        }

        kfree(bmp);
        if (run_len == 0) return false;
        if (!bitmap_set_range(tx, run_start, run_len, true)) return false;

        *out_start = run_start;
        *out_got   = run_len;
        return true;
    }

    // Inode and extent helpers

    static bool read_inode(const Volume* vol, const Txn* tx, uint32_t inode_id, Inode* out) {
        if (inode_id == 0 || inode_id >= vol->sb.inode_blocks * INODES_PER_BLK) return false;
        uint64_t blk_idx = vol->sb.inode_start + (inode_id / INODES_PER_BLK);
        uint32_t slot = inode_id % INODES_PER_BLK;

        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        bool ok = tx ? txn_read_block(*tx, blk_idx, blk) : read_block(vol, blk_idx, blk);
        if (ok) *out = reinterpret_cast<Inode*>(blk)[slot];

        kfree(blk);
        return ok;
    }

    static bool write_inode(Txn& tx, const Inode& ino) {
        if (ino.id == 0 || ino.id >= tx.vol->sb.inode_blocks * INODES_PER_BLK) return false;
        uint64_t blk_idx = tx.vol->sb.inode_start + (ino.id / INODES_PER_BLK);
        uint32_t slot = ino.id % INODES_PER_BLK;

        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        bool ok = txn_read_block(tx, blk_idx, blk);
        if (ok) {
            reinterpret_cast<Inode*>(blk)[slot] = ino;
            ok = txn_write_block(tx, blk_idx, blk);
        }

        kfree(blk);
        return ok;
    }

    static uint32_t alloc_inode(Txn& tx) {
        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return 0;

        for (uint64_t b = 0; b < tx.vol->sb.inode_blocks; b++) {
            if (!txn_read_block(tx, tx.vol->sb.inode_start + b, blk)) {
                kfree(blk);
                return 0;
            }
            Inode* inodes = reinterpret_cast<Inode*>(blk);
            for (uint32_t i = 0; i < INODES_PER_BLK; i++) {
                uint32_t id = (uint32_t)(b * INODES_PER_BLK + i);
                if (id == 0) continue; // inode 0 reserved
                if (inodes[i].type == TYPE_FREE) {
                    kfree(blk);
                    return id;
                }
            }
        }

        kfree(blk);
        return 0;
    }

    static bool get_extent(const Volume* vol, const Txn* tx, const Inode& ino, uint32_t idx, Extent* out) {
        if (idx >= ino.extent_count) return false;
        if (idx < 8) {
            *out = ino.direct[idx];
            return true;
        }
        if (ino.indirect_block == 0) return false;

        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        bool ok = tx ? txn_read_block(*tx, ino.indirect_block, blk)
                     : read_block(vol, ino.indirect_block, blk);
        if (ok) *out = reinterpret_cast<Extent*>(blk)[idx - 8];

        kfree(blk);
        return ok;
    }

    static bool append_extent(Txn& tx, Inode& ino, Extent ext) {
        if (ino.extent_count >= MAX_EXTENTS) return false;

        if (ino.extent_count < 8) {
            ino.direct[ino.extent_count++] = ext;
            return true;
        }

        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        if (ino.indirect_block == 0) {
            uint64_t ind_blk = 0, got = 0;
            if (!bitmap_alloc_run(tx, 1, &ind_blk, &got)) {
                kfree(blk);
                return false;
            }
            ino.indirect_block = ind_blk;
            memset(blk, 0, BLOCK_SIZE);
        } else if (!txn_read_block(tx, ino.indirect_block, blk)) {
            kfree(blk);
            return false;
        }

        reinterpret_cast<Extent*>(blk)[ino.extent_count - 8] = ext;
        ino.extent_count++;

        bool ok = txn_write_block(tx, ino.indirect_block, blk);
        kfree(blk);
        return ok;
    }

    static bool free_inode_data(Txn& tx, Inode& ino) {
        for (uint32_t i = 0; i < ino.extent_count; i++) {
            Extent ext{};
            if (!get_extent(tx.vol, &tx, ino, i, &ext)) return false;
            if (!bitmap_set_range(tx, ext.start_block, ext.block_count, false)) return false;
        }
        if (ino.indirect_block != 0) {
            if (!bitmap_set_range(tx, ino.indirect_block, 1, false)) return false;
            ino.indirect_block = 0;
        }
        ino.extent_count = 0;
        ino.size_bytes = 0;
        memset(ino.direct, 0, sizeof(ino.direct));
        return true;
    }

    // Directory and Path Resolution

    static bool dir_lookup(const Volume* vol, const Txn* tx, const Inode& dir, const char* name, uint32_t* out_inode) {
        if (dir.type != TYPE_DIR) return false;
        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        for (uint32_t e = 0; e < dir.extent_count; e++) {
            Extent ext{};
            if (!get_extent(vol, tx, dir, e, &ext)) {
                kfree(blk);
                return false;
            }
            for (uint32_t b = 0; b < ext.block_count; b++) {
                uint64_t blk_idx = ext.start_block + b;
                bool ok = tx ? txn_read_block(*tx, blk_idx, blk) : read_block(vol, blk_idx, blk);
                if (!ok) {
                    kfree(blk);
                    return false;
                }
                DirEntry* ents = reinterpret_cast<DirEntry*>(blk);
                for (uint32_t i = 0; i < DIRENTS_PER_BLK; i++) {
                    if (ents[i].inode_id != 0 && str_eq(ents[i].name, name)) {
                        *out_inode = ents[i].inode_id;
                        kfree(blk);
                        return true;
                    }
                }
            }
        }

        kfree(blk);
        return false;
    }

    static bool resolve_path(const Volume* vol, const Txn* tx, const char* rel_path, uint32_t* out_inode) {
        uint32_t cur_id = vol->sb.root_inode;
        if (!rel_path || rel_path[0] == '\0') {
            *out_inode = cur_id;
            return true;
        }

        const char* p = rel_path;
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

            Inode dir{};
            if (!read_inode(vol, tx, cur_id, &dir) || dir.type != TYPE_DIR) return false;
            if (!dir_lookup(vol, tx, dir, comp, &cur_id)) return false;
        }

        *out_inode = cur_id;
        return true;
    }

    static bool split_parent_and_name(const char* rel_path, char* parent_out, size_t parent_max,
                                      char* name_out, size_t name_max) {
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

    static bool dir_add_entry(Txn& tx, Inode& dir, uint32_t child_id, uint16_t child_type, const char* name) {
        size_t nlen = str_len(name);
        if (nlen == 0 || nlen >= 248) return false;

        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        // Look for an unused slot in existing directory blocks
        for (uint32_t e = 0; e < dir.extent_count; e++) {
            Extent ext{};
            if (!get_extent(tx.vol, &tx, dir, e, &ext)) {
                kfree(blk);
                return false;
            }
            for (uint32_t b = 0; b < ext.block_count; b++) {
                uint64_t blk_idx = ext.start_block + b;
                if (!txn_read_block(tx, blk_idx, blk)) {
                    kfree(blk);
                    return false;
                }
                DirEntry* ents = reinterpret_cast<DirEntry*>(blk);
                for (uint32_t i = 0; i < DIRENTS_PER_BLK; i++) {
                    if (ents[i].inode_id == 0) {
                        memset(&ents[i], 0, sizeof(DirEntry));
                        ents[i].inode_id = child_id;
                        ents[i].type     = child_type;
                        ents[i].name_len = (uint16_t)nlen;
                        memcpy(ents[i].name, name, nlen);
                        bool ok = txn_write_block(tx, blk_idx, blk);
                        kfree(blk);
                        return ok;
                    }
                }
            }
        }

        // No free slot: allocate a new directory block
        uint64_t new_blk = 0, got = 0;
        if (!bitmap_alloc_run(tx, 1, &new_blk, &got)) {
            kfree(blk);
            return false;
        }

        memset(blk, 0, BLOCK_SIZE);
        DirEntry* ents = reinterpret_cast<DirEntry*>(blk);
        ents[0].inode_id = child_id;
        ents[0].type     = child_type;
        ents[0].name_len = (uint16_t)nlen;
        memcpy(ents[0].name, name, nlen);

        bool ok = txn_write_block(tx, new_blk, blk) &&
                  append_extent(tx, dir, Extent{ new_blk, 1, 0 });
        kfree(blk);
        if (!ok) return false;

        dir.size_bytes += BLOCK_SIZE;
        return write_inode(tx, dir);
    }

    static bool dir_remove_entry(Txn& tx, const Inode& dir, const char* name, uint32_t* out_removed_id) {
        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        for (uint32_t e = 0; e < dir.extent_count; e++) {
            Extent ext{};
            if (!get_extent(tx.vol, &tx, dir, e, &ext)) {
                kfree(blk);
                return false;
            }
            for (uint32_t b = 0; b < ext.block_count; b++) {
                uint64_t blk_idx = ext.start_block + b;
                if (!txn_read_block(tx, blk_idx, blk)) {
                    kfree(blk);
                    return false;
                }
                DirEntry* ents = reinterpret_cast<DirEntry*>(blk);
                for (uint32_t i = 0; i < DIRENTS_PER_BLK; i++) {
                    if (ents[i].inode_id != 0 && str_eq(ents[i].name, name)) {
                        *out_removed_id = ents[i].inode_id;
                        memset(&ents[i], 0, sizeof(DirEntry));
                        bool ok = txn_write_block(tx, blk_idx, blk);
                        kfree(blk);
                        return ok;
                    }
                }
            }
        }

        kfree(blk);
        return false;
    }

    static bool dir_is_empty(const Volume* vol, const Txn* tx, const Inode& dir) {
        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        for (uint32_t e = 0; e < dir.extent_count; e++) {
            Extent ext{};
            if (!get_extent(vol, tx, dir, e, &ext)) {
                kfree(blk);
                return false;
            }
            for (uint32_t b = 0; b < ext.block_count; b++) {
                uint64_t blk_idx = ext.start_block + b;
                bool ok = tx ? txn_read_block(*tx, blk_idx, blk) : read_block(vol, blk_idx, blk);
                if (!ok) {
                    kfree(blk);
                    return false;
                }
                DirEntry* ents = reinterpret_cast<DirEntry*>(blk);
                for (uint32_t i = 0; i < DIRENTS_PER_BLK; i++) {
                    if (ents[i].inode_id != 0) {
                        kfree(blk);
                        return false;
                    }
                }
            }
        }

        kfree(blk);
        return true;
    }

    // VFS callbacks

    static bool cpfs_stat(void* ctx, const char* rel_path, vfs::FileInfo* out) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        uint32_t ino_id = 0;
        if (!resolve_path(vol, nullptr, rel_path, &ino_id)) return false;

        Inode ino{};
        if (!read_inode(vol, nullptr, ino_id, &ino)) return false;
        if (out) {
            out->size = ino.size_bytes;
            out->flags = ino.type;
        }
        return true;
    }

    static bool cpfs_read_file(void* ctx, const char* rel_path, void* buf, size_t max_bytes, size_t* out_read) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        uint32_t ino_id = 0;
        if (!resolve_path(vol, nullptr, rel_path, &ino_id)) return false;

        Inode ino{};
        if (!read_inode(vol, nullptr, ino_id, &ino) || ino.type != TYPE_FILE) return false;

        size_t to_read = (ino.size_bytes < max_bytes) ? (size_t)ino.size_bytes : max_bytes;
        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        uint8_t* dst = reinterpret_cast<uint8_t*>(buf);
        size_t copied = 0;

        for (uint32_t e = 0; e < ino.extent_count && copied < to_read; e++) {
            Extent ext{};
            if (!get_extent(vol, nullptr, ino, e, &ext)) {
                kfree(blk);
                return false;
            }
            uint32_t b = 0;
            while (b < ext.block_count && copied < to_read) {
                size_t rem = to_read - copied;
                uint32_t full_needed = (uint32_t)(rem / BLOCK_SIZE);
                uint32_t avail = ext.block_count - b;

                if (full_needed > 0) {
                    uint32_t run = (full_needed < avail) ? full_needed : avail;
                    if (run > 16) run = 16;
                    uint64_t lba = vol->start_lba + (ext.start_block + b) * SECTORS_PER_BLK;
                    if (!blk::read_sectors(vol->disk_idx, lba, run * SECTORS_PER_BLK, dst + copied)) {
                        kfree(blk);
                        return false;
                    }
                    copied += (size_t)run * BLOCK_SIZE;
                    b += run;
                } else {
                    if (!read_block(vol, ext.start_block + b, blk)) {
                        kfree(blk);
                        return false;
                    }
                    memcpy(dst + copied, blk, rem);
                    copied += rem;
                    b++;
                }
            }
        }

        kfree(blk);
        if (out_read) *out_read = copied;
        return true;
    }

    static bool cpfs_write_file(void* ctx, const char* rel_path, const void* buf, size_t bytes) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        if (bytes > 0 && !buf) return false;

        char parent_path[256];
        char leaf_name[248];
        if (!split_parent_and_name(rel_path, parent_path, sizeof(parent_path), leaf_name, sizeof(leaf_name))) {
            return false;
        }

        Txn tx{};
        if (!txn_begin(tx, vol)) return false;

        uint32_t parent_id = 0;
        Inode parent{};
        if (!resolve_path(vol, &tx, parent_path, &parent_id) ||
            !read_inode(vol, &tx, parent_id, &parent) ||
            parent.type != TYPE_DIR) {
            txn_abort(tx);
            return false;
        }

        uint32_t file_id = 0;
        Inode file{};
        bool exists = dir_lookup(vol, &tx, parent, leaf_name, &file_id);

        if (exists) {
            if (!read_inode(vol, &tx, file_id, &file) || file.type != TYPE_FILE) {
                txn_abort(tx);
                return false;
            }
            if (!free_inode_data(tx, file)) {
                txn_abort(tx);
                return false;
            }
        } else {
            file_id = alloc_inode(tx);
            if (file_id == 0) {
                txn_abort(tx);
                return false;
            }
            memset(&file, 0, sizeof(Inode));
            file.id = file_id;
            file.type = TYPE_FILE;
            file.parent_inode = parent_id;
            if (!dir_add_entry(tx, parent, file_id, TYPE_FILE, leaf_name)) {
                txn_abort(tx);
                return false;
            }
            vol->sb.inode_count++;
        }

        // Ordered data write: write file payload directly to freshly allocated blocks before committing metadata through the WAL.
        uint64_t blocks_needed = (bytes + BLOCK_SIZE - 1) / BLOCK_SIZE;
        uint64_t blocks_written = 0;
        const uint8_t* src = reinterpret_cast<const uint8_t*>(buf);

        uint8_t* scratch = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!scratch) {
            txn_abort(tx);
            return false;
        }

        while (blocks_written < blocks_needed) {
            uint64_t run_start = 0, run_got = 0;
            if (!bitmap_alloc_run(tx, blocks_needed - blocks_written, &run_start, &run_got)) {
                kfree(scratch);
                txn_abort(tx);
                return false;
            }

            for (uint64_t i = 0; i < run_got; i++) {
                memset(scratch, 0, BLOCK_SIZE);
                size_t off = (size_t)((blocks_written + i) * BLOCK_SIZE);
                size_t rem = bytes - off;
                size_t chunk = (rem > BLOCK_SIZE) ? BLOCK_SIZE : rem;
                memcpy(scratch, src + off, chunk);

                if (!write_block(vol, run_start + i, scratch)) {
                    kfree(scratch);
                    txn_abort(tx);
                    return false;
                }
            }

            if (!append_extent(tx, file, Extent{ run_start, (uint32_t)run_got, 0 })) {
                kfree(scratch);
                txn_abort(tx);
                return false;
            }
            blocks_written += run_got;
        }

        kfree(scratch);

        file.size_bytes = bytes;
        if (!write_inode(tx, file)) {
            txn_abort(tx);
            return false;
        }

        return txn_commit(tx);
    }

    static bool cpfs_mkdir(void* ctx, const char* rel_path) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        char parent_path[256];
        char leaf_name[248];
        if (!split_parent_and_name(rel_path, parent_path, sizeof(parent_path), leaf_name, sizeof(leaf_name))) {
            return false;
        }

        Txn tx{};
        if (!txn_begin(tx, vol)) return false;

        uint32_t parent_id = 0;
        Inode parent{};
        if (!resolve_path(vol, &tx, parent_path, &parent_id) ||
            !read_inode(vol, &tx, parent_id, &parent) ||
            parent.type != TYPE_DIR) {
            txn_abort(tx);
            return false;
        }

        uint32_t existing = 0;
        if (dir_lookup(vol, &tx, parent, leaf_name, &existing)) {
            txn_abort(tx);
            return false; // already exists
        }

        uint32_t new_id = alloc_inode(tx);
        if (new_id == 0) {
            txn_abort(tx);
            return false;
        }

        Inode dir{};
        dir.id = new_id;
        dir.type = TYPE_DIR;
        dir.parent_inode = parent_id;

        if (!write_inode(tx, dir) || !dir_add_entry(tx, parent, new_id, TYPE_DIR, leaf_name)) {
            txn_abort(tx);
            return false;
        }

        vol->sb.inode_count++;
        return txn_commit(tx);
    }

    static bool cpfs_list_dir(void* ctx, const char* rel_path, vfs::DirEntry* out, size_t max_entries, size_t* out_count) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        uint32_t dir_id = 0;
        Inode dir{};
        if (!resolve_path(vol, nullptr, rel_path, &dir_id) ||
            !read_inode(vol, nullptr, dir_id, &dir) ||
            dir.type != TYPE_DIR) {
            return false;
        }

        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        size_t count = 0;
        for (uint32_t e = 0; e < dir.extent_count && count < max_entries; e++) {
            Extent ext{};
            if (!get_extent(vol, nullptr, dir, e, &ext)) {
                kfree(blk);
                return false;
            }
            for (uint32_t b = 0; b < ext.block_count && count < max_entries; b++) {
                if (!read_block(vol, ext.start_block + b, blk)) {
                    kfree(blk);
                    return false;
                }
                DirEntry* ents = reinterpret_cast<DirEntry*>(blk);
                for (uint32_t i = 0; i < DIRENTS_PER_BLK && count < max_entries; i++) {
                    if (ents[i].inode_id == 0) continue;
                    Inode child{};
                    uint64_t child_size = 0;
                    if (read_inode(vol, nullptr, ents[i].inode_id, &child)) {
                        child_size = child.size_bytes;
                    }
                    memset(&out[count], 0, sizeof(vfs::DirEntry));
                    memcpy(out[count].name, ents[i].name, sizeof(out[count].name));
                    out[count].size = child_size;
                    out[count].type = ents[i].type;
                    count++;
                }
            }
        }

        kfree(blk);
        if (out_count) *out_count = count;
        return true;
    }

    static bool cpfs_unlink(void* ctx, const char* rel_path) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        char parent_path[256];
        char leaf_name[248];
        if (!split_parent_and_name(rel_path, parent_path, sizeof(parent_path), leaf_name, sizeof(leaf_name))) {
            return false;
        }

        Txn tx{};
        if (!txn_begin(tx, vol)) return false;

        uint32_t parent_id = 0;
        Inode parent{};
        if (!resolve_path(vol, &tx, parent_path, &parent_id) ||
            !read_inode(vol, &tx, parent_id, &parent) ||
            parent.type != TYPE_DIR) {
            txn_abort(tx);
            return false;
        }

        uint32_t target_id = 0;
        Inode target{};
        if (!dir_lookup(vol, &tx, parent, leaf_name, &target_id) ||
            !read_inode(vol, &tx, target_id, &target)) {
            txn_abort(tx);
            return false;
        }

        if (target.type == TYPE_DIR && !dir_is_empty(vol, &tx, target)) {
            txn_abort(tx);
            return false; // refuse to remove non-empty directory
        }

        uint32_t removed_id = 0;
        if (!dir_remove_entry(tx, parent, leaf_name, &removed_id) ||
            !free_inode_data(tx, target)) {
            txn_abort(tx);
            return false;
        }

        memset(&target, 0, sizeof(Inode));
        target.id   = target_id;
        target.type = TYPE_FREE;
        if (!write_inode(tx, target)) {
            txn_abort(tx);
            return false;
        }

        if (vol->sb.inode_count > 0) vol->sb.inode_count--;
        return txn_commit(tx);
    }

    static bool cpfs_statfs(void* ctx, vfs::FsStats* out) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        if (!vol || !out) return false;

        uint8_t* bmp = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!bmp) return false;

        uint64_t total = vol->sb.total_blocks;
        uint64_t used  = 0;

        for (uint64_t b = 0; b < vol->sb.bitmap_blocks; b++) {
            if (!read_block(vol, vol->sb.bitmap_start + b, bmp)) {
                kfree(bmp);
                return false;
            }
            uint64_t base_bit = b * BITS_PER_BLK;
            for (uint32_t byte_idx = 0; byte_idx < BLOCK_SIZE; byte_idx++) {
                uint64_t bit_pos = base_bit + (uint64_t)byte_idx * 8ULL;
                if (bit_pos >= total) break;

                uint8_t v = bmp[byte_idx];
                if (v == 0) continue;

                if (bit_pos + 8ULL <= total) {
                    // Fast popcount for full byte within volume bounds
                    used += (uint64_t)__builtin_popcount((unsigned int)v);
                } else {
                    for (uint32_t bit = 0; bit < 8 && (bit_pos + bit) < total; bit++) {
                        if (v & (1u << bit)) used++;
                    }
                }
            }
        }

        kfree(bmp);

        // Ensure metadata blocks before data_start are always accounted for even if a format script didn't mark bit 0..data_start-1
        if (used < vol->sb.data_start) {
            used = vol->sb.data_start;
        }
        if (used > total) used = total;

        out->block_size   = BLOCK_SIZE;
        out->total_blocks = total;
        out->used_blocks  = used;
        out->free_blocks  = total - used;
        out->inode_count  = vol->sb.inode_count;
        return true;
    }

    bool mount(uint32_t disk_idx, uint64_t start_lba, const char* mount_prefix) {
        uint8_t* blk = (uint8_t*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        if (!blk::read_sectors(disk_idx, start_lba, SECTORS_PER_BLK, blk)) {
            kfree(blk);
            return false;
        }

        Superblock sb{};
        memcpy(&sb, blk, sizeof(Superblock));
        kfree(blk);

        const char expected[8] = {'C','P','F','S','0','0','0','2'};
        for (int i = 0; i < 8; i++) {
            if (sb.magic[i] != expected[i]) {
                kputs("CPFS: invalid superblock magic (expected CPFS0002)");
                return false;
            }
        }

        auto* vol = new Volume{ disk_idx, start_lba, sb };
        replay_journal_if_needed(vol);

        vfs::FsOps ops{};
        ops.stat = cpfs_stat;
        ops.read_file = cpfs_read_file;
        ops.write_file = cpfs_write_file;
        ops.mkdir = cpfs_mkdir;
        ops.list_dir = cpfs_list_dir;
        ops.unlink = cpfs_unlink;
        ops.statfs = cpfs_statfs;

        kprintf("CPFS: v%u mounted at '%s' (%u inodes, %u blocks, journal seq=%u)\n",
                vol->sb.version, mount_prefix, vol->sb.inode_count,
                (uint32_t)vol->sb.total_blocks, (uint32_t)vol->sb.journal_seq);

        return vfs::mount(mount_prefix, ops, vol);
    }
}