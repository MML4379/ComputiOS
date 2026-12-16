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
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BUILD_DIR = ROOT / "build"
OBJ_DIR = BUILD_DIR / "obj"
USER_BUILD = BUILD_DIR / "user"

BOOT_DIR = ROOT / "boot"
KERNEL_DIR = ROOT / "kernel"
SDK_DIR = ROOT / "sdk"
BASE_DIR = ROOT / "base"
ASSETS_DIR = ROOT / "assets"

BLOCK_SIZE = 4096
DISK_SIZE_BYTES = 32 * 1024 * 1024
START_LBA = 2048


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


def run(cmd: list[str]) -> None:
    res = subprocess.run(cmd)
    if res.returncode != 0:
        raise RuntimeError(f"Command failed ({res.returncode}): {' '.join(cmd)}")


def parse_depfile(dep_path: Path) -> list[Path] | None:
    if not dep_path.exists():
        return None
    text = dep_path.read_text(encoding="utf-8", errors="replace")
    # Join Makefile line continuations ("\" + newline)
    text = re.sub(r"\\\r?\n", " ", text)
    # Strip the target prefix up to the first ":" followed by whitespace (ignores "D:\")
    match = re.search(r":(?:\s|$)", text)
    if not match:
        return None
    deps_str = text[match.end():]
    # Split on unescaped whitespace while keeping "\ " inside paths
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


def build_all() -> Path:
    llvm_bin = detect_llvm_bin()
    nasm = resolve_tool("NASM", "nasm")
    clangxx = resolve_tool("CLANGXX", "clang++", llvm_bin)
    lld = resolve_tool("LLD", "ld.lld", llvm_bin)
    objcopy = resolve_tool("OBJCOPY", "llvm-objcopy", llvm_bin)

    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    USER_BUILD.mkdir(parents=True, exist_ok=True)

    # 1. Bootloader
    stage1_bin = BUILD_DIR / "stage1.bin"
    stage2_elf = BUILD_DIR / "cposload.elf"
    stage2_bin = BUILD_DIR / "stage2.bin"
    cposload_entry_o = BUILD_DIR / "cposload_entry.o"
    cposload_o = BUILD_DIR / "cposload.o"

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

    # 2. Auto-discover kernel sources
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

    kernel_objs: list[Path] = []
    for asm_src in sorted(KERNEL_DIR.rglob("*.asm")):
        rel = asm_src.relative_to(KERNEL_DIR)
        obj = OBJ_DIR / f"{rel}.o"
        obj.parent.mkdir(parents=True, exist_ok=True)
        if needs_rebuild(asm_src, obj):
            run([nasm, "-f", "elf64", str(asm_src), "-o", str(obj)])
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

    # 3. Auto-discover userspace libraries, apps, and UDM drivers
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

    lib_objs: list[Path] = []
    for lib_src in sorted((BASE_DIR / "lib").glob("*.cpp")):
        obj = USER_BUILD / f"lib_{lib_src.stem}.o"
        compile_cxx(clangxx, user_cxxflags, lib_src, obj)
        lib_objs.append(obj)

    elf_deps = [*lib_objs, user_ld]
    app_elfs: dict[str, Path] = {}
    for app_main in sorted((BASE_DIR / "apps").glob("*/main.cpp")):
        name = app_main.parent.name
        obj = USER_BUILD / f"app_{name}.o"
        elf = USER_BUILD / f"{name}.elf"
        compile_cxx(clangxx, user_cxxflags, app_main, obj)
        if needs_rebuild(obj, elf, elf_deps):
            run([lld, "-T", str(user_ld), "-o", str(elf), *[str(o) for o in lib_objs], str(obj)])
        app_elfs[name] = elf

    drv_elfs: dict[str, Path] = {}
    for drv_main in sorted((BASE_DIR / "drivers").glob("*/main.cpp")):
        name = drv_main.parent.name
        obj = USER_BUILD / f"drv_{name}.o"
        elf = USER_BUILD / f"{name}.elf"
        compile_cxx(clangxx, user_cxxflags, drv_main, obj)
        if needs_rebuild(obj, elf, elf_deps):
            run([lld, "-T", str(user_ld), "-o", str(elf), *[str(o) for o in lib_objs], str(obj)])
        drv_elfs[name] = elf

    # 4. Pack 32 MiB CPFS disk image
    img_path = BUILD_DIR / "disk.img"
    total_blocks = (DISK_SIZE_BYTES - (START_LBA * 512)) // BLOCK_SIZE

    cpfs_files: dict[str, Path] = {
        "cpos/system/cposkrnl.bin": kernel_bin,
        "cpos/system/fonts/ui.ttf": ASSETS_DIR / "fonts/Inter-Regular.ttf",
        "cpos/system/fonts/terminal.ttf": ASSETS_DIR / "fonts/JetBrainsMono-Regular.ttf",
        "cpos/system/cursors/arrow.bmp": ASSETS_DIR / "cursors/arrow.bmp",
    }

    system_apps = {"login", "desktop"}
    app_dest_names = {
        "file_manager": "fm.elf",
    }
    for name, elf_path in app_elfs.items():
        if name in system_apps:
            cpfs_files[f"cpos/system/{name}.elf"] = elf_path
        else:
            pretty_dir = "".join(part.capitalize() for part in name.split("_"))
            dest_elf = app_dest_names.get(name, f"{name}.elf")
            cpfs_files[f"apps/ComputiOS/{pretty_dir}/{dest_elf}"] = elf_path

    for name, elf_path in drv_elfs.items():
        cpfs_files[f"cpos/system/drivers/{name}.elf"] = elf_path

    with open(img_path, "wb+") as f:
        f.truncate(DISK_SIZE_BYTES)
        f.seek(0)
        f.write(stage1_bin.read_bytes())
        f.seek(512)
        f.write(stage2_bin.read_bytes())

        write_cpfs_volume(
            f,
            start_lba=START_LBA,
            total_blocks=total_blocks,
            directories=[
                "cpos/system/drivers",
                "cpos/system/fonts",
                "cpos/system/cursors",
                "users",
                "apps",
            ],
            files=cpfs_files,
        )

    print(f"Built disk image: {img_path}")
    return img_path


def run_qemu(img_path: Path) -> None:
    qemu = os.environ.get("QEMU", "qemu-system-x86_64")
    sys_name = platform.system()
    machine = platform.machine().lower()

    cmd = [
        qemu,
        "-machine", "q35",
        "-m", "2G",
        "-serial", "stdio",
        "-vga", "std",
        "-device", "ich9-ahci,id=ahci",
        "-drive", f"id=disk,file={img_path},format=raw,if=none",
        "-device", "ide-hd,drive=disk,bus=ahci.0",
        "-rtc", "base=utc",
    ]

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
    args = parser.parse_args()

    if args.clean:
        if BUILD_DIR.exists():
            shutil.rmtree(BUILD_DIR)
        print("Cleaned build directory.")
        return 0

    img_path = build_all()
    if args.run:
        run_qemu(img_path)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())