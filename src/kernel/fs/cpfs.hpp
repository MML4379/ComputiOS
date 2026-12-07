#pragma once
#include <libk/types.hpp>

namespace cpfs {
    static constexpr uint32 BLOCK_SIZE = 4096;
    static constexpr uint32 SECTORS_PER_BLK = BLOCK_SIZE / 512;
    static constexpr uint32 FLAG_DIRTY = 1u << 0;
    static constexpr uint32 MAX_TXN_BLOCKS  = 63;

    static constexpr uint16 TYPE_FREE = 0;
    static constexpr uint16 TYPE_FILE = 1;
    static constexpr uint16 TYPE_DIR  = 2;

    struct Superblock {
        char magic[8]; // "CPFS0002" for CPFS v2
        uint32 version; // 2
        uint32 block_size; // 4096
        uint64 total_blocks;
        uint64 journal_start; // Block 1
        uint64 journal_blocks; // 64 blocks (256 KiB)
        uint64 journal_seq;
        uint64 bitmap_start; // Block 65
        uint64 bitmap_blocks; // ceil(total_blocks / 32768)
        uint64 inode_start; // bitmap_start + bitmap_blocks
        uint64 inode_blocks; // e.g. 256 blocks = 4096 inodes
        uint32 inode_count;
        uint32 root_inode; // 1 (inode 0 is reserved/invalid)
        uint64 data_start; // inode_start + inode_blocks
        uint32 flags;
        uint32 reserved;
    } __attribute__((packed));

    struct JournalHeader {
        char magic[4]; // "CPJL"
        uint32 block_count;
        uint64 seq;
        uint32 checksum;
        uint32 committed;
        uint64 target_blocks[MAX_TXN_BLOCKS];
    } __attribute__((packed));

    struct Extent {
        uint64 start_block;
        uint32 block_count;
        uint32 reserved;
    } __attribute__((packed));

    struct Inode {
        uint32 id;
        uint16 type; // TYPE_FREE / TYPE_FILE / TYPE_DIR
        uint16 flags;
        uint64 size_bytes;
        uint64 ctime;
        uint64 mtime;
        uint32 parent_inode;
        uint32 extent_count;
        Extent direct[8]; // 8 direct extents (128 bytes)
        uint64 indirect_block; // Block holding up to 256 additional Extents
        uint8 reserved[80];
    } __attribute__((packed));

    struct DirEntry {
        uint32 inode_id; // 0 = unused/deleted slot
        uint16 type; // TYPE_FILE / TYPE_DIR
        uint16 name_len;
        char name[248]; // null-terminated, up to 247 chars per component
    } __attribute__((packed));

    static_assert(sizeof(Extent) == 16, "CPFS Extent must be 16 bytes");
    static_assert(sizeof(Inode) == 256, "CPFS Inode must be 256 bytes");
    static_assert(sizeof(DirEntry) == 256, "CPFS DirEntry must be 256 bytes");
    static_assert(sizeof(JournalHeader) <= BLOCK_SIZE, "JournalHeader must fit in 1 block");

    bool mount(uint32 disk_idx, uint64 start_lba, const char* mount_prefix);
}