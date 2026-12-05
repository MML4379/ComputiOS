#include "cpfs.hpp"
#include "vfs.hpp"

#include <drivers/storage/ahci/ahci.hpp>
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <mm/heap.hpp>

namespace cpfs {
    struct Volume {
        uint32 disk_idx;
        uint64 start_lba;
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

    static uint32 fnv1a_update(uint32 hash, const void* data, size_t len) {
        const uint8* p = reinterpret_cast<const uint8*>(data);
        for (size_t i = 0; i < len; i++) {
            hash ^= p[i];
            hash *= 16777619u;
        }
        return hash;
    }

    static bool read_block(const Volume* vol, uint64 block_idx, void* buf) {
        uint64 lba = vol->start_lba + (block_idx * SECTORS_PER_BLK);
        return ahci::read_sectors(vol->disk_idx, lba, SECTORS_PER_BLK, buf);
    }

    static bool write_block(const Volume* vol, uint64 block_idx, const void* buf) {
        uint64 lba = vol->start_lba + (block_idx * SECTORS_PER_BLK);
        return ahci::write_sectors(vol->disk_idx, lba, SECTORS_PER_BLK, buf);
    }

    // --- WAL Journal Engine ---

    struct Txn {
        Volume* vol;
        uint8* hdr_blk;
        JournalHeader* hdr;
        uint32 hash;
    };

    static bool apply_journal(const Volume* vol, const JournalHeader* hdr) {
        uint8* scratch = (uint8*)kmalloc(BLOCK_SIZE);
        if (!scratch) return false;

        for (uint32 i = 0; i < hdr->block_count; i++) {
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
        tx.vol     = vol;
        tx.hdr_blk = (uint8*)kmalloc(BLOCK_SIZE);
        if (!tx.hdr_blk) return false;

        memset(tx.hdr_blk, 0, BLOCK_SIZE);
        tx.hdr = reinterpret_cast<JournalHeader*>(tx.hdr_blk);
        tx.hdr->magic[0] = 'C';
        tx.hdr->magic[1] = 'P';
        tx.hdr->magic[2] = 'J';
        tx.hdr->magic[3] = 'L';
        tx.hdr->seq = vol->sb.journal_seq + 1;
        tx.hash = 2166136261u;
        return true;
    }

    static bool txn_add_block(Txn& tx, uint64 target_block, const void* data) {
        uint32 max_slots = (uint32)(tx.vol->sb.journal_blocks - 1);
        if (max_slots > MAX_TXN_BLOCKS) max_slots = MAX_TXN_BLOCKS;
        if (tx.hdr->block_count >= max_slots) return false;

        uint32 idx = tx.hdr->block_count;
        if (!write_block(tx.vol, tx.vol->sb.journal_start + 1 + idx, data)) {
            return false;
        }

        tx.hdr->target_blocks[idx] = target_block;
        tx.hash = fnv1a_update(tx.hash, &target_block, sizeof(target_block));
        tx.hash = fnv1a_update(tx.hash, data, BLOCK_SIZE);
        tx.hdr->block_count++;
        return true;
    }

    static bool txn_commit(Txn& tx) {
        // Write committed header to WAL (atomic commit point)
        tx.hdr->checksum  = tx.hash;
        tx.hdr->committed = 1;
        if (!write_block(tx.vol, tx.vol->sb.journal_start, tx.hdr_blk)) {
            kfree(tx.hdr_blk);
            return false;
        }

        // Checkpoint all journaled blocks to their real locations
        if (!apply_journal(tx.vol, tx.hdr)) {
            kfree(tx.hdr_blk);
            return false;
        }

        // Clear committed flag in WAL header
        tx.hdr->committed = 0;
        bool ok = write_block(tx.vol, tx.vol->sb.journal_start, tx.hdr_blk);
        kfree(tx.hdr_blk);
        return ok;
    }

    static void txn_abort(Txn& tx) {
        if (tx.hdr_blk) {
            kfree(tx.hdr_blk);
            tx.hdr_blk = nullptr;
        }
    }

    static void replay_journal_if_needed(Volume* vol) {
        uint8* hdr_blk = (uint8*)kmalloc(BLOCK_SIZE);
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

        // Verify checksum across all journaled payload blocks
        uint8* scratch = (uint8*)kmalloc(BLOCK_SIZE);
        if (!scratch) {
            kfree(hdr_blk);
            return;
        }

        uint32 hash = 2166136261u;
        bool read_ok = true;
        for (uint32 i = 0; i < hdr->block_count; i++) {
            if (!read_block(vol, vol->sb.journal_start + 1 + i, scratch)) {
                read_ok = false;
                break;
            }
            hash = fnv1a_update(hash, &hdr->target_blocks[i], sizeof(uint64));
            hash = fnv1a_update(hash, scratch, BLOCK_SIZE);
        }
        kfree(scratch);

        if (read_ok && hash == hdr->checksum) {
            kprintf("CPFS: replaying journal txn seq=%u (%u blocks)\n",
                    (uint32)hdr->seq, hdr->block_count);
            if (apply_journal(vol, hdr)) {
                // Reload superblock in case Block 0 was part of the replayed transaction
                uint8* sb_blk = (uint8*)kmalloc(BLOCK_SIZE);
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

    // --- File Lookup & Operations ---

    static bool find_entry(const Volume* vol, const char* rel_path, Entry* out, uint32* out_idx = nullptr) {
        uint8* blk = (uint8*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        constexpr uint32 entries_per_blk = BLOCK_SIZE / sizeof(Entry);
        uint32 checked = 0;

        for (uint64 b = 0; b < vol->sb.table_blocks && checked < vol->sb.entry_count; b++) {
            if (!read_block(vol, vol->sb.table_start + b, blk)) {
                kfree(blk);
                return false;
            }

            Entry* entries = reinterpret_cast<Entry*>(blk);
            for (uint32 i = 0; i < entries_per_blk && checked < vol->sb.entry_count; i++, checked++) {
                if (str_eq(entries[i].path, rel_path)) {
                    if (out) *out = entries[i];
                    if (out_idx) *out_idx = checked;
                    kfree(blk);
                    return true;
                }
            }
        }

        kfree(blk);
        return false;
    }

    static uint64 find_next_free_block(const Volume* vol) {
        uint64 next_free = vol->sb.data_start;
        uint8* blk = (uint8*)kmalloc(BLOCK_SIZE);
        if (!blk) return next_free;

        constexpr uint32 entries_per_blk = BLOCK_SIZE / sizeof(Entry);
        uint32 checked = 0;

        for (uint64 b = 0; b < vol->sb.table_blocks && checked < vol->sb.entry_count; b++) {
            if (!read_block(vol, vol->sb.table_start + b, blk)) break;
            Entry* entries = reinterpret_cast<Entry*>(blk);
            for (uint32 i = 0; i < entries_per_blk && checked < vol->sb.entry_count; i++, checked++) {
                uint64 blks = (entries[i].size_bytes + BLOCK_SIZE - 1) / BLOCK_SIZE;
                uint64 end  = entries[i].start_block + blks;
                if (end > next_free) next_free = end;
            }
        }

        kfree(blk);
        return next_free;
    }

    static bool cpfs_stat(void* ctx, const char* rel_path, vfs::FileInfo* out) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        Entry e{};
        if (!find_entry(vol, rel_path, &e)) return false;
        if (out) {
            out->size  = e.size_bytes;
            out->flags = e.flags;
        }
        return true;
    }

    static bool cpfs_read_file(void* ctx, const char* rel_path, void* buf, size_t max_bytes, size_t* out_read) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        Entry e{};
        if (!find_entry(vol, rel_path, &e)) return false;

        size_t to_read = (e.size_bytes < max_bytes) ? (size_t)e.size_bytes : max_bytes;
        uint8* blk = (uint8*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        uint8* dst = reinterpret_cast<uint8*>(buf);
        size_t copied = 0;
        uint64 cur_blk = e.start_block;

        while (copied < to_read) {
            if (!read_block(vol, cur_blk, blk)) {
                kfree(blk);
                return false;
            }
            size_t chunk = (to_read - copied > BLOCK_SIZE) ? BLOCK_SIZE : (to_read - copied);
            memcpy(dst + copied, blk, chunk);
            copied += chunk;
            cur_blk++;
        }

        kfree(blk);
        if (out_read) *out_read = copied;
        return true;
    }

    static bool cpfs_write_file(void* ctx, const char* rel_path, const void* buf, size_t bytes) {
        auto* vol = reinterpret_cast<Volume*>(ctx);
        size_t plen = str_len(rel_path);
        if (plen == 0 || plen >= 96 || (bytes > 0 && !buf)) return false;

        uint64 data_blocks = (bytes + BLOCK_SIZE - 1) / BLOCK_SIZE;
        // Reserve 2 journal slots for the table block + superblock
        if (data_blocks + 2 > MAX_TXN_BLOCKS) {
            kputs("CPFS: file exceeds single-transaction journal limit");
            return false;
        }

        constexpr uint32 entries_per_blk = BLOCK_SIZE / sizeof(Entry);
        uint32 max_entries = (uint32)(vol->sb.table_blocks * entries_per_blk);

        Entry existing{};
        uint32 entry_idx = 0;
        bool exists = find_entry(vol, rel_path, &existing, &entry_idx);

        uint64 start_block = 0;
        uint32 new_entry_count = vol->sb.entry_count;

        if (exists) {
            uint64 old_blocks = (existing.size_bytes + BLOCK_SIZE - 1) / BLOCK_SIZE;
            start_block = (data_blocks <= old_blocks) ? existing.start_block : find_next_free_block(vol);
        } else {
            if (vol->sb.entry_count >= max_entries) return false;
            entry_idx = vol->sb.entry_count;
            new_entry_count = vol->sb.entry_count + 1;
            start_block = find_next_free_block(vol);
        }

        if (start_block + data_blocks > vol->sb.total_blocks) {
            kputs("CPFS: volume full");
            return false;
        }

        // Load the table block containing entry_idx
        uint64 tbl_blk_off = entry_idx / entries_per_blk;
        uint32 slot_in_blk = entry_idx % entries_per_blk;
        uint64 tbl_blk_idx = vol->sb.table_start + tbl_blk_off;

        uint8* tbl_blk = (uint8*)kmalloc(BLOCK_SIZE);
        uint8* scratch = (uint8*)kmalloc(BLOCK_SIZE);
        if (!tbl_blk || !scratch) {
            kfree(tbl_blk);
            kfree(scratch);
            return false;
        }

        if (!read_block(vol, tbl_blk_idx, tbl_blk)) {
            kfree(tbl_blk);
            kfree(scratch);
            return false;
        }

        // Update the entry in memory
        Entry* entries = reinterpret_cast<Entry*>(tbl_blk);
        memset(&entries[slot_in_blk], 0, sizeof(Entry));
        memcpy(entries[slot_in_blk].path, rel_path, plen);
        entries[slot_in_blk].start_block = start_block;
        entries[slot_in_blk].size_bytes  = bytes;
        entries[slot_in_blk].flags       = 1;

        // Begin atomic WAL transaction
        Txn tx{};
        if (!txn_begin(tx, vol)) {
            kfree(tbl_blk);
            kfree(scratch);
            return false;
        }

        // Journal file data blocks
        const uint8* src = reinterpret_cast<const uint8*>(buf);
        for (uint64 i = 0; i < data_blocks; i++) {
            memset(scratch, 0, BLOCK_SIZE);
            size_t off = (size_t)(i * BLOCK_SIZE);
            size_t rem = bytes - off;
            size_t chunk = (rem > BLOCK_SIZE) ? BLOCK_SIZE : rem;
            memcpy(scratch, src + off, chunk);

            if (!txn_add_block(tx, start_block + i, scratch)) {
                txn_abort(tx);
                kfree(tbl_blk);
                kfree(scratch);
                return false;
            }
        }

        // Journal updated file table block
        if (!txn_add_block(tx, tbl_blk_idx, tbl_blk)) {
            txn_abort(tx);
            kfree(tbl_blk);
            kfree(scratch);
            return false;
        }

        // Journal updated superblock (Block 0)
        Superblock new_sb = vol->sb;
        new_sb.entry_count = new_entry_count;
        new_sb.journal_seq = vol->sb.journal_seq + 1;
        new_sb.flags      &= ~FLAG_DIRTY;

        memset(scratch, 0, BLOCK_SIZE);
        memcpy(scratch, &new_sb, sizeof(Superblock));
        if (!txn_add_block(tx, 0, scratch)) {
            txn_abort(tx);
            kfree(tbl_blk);
            kfree(scratch);
            return false;
        }

        kfree(tbl_blk);
        kfree(scratch);

        if (!txn_commit(tx)) return false;

        vol->sb = new_sb;
        return true;
    }

    bool mount(uint32 disk_idx, uint64 start_lba, const char* mount_prefix) {
        uint8* blk = (uint8*)kmalloc(BLOCK_SIZE);
        if (!blk) return false;

        if (!ahci::read_sectors(disk_idx, start_lba, SECTORS_PER_BLK, blk)) {
            kfree(blk);
            return false;
        }

        Superblock sb{};
        memcpy(&sb, blk, sizeof(Superblock));
        kfree(blk);

        const char expected[8] = {'C','P','F','S','0','0','0','1'};
        for (int i = 0; i < 8; i++) {
            if (sb.magic[i] != expected[i]) {
                kputs("CPFS: invalid superblock magic");
                return false;
            }
        }

        auto* vol = new Volume{ disk_idx, start_lba, sb };
        replay_journal_if_needed(vol);

        vfs::FsOps ops{};
        ops.stat       = cpfs_stat;
        ops.read_file  = cpfs_read_file;
        ops.write_file = cpfs_write_file;

        kprintf("CPFS: v%u mounted at '%s' (%u entries, journal seq=%u, %u KiB)\n",
                vol->sb.version, mount_prefix, vol->sb.entry_count,
                (uint32)vol->sb.journal_seq,
                (uint32)((vol->sb.journal_blocks * BLOCK_SIZE) / 1024));

        return vfs::mount(mount_prefix, ops, vol);
    }
}