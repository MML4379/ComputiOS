param(
    [switch]$Run,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$NASM       = "nasm"
$QEMU       = "qemu-system-x86_64"
$CLANGXX    = "clang++"
$LLD        = "ld.lld"
$OBJCOPY    = "llvm-objcopy"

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

if ($Clean) {
    if (Test-Path $BUILD_DIR) {
        Remove-Item -Recurse -Force $BUILD_DIR
    }
    exit 0
}

New-Item -ItemType Directory -Force -Path $BUILD_DIR | Out-Null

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
Build-AsmBin "$BOOT_DIR\stage2.asm" "$BUILD_DIR\stage2.bin"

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

    @{ Src = "$IPC_DIR\syscall.cpp"; Out = "$BUILD_DIR\syscall.o"; Type = "cpp" },
    @{ Src = "$IPC_DIR\sys_write.cpp"; Out = "$BUILD_DIR\sys_write.o"; Type = "cpp" },
    @{ Src = "$IPC_DIR\sys_exit.cpp"; Out = "$BUILD_DIR\sys_exit.o"; Type = "cpp" },
    @{ Src = "$PROC_DIR\scheduler.cpp"; Out = "$BUILD_DIR\scheduler.o"; Type = "cpp" },
    @{ Src = "$KERNEL_DIR\proc\user_blobs.asm"; Out = "$BUILD_DIR\user_blobs.o"; Type = "asm" },

    @{ Src = "$KERNEL_DIR\kernel.cpp"; Out = "$BUILD_DIR\kernel.o"; Type = "cpp" },
    @{ Src = "$KERNEL_DIR\panic.cpp"; Out = "$BUILD_DIR\panic.o"; Type = "cpp" },

    @{ Src = "$MM_DIR\memory_manager.cpp";Out = "$BUILD_DIR\memory_manager.o";Type = "cpp" },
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

    @{ Src = "$GFX_DIR\graphics.cpp"; Out = "$BUILD_DIR\graphics.o"; Type = "cpp" },
    @{ Src = "$GFX_DIR\wm.cpp"; Out = "$BUILD_DIR\wm.o"; Type = "cpp" }
)

# --- Build Userspace Runtime & Apps ---
$USER_DIR   = "$SRC_DIR\user"
$USER_BUILD = "$BUILD_DIR\user"
New-Item -ItemType Directory -Force -Path $USER_BUILD | Out-Null

$USER_CXXFLAGS = @(
    "-target", "x86_64-unknown-none-elf",
    "-ffreestanding", "-fno-exceptions", "-fno-rtti",
    "-mno-red-zone", "-fPIE", "-O2", "-Wall", "-Wextra",
    "-I$USER_DIR\include"
)

# Shared user runtime (crt0 + ComputiOS API)
$user_lib_objs = @()
foreach ($lib in @("crt0", "api")) {
    $out = "$USER_BUILD\$lib.o"
    & clang++ @USER_CXXFLAGS -c "$USER_DIR\lib\$lib.cpp" -o $out
    if ($LASTEXITCODE -ne 0) { exit 1 }
    $user_lib_objs += $out
}

# User applications
$user_apps = @("test_app")
foreach ($app in $user_apps) {
    $app_obj = "$USER_BUILD\$app.o"
    $app_elf = "$USER_BUILD\$app.elf"
    $app_bin = "$USER_BUILD\$app.bin"

    & clang++ @USER_CXXFLAGS -c "$USER_DIR\apps\$app\main.cpp" -o $app_obj
    if ($LASTEXITCODE -ne 0) { exit 1 }

    & ld.lld -T "$USER_DIR\user.ld" -o $app_elf @user_lib_objs $app_obj
    if ($LASTEXITCODE -ne 0) { exit 1 }

    & llvm-objcopy -O binary $app_elf $app_bin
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
$diskSizeBytes = 512MB
$fs = [System.IO.File]::Open($imgPath, [System.IO.FileMode]::Create, [System.IO.FileAccess]::ReadWrite)
try {
    $fs.SetLength($diskSizeBytes)
    Write-BytesAtSector $fs "$BUILD_DIR\stage1.bin" 0
    Write-BytesAtSector $fs "$BUILD_DIR\stage2.bin" 1
    Write-BytesAtSector $fs "$BUILD_DIR\kernel.bin" 33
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
        "-device", "ide-hd,drive=disk,bus=ahci.0"
    )
}