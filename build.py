#!/usr/bin/env python3
import argparse
import math
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import uuid
import zlib
from pathlib import Path

VERSION = "0.5.0"
ISO_CPFS_MB = 24

ROOT = Path(__file__).resolve().parent
BUILD_DIR = ROOT / "build"
OBJ_DIR = BUILD_DIR / "obj"
KDRV_BUILD = BUILD_DIR / "kdrv"
USER_BUILD = BUILD_DIR / "user"

BOOT_DIR = ROOT / "boot"
KERNEL_DIR = ROOT / "kernel"
KDRV_DIR = ROOT / "kdrivers"
SDK_DIR = ROOT / "sdk"
BASE_DIR = ROOT / "base"
ASSETS_DIR = ROOT / "assets"

BOOT_START_KDRVS = ["ahci", "xhci"]

BLOCK_SIZE = 4096
DISK_SIZE_BYTES = 32 * 1024 * 1024
START_LBA = 2048

UEFI_ESP_START_LBA = 2048
UEFI_ESP_SECTORS = 36 * 1024 * 1024 // 512 # 36 MiB FAT32 EFI System Partition
UEFI_CPFS_START_LBA = UEFI_ESP_START_LBA + UEFI_ESP_SECTORS # 75776
UEFI_CPFS_SECTORS = 32 * 1024 * 1024 // 512 # 32 MiB CPFS v2 volume
UEFI_DISK_SECTORS = UEFI_CPFS_START_LBA + UEFI_CPFS_SECTORS + 64 # + backup GPT room


def detect_llvm_bin() -> str:
    if platform.system() == "Darwin":
        try:
            res = subprocess.run(
                ["brew", "--prefix", "llvm"],
                capture_output=True,
                text=True,
                check=False,
            )
            if res.returncode == 0:
                prefix = Path(res.stdout.strip())
                if (prefix / "bin" / "clang++").exists():
                    return str(prefix / "bin") + "/"
        except OSError:
            pass
    return ""


def resolve_tool(env_var: str, default_name: str, llvm_bin: str = "") -> str:
    explicit = os.environ.get(env_var)
    if explicit:
        return explicit

    candidate = f"{llvm_bin}{default_name}" if llvm_bin else default_name
    found = shutil.which(candidate)
    if found:
        return found

    if platform.system() == "Windows" and not candidate.lower().endswith(".exe"):
        found_exe = shutil.which(f"{candidate}.exe")
        if found_exe:
            return found_exe

    return candidate


def find_ovmf_code(qemu_bin: str) -> Path:
    explicit = os.environ.get("OVMF_CODE")
    if explicit and Path(explicit).exists():
        return Path(explicit)

    candidates: list[Path] = []
    qemu_path = shutil.which(qemu_bin)
    if qemu_path:
        qdir = Path(qemu_path).resolve().parent
        candidates += [
            qdir / "share" / "edk2-x86_64-code.fd",
            qdir.parent / "share" / "qemu" / "edk2-x86_64-code.fd",
        ]
    candidates += [
        Path("C:/Program Files/qemu/share/edk2-x86_64-code.fd"),
        Path("/opt/homebrew/share/qemu/edk2-x86_64-code.fd"),
        Path("/usr/share/OVMF/OVMF_CODE.fd"),
        Path("/usr/share/edk2/x64/OVMF_CODE.fd"),
        Path("/usr/share/qemu/edk2-x86_64-code.fd"),
    ]
    for p in candidates:
        if p.exists():
            return p
    raise RuntimeError(
        "Could not locate OVMF firmware (edk2-x86_64-code.fd / OVMF_CODE.fd). "
        "Set the OVMF_CODE environment variable to its path."
    )


def run(cmd: list[str]) -> None:
    res = subprocess.run(cmd)
    if res.returncode != 0:
        raise RuntimeError(f"Command failed ({res.returncode}): {' '.join(cmd)}")


def parse_depfile(dep_path: Path) -> list[Path] | None:
    if not dep_path.exists():
        return None
    text = dep_path.read_text(encoding="utf-8", errors="replace")
    text = re.sub(r"\\\r?\n", " ", text)
    match = re.search(r":(?:\s|$)", text)
    if not match:
        return None
    deps_str = text[match.end():]
    tokens = re.findall(r"(?:\\.|[^\s])+", deps_str)
    return [
        Path(tok.replace("\\ ", " ").replace("\\#", "#").replace("$$", "$"))
        for tok in tokens
    ]


def needs_rebuild(
    src: Path,
    dst: Path,
    extra_deps: list[Path] | None = None,
    depfile: Path | None = None,
) -> bool:
    if not dst.exists():
        return True
    dst_mtime = dst.stat().st_mtime
    if src.stat().st_mtime > dst_mtime:
        return True
    for dep in extra_deps or []:
        if dep.exists() and dep.stat().st_mtime > dst_mtime:
            return True
    if depfile is not None:
        deps = parse_depfile(depfile)
        if deps is None:
            return True
        for dep in deps:
            if not dep.exists() or dep.stat().st_mtime > dst_mtime:
                return True
    return False


def compile_cxx(clangxx: str, flags: list[str], src: Path, obj: Path) -> None:
    dep = obj.with_suffix(obj.suffix + ".d")
    if needs_rebuild(src, obj, depfile=dep):
        run([
            clangxx, *flags,
            "-MMD", "-MF", str(dep),
            "-c", str(src), "-o", str(obj),
        ])


def write_bmp32(path: Path, width: int, height: int, pixels_rgb: list[tuple[int, int, int]]) -> None:
    row_bytes = width * 4
    img_size = row_bytes * height
    file_size = 54 + img_size
    hdr = bytearray(54)
    hdr[0:2] = b"BM"
    struct.pack_into("<IHHI", hdr, 2, file_size, 0, 0, 54)
    struct.pack_into("<IiiHHIIIIII", hdr, 14, 40, width, -height, 1, 32, 0, img_size, 2835, 2835, 0, 0)
    data = bytearray(img_size)
    for idx, (r, g, b) in enumerate(pixels_rgb):
        off = idx * 4
        data[off] = b & 0xFF
        data[off + 1] = g & 0xFF
        data[off + 2] = r & 0xFF
        data[off + 3] = 0xFF
    path.write_bytes(bytes(hdr) + bytes(data))


def read_bmp_rgba(path: Path) -> tuple[int, int, list[tuple[int, int, int, int]]] | None:
    if not path.exists():
        return None
    raw = path.read_bytes()
    if len(raw) < 54 or raw[0:2] != b"BM":
        return None
    data_off = struct.unpack_from("<I", raw, 10)[0]
    dib_size = struct.unpack_from("<I", raw, 14)[0]
    w, raw_h = struct.unpack_from("<ii", raw, 18)
    bpp = struct.unpack_from("<H", raw, 28)[0]
    comp = struct.unpack_from("<I", raw, 30)[0]
    top_down = raw_h < 0
    h = -raw_h if top_down else raw_h
    if w <= 0 or h <= 0 or bpp not in (24, 32) or comp not in (0, 3, 6):
        return None

    r_mask, g_mask, b_mask, a_mask = 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000
    if bpp == 32 and comp in (3, 6) and len(raw) >= 66:
        r_mask, g_mask, b_mask = struct.unpack_from("<III", raw, 54)
        if (dib_size >= 56 or comp == 6) and len(raw) >= 70:
            am = struct.unpack_from("<I", raw, 66)[0]
            if am:
                a_mask = am

    def shift_of(m: int) -> int:
        s = 0
        while m and (m & 1) == 0:
            m >>= 1
            s += 1
        return s

    r_sh, g_sh, b_sh, a_sh = shift_of(r_mask), shift_of(g_mask), shift_of(b_mask), shift_of(a_mask)
    stride = ((w * (bpp // 8)) + 3) & ~3
    if data_off + stride * h > len(raw):
        return None

    out: list[tuple[int, int, int, int]] = [(0, 0, 0, 255)] * (w * h)
    has_alpha = False
    for y in range(h):
        src_y = y if top_down else (h - 1 - y)
        row_off = data_off + src_y * stride
        for x in range(w):
            if bpp == 32:
                px = struct.unpack_from("<I", raw, row_off + x * 4)[0]
                r = (px & r_mask) >> r_sh
                g = (px & g_mask) >> g_sh
                b = (px & b_mask) >> b_sh
                a = ((px & a_mask) >> a_sh) if a_mask else 255
                if a:
                    has_alpha = True
                out[y * w + x] = (r, g, b, a)
            else:
                b, g, r = raw[row_off + x * 3 : row_off + x * 3 + 3]
                out[y * w + x] = (r, g, b, 255)
    if bpp == 32 and not has_alpha:
        out = [(r, g, b, 255) for (r, g, b, _) in out]
    return (w, h, out)


def render_orb_tile_from_logo(logo_path: Path, size: int = 80) -> list[tuple[int, int, int]] | None:
    parsed = read_bmp_rgba(logo_path)
    if parsed is None:
        return None
    sw, sh, spx = parsed
    has_alpha = any(spx[i][3] < 128 for i in (0, sw - 1, (sh - 1) * sw, sh * sw - 1))

    # Build a clean deep-navy tile background with the real ComputiOS logo centered at ~78% width
    pad = int(size * 0.11)
    dw = size - pad * 2
    out: list[tuple[int, int, int]] = []
    for y in range(size):
        ny = y / (size - 1)
        for x in range(size):
            nx = x / (size - 1)
            t = min(1.0, (nx + ny) * 0.5)
            br = int(16 + (8 - 16) * t)
            bg = int(32 + (15 - 32) * t)
            bb = int(68 + (32 - 68) * t)

            lx = x - pad
            ly = y - pad
            if 0 <= lx < dw and 0 <= ly < dw:
                sx0 = int(lx * sw / dw)
                sx1 = max(sx0 + 1, int((lx + 1) * sw / dw))
                sy0 = int(ly * sh / dw)
                sy1 = max(sy0 + 1, int((ly + 1) * sh / dw))
                ar = ag = ab = aa = cnt = 0
                for sy in range(sy0, min(sh, sy1)):
                    row = sy * sw
                    for sx in range(sx0, min(sw, sx1)):
                        r, g, b, a = spx[row + sx]
                        if not has_alpha and r < 10 and g < 10 and b < 10:
                            a = 0
                        ar += r * a
                        ag += g * a
                        ab += b * a
                        aa += a
                        cnt += 1
                if cnt > 0 and aa > 0:
                    avg_a = (aa / cnt) / 255.0
                    sr = ar / aa
                    sg = ag / aa
                    sb = ab / aa
                    br = int(sr * avg_a + br * (1.0 - avg_a))
                    bg = int(sg * avg_a + bg * (1.0 - avg_a))
                    bb = int(sb * avg_a + bb * (1.0 - avg_a))
            out.append((br, bg, bb))
    return out


def ensure_default_profile_images(out_dir: Path) -> list[Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    names = ["orb.bmp", "lake.bmp", "aurora.bmp", "botanical.bmp", "cat.bmp", "compass.bmp"]
    result: list[Path] = []
    W = H = 80
    logo_256 = ASSETS_DIR / "icons" / "cpos-256.bmp"

    def lerp(a: float, b: float, t: float) -> int:
        t = 0.0 if t < 0.0 else (1.0 if t > 1.0 else t)
        return int(a + (b - a) * t)

    for name in names:
        custom = ASSETS_DIR / "profile_img" / name
        if custom.exists():
            result.append(custom)
            continue
        dst = out_dir / name

        # For orb.bmp, always prefer the real cpos-256.bmp asset and refresh if newer
        if name == "orb.bmp" and logo_256.exists():
            need_orb = (not dst.exists()) or (logo_256.stat().st_mtime > dst.stat().st_mtime) or (
                Path(__file__).stat().st_mtime > dst.stat().st_mtime
            )
            if need_orb:
                real_px = render_orb_tile_from_logo(logo_256, W)
                if real_px is not None:
                    write_bmp32(dst, W, H, real_px)
                    result.append(dst)
                    continue
            else:
                result.append(dst)
                continue

        if dst.exists():
            result.append(dst)
            continue

        px: list[tuple[int, int, int]] = []
        for y in range(H):
            ny = y / (H - 1)
            for x in range(W):
                nx = x / (W - 1)
                dx = nx - 0.5
                dy = ny - 0.5
                d = math.hypot(dx, dy)
                if name == "orb.bmp":
                    t = min(1.0, math.hypot(nx - 0.35, ny - 0.25) * 1.2)
                    r, g, b = lerp(56, 11, t), lerp(189, 31, t), lerp(248, 75, t)
                    gd = math.hypot(nx - 0.5, ny - 0.88)
                    if gd < 0.45:
                        k = (1.0 - gd / 0.45) ** 2
                        r, g, b = lerp(r, 103, k), lerp(g, 232, k), lerp(b, 249, k)
                    if 0.19 <= d <= 0.34 and not (dx > 0.05 and abs(dy) < dx * 0.78):
                        r, g, b = 255, 255, 255
                elif name == "lake.bmp":
                    if ny < 0.56:
                        t = ny / 0.56
                        r, g, b = lerp(51, 244, t), lerp(65, 186, t), lerp(85, 106, t)
                        sd = math.hypot(nx - 0.68, ny - 0.44)
                        if sd < 0.14:
                            r, g, b = 254, 243, 199
                    else:
                        t = (ny - 0.56) / 0.44
                        r, g, b = lerp(71, 15, t), lerp(85, 23, t), lerp(105, 42, t)
                        if abs(nx - 0.68) < 0.12 and (y % 4) == 0:
                            r, g, b = lerp(r, 253, 0.6), lerp(g, 230, 0.6), lerp(b, 138, 0.6)
                elif name == "aurora.bmp":
                    r, g, b = lerp(4, 15, ny), lerp(9, 41, ny), lerp(20, 74, ny)
                    band = abs(ny - (0.36 + 0.1 * math.sin(nx * 5.0)))
                    if band < 0.18:
                        k = 1.0 - band / 0.18
                        r, g, b = lerp(r, 45, k), lerp(g, 212, k), lerp(b, 191, k)
                    peak = 0.68 - 0.24 * abs(math.sin(nx * 4.2))
                    if ny > peak:
                        r, g, b = 6, 12, 24
                elif name == "botanical.bmp":
                    t = (nx + ny) * 0.5
                    r, g, b = lerp(6, 2, t), lerp(110, 44, t), lerp(88, 34, t)
                    if (nx + ny > 0.65) and (nx + ny < 1.38) and abs(nx - ny) < 0.35:
                        r, g, b = lerp(110, 5, ny), lerp(231, 150, ny), lerp(183, 105, ny)
                    if abs((nx + ny) - 1.0) < 0.025 and 0.22 < nx < 0.78:
                        r, g, b = 209, 250, 229
                elif name == "cat.bmp":
                    t = (nx + ny) * 0.5
                    r, g, b = lerp(245, 124, t), lerp(158, 45, t), lerp(11, 18, t)
                    head = math.hypot(nx - 0.5, ny - 0.6) < 0.27
                    ear_l = (0.26 < nx < 0.44) and (0.24 < ny < 0.52) and (ny > 0.24 + abs(nx - 0.32) * 1.4)
                    ear_r = (0.56 < nx < 0.74) and (0.24 < ny < 0.52) and (ny > 0.24 + abs(nx - 0.68) * 1.4)
                    if head or ear_l or ear_r:
                        r, g, b = 30, 27, 46
                    if math.hypot(nx - 0.40, ny - 0.58) < 0.045 or math.hypot(nx - 0.60, ny - 0.58) < 0.045:
                        r, g, b = 253, 224, 71
                else:
                    t = (nx + ny) * 0.5
                    r, g, b = lerp(49, 30, t), lerp(46, 27, t), lerp(129, 75, t)
                    if 0.27 < d < 0.31:
                        r, g, b = 199, 210, 254
                    if abs(dx) < (0.26 - abs(dy)) * 0.36 and abs(dy) < 0.26:
                        r, g, b = (56, 189, 248) if dy < 0 else (224, 231, 255)
                px.append((r, g, b))
        write_bmp32(dst, W, H, px)
        result.append(dst)
    return result


def wrap_cpos_drv(name: str, elf_path: Path, out_drv: Path, flags: int = 0) -> None:
    payload = elf_path.read_bytes()
    crc = zlib.crc32(payload) & 0xFFFFFFFF
    name_bytes = name.encode("ascii")[:31]
    hdr = bytearray(64)
    struct.pack_into("<8sIIII", hdr, 0, b"CPDRV001", 1, flags, len(payload), crc)
    hdr[24 : 24 + len(name_bytes)] = name_bytes
    out_drv.write_bytes(bytes(hdr) + payload)


def build_bootdrv_pack(drv_paths: dict[str, Path], boot_names: list[str], out_pack: Path) -> None:
    missing = [n for n in boot_names if n not in drv_paths]
    if missing:
        raise RuntimeError(
            f"Boot-start kernel drivers missing from kdrivers/*/main.cpp: {missing} "
            f"(discovered: {sorted(drv_paths.keys())})"
        )
    selected = [(n, drv_paths[n].read_bytes()) for n in boot_names]
    hdr_size = 16 + len(selected) * 40
    offset = hdr_size
    buf = bytearray(hdr_size)
    struct.pack_into("<IIII", buf, 0, 0x50445043, 1, len(selected), 0)
    for idx, (name, data) in enumerate(selected):
        off = 16 + idx * 40
        nb = name.encode("ascii")[:31]
        buf[off : off + len(nb)] = nb
        struct.pack_into("<II", buf, off + 32, offset, len(data))
        offset += len(data)
    for _, data in selected:
        buf.extend(data)
    out_pack.write_bytes(bytes(buf))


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
    bitmap_start = journal_start + journal_blocks
    bitmap_blocks = math.ceil(total_blocks / 32768.0)
    inode_start = bitmap_start + bitmap_blocks
    inode_blocks = 256
    data_start = inode_start + inode_blocks

    bitmap_buf = bytearray(bitmap_blocks * BLOCK_SIZE)
    inode_buf = bytearray(inode_blocks * BLOCK_SIZE)

    next_inode_id = 2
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

    for b in range(data_start):
        set_block_used(b)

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

    for d in directories:
        ensure_dir(d)

    for dest_path, src_path in files.items():
        if not src_path.exists():
            continue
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
            if start_blk + blocks_used > total_blocks:
                raise RuntimeError(
                    f"CPFS volume overflow writing '{dest_path}' "
                    f"(needed block {start_blk + blocks_used}, total_blocks={total_blocks})"
                )

            f.seek(vol_byte_offset + start_blk * BLOCK_SIZE)
            f.write(file_bytes)

            for i in range(blocks_used):
                set_block_used(start_blk + i)
            next_data_block += blocks_used

        write_inode_record(file_id, 1, len(file_bytes), parent["id"], start_blk, blocks_used)
        parent["entries"].append({"id": file_id, "type": 1, "name": file_name})

    for d in dirs.values():
        start_blk = 0
        blocks_used = 0
        size_bytes = 0

        if d["entries"]:
            start_blk = next_data_block
            blocks_used = math.ceil(len(d["entries"]) / 16.0)
            if start_blk + blocks_used > total_blocks:
                raise RuntimeError("CPFS volume overflow writing directory entries")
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

    f.seek(vol_byte_offset + bitmap_start * BLOCK_SIZE)
    f.write(bitmap_buf)

    f.seek(vol_byte_offset + inode_start * BLOCK_SIZE)
    f.write(inode_buf)

    sb = bytearray(BLOCK_SIZE)
    inode_count = next_inode_id - 1
    struct.pack_into(
        "<8sIIQQQQQQQQIIQI",
        sb,
        0,
        b"CPFS0002",
        2,
        BLOCK_SIZE,
        total_blocks,
        journal_start,
        journal_blocks,
        0,
        bitmap_start,
        bitmap_blocks,
        inode_start,
        inode_blocks,
        inode_count,
        1,
        data_start,
        0,
    )

    f.seek(vol_byte_offset)
    f.write(sb)


def write_fat32_esp(
    f,
    part_lba: int,
    part_sectors: int,
    bootx64_efi: Path,
    kernel_bin: Path,
    bootdrv_pak: Path,
    cpfs_img: Path | None = None,
) -> int:
    sector_size = 512
    spc = 1
    reserved = 32
    num_fats = 2
    fat_size = math.ceil((part_sectors - reserved + 2) / 130.0)

    efi_bytes = bootx64_efi.read_bytes()
    krnl_bytes = kernel_bin.read_bytes()
    pak_bytes = bootdrv_pak.read_bytes()
    cpfs_bytes = cpfs_img.read_bytes() if cpfs_img is not None else b""

    efi_clus_cnt = max(1, math.ceil(len(efi_bytes) / sector_size))
    krnl_clus_cnt = max(1, math.ceil(len(krnl_bytes) / sector_size))
    pak_clus_cnt = max(1, math.ceil(len(pak_bytes) / sector_size))
    cpfs_clus_cnt = math.ceil(len(cpfs_bytes) / sector_size) if cpfs_bytes else 0

    efi_start_clus = 6
    krnl_start_clus = efi_start_clus + efi_clus_cnt
    pak_start_clus = krnl_start_clus + krnl_clus_cnt
    cpfs_start_clus = pak_start_clus + pak_clus_cnt
    next_free = cpfs_start_clus + cpfs_clus_cnt

    if cpfs_clus_cnt > 0:
        cpfs_rel_sec = reserved + num_fats * fat_size + (cpfs_start_clus - 2) * spc
        rem = cpfs_rel_sec % 8
        if rem != 0:
            reserved += (8 - rem)

    data_start = reserved + num_fats * fat_size
    total_clusters = (part_sectors - data_start) // spc
    if total_clusters < 65525:
        raise RuntimeError(f"ESP too small for FAT32 ({total_clusters} clusters < 65525)")
    if next_free - 2 > total_clusters:
        raise RuntimeError("ESP overflow packing boot files")
    free_clusters = total_clusters - (next_free - 2)

    boot = bytearray(sector_size)
    boot[0:3] = b"\xEB\x58\x90"
    boot[3:11] = b"CPOSUEFI"
    struct.pack_into(
        "<HBHBHHBHHHII",
        boot,
        11,
        sector_size,
        spc,
        reserved,
        num_fats,
        0,
        0,
        0xF8,
        0,
        63,
        255,
        part_lba,
        part_sectors,
    )
    struct.pack_into("<IHHIHH", boot, 36, fat_size, 0, 0, 2, 1, 6)
    struct.pack_into("<BBBI11s8s", boot, 64, 0x80, 0, 0x29, 0x20261224, b"CPOS_ESP   ", b"FAT32   ")
    boot[510:512] = b"\x55\xAA"

    fsinfo = bytearray(sector_size)
    struct.pack_into("<I", fsinfo, 0, 0x41615252)
    struct.pack_into("<III", fsinfo, 484, 0x61417272, free_clusters, next_free)
    struct.pack_into("<I", fsinfo, 508, 0xAA550000)

    fat = bytearray(fat_size * sector_size)
    struct.pack_into(
        "<IIIIII",
        fat,
        0,
        0x0FFFFFF8,
        0x0FFFFFFF,
        0x0FFFFFFF,
        0x0FFFFFFF,
        0x0FFFFFFF,
        0x0FFFFFFF,
    )

    def write_chain(start_c: int, count: int) -> None:
        for i in range(count):
            c = start_c + i
            nxt = (c + 1) if (i + 1 < count) else 0x0FFFFFFF
            struct.pack_into("<I", fat, c * 4, nxt)

    write_chain(efi_start_clus, efi_clus_cnt)
    write_chain(krnl_start_clus, krnl_clus_cnt)
    write_chain(pak_start_clus, pak_clus_cnt)
    if cpfs_clus_cnt > 0:
        write_chain(cpfs_start_clus, cpfs_clus_cnt)

    def make_ent(name11: bytes, attr: int, clus: int, size: int) -> bytes:
        e = bytearray(32)
        e[0:11] = name11
        e[11] = attr
        struct.pack_into("<H", e, 20, (clus >> 16) & 0xFFFF)
        struct.pack_into("<H", e, 26, clus & 0xFFFF)
        struct.pack_into("<I", e, 28, size)
        return bytes(e)

    root_dir = bytearray(sector_size)
    root_dir[0:32] = make_ent(b"CPOS_ESP   ", 0x08, 0, 0)
    root_dir[32:64] = make_ent(b"EFI        ", 0x10, 3, 0)

    efi_dir = bytearray(sector_size)
    efi_dir[0:32] = make_ent(b".          ", 0x10, 3, 0)
    efi_dir[32:64] = make_ent(b"..         ", 0x10, 0, 0)
    efi_dir[64:96] = make_ent(b"BOOT       ", 0x10, 4, 0)
    efi_dir[96:128] = make_ent(b"CPOS       ", 0x10, 5, 0)

    boot_dir = bytearray(sector_size)
    boot_dir[0:32] = make_ent(b".          ", 0x10, 4, 0)
    boot_dir[32:64] = make_ent(b"..         ", 0x10, 3, 0)
    boot_dir[64:96] = make_ent(b"BOOTX64 EFI", 0x20, efi_start_clus, len(efi_bytes))

    cpos_dir = bytearray(sector_size)
    cpos_dir[0:32] = make_ent(b".          ", 0x10, 5, 0)
    cpos_dir[32:64] = make_ent(b"..         ", 0x10, 3, 0)
    cpos_dir[64:96] = make_ent(b"CPOSKRNLBIN", 0x20, krnl_start_clus, len(krnl_bytes))
    cpos_dir[96:128] = make_ent(b"BOOTDRV PAK", 0x20, pak_start_clus, len(pak_bytes))
    if cpfs_clus_cnt > 0:
        cpos_dir[128:160] = make_ent(b"CPFS    IMG", 0x20, cpfs_start_clus, len(cpfs_bytes))

    part_off = part_lba * sector_size
    f.seek(part_off + 0 * sector_size)
    f.write(boot)
    f.seek(part_off + 1 * sector_size)
    f.write(fsinfo)
    f.seek(part_off + 6 * sector_size)
    f.write(boot)
    f.seek(part_off + 7 * sector_size)
    f.write(fsinfo)
    for i in range(num_fats):
        f.seek(part_off + (reserved + i * fat_size) * sector_size)
        f.write(fat)

    def write_cluster(clus: int, data: bytes) -> None:
        f.seek(part_off + (data_start + (clus - 2) * spc) * sector_size)
        f.write(data)

    write_cluster(2, root_dir)
    write_cluster(3, efi_dir)
    write_cluster(4, boot_dir)
    write_cluster(5, cpos_dir)
    write_cluster(efi_start_clus, efi_bytes)
    write_cluster(krnl_start_clus, krnl_bytes)
    write_cluster(pak_start_clus, pak_bytes)
    if cpfs_clus_cnt > 0:
        write_cluster(cpfs_start_clus, cpfs_bytes)
        return (data_start + (cpfs_start_clus - 2) * spc) * sector_size
    return 0


def write_gpt(f, total_sectors: int) -> None:
    mbr = bytearray(512)
    struct.pack_into(
        "<BBBBBBBBII",
        mbr,
        446,
        0x00,
        0x00, 0x02, 0x00,
        0xEE,
        0xFF, 0xFF, 0xFF,
        1,
        min(total_sectors - 1, 0xFFFFFFFF),
    )
    mbr[510:512] = b"\x55\xAA"
    f.seek(0)
    f.write(mbr)

    entries = bytearray(128 * 128)
    esp_type = uuid.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B").bytes_le
    cpfs_type = uuid.UUID("43504653-3032-4F53-8000-434F4D505554").bytes_le

    def pack_part(idx: int, type_guid: bytes, first_lba: int, last_lba: int, name: str) -> None:
        off = idx * 128
        entries[off : off + 16] = type_guid
        entries[off + 16 : off + 32] = uuid.uuid4().bytes_le
        struct.pack_into("<QQQ", entries, off + 32, first_lba, last_lba, 0)
        utf16 = name.encode("utf-16-le")[:72]
        entries[off + 56 : off + 56 + len(utf16)] = utf16

    pack_part(0, esp_type, UEFI_ESP_START_LBA, UEFI_ESP_START_LBA + UEFI_ESP_SECTORS - 1, "EFI System")
    pack_part(1, cpfs_type, UEFI_CPFS_START_LBA, UEFI_CPFS_START_LBA + UEFI_CPFS_SECTORS - 1, "ComputiOS")

    ent_crc = zlib.crc32(entries) & 0xFFFFFFFF
    disk_guid = uuid.uuid4().bytes_le
    first_usable = 34
    last_usable = total_sectors - 34

    def make_hdr(cur_lba: int, bak_lba: int, ent_lba: int) -> bytes:
        hdr = bytearray(512)
        struct.pack_into(
            "<8sIIIIQQQQ16sQIII",
            hdr,
            0,
            b"EFI PART",
            0x00010000,
            92,
            0,
            0,
            cur_lba,
            bak_lba,
            first_usable,
            last_usable,
            disk_guid,
            ent_lba,
            128,
            128,
            ent_crc,
        )
        crc = zlib.crc32(hdr[:92]) & 0xFFFFFFFF
        struct.pack_into("<I", hdr, 16, crc)
        return bytes(hdr)

    f.seek(1 * 512)
    f.write(make_hdr(1, total_sectors - 1, 2))
    f.seek(2 * 512)
    f.write(entries)
    f.seek((total_sectors - 33) * 512)
    f.write(entries)
    f.seek((total_sectors - 1) * 512)
    f.write(make_hdr(total_sectors - 1, 1, total_sectors - 33))


def patch_stage2_cfg(stage2_bytes: bytes, cpfs_start_lba: int, cpfs_sectors: int) -> bytes:
    buf = bytearray(stage2_bytes)
    idx = buf.find(b"CCFG")
    if idx < 0:
        raise RuntimeError("Could not find CCFG header inside stage2.bin")
    struct.pack_into("<QQ", buf, idx + 4, cpfs_start_lba, cpfs_sectors)
    return bytes(buf)


def build_hybrid_iso(
    iso_path: Path,
    stage1_bin: Path,
    stage1_cd_bin: Path,
    stage2_bin: Path,
    bootx64_efi: Path,
    kernel_bin: Path,
    bootdrv_pak: Path,
    cpfs_dirs: list[str],
    cpfs_files: dict[str, Path],
) -> None:
    ISO_SEC = 2048
    CDBOOT_LBA = 23
    STAGE2_LBA = 24
    ESP_ISO_LBA = 40

    cpfs_img = BUILD_DIR / "CPFS.IMG"
    cpfs_bytes_total = ISO_CPFS_MB * 1024 * 1024
    cpfs_blocks = cpfs_bytes_total // BLOCK_SIZE
    with open(cpfs_img, "wb+") as f:
        f.truncate(cpfs_bytes_total)
        write_cpfs_volume(f, 0, cpfs_blocks, cpfs_dirs, cpfs_files)

    esp_img = BUILD_DIR / "efiboot.img"
    esp_mb = max(36, ISO_CPFS_MB + 12)
    esp_sectors_512 = (esp_mb * 1024 * 1024) // 512
    esp_bytes_total = esp_sectors_512 * 512
    esp_iso_sectors = esp_bytes_total // ISO_SEC
    esp_lba_512 = ESP_ISO_LBA * 4

    with open(esp_img, "wb+") as f:
        f.truncate(esp_bytes_total)
        cpfs_in_esp_off = write_fat32_esp(f, 0, esp_sectors_512, bootx64_efi, kernel_bin, bootdrv_pak, cpfs_img)

    cpfs_iso_lba_512 = esp_lba_512 + (cpfs_in_esp_off // 512)
    cpfs_sectors_512 = cpfs_bytes_total // 512

    stage2_raw = patch_stage2_cfg(stage2_bin.read_bytes(), cpfs_iso_lba_512, cpfs_sectors_512)
    if len(stage2_raw) > 60 * 512:
        raise RuntimeError(f"stage2.bin too large for ISO System Area ({len(stage2_raw)} bytes > 30720)")

    total_iso_sectors = ESP_ISO_LBA + esp_iso_sectors

    def both16(v: int) -> bytes:
        return struct.pack("<H", v) + struct.pack(">H", v)

    def both32(v: int) -> bytes:
        return struct.pack("<I", v) + struct.pack(">I", v)

    def dir_rec(ident: bytes, lba: int, length: int, flags: int) -> bytes:
        rec_len = 33 + len(ident)
        if rec_len % 2 != 0:
            rec_len += 1
        rec = bytearray(rec_len)
        rec[0] = rec_len
        rec[2:10] = both32(lba)
        rec[10:18] = both32(length)
        rec[18:25] = bytes([126, 12, 24, 0, 0, 0, 0])
        rec[25] = flags
        rec[28:32] = both16(1)
        rec[32] = len(ident)
        rec[33 : 33 + len(ident)] = ident
        return bytes(rec)

    root_rec = dir_rec(b"\x00", 21, ISO_SEC, 0x02)
    root_dir = bytearray(ISO_SEC)
    pos = 0
    for rec in [
        dir_rec(b"\x00", 21, ISO_SEC, 0x02),
        dir_rec(b"\x01", 21, ISO_SEC, 0x02),
        dir_rec(b"EFIBOOT.IMG;1", ESP_ISO_LBA, esp_bytes_total, 0x00),
    ]:
        root_dir[pos : pos + len(rec)] = rec
        pos += len(rec)

    l_path = bytearray(ISO_SEC)
    struct.pack_into("<BBIH", l_path, 0, 1, 0, 21, 1)
    m_path = bytearray(ISO_SEC)
    struct.pack_into(">BBIH", m_path, 0, 1, 0, 21, 1)

    pvd = bytearray(ISO_SEC)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[8:40] = b"COMPUTIOS".ljust(32, b" ")
    pvd[40:72] = b"COMPUTIOS".ljust(32, b" ")
    pvd[80:88] = both32(total_iso_sectors)
    pvd[120:124] = both16(1)
    pvd[124:128] = both16(1)
    pvd[128:132] = both16(ISO_SEC)
    pvd[132:140] = both32(10)
    struct.pack_into("<I", pvd, 140, 19)
    struct.pack_into(">I", pvd, 148, 20)
    pvd[156:190] = root_rec
    pvd[190:813] = b" " * (813 - 190)
    pvd[574:702] = b"COMPUTIOS BUILD SYSTEM".ljust(128, b" ")
    ts = b"2026122400000000\x00"
    pvd[813:830] = ts
    pvd[830:847] = ts
    pvd[847:864] = b"0000000000000000\x00"
    pvd[864:881] = b"0000000000000000\x00"
    pvd[881] = 1

    brvd = bytearray(ISO_SEC)
    brvd[0] = 0
    brvd[1:6] = b"CD001"
    brvd[6] = 1
    brvd[7:30] = b"EL TORITO SPECIFICATION"
    struct.pack_into("<I", brvd, 71, 22)

    term = bytearray(ISO_SEC)
    term[0] = 0xFF
    term[1:6] = b"CD001"
    term[6] = 1

    cat = bytearray(ISO_SEC)
    val = bytearray(32)
    val[0] = 0x01
    val[1] = 0x00
    val[4:13] = b"ComputiOS"
    val[30] = 0x55
    val[31] = 0xAA
    s = sum(struct.unpack("<16H", val))
    struct.pack_into("<H", val, 28, (-s) & 0xFFFF)
    cat[0:32] = val

    efi_et_sectors = esp_sectors_512 if esp_sectors_512 <= 0xFFFF else 0
    struct.pack_into("<BBHBBHI", cat, 32, 0x88, 0x00, 0x0000, 0x00, 0x00, 4, CDBOOT_LBA)
    struct.pack_into("<BBH", cat, 64, 0x91, 0xEF, 1)
    cat[68:72] = b"UEFI"
    struct.pack_into("<BBHBBHI", cat, 96, 0x88, 0x00, 0x0000, 0x00, 0x00, efi_et_sectors, ESP_ISO_LBA)

    mbr = bytearray(stage1_bin.read_bytes())
    struct.pack_into(
        "<BBBBBBBBII",
        mbr,
        446,
        0x80,
        0xFE, 0xFF, 0xFF,
        0xEF,
        0xFE, 0xFF, 0xFF,
        esp_lba_512,
        esp_sectors_512,
    )
    mbr[510:512] = b"\x55\xAA"

    with open(iso_path, "wb+") as f:
        f.truncate(total_iso_sectors * ISO_SEC)
        f.seek(0)
        f.write(mbr)
        f.seek(512)
        f.write(stage2_raw)
        f.seek(16 * ISO_SEC)
        f.write(pvd)
        f.seek(17 * ISO_SEC)
        f.write(brvd)
        f.seek(18 * ISO_SEC)
        f.write(term)
        f.seek(19 * ISO_SEC)
        f.write(l_path)
        f.seek(20 * ISO_SEC)
        f.write(m_path)
        f.seek(21 * ISO_SEC)
        f.write(root_dir)
        f.seek(22 * ISO_SEC)
        f.write(cat)
        f.seek(CDBOOT_LBA * ISO_SEC)
        f.write(stage1_cd_bin.read_bytes())
        f.seek(STAGE2_LBA * ISO_SEC)
        f.write(stage2_raw)
        f.seek(ESP_ISO_LBA * ISO_SEC)
        f.write(esp_img.read_bytes())

    print(f"Built Hybrid BIOS+UEFI ISO: {iso_path} ({(total_iso_sectors * ISO_SEC) // (1024 * 1024)} MiB)")


def build_vhd_footer(disk_bytes: int) -> bytes:
    total_sectors = disk_bytes // 512
    if total_sectors > 65535 * 16 * 255:
        total_sectors = 65535 * 16 * 255
    if total_sectors >= 65535 * 16 * 63:
        spt = 255
        heads = 16
        cyl_times_heads = total_sectors // spt
    else:
        spt = 17
        cyl_times_heads = total_sectors // spt
        heads = (cyl_times_heads + 1023) // 1024
        if heads < 4:
            heads = 4
        if cyl_times_heads >= heads * 1024 or heads > 16:
            spt = 31
            heads = 16
            cyl_times_heads = total_sectors // spt
        if cyl_times_heads >= heads * 1024:
            spt = 63
            heads = 16
            cyl_times_heads = total_sectors // spt
    cylinders = cyl_times_heads // heads

    footer = bytearray(512)
    struct.pack_into(
        ">8sIIQI4sI4sQQHBBII16sB",
        footer,
        0,
        b"conectix",
        0x00000002,
        0x00010000,
        0xFFFFFFFFFFFFFFFF,
        850000000,
        b"cpos",
        0x00010000,
        b"Wi2k",
        disk_bytes,
        disk_bytes,
        cylinders,
        heads,
        spt,
        2,
        0,
        uuid.uuid4().bytes,
        0,
    )

    checksum = (~sum(footer)) & 0xFFFFFFFF
    struct.pack_into(">I", footer, 64, checksum)
    return bytes(footer)


def create_fat32_image(img_path: Path, size_mb: int = 36) -> None:
    sector_size = 512
    spc = 1
    part_lba = 2048
    reserved_sectors = 32
    num_fats = 2
    part_sectors = (size_mb * 1024 * 1024) // sector_size
    total_disk_sectors = part_lba + part_sectors

    fat_size = math.ceil((part_sectors - reserved_sectors + 2) / 130.0)
    data_start = reserved_sectors + num_fats * fat_size
    total_clusters = (part_sectors - data_start) // spc

    welcome_bytes = b"Welcome to ComputiOS FAT32 (2:/).\nTry creating, editing, and deleting files here!\n"
    welcome_clusters = max(1, math.ceil(len(welcome_bytes) / (spc * sector_size)))
    free_clusters = total_clusters - 1 - welcome_clusters
    next_free = 3 + welcome_clusters

    mbr = bytearray(sector_size)
    struct.pack_into("<I", mbr, 440, 0x43504F53)
    struct.pack_into(
        "<BBBBBBBBII",
        mbr,
        446,
        0x00,
        0xFE, 0xFF, 0xFF,
        0x0C,
        0xFE, 0xFF, 0xFF,
        part_lba,
        part_sectors,
    )
    mbr[510] = 0x55
    mbr[511] = 0xAA

    boot = bytearray(sector_size)
    boot[0:3] = b"\xEB\x58\x90"
    boot[3:11] = b"CPOSFAT "
    struct.pack_into(
        "<HBHBHHBHHHII",
        boot,
        11,
        sector_size,
        spc,
        reserved_sectors,
        num_fats,
        0,
        0,
        0xF8,
        0,
        63,
        255,
        part_lba,
        part_sectors,
    )
    struct.pack_into("<IHHIHH", boot, 36, fat_size, 0, 0, 2, 1, 6)
    struct.pack_into("<BBBI11s8s", boot, 64, 0x80, 0, 0x29, 0x20261215, b"CPOSDATA   ", b"FAT32   ")
    boot[510] = 0x55
    boot[511] = 0xAA

    fsinfo = bytearray(sector_size)
    struct.pack_into("<I", fsinfo, 0, 0x41615252)
    struct.pack_into("<III", fsinfo, 484, 0x61417272, free_clusters, next_free)
    struct.pack_into("<I", fsinfo, 508, 0xAA550000)

    fat = bytearray(fat_size * sector_size)
    struct.pack_into("<III", fat, 0, 0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF)
    for i in range(welcome_clusters):
        clus = 3 + i
        nxt = (clus + 1) if (i + 1 < welcome_clusters) else 0x0FFFFFFF
        struct.pack_into("<I", fat, clus * 4, nxt)

    root_dir = bytearray(spc * sector_size)
    root_dir[0:11] = b"CPOSDATA   "
    root_dir[11] = 0x08

    sfn = b"WELCOME TXT"
    chksum = 0
    for b in sfn:
        chksum = (((chksum & 1) << 7) + (chksum >> 1) + b) & 0xFF

    lfn_name = "Welcome.txt"
    chars = [ord(c) for c in lfn_name] + [0x0000]
    while len(chars) < 13:
        chars.append(0xFFFF)
    lfn = bytearray(32)
    lfn[0] = 0x41
    struct.pack_into("<5H", lfn, 1, *chars[0:5])
    lfn[11] = 0x0F
    lfn[13] = chksum
    struct.pack_into("<6H", lfn, 14, *chars[5:11])
    struct.pack_into("<2H", lfn, 28, *chars[11:13])
    root_dir[32:64] = lfn

    ent = bytearray(32)
    ent[0:11] = sfn
    ent[11] = 0x20
    struct.pack_into("<H", ent, 20, 0)
    struct.pack_into("<H", ent, 26, 3)
    struct.pack_into("<I", ent, 28, len(welcome_bytes))
    root_dir[64:96] = ent

    disk_bytes = total_disk_sectors * sector_size
    part_off = part_lba * sector_size

    with open(img_path, "wb") as f:
        f.truncate(disk_bytes + 512)
        f.seek(0)
        f.write(mbr)
        f.seek(part_off + 0 * sector_size)
        f.write(boot)
        f.seek(part_off + 1 * sector_size)
        f.write(fsinfo)
        f.seek(part_off + 6 * sector_size)
        f.write(boot)
        f.seek(part_off + 7 * sector_size)
        f.write(fsinfo)
        for i in range(num_fats):
            f.seek(part_off + (reserved_sectors + i * fat_size) * sector_size)
            f.write(fat)
        f.seek(part_off + data_start * sector_size)
        f.write(root_dir)
        f.seek(part_off + (data_start + spc) * sector_size)
        f.write(welcome_bytes)
        f.seek(disk_bytes)
        f.write(build_vhd_footer(disk_bytes))


def build_all(boot_mode: str = "iso", version: str = VERSION) -> Path:
    llvm_bin = detect_llvm_bin()
    nasm = resolve_tool("NASM", "nasm")
    clangxx = resolve_tool("CLANGXX", "clang++", llvm_bin)
    lld = resolve_tool("LLD", "ld.lld", llvm_bin)
    lld_link = resolve_tool("LLD_LINK", "lld-link", llvm_bin)
    objcopy = resolve_tool("OBJCOPY", "llvm-objcopy", llvm_bin)
    ar = resolve_tool("AR", "llvm-ar", llvm_bin)

    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    KDRV_BUILD.mkdir(parents=True, exist_ok=True)
    USER_BUILD.mkdir(parents=True, exist_ok=True)

    is_iso = boot_mode in ("iso", "iso-uefi")
    need_bios = is_iso or boot_mode == "bios"
    need_uefi = is_iso or boot_mode == "uefi"

    # 1. Bootloaders (BIOS and/or UEFI)
    stage1_bin = BUILD_DIR / "stage1.bin"
    stage1_cd_bin = BUILD_DIR / "stage1_cd.bin"
    stage2_elf = BUILD_DIR / "cposload.elf"
    stage2_bin = BUILD_DIR / "stage2.bin"
    cposload_entry_o = BUILD_DIR / "cposload_entry.o"
    cposload_o = BUILD_DIR / "cposload.o"
    bootx64_efi = BUILD_DIR / "BOOTX64.EFI"

    if need_bios:
        boot_cflags = [
            "--target=i386-unknown-none-elf",
            "-m32",
            "-std=gnu++17",
            "-ffreestanding",
            "-fno-exceptions",
            "-fno-rtti",
            "-fno-pie",
            "-mno-mmx",
            "-mno-sse",
            "-mno-sse2",
            "-Os",
            "-Wall",
            "-Wextra",
            f"-I{ROOT}",
            f"-I{ROOT / 'common'}",
            "-fno-builtin",
        ]

        if needs_rebuild(BOOT_DIR / "stage1.asm", stage1_bin):
            run([nasm, "-f", "bin", str(BOOT_DIR / "stage1.asm"), "-o", str(stage1_bin)])
        if is_iso and needs_rebuild(BOOT_DIR / "stage1_cd.asm", stage1_cd_bin):
            run([nasm, "-f", "bin", str(BOOT_DIR / "stage1_cd.asm"), "-o", str(stage1_cd_bin)])
        if needs_rebuild(BOOT_DIR / "cposload_entry.asm", cposload_entry_o):
            run([nasm, "-f", "elf32", str(BOOT_DIR / "cposload_entry.asm"), "-o", str(cposload_entry_o)])
        compile_cxx(clangxx, boot_cflags, BOOT_DIR / "cposload.cpp", cposload_o)
        if needs_rebuild(cposload_o, stage2_elf, [cposload_entry_o, BOOT_DIR / "cposload.ld"]):
            run([
                lld, "-m", "elf_i386", "-nostdlib", "--no-pie",
                "-T", str(BOOT_DIR / "cposload.ld"),
                str(cposload_entry_o), str(cposload_o), "-o", str(stage2_elf),
            ])
        if needs_rebuild(stage2_elf, stage2_bin):
            run([objcopy, "-O", "binary", str(stage2_elf), str(stage2_bin)])

    if need_uefi:
        uefi_o = BUILD_DIR / "uefi_boot.o"
        uefi_cxxflags = [
            "--target=x86_64-unknown-windows",
            "-std=gnu++17",
            "-ffreestanding",
            "-fno-builtin",
            "-fno-exceptions",
            "-fno-rtti",
            "-fno-stack-protector",
            "-fno-stack-check",
            "-mno-stack-arg-probe",
            "-fshort-wchar",
            "-mno-red-zone",
            "-O2",
            "-Wall",
            "-Wextra",
            f"-I{ROOT}",
            f"-I{ROOT / 'common'}",
        ]
        compile_cxx(clangxx, uefi_cxxflags, BOOT_DIR / "uefi" / "main.cpp", uefi_o)
        if needs_rebuild(uefi_o, bootx64_efi):
            run([
                lld_link,
                "/subsystem:efi_application",
                "/entry:efi_main",
                "/nodefaultlib",
                f"/out:{bootx64_efi}",
                str(uefi_o),
            ])

    # 2. Auto-discover core kernel sources
    kernel_cxxflags = [
        "--target=x86_64-unknown-none-elf",
        "-std=gnu++17",
        "-ffreestanding",
        "-fno-exceptions",
        "-fno-rtti",
        "-fno-pie",
        "-mno-red-zone",
        "-mno-mmx",
        "-mno-sse",
        "-mno-sse2",
        "-mno-avx",
        "-mno-avx2",
        "-O2",
        "-Wall",
        "-Wextra",
        f"-I{ROOT}",
        f"-I{KERNEL_DIR}",
        f"-I{ROOT / 'common'}",
    ]

    splash_logo_bmp = ASSETS_DIR / "icons" / "cpos-256.bmp"
    kernel_objs: list[Path] = []
    for asm_src in sorted(KERNEL_DIR.rglob("*.asm")):
        rel = asm_src.relative_to(KERNEL_DIR)
        obj = OBJ_DIR / f"{rel}.o"
        obj.parent.mkdir(parents=True, exist_ok=True)
        extra = [splash_logo_bmp] if asm_src.name == "boot_splash_logo.asm" else None
        if needs_rebuild(asm_src, obj, extra_deps=extra):
            run([nasm, "-f", "elf64", f"-I{ROOT}{os.sep}", str(asm_src), "-o", str(obj)])
        kernel_objs.append(obj)

    for cpp_src in sorted(KERNEL_DIR.rglob("*.cpp")):
        rel = cpp_src.relative_to(KERNEL_DIR)
        obj = OBJ_DIR / f"{rel}.o"
        obj.parent.mkdir(parents=True, exist_ok=True)
        compile_cxx(clangxx, kernel_cxxflags, cpp_src, obj)
        kernel_objs.append(obj)

    kernel_elf = BUILD_DIR / "kernel.elf"
    kernel_bin = BUILD_DIR / "kernel.bin"
    linker_ld = ROOT / "linker.ld"

    if any(needs_rebuild(o, kernel_elf, [linker_ld]) for o in kernel_objs):
        run([
            lld, "-m", "elf_x86_64", "-nostdlib", "--no-pie",
            "-T", str(linker_ld), *[str(o) for o in kernel_objs], "-o", str(kernel_elf),
        ])
    if needs_rebuild(kernel_elf, kernel_bin):
        run([objcopy, "-O", "binary", str(kernel_elf), str(kernel_bin)])

    # 2b. Build standalone Ring 0 kernel drivers (*.drv) and BOOTDRV.PAK
    kdrv_cxxflags = [
        "--target=x86_64-unknown-none-elf",
        "-std=gnu++17",
        "-ffreestanding",
        "-fno-exceptions",
        "-fno-rtti",
        "-fno-threadsafe-statics",
        "-fPIC",
        "-fvisibility=hidden",
        "-mno-red-zone",
        "-mno-mmx",
        "-mno-sse",
        "-mno-sse2",
        "-mno-avx",
        "-mno-avx2",
        "-O2",
        "-Wall",
        "-Wextra",
        f"-I{ROOT}",
        f"-I{KERNEL_DIR}",
        f"-I{ROOT / 'common'}",
        f"-I{KDRV_DIR / 'common'}",
    ]

    kdrv_rt_src = KDRV_DIR / "common" / "kdrv_rt.cpp"
    kdrv_rt_obj = KDRV_BUILD / "kdrv_rt.o"
    compile_cxx(clangxx, kdrv_cxxflags, kdrv_rt_src, kdrv_rt_obj)

    kdrv_files: dict[str, Path] = {}
    for mod_main in sorted(KDRV_DIR.glob("*/main.cpp")):
        name = mod_main.parent.name
        if name == "common":
            continue
        obj = KDRV_BUILD / f"{name}.o"
        so = KDRV_BUILD / f"{name}.so"
        drv = KDRV_BUILD / f"{name}.drv"
        compile_cxx(clangxx, kdrv_cxxflags, mod_main, obj)
        if needs_rebuild(obj, so, [kdrv_rt_obj]):
            run([
                lld, "-m", "elf_x86_64", "-shared", "-nostdlib",
                "--no-undefined", "-Bsymbolic", "-e", "drv_entry",
                "-z", "max-page-size=4096",
                str(kdrv_rt_obj), str(obj), "-o", str(so),
            ])
        if needs_rebuild(so, drv):
            flags = 1 if name in BOOT_START_KDRVS else 0
            wrap_cpos_drv(name, so, drv, flags)
            print(f"[KDRV] built {drv.name}")
        kdrv_files[name] = drv

    bootdrv_pak = BUILD_DIR / "BOOTDRV.PAK"
    build_bootdrv_pack(kdrv_files, BOOT_START_KDRVS, bootdrv_pak)

    # 3. Build userspace runtime (crt0.o + libc.a) and package standalone SDK
    user_cxxflags = [
        "--target=x86_64-unknown-none-elf",
        "-std=gnu++17",
        "-ffreestanding",
        "-fno-exceptions",
        "-fno-rtti",
        "-mstackrealign",
        "-mno-red-zone",
        "-fPIE",
        "-O2",
        "-Wall",
        "-Wextra",
        f"-I{SDK_DIR}",
        f"-I{ROOT / 'common'}",
    ]
    user_ld = BASE_DIR / "user.ld"

    sdk_out = BUILD_DIR / "sdk"
    sdk_inc = sdk_out / "include"
    sdk_lib = sdk_out / "lib"
    sdk_inc.mkdir(parents=True, exist_ok=True)
    sdk_lib.mkdir(parents=True, exist_ok=True)

    crt0_src = BASE_DIR / "lib" / "crt0.cpp"
    crt0_obj = sdk_lib / "crt0.o"
    compile_cxx(clangxx, user_cxxflags, crt0_src, crt0_obj)

    lib_objs: list[Path] = []
    for lib_src in sorted((BASE_DIR / "lib").glob("*.cpp")):
        if lib_src.name == "crt0.cpp":
            continue
        obj = USER_BUILD / f"lib_{lib_src.stem}.o"
        compile_cxx(clangxx, user_cxxflags, lib_src, obj)
        lib_objs.append(obj)

    libc_a = sdk_lib / "libc.a"
    if any(needs_rebuild(o, libc_a) for o in lib_objs):
        if libc_a.exists():
            libc_a.unlink()
        run([ar, "rcs", str(libc_a), *[str(o) for o in lib_objs]])
        print(f"Packaged SDK archive: {libc_a}")

    shutil.copy2(user_ld, sdk_lib / "user.ld")
    shutil.copytree(SDK_DIR, sdk_inc, dirs_exist_ok=True)
    if (ROOT / "common").exists():
        shutil.copytree(ROOT / "common", sdk_inc, dirs_exist_ok=True)

    elf_deps = [crt0_obj, libc_a, user_ld]
    app_elfs: dict[str, Path] = {}
    for app_main in sorted((BASE_DIR / "apps").glob("*/main.cpp")):
        name = app_main.parent.name
        obj = USER_BUILD / f"app_{name}.o"
        elf = USER_BUILD / f"{name}.elf"
        compile_cxx(clangxx, user_cxxflags, app_main, obj)
        if needs_rebuild(obj, elf, elf_deps):
            run([lld, "-T", str(user_ld), "-o", str(elf), str(crt0_obj), str(obj), str(libc_a)])
        app_elfs[name] = elf

    drv_elfs: dict[str, Path] = {}
    for drv_main in sorted((BASE_DIR / "drivers").glob("*/main.cpp")):
        name = drv_main.parent.name
        obj = USER_BUILD / f"drv_{name}.o"
        elf = USER_BUILD / f"{name}.elf"
        compile_cxx(clangxx, user_cxxflags, drv_main, obj)
        if needs_rebuild(obj, elf, elf_deps):
            run([lld, "-T", str(user_ld), "-o", str(elf), str(crt0_obj), str(obj), str(libc_a)])
        drv_elfs[name] = elf

    # 4. Pack artifact (Hybrid BIOS+UEFI ISO, UEFI GPT img, or BIOS MBR img)
    cpfs_files: dict[str, Path] = {
        "cpos/system/cposkrnl.bin": kernel_bin,
        "cpos/system/bootdrv.pak": bootdrv_pak,
        "cpos/system/fonts/ui.ttf": ASSETS_DIR / "fonts/Inter-Regular.ttf",
        "cpos/system/fonts/terminal.ttf": ASSETS_DIR / "fonts/JetBrainsMono-Regular.ttf",
        "cpos/system/cursors/arrow.bmp": ASSETS_DIR / "cursors/arrow.bmp",
        "cpos/wallpapers/lake.bmp": ASSETS_DIR / "wallpapers/lake.bmp",
        "cpos/icons/cpos-24.bmp": ASSETS_DIR / "icons/cpos-24.bmp",
        "cpos/icons/cpos-256.bmp": ASSETS_DIR / "icons/cpos-256.bmp",
        "cpos/icons/vol-low.bmp": ASSETS_DIR / "icons/vol-low.bmp",
        "cpos/icons/vol-mid.bmp": ASSETS_DIR / "icons/vol-mid.bmp",
        "cpos/icons/vol-high.bmp": ASSETS_DIR / "icons/vol-high.bmp",
        "cpos/icons/vol-mute.bmp": ASSETS_DIR / "icons/vol-mute.bmp",
        "cpos/icons/vol-none.bmp": ASSETS_DIR / "icons/vol-none.bmp",
    }

    wall_dir = ASSETS_DIR / "wallpapers"
    if wall_dir.exists():
        for bmp in sorted(wall_dir.glob("*.bmp")):
            cpfs_files[f"cpos/wallpapers/{bmp.name}"] = bmp

    for pimg in ensure_default_profile_images(BUILD_DIR / "profile_img"):
        cpfs_files[f"cpos/profile_img/{pimg.name}"] = pimg

    core_app_paths = {
        "login": "cpos/system/login.elf",
        "oobe": "cpos/system/oobe.elf",
        "desktop": "cpos/system/desktop.elf",
        "file_manager": "cpos/fm.elf",
        "terminal": "cpos/system/terminal.elf",
        "system_monitor": "cpos/system/sysmon.elf",
        "about": "cpos/system/about.elf",
        "settings": "cpos/system/settings.elf",
        "text_editor": "cpos/system/editor.elf",
        "calc": "cpos/system/calc.elf",
    }

    found_core = set()
    for name, elf_path in app_elfs.items():
        key = name.lower()
        if key in core_app_paths:
            dest = core_app_paths[key]
            found_core.add(key)
        else:
            pretty_dir = "".join(part.capitalize() for part in name.split("_"))
            dest = f"apps/ComputiOS/{pretty_dir}/{name}.elf"
        cpfs_files[dest] = elf_path
        print(f"[CPFS] {name} -> 1:/{dest}")

    missing_core = [k for k in core_app_paths if k not in found_core]
    if missing_core:
        raise RuntimeError(
            f"Core apps missing from base/apps/*/main.cpp: {missing_core} "
            f"(discovered: {sorted(app_elfs.keys())})"
        )

    for name, drv_path in kdrv_files.items():
        cpfs_files[f"cpos/system/drivers/{name}.drv"] = drv_path

    for name, elf_path in drv_elfs.items():
        cpfs_files[f"cpos/drivers/{name}.elf"] = elf_path

    cpfs_dirs = [
        "cpos/system/drivers",
        "cpos/drivers",
        "cpos/system/fonts",
        "cpos/system/cursors",
        "cpos/wallpapers",
        "cpos/icons",
        "cpos/profile_img",
        "users",
        "apps",
    ]

    if is_iso:
        img_path = BUILD_DIR / f"cpos-v{version}.iso"
        build_hybrid_iso(
            img_path,
            stage1_bin,
            stage1_cd_bin,
            stage2_bin,
            bootx64_efi,
            kernel_bin,
            bootdrv_pak,
            cpfs_dirs,
            cpfs_files,
        )
    elif boot_mode == "uefi":
        img_path = BUILD_DIR / "disk-uefi.img"
        disk_bytes = UEFI_DISK_SECTORS * 512
        cpfs_blocks = (UEFI_CPFS_SECTORS * 512) // BLOCK_SIZE
        with open(img_path, "wb+") as f:
            f.truncate(disk_bytes)
            write_gpt(f, UEFI_DISK_SECTORS)
            write_fat32_esp(f, UEFI_ESP_START_LBA, UEFI_ESP_SECTORS, bootx64_efi, kernel_bin, bootdrv_pak)
            write_cpfs_volume(
                f,
                start_lba=UEFI_CPFS_START_LBA,
                total_blocks=cpfs_blocks,
                directories=cpfs_dirs,
                files=cpfs_files,
            )
        print(f"Built UEFI GPT disk image: {img_path}")
    else:
        img_path = BUILD_DIR / "disk.img"
        total_blocks = (DISK_SIZE_BYTES - (START_LBA * 512)) // BLOCK_SIZE
        stage2_raw = patch_stage2_cfg(stage2_bin.read_bytes(), START_LBA, 0)
        with open(img_path, "wb+") as f:
            f.truncate(DISK_SIZE_BYTES)
            f.seek(0)
            f.write(stage1_bin.read_bytes())
            f.seek(512)
            f.write(stage2_raw)
            write_cpfs_volume(
                f,
                start_lba=START_LBA,
                total_blocks=total_blocks,
                directories=cpfs_dirs,
                files=cpfs_files,
            )
        print(f"Built BIOS disk image: {img_path}")

    # 5. Create persistent 36 MiB FAT32 VHD test disk if missing
    fat_img = BUILD_DIR / "fat32.vhd"
    if not fat_img.exists():
        create_fat32_image(fat_img)
        print(f"Created FAT32 VHD image: {fat_img}")

    return img_path


def run_qemu(img_path: Path, boot_mode: str = "iso", usb: bool = False) -> None:
    qemu = os.environ.get("QEMU", "qemu-system-x86_64")
    sys_name = platform.system()
    machine = platform.machine().lower()

    cmd = [
        qemu,
        "-machine", "q35",
        "-smp", "4",
        "-m", "2G",
        "-serial", "stdio",
        "-vga", "std",
        "-device", "ich9-ahci,id=ahci",
    ]

    if usb:
        cmd += [
            "-device", "qemu-xhci,id=xhci",
            "-device", "usb-kbd,bus=xhci.0",
            "-device", "usb-mouse,bus=xhci.0",
            "-drive", f"id=usbdisk,file={img_path},format=raw,if=none",
            "-device", "usb-storage,drive=usbdisk,bus=xhci.0,bootindex=1",
        ]
    elif img_path.suffix.lower() == ".iso":
        cmd += ["-cdrom", str(img_path), "-boot", "d"]
    else:
        cmd += [
            "-drive", f"id=disk,file={img_path},format=raw,if=none",
            "-device", "ide-hd,drive=disk,bus=ahci.0",
        ]

    cmd += [
        "-drive", f"id=fatdisk,file={BUILD_DIR / 'fat32.vhd'},format=raw,if=none",
        "-device", "ide-hd,drive=fatdisk,bus=ahci.1",
        "-rtc", "base=utc",
    ]

    if boot_mode in ("uefi", "iso-uefi"):
        ovmf = find_ovmf_code(qemu)
        cmd += ["-drive", f"if=pflash,format=raw,readonly=on,file={ovmf}"]

    if sys_name == "Windows":
        cmd += ["-accel", "whpx,kernel-irqchip=off", "-audiodev", "dsound,id=snd0", "-device", "AC97,audiodev=snd0"]
    elif sys_name == "Darwin":
        if machine in ("x86_64", "amd64"):
            cmd += ["-accel", "hvf"]
        cmd += ["-audiodev", "coreaudio,id=snd0", "-device", "AC97,audiodev=snd0"]
    elif sys_name == "Linux":
        if machine in ("x86_64", "amd64") and Path("/dev/kvm").exists():
            cmd += ["-accel", "kvm"]
        cmd += ["-audiodev", "pa,id=snd0", "-device", "AC97,audiodev=snd0"]

    run(cmd)


def main() -> int:
    parser = argparse.ArgumentParser(description="ComputiOS cross-platform build system")
    parser.add_argument("--run", action="store_true", help="Launch QEMU after building")
    parser.add_argument("--clean", action="store_true", help="Remove build artifacts and exit")
    parser.add_argument(
        "--boot",
        choices=["iso", "iso-uefi", "bios", "uefi"],
        default="iso",
        help="Target artifact / firmware mode (default: iso builds dual-mode Hybrid ISO)",
    )
    parser.add_argument(
        "--version",
        default=VERSION,
        help=f"ISO version string (default: {VERSION})",
    )
    parser.add_argument(
        "--usb",
        action="store_true",
        help="Boot image from xHCI USB storage with USB keyboard and mouse in QEMU",
    )
    args = parser.parse_args()

    if args.clean:
        if BUILD_DIR.exists():
            shutil.rmtree(BUILD_DIR)
        print("Cleaned build directory.")
        return 0

    img_path = build_all(args.boot, args.version)
    if args.run:
        run_qemu(img_path, args.boot, args.usb)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())