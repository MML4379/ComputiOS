param(
    [switch]$Run,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$NASM = "nasm"
$QEMU = "qemu-system-x86_64"
$CLANGXX = "clang++"
$LLD = "ld.lld"
$OBJCOPY = "llvm-objcopy"

$BUILD_DIR = Join-Path $PSScriptRoot "build"
$SRC_DIR = Join-Path $PSScriptRoot "src"
$BOOT_DIR = "$SRC_DIR\boot"
$KERNEL_DIR = "$SRC_DIR\kernel"
$ARCH_DIR = "$KERNEL_DIR\arch\x86_64"
$MM_DIR = "$KERNEL_DIR\mm"
$LIBK_DIR = "$KERNEL_DIR\libk"
$DRV_DIR = "$KERNEL_DIR\drivers"
$INP_DIR = "$DRV_DIR\input"
$GFX_DIR = "$KERNEL_DIR\gfx"
$IPC_DIR = "$KERNEL_DIR\ipc"
$STO_DIR = "$DRV_DIR\storage"
$PROC_DIR = "$KERNEL_DIR\proc"
$FS_DIR = "$KERNEL_DIR\fs"

if ($Clean) {
    if (Test-Path $BUILD_DIR) {
        Remove-Item -Recurse -Force $BUILD_DIR
    }
    exit 0
}

New-Item -ItemType Directory -Force -Path $BUILD_DIR | Out-Null

$BOOT_CFLAGS = @(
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
    "-Isrc",
    "-fno-builtin"
)

$CXXFLAGS = @(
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
    "-Isrc",
    "-Isrc/kernel"
)

$LDFLAGS = @(
    "-m", "elf_x86_64",
    "-nostdlib",
    "--no-pie",
    "-T", (Join-Path $PSScriptRoot "linker.ld")
)

function Invoke-Tool {
    param([string]$Exe, [string[]]$ToolArgs)
    & $Exe @ToolArgs
    if ($LASTEXITCODE -ne 0) {
        throw "$Exe failed with exit code $LASTEXITCODE"
    }
}

function Build-AsmBin {
    param([string]$Src, [string]$Out)
    Invoke-Tool $NASM @("-f", "bin", $Src, "-o", $Out)
}

function Build-AsmObj {
    param([string]$Src, [string]$Out)
    Invoke-Tool $NASM @("-f", "elf64", $Src, "-o", $Out)
}

function Build-CppObj {
    param([string]$Src, [string]$Out)
    $args = $CXXFLAGS + @("-c", $Src, "-o", $Out)
    Invoke-Tool $CLANGXX $args
}

function Write-BytesAtSector {
    param(
        [System.IO.FileStream]$Stream,
        [string]$InputFile,
        [long]$SectorOffset
    )
    [byte[]]$data = [System.IO.File]::ReadAllBytes($InputFile)
    $Stream.Position = $SectorOffset * 512
    $Stream.Write($data, 0, $data.Length)
}

# Bootloader
Build-AsmBin "$BOOT_DIR\stage1.asm" "$BUILD_DIR\stage1.bin"
Invoke-Tool $NASM @("-f", "elf32", "$BOOT_DIR\cposload_entry.asm", "-o", "$BUILD_DIR\cposload_entry.o")
Invoke-Tool $CLANGXX ($BOOT_CFLAGS + @("-c", "$BOOT_DIR\cposload.cpp", "-o", "$BUILD_DIR\cposload.o"))
Invoke-Tool $LLD @("-m", "elf_i386", "-nostdlib", "--no-pie", "-T", "$BOOT_DIR\cposload.ld", "$BUILD_DIR\cposload_entry.o", "$BUILD_DIR\cposload.o", "-o", "$BUILD_DIR\cposload.elf")
Invoke-Tool $OBJCOPY @("-O", "binary", "$BUILD_DIR\cposload.elf", "$BUILD_DIR\stage2.bin")

# Objects
$objs = @(
    @{ Src = "$ARCH_DIR\kernel_entry.asm"; Out = "$BUILD_DIR\kernel_entry.o"; Type = "asm" },
    @{ Src = "$ARCH_DIR\tss.cpp"; Out = "$BUILD_DIR\tss.o"; Type = "cpp" },
    @{ Src = "$ARCH_DIR\gdt.asm"; Out = "$BUILD_DIR\gdt.o"; Type = "asm" },
    @{ Src = "$ARCH_DIR\usermode.asm"; Out = "$BUILD_DIR\usermode.o"; Type = "asm" },
    @{ Src = "$ARCH_DIR\isr.asm"; Out = "$BUILD_DIR\isr.o"; Type = "asm" },
    @{ Src = "$ARCH_DIR\gdt.cpp"; Out = "$BUILD_DIR\gdt64.o"; Type = "cpp" },
    @{ Src = "$ARCH_DIR\stacks.cpp"; Out = "$BUILD_DIR\stacks.o"; Type = "cpp" },
    @{ Src = "$ARCH_DIR\interrupt.cpp"; Out = "$BUILD_DIR\interrupt.o"; Type = "cpp" },
    @{ Src = "$ARCH_DIR\idt.cpp"; Out = "$BUILD_DIR\idt.o"; Type = "cpp" },
    @{ Src = "$ARCH_DIR\pic.cpp"; Out = "$BUILD_DIR\pic.o"; Type = "cpp" },
    @{ Src = "$ARCH_DIR\serial.cpp"; Out = "$BUILD_DIR\serial.o"; Type = "cpp" },
    @{ Src = "$ARCH_DIR\syscall_entry.asm"; Out = "$BUILD_DIR\syscall_entry.o"; Type = "asm" },
    @{ Src = "$ARCH_DIR\syscall_init.cpp"; Out = "$BUILD_DIR\syscall_init.o"; Type = "cpp" },
    @{ Src = "$ARCH_DIR\acpi.cpp"; Out = "$BUILD_DIR\acpi.o"; Type = "cpp" },
    @{ Src = "$ARCH_DIR\apic.cpp"; Out = "$BUILD_DIR\apic.o"; Type = "cpp" },

    @{ Src = "$IPC_DIR\syscall.cpp"; Out = "$BUILD_DIR\syscall.o"; Type = "cpp" },
    @{ Src = "$IPC_DIR\sys_fs.cpp"; Out = "$BUILD_DIR\sys_fs.o"; Type = "cpp" },
    @{ Src = "$IPC_DIR\sys_proc.cpp"; Out = "$BUILD_DIR\sys_proc.o"; Type = "cpp" },
    @{ Src = "$IPC_DIR\sys_exit.cpp"; Out = "$BUILD_DIR\sys_exit.o"; Type = "cpp" },
    @{ Src = "$IPC_DIR\sys_mm.cpp"; Out = "$BUILD_DIR\sys_mm.o"; Type = "cpp" },
    @{ Src = "$IPC_DIR\sys_desktop.cpp"; Out = "$BUILD_DIR\sys_desktop.o"; Type = "cpp" },
    @{ Src = "$IPC_DIR\sys_ipc.cpp"; Out = "$BUILD_DIR\sys_ipc.o"; Type = "cpp" },
    @{ Src = "$IPC_DIR\sys_udm.cpp"; Out = "$BUILD_DIR\sys_udm.o"; Type = "cpp" },

    @{ Src = "$PROC_DIR\scheduler.cpp"; Out = "$BUILD_DIR\scheduler.o"; Type = "cpp" },
    @{ Src = "$PROC_DIR\elf.cpp"; Out = "$BUILD_DIR\elf.o"; Type = "cpp" },

    @{ Src = "$KERNEL_DIR\kernel.cpp"; Out = "$BUILD_DIR\kernel.o"; Type = "cpp" },
    @{ Src = "$KERNEL_DIR\panic.cpp"; Out = "$BUILD_DIR\panic.o"; Type = "cpp" },

    @{ Src = "$MM_DIR\memory_manager.cpp"; Out = "$BUILD_DIR\memory_manager.o"; Type = "cpp" },
    @{ Src = "$MM_DIR\vmm.cpp"; Out = "$BUILD_DIR\vmm.o"; Type = "cpp" },
    @{ Src = "$MM_DIR\heap.cpp"; Out = "$BUILD_DIR\heap.o"; Type = "cpp" },

    @{ Src = "$LIBK_DIR\memory.cpp"; Out = "$BUILD_DIR\memory.o"; Type = "cpp" },
    @{ Src = "$LIBK_DIR\string.cpp"; Out = "$BUILD_DIR\string.o"; Type = "cpp" },
    @{ Src = "$LIBK_DIR\kprint.cpp"; Out = "$BUILD_DIR\kprint.o"; Type = "cpp" },
    @{ Src = "$LIBK_DIR\new.cpp"; Out = "$BUILD_DIR\new.o"; Type = "cpp" },

    @{ Src = "$DRV_DIR\kdm.cpp"; Out = "$BUILD_DIR\kdm.o"; Type = "cpp" },
    @{ Src = "$DRV_DIR\pci.cpp"; Out = "$BUILD_DIR\pci.o"; Type = "cpp" },

    @{ Src = "$INP_DIR\ps2.cpp"; Out = "$BUILD_DIR\ps2.o"; Type = "cpp" },
    @{ Src = "$INP_DIR\ps2_kb.cpp"; Out = "$BUILD_DIR\ps2_kb.o"; Type = "cpp" },
    @{ Src = "$INP_DIR\ps2_mouse.cpp"; Out = "$BUILD_DIR\ps2_mouse.o"; Type = "cpp" },

    @{ Src = "$STO_DIR\ahci\ahci.cpp"; Out = "$BUILD_DIR\ahci.o"; Type = "cpp" },

    @{ Src = "$FS_DIR\vfs.cpp"; Out = "$BUILD_DIR\vfs.o"; Type = "cpp" },
    @{ Src = "$FS_DIR\cpfs.cpp"; Out = "$BUILD_DIR\cpfs.o"; Type = "cpp" },

    @{ Src = "$GFX_DIR\graphics.cpp"; Out = "$BUILD_DIR\graphics.o"; Type = "cpp" }
)

function Write-CpfsVolume {
    param(
        [System.IO.FileStream]$Stream,
        [long]$StartLba,
        [long]$TotalBlocks,
        [string[]]$Directories = @(),
        [hashtable]$Files = @{}
    )

    $blockSize = 4096
    $volByteOffset = $StartLba * 512

    $journalStart = [uint64]1
    $journalBlocks = [uint64]64
    $bitmapStart = [uint64]($journalStart + $journalBlocks) # Block 65
    $bitmapBlocks = [uint64][Math]::Ceiling($TotalBlocks / 32768.0)
    $inodeStart = [uint64]($bitmapStart + $bitmapBlocks)
    $inodeBlocks = [uint64]256 # 4096 inodes (16 per block)
    $dataStart = [uint64]($inodeStart + $inodeBlocks)

    $bitmapBuf = New-Object byte[] ($bitmapBlocks * $blockSize)
    $inodeBuf = New-Object byte[] ($inodeBlocks * $blockSize)

    $script:nextInodeId = [uint32]2 # 0 = reserved, 1 = root dir
    $script:nextDataBlock = [uint64]$dataStart

    function Set-BlockUsed([uint64]$blk) {
        $byteIdx = [int]($blk -shr 3)
        $bitIdx = [int]($blk -band 7)
        $bitmapBuf[$byteIdx] = $bitmapBuf[$byteIdx] -bor (1 -shl $bitIdx)
    }

    function Write-InodeRecord {
        param(
            [uint32]$Id,
            [uint16]$Type,
            [uint64]$SizeBytes,
            [uint32]$ParentId,
            [uint64]$ExtentStart,
            [uint32]$ExtentBlocks
        )
        $off = [int]($Id * 256)
        [Array]::Copy([BitConverter]::GetBytes($Id), 0, $inodeBuf, $off + 0, 4)
        [Array]::Copy([BitConverter]::GetBytes($Type), 0, $inodeBuf, $off + 4, 2)
        [Array]::Copy([BitConverter]::GetBytes([uint16]0), 0, $inodeBuf, $off + 6, 2) # flags
        [Array]::Copy([BitConverter]::GetBytes($SizeBytes), 0, $inodeBuf, $off + 8, 8)
        [Array]::Copy([BitConverter]::GetBytes($ParentId), 0, $inodeBuf, $off + 32, 4)
        if ($ExtentBlocks -gt 0) {
            [Array]::Copy([BitConverter]::GetBytes([uint32]1), 0, $inodeBuf, $off + 36, 4) # extent_count
            [Array]::Copy([BitConverter]::GetBytes($ExtentStart), 0, $inodeBuf, $off + 40, 8) # direct[0].start_block
            [Array]::Copy([BitConverter]::GetBytes($ExtentBlocks), 0, $inodeBuf, $off + 48, 4) # direct[0].block_count
        }
    }

    # Mark metadata blocks [0 .. dataStart - 1] as used
    for ([uint64]$b = 0; $b -lt $dataStart; $b++) {
        Set-BlockUsed $b
    }

    # In-memory directory tree ("" = root inode 1)
    $dirs = [ordered]@{}
    $dirs[""] = @{
        Id = [uint32]1
        ParentId = [uint32]1
        Entries = New-Object System.Collections.ArrayList
    }

    function Ensure-Dir([string]$RelPath) {
        $clean = $RelPath.Trim('/')
        if ([string]::IsNullOrEmpty($clean)) { return $dirs[""] }
        if ($dirs.Contains($clean)) { return $dirs[$clean] }

        $parts = $clean.Split('/', [System.StringSplitOptions]::RemoveEmptyEntries)
        $curPath = ""
        $parent = $dirs[""]

        foreach ($part in $parts) {
            $nextPath = if ($curPath -eq "") { $part } else { "$curPath/$part" }
            if (-not $dirs.Contains($nextPath)) {
                $id = $script:nextInodeId
                $script:nextInodeId++
                $dirs[$nextPath] = @{
                    Id = $id
                    ParentId = $parent.Id
                    Entries = New-Object System.Collections.ArrayList
                }
                [void]$parent.Entries.Add(@{ Id = $id; Type = [uint16]2; Name = $part })
            }
            $parent = $dirs[$nextPath]
            $curPath = $nextPath
        }
        return $parent
    }

    # 1. Create seeded directories
    foreach ($d in $Directories) {
        [void](Ensure-Dir $d)
    }

    # 2. Write files and attach them to their parent directories
    foreach ($kv in $Files.GetEnumerator()) {
        $clean = $kv.Key.Trim('/')
        $srcFile = $kv.Value
        $slash = $clean.LastIndexOf('/')
        $parentPath = if ($slash -ge 0) { $clean.Substring(0, $slash) } else { "" }
        $fileName = if ($slash -ge 0) { $clean.Substring($slash + 1) } else { $clean }

        $parent = Ensure-Dir $parentPath
        [byte[]]$fileBytes = [System.IO.File]::ReadAllBytes($srcFile)

        $fileId = $script:nextInodeId
        $script:nextInodeId++

        $startBlk = [uint64]0
        $blocksUsed = [uint32]0
        if ($fileBytes.Length -gt 0) {
            $startBlk = $script:nextDataBlock
            $blocksUsed = [uint32][Math]::Ceiling($fileBytes.Length / [double]$blockSize)

            $Stream.Position = $volByteOffset + ($startBlk * $blockSize)
            $Stream.Write($fileBytes, 0, $fileBytes.Length)

            for ([uint64]$i = 0; $i -lt $blocksUsed; $i++) {
                Set-BlockUsed ($startBlk + $i)
            }
            $script:nextDataBlock += $blocksUsed
        }

        Write-InodeRecord -Id $fileId -Type 1 -SizeBytes ([uint64]$fileBytes.Length) `
            -ParentId $parent.Id -ExtentStart $startBlk -ExtentBlocks $blocksUsed

        [void]$parent.Entries.Add(@{ Id = $fileId; Type = [uint16]1; Name = $fileName })
    }

    # 3. Serialize directory data blocks and directory inodes
    foreach ($dir in $dirs.Values) {
        $startBlk = [uint64]0
        $blocksUsed = [uint32]0
        $sizeBytes = [uint64]0

        if ($dir.Entries.Count -gt 0) {
            $startBlk = $script:nextDataBlock
            $blocksUsed = [uint32][Math]::Ceiling($dir.Entries.Count / 16.0)
            $sizeBytes = [uint64]($blocksUsed * $blockSize)
            $dirBuf = New-Object byte[] ($blocksUsed * $blockSize)

            for ($i = 0; $i -lt $dir.Entries.Count; $i++) {
                $ent = $dir.Entries[$i]
                $off = $i * 256
                $nameBytes = [System.Text.Encoding]::ASCII.GetBytes($ent.Name)
                $nameLen = [Math]::Min($nameBytes.Length, 247)

                [Array]::Copy([BitConverter]::GetBytes([uint32]$ent.Id), 0, $dirBuf, $off + 0, 4)
                [Array]::Copy([BitConverter]::GetBytes([uint16]$ent.Type), 0, $dirBuf, $off + 4, 2)
                [Array]::Copy([BitConverter]::GetBytes([uint16]$nameLen), 0, $dirBuf, $off + 6, 2)
                [Array]::Copy($nameBytes, 0, $dirBuf, $off + 8, $nameLen)
            }

            $Stream.Position = $volByteOffset + ($startBlk * $blockSize)
            $Stream.Write($dirBuf, 0, $dirBuf.Length)

            for ([uint64]$i = 0; $i -lt $blocksUsed; $i++) {
                Set-BlockUsed ($startBlk + $i)
            }
            $script:nextDataBlock += $blocksUsed
        }

        Write-InodeRecord -Id $dir.Id -Type 2 -SizeBytes $sizeBytes `
            -ParentId $dir.ParentId -ExtentStart $startBlk -ExtentBlocks $blocksUsed
    }

    # 4. Write Block Bitmap & Inode Table
    $Stream.Position = $volByteOffset + ($bitmapStart * $blockSize)
    $Stream.Write($bitmapBuf, 0, $bitmapBuf.Length)

    $Stream.Position = $volByteOffset + ($inodeStart * $blockSize)
    $Stream.Write($inodeBuf, 0, $inodeBuf.Length)

    # 5. Write Superblock (Block 0)
    $sb = New-Object byte[] $blockSize
    $magic = [System.Text.Encoding]::ASCII.GetBytes("CPFS0002")
    $inodeCount = [uint32]($script:nextInodeId - 1)

    [Array]::Copy($magic, 0, $sb, 0, 8)
    [Array]::Copy([BitConverter]::GetBytes([uint32]2), 0, $sb, 8, 4) # version
    [Array]::Copy([BitConverter]::GetBytes([uint32]$blockSize), 0, $sb, 12, 4) # block_size
    [Array]::Copy([BitConverter]::GetBytes([uint64]$TotalBlocks), 0, $sb, 16, 8) # total_blocks
    [Array]::Copy([BitConverter]::GetBytes($journalStart), 0, $sb, 24, 8) # journal_start
    [Array]::Copy([BitConverter]::GetBytes($journalBlocks), 0, $sb, 32, 8) # journal_blocks
    [Array]::Copy([BitConverter]::GetBytes([uint64]0), 0, $sb, 40, 8) # journal_seq
    [Array]::Copy([BitConverter]::GetBytes($bitmapStart), 0, $sb, 48, 8) # bitmap_start
    [Array]::Copy([BitConverter]::GetBytes($bitmapBlocks), 0, $sb, 56, 8) # bitmap_blocks
    [Array]::Copy([BitConverter]::GetBytes($inodeStart), 0, $sb, 64, 8) # inode_start
    [Array]::Copy([BitConverter]::GetBytes($inodeBlocks), 0, $sb, 72, 8) # inode_blocks
    [Array]::Copy([BitConverter]::GetBytes($inodeCount), 0, $sb, 80, 4) # inode_count
    [Array]::Copy([BitConverter]::GetBytes([uint32]1), 0, $sb, 84, 4) # root_inode
    [Array]::Copy([BitConverter]::GetBytes($dataStart), 0, $sb, 88, 8) # data_start
    [Array]::Copy([BitConverter]::GetBytes([uint32]0), 0, $sb, 96, 4) # flags

    $Stream.Position = $volByteOffset
    $Stream.Write($sb, 0, $sb.Length)
}

# --- Build Userspace Runtime & Apps ---
$USER_DIR = "$SRC_DIR\user"
$USER_BUILD = "$BUILD_DIR\user"
New-Item -ItemType Directory -Force -Path $USER_BUILD | Out-Null

$USER_CXXFLAGS = @(
    "-target", "x86_64-unknown-none-elf",
    "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-mstackrealign",
    "-mno-red-zone", "-fPIE", "-O2", "-Wall", "-Wextra",
    "-I$USER_DIR\include"
)

# Shared user runtime (crt0 + ComputiOS API)
$user_lib_objs = @()
foreach ($lib in @("crt0", "api", "font", "math", "string", "ui")) {
    $out = "$USER_BUILD\$lib.o"
    & clang++ @USER_CXXFLAGS -c "$USER_DIR\lib\$lib.cpp" -o $out
    if ($LASTEXITCODE -ne 0) { exit 1 }
    $user_lib_objs += $out
}

# User applications
$user_apps = @("test_app", "login", "desktop", "terminal", "file_manager", "about", "settings")
foreach ($app in $user_apps) {
    $app_obj = "$USER_BUILD\$app.o"
    $app_elf = "$USER_BUILD\$app.elf"

    & clang++ @USER_CXXFLAGS -c "$USER_DIR\apps\$app\main.cpp" -o $app_obj
    if ($LASTEXITCODE -ne 0) { exit 1 }

    & ld.lld -T "$USER_DIR\user.ld" -o $app_elf @user_lib_objs $app_obj
    if ($LASTEXITCODE -ne 0) { exit 1 }
}

# User-mode drivers (UDM)
$user_drivers = @("ac97")
foreach ($drv in $user_drivers) {
    $drv_obj = "$USER_BUILD\$drv.o"
    $drv_elf = "$USER_BUILD\$drv.elf"

    & clang++ @USER_CXXFLAGS -c "$USER_DIR\drivers\$drv\main.cpp" -o $drv_obj
    if ($LASTEXITCODE -ne 0) { exit 1 }

    & ld.lld -T "$USER_DIR\user.ld" -o $drv_elf @user_lib_objs $drv_obj
    if ($LASTEXITCODE -ne 0) { exit 1 }
}

$objPaths = @()
foreach ($item in $objs) {
    if ($item.Type -eq "asm") {
        Build-AsmObj $item.Src $item.Out
    } else {
        Build-CppObj $item.Src $item.Out
    }
    $objPaths += $item.Out
}

# Link/Binary
$elfPath = "$BUILD_DIR\kernel.elf"
$binPath = "$BUILD_DIR\kernel.bin"
$imgPath = "$BUILD_DIR\disk.img"

Invoke-Tool $LLD ($LDFLAGS + $objPaths + @("-o", $elfPath))
Invoke-Tool $OBJCOPY @("-O", "binary", $elfPath, $binPath)

# Disk Image
$diskSizeBytes = 32MB
$fs = [System.IO.File]::Open($imgPath, [System.IO.FileMode]::Create, [System.IO.FileAccess]::ReadWrite)
try {
    $fs.SetLength($diskSizeBytes)
    Write-BytesAtSector $fs "$BUILD_DIR\stage1.bin" 0
    Write-BytesAtSector $fs "$BUILD_DIR\stage2.bin" 1
    Write-CpfsVolume -Stream $fs -StartLba 2048 -TotalBlocks 130816 -Directories @(
        "cpos/system/drivers",
        "cpos/system/fonts",
        "cpos/system/cursors",
        "users",
        "apps"
    ) -Files @{
        "cpos/system/cposkrnl.bin" = $binPath
        "cpos/system/login.elf" = "$USER_BUILD\login.elf"
        "cpos/system/desktop.elf" = "$USER_BUILD\desktop.elf"
        "cpos/system/fonts/ui.ttf" = "$SRC_DIR\assets\fonts\Inter-Regular.ttf"
        "cpos/system/cursors/arrow.bmp" = "$SRC_DIR\assets\cursors\arrow.bmp"
        "apps/ComputiOS/Terminal/terminal.elf" = "$USER_BUILD\terminal.elf"
        "apps/ComputiOS/FileManager/fm.elf" = "$USER_BUILD\file_manager.elf"
        "apps/ComputiOS/About/about.elf" = "$USER_BUILD\about.elf"
        "apps/ComputiOS/Settings/settings.elf" = "$USER_BUILD\settings.elf"
        "cpos/system/drivers/ac97.elf" = "$USER_BUILD\ac97.elf"
    }
} finally {
    $fs.Dispose()
}

if ($Run) {
    Invoke-Tool $QEMU @(
        "-machine", "q35",
        "-m", "2G",
        "-serial", "stdio",
        "-vga", "std",
        "-device", "ich9-ahci,id=ahci",
        "-drive", "id=disk,file=$imgPath,format=raw,if=none",
        "-device", "ide-hd,drive=disk,bus=ahci.0",
        "-rtc", "base=utc",
        "-accel", "whpx,kernel-irqchip=off",
        "-audiodev", "dsound,id=snd0",
        "-device", "AC97,audiodev=snd0"
    )
}