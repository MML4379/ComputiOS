#!/usr/bin/env python3
import math
import struct
import sys
from pathlib import Path

BLOCK_SIZE = 4096
DISK_SIZE_BYTES = 32 * 1024 * 1024


def write_bytes_at_sector(f, input_path: Path, sector_offset: int) -> None:
    data = input_path.read_bytes()
    f.seek(sector_offset * 512)
    f.write(data)


def write_cpfs_volume(
    f,
    start_lba: int,
    total_blocks: int,
    directories: list[str],
    files: dict[str, Path],
) -> None:
    vol_byte_offset = start_lba * 512

    journal_start = 1
    journal_blocks = 64
    bitmap_start = journal_start + journal_blocks # Block 65
    bitmap_blocks = math.ceil(total_blocks / 32768.0)
    inode_start = bitmap_start + bitmap_blocks
    inode_blocks = 256 # 4096 inodes (16 per block)
    data_start = inode_start + inode_blocks

    bitmap_buf = bytearray(bitmap_blocks * BLOCK_SIZE)
    inode_buf = bytearray(inode_blocks * BLOCK_SIZE)

    next_inode_id = 2 # 0 = reserved, 1 = root dir
    next_data_block = data_start

    def set_block_used(blk: int) -> None:
        bitmap_buf[blk >> 3] |= 1 << (blk & 7)

    def write_inode_record(
        inode_id: int,
        inode_type: int,
        size_bytes: int,
        parent_id: int,
        extent_start: int,
        extent_blocks: int,
    ) -> None:
        off = inode_id * 256
        struct.pack_into("<IHHQ", inode_buf, off + 0, inode_id, inode_type, 0, size_bytes)
        struct.pack_into("<I", inode_buf, off + 32, parent_id)
        if extent_blocks > 0:
            struct.pack_into("<IQI", inode_buf, off + 36, 1, extent_start, extent_blocks)

    # Mark metadata blocks [0 .. data_start - 1] as used
    for b in range(data_start):
        set_block_used(b)

    # In-memory directory tree ("" = root inode 1)
    dirs: dict[str, dict] = {
        "": {"id": 1, "parent_id": 1, "entries": []}
    }

    def ensure_dir(rel_path: str) -> dict:
        nonlocal next_inode_id
        clean = rel_path.strip("/")
        if not clean:
            return dirs[""]
        if clean in dirs:
            return dirs[clean]

        cur_path = ""
        parent = dirs[""]
        for part in [p for p in clean.split("/") if p]:
            next_path = part if not cur_path else f"{cur_path}/{part}"
            if next_path not in dirs:
                dir_id = next_inode_id
                next_inode_id += 1
                dirs[next_path] = {"id": dir_id, "parent_id": parent["id"], "entries": []}
                parent["entries"].append({"id": dir_id, "type": 2, "name": part})
            parent = dirs[next_path]
            cur_path = next_path
        return parent

    # Create seeded directories
    for d in directories:
        ensure_dir(d)

    # Write files and attach them to their parent directories
    for dest_path, src_path in files.items():
        clean = dest_path.strip("/")
        if "/" in clean:
            parent_path, file_name = clean.rsplit("/", 1)
        else:
            parent_path, file_name = "", clean

        parent = ensure_dir(parent_path)
        file_bytes = src_path.read_bytes()

        file_id = next_inode_id
        next_inode_id += 1

        start_blk = 0
        blocks_used = 0
        if len(file_bytes) > 0:
            start_blk = next_data_block
            blocks_used = math.ceil(len(file_bytes) / BLOCK_SIZE)

            f.seek(vol_byte_offset + start_blk * BLOCK_SIZE)
            f.write(file_bytes)

            for i in range(blocks_used):
                set_block_used(start_blk + i)
            next_data_block += blocks_used

        write_inode_record(file_id, 1, len(file_bytes), parent["id"], start_blk, blocks_used)
        parent["entries"].append({"id": file_id, "type": 1, "name": file_name})

    # Serialize directory data blocks and directory inodes
    for d in dirs.values():
        start_blk = 0
        blocks_used = 0
        size_bytes = 0

        if d["entries"]:
            start_blk = next_data_block
            blocks_used = math.ceil(len(d["entries"]) / 16.0)
            size_bytes = blocks_used * BLOCK_SIZE
            dir_buf = bytearray(size_bytes)

            for i, ent in enumerate(d["entries"]):
                off = i * 256
                name_bytes = ent["name"].encode("ascii")[:247]
                struct.pack_into("<IHH", dir_buf, off, ent["id"], ent["type"], len(name_bytes))
                dir_buf[off + 8 : off + 8 + len(name_bytes)] = name_bytes

            f.seek(vol_byte_offset + start_blk * BLOCK_SIZE)
            f.write(dir_buf)

            for i in range(blocks_used):
                set_block_used(start_blk + i)
            next_data_block += blocks_used

        write_inode_record(d["id"], 2, size_bytes, d["parent_id"], start_blk, blocks_used)

    # Write Block Bitmap & Inode Table
    f.seek(vol_byte_offset + bitmap_start * BLOCK_SIZE)
    f.write(bitmap_buf)

    f.seek(vol_byte_offset + inode_start * BLOCK_SIZE)
    f.write(inode_buf)

    # Write Superblock
    sb = bytearray(BLOCK_SIZE)
    inode_count = next_inode_id - 1
    struct.pack_into(
        "<8sIIQQQQQQQQIIQI",
        sb,
        0,
        b"CPFS0002",
        2, # version
        BLOCK_SIZE, # block_size
        total_blocks, # total_blocks
        journal_start, # journal_start
        journal_blocks, # journal_blocks
        0, # journal_seq
        bitmap_start, # bitmap_start
        bitmap_blocks, # bitmap_blocks
        inode_start, # inode_start
        inode_blocks, # inode_blocks
        inode_count, # inode_count
        1, # root_inode
        data_start, # data_start
        0, # flags
    )

    f.seek(vol_byte_offset)
    f.write(sb)


def main() -> int:
    build_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("build")
    src_dir = Path(sys.argv[2]) if len(sys.argv) > 2 else Path("src")
    user_build = build_dir / "user"
    assets_dir = src_dir / "assets"
    img_path = build_dir / "disk.img"

    start_lba = 2048
    total_blocks = (DISK_SIZE_BYTES - (start_lba * 512)) // BLOCK_SIZE # 7936 blocks (31 MiB)

    with open(img_path, "wb+") as f:
        f.truncate(DISK_SIZE_BYTES)
        write_bytes_at_sector(f, build_dir / "stage1.bin", 0)
        write_bytes_at_sector(f, build_dir / "stage2.bin", 1)

        write_cpfs_volume(
            f,
            start_lba=start_lba,
            total_blocks=total_blocks,
            directories=[
                "cpos/system/drivers",
                "cpos/system/fonts",
                "cpos/system/cursors",
                "users",
                "apps",
            ],
            files={
                "cpos/system/cposkrnl.bin": build_dir / "kernel.bin",
                "cpos/system/login.elf": user_build / "login.elf",
                "cpos/system/desktop.elf": user_build / "desktop.elf",
                "cpos/system/fonts/ui.ttf": assets_dir / "fonts/Inter-Regular.ttf",
                "cpos/system/cursors/arrow.bmp": assets_dir / "cursors/arrow.bmp",
                "apps/ComputiOS/Terminal/terminal.elf": user_build / "terminal.elf",
                "apps/ComputiOS/FileManager/fm.elf": user_build / "file_manager.elf",
                "apps/ComputiOS/About/about.elf": user_build / "about.elf",
                "apps/ComputiOS/Settings/settings.elf": user_build / "settings.elf",
                "cpos/system/drivers/ac97.elf": user_build / "ac97.elf",
            },
        )

    print(f"Created disk image: {img_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())