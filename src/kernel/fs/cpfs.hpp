#pragma once
#include <libk/types.hpp>

namespace cpfs {
    static constexpr uint32 BLOCK_SIZE = 4096;
    static constexpr uint32 SECTORS_PER_BLK = BLOCK_SIZE / 512;
    static constexpr uint32 FLAG_DIRTY = 1u << 0;
    static constexpr uint32 MAX_TXN_BLOCKS = 63; // 64 journal blocks - 1 header block

    struct Superblock {
        char magic[8]; // "CPFS0001"
        uint32 version; // 1
        uint32 block_size; // 4096
        uint64 total_blocks;
        uint64 journal_start; // Block 1
        uint64 journal_blocks; // 64 blocks (256 KiB)
        uint64 journal_seq; // Last committed transaction ID
        uint64 table_start; // Block 65
        uint64 table_blocks; // 8 blocks (256 entries)
        uint64 data_start; // Block 73
        uint32 entry_count;
        uint32 flags;
    } __attribute__((packed));

    struct JournalHeader {
        char magic[4]; // "CPJL"
        uint32 block_count;
        uint64 seq;
        uint32 checksum;
        uint32 committed; // 1 = durable in WAL, ready to checkpoint/replay
        uint64 target_blocks[MAX_TXN_BLOCKS];
    } __attribute__((packed));

    struct Entry {
        char path[96];
        uint64 start_block;
        uint64 size_bytes;
        uint32 flags; // 1 = file
        uint8 reserved[12];
    } __attribute__((packed));

    static_assert(sizeof(Entry) == 128, "CPFS Entry must be 128 bytes");
    static_assert(sizeof(JournalHeader) <= BLOCK_SIZE, "JournalHeader must fit in 1 block");

    bool mount(uint32 disk_idx, uint64 start_lba, const char* mount_prefix);
}