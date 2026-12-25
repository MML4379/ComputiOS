# ComputiOS
Computer Operating System, something I work on in the free time I have.
I started this in 2024 because it was always a passion of mine to build my own OS, and now that I know what I am doing, its been my passion project.
I don't have any idea where the name (more so the "i" in ComputiOS) came from, but it clicks.

[Website](https://computios.web.app)

## My goals for this OS
I want this operating system to be able to play Crab Rave on YouTube, while rendering a nice looking UI. This goal is definitely more than ambitious, but I believe with enough time I can meet that goal. It will be a 64-bit OS, targeted towards real, modern hardware.

You can see the roadmap at: [computios.web.app/#roadmap](https://computios.web.app/#roadmap)

## What I've built so far
- A custom BIOS/UEFI bootloader (cposload) with a built-in mini CPFS driver to load the kernel from the filesystem.
- A 64-bit higher-half kernel with GDT, TSS, IDT, exception handling, COM1 serial logging, and a APIC tick system.
- Physical memory manager (E820-based), virtual memory manager (4 GiB identity map + per-process address spaces), and a 256 MiB kernel heap.
- A device/driver manager (KDM) with PCI bus scanning that binds devices to drivers on boot.
- An AHCI SATA DMA driver for reading and writing disks (`disk0`, etc.), plus PS/2 keyboard and mouse drivers.
- A Virtual Filesystem (VFS) layer and CPFS v2, a custom journaling filesystem with real directory trees, block bitmaps, and a Write-Ahead Log (WAL) for atomic writes and crash replay.
- An ELF64 loader that loads and runs user-space executables directly from disk.
- A preemptive Ring 3 scheduler with process cleanup/reaping and address-space/SHM teardown on exit with thread support.
- A `syscall`/`sysretq` interface with per-process file descriptors, filesystem ops (`open`, `read`, `write`, `close`, `mkdir`, `readdir`), process management (`spawn`, `wait`, `exit`, `yield`), userspace memory (`mmap`/`munmap`), Shared Memory (`shm_create`/`shm_map`), and message-passing IPC (`ipc_send`/`ipc_recv`).
- A custom Desktop Compositor (`desktop.elf`) with dirty-rectangle rendering, shared-memory window blitting, Z-ordering, draggable windows, taskbar, launcher menu, and power controls.
- A First-Boot Profile Wizard & Login Manager (`login.elf`) supporting multi-user profiles, optional hashed passwords, session persistence, and logging out/switching users.
- Standalone Ring 3 apps (Terminal and File Manager) built on a shared userspace GUI toolkit.
- Local APIC timer with I/O APIC.
- A user-level driver model (capability-gated MMIO, port I/O, and IRQ-to-IPC forwarding).
- Red screen of death (it's very similar to the Windows BSOD in terms of its purpose, in fact it was inspired by the Windows Vista/7 BSOD).
- AC97 Driver
- Very clean UI library
- Settings App
- TrueType fonts
- Themes
- Full libc/c++ support
- System monitor (sysmon.elf)
- Symmetric Multiprocessing
- Object Manager
- Text Editor
- Window Snap/Minimize
- Clipboard
- Real Hardware Support
- xHCI support
- USB Support
- PCI-E MSI/MSI-X

## Current Work In Progress
- More real hardware support
- Boot Menu + Boot Configuration File

## What I'm planning to add in the future (in a loosely straight order)
- Window resizing
- NVMe
- Intel HDA
- VirtIO-Net/e1000e/r8169 drivers
- TCP/IP support
- DHCP support
- DNS support
- CSPRNG entropy
- RTC + NTP clock sync
- TLS 1.3 support
- HTTP/HTTPS support
- Image decoding
- FFmpeg
- A/V Sync
- DASH/HLS streaming
- Bootable USB image
- Real Hardware Support

## Future Apps
- Text Editor, Calculator
- Device Manager, Revised File Manager, Sound/Storage Managers
- Terminal Network Tools, App Downloader
- Clock, Calendar, Docs Viewer
- Media Player, Image Viewer, Screenshot tool
- Installer, First Boot Setup
- Web Browser, App Launcher

## How to build and run 

### Prerequisites
#### Windows 10/11
Make sure the following tools are installed and available in your system `PATH`:
- **LLVM / Clang** (`clang++` and `ld.lld` targeting `x86_64-unknown-none-elf`)
- **NASM** (`nasm`) for assembling the bootloader and kernel assembly files
- **QEMU** (`qemu-system-x86_64`) for running the OS image
- **PowerShell** (included with Windows)

#### Linux or MacOS
All of the tools (with the exception of Powershell) stay the same. However, if you are on MacOS, you will need to install Homebrew.
- **Ubuntu/Debian**: `sudo apt install clang lld llvm nasm qemu-system-x86 python3 make`
- **Arch Linux**: `sudo pacman -S clang lld llvm nasm qemu python make`
- **MacOS (Homebrew)**: `brew install llvm nasm qemu python make`

### Building and Running
The ComputiOS Build System relies entirely on Python so it can be built on most major OSes with ease.
- To Build+Run:
```bash
python3 build.py --run
```
- To clean build directory:
```bash
python3 build.py --clean
```
