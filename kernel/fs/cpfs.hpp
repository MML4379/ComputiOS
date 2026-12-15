#pragma once
#include <stdint.h>
#include <stddef.h>

namespace cpfs {
    static constexpr uint32_t BLOCK_SIZE = 4096;
    static constexpr uint32_t SECTORS_PER_BLK = BLOCK_SIZE / 512;
    static constexpr uint32_t FLAG_DIRTY = 1u << 0;
    static constexpr uint32_t MAX_TXN_BLOCKS  = 63;

    static constexpr uint16_t TYPE_FREE = 0;
    static constexpr uint16_t TYPE_FILE = 1;
    static constexpr uint16_t TYPE_DIR  = 2;

    struct Superblock {
        char magic[8]; // "CPFS0002" for CPFS v2
        uint32_t version; // 2
        uint32_t block_size; // 4096
        uint64_t total_blocks;
        uint64_t journal_start; // Block 1
        uint64_t journal_blocks; // 64 blocks (256 KiB)
        uint64_t journal_seq;
        uint64_t bitmap_start; // Block 65
        uint64_t bitmap_blocks; // ceil(total_blocks / 32768)
        uint64_t inode_start; // bitmap_start + bitmap_blocks
        uint64_t inode_blocks; // e.g. 256 blocks = 4096 inodes
        uint32_t inode_count;
        uint32_t root_inode; // 1 (inode 0 is reserved/invalid)
        uint64_t data_start; // inode_start + inode_blocks
        uint32_t flags;
        uint32_t reserved;
    } __attribute__((packed));

    struct JournalHeader {
        char magic[4]; // "CPJL"
        uint32_t block_count;
        uint64_t seq;
        uint32_t checksum;
        uint32_t committed;
        uint64_t target_blocks[MAX_TXN_BLOCKS];
    } __attribute__((packed));

    struct Extent {
        uint64_t start_block;
        uint32_t block_count;
        uint32_t reserved;
    } __attribute__((packed));

    struct Inode {
        uint32_t id;
        uint16_t type; // TYPE_FREE / TYPE_FILE / TYPE_DIR
        uint16_t flags;
        uint64_t size_bytes;
        uint64_t ctime;
        uint64_t mtime;
        uint32_t parent_inode;
        uint32_t extent_count;
        Extent direct[8]; // 8 direct extents (128 bytes)
        uint64_t indirect_block; // Block holding up to 256 additional Extents
        uint8_t reserved[80];
    } __attribute__((packed));

    struct DirEntry {
        uint32_t inode_id; // 0 = unused/deleted slot
        uint16_t type; // TYPE_FILE / TYPE_DIR
        uint16_t name_len;
        char name[248]; // null-terminated, up to 247 chars per component
    } __attribute__((packed));

    static_assert(sizeof(Extent) == 16, "CPFS Extent must be 16 bytes");
    static_assert(sizeof(Inode) == 256, "CPFS Inode must be 256 bytes");
    static_assert(sizeof(DirEntry) == 256, "CPFS DirEntry must be 256 bytes");
    static_assert(sizeof(JournalHeader) <= BLOCK_SIZE, "JournalHeader must fit in 1 block");

    bool mount(uint32_t disk_idx, uint64_t start_lba, const char* mount_prefix);
}