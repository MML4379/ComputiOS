# ComputiOS
Computer Operating System, something I work on in the free time I have.
I don't have any idea where the name (more so the "i" in ComputiOS) came from, but it clicks.

## My goals for this OS
I want this operating system to be able to play Crab Rave on YouTube, while rendering a nice looking UI. This goal is definitely more than ambitious, but I believe with enough time I can meet that goal. It will be a 64-bit OS, targeted towards real, modern hardware.

## What I've built so far
- A custom BIOS bootloader that sets up long mode, paging, VBE video, and loads the kernel.
- A revised loader (`cposload`) that loads the kernel from the filesystem rather than just loading 33 sectors off the disk with `INT 0x13`
- A 64-bit higher-half kernel with GDT, TSS, IDT, exception handling, COM1 serial logging, and a PIC tick system.
- Physical memory manager (E820-based), virtual memory manager (4 GiB identity map + per-process address spaces), and a 256 MiB kernel heap.
- A device/driver manager (KDM) with PCI bus scanning that binds devices to drivers on boot.
- An AHCI SATA DMA driver for reading and writing disks (`disk0`, etc.), plus PS/2 keyboard and mouse drivers.
- A Virtual Filesystem (VFS) layer and **CPFS v2**, a custom journaling filesystem with real directory trees, block bitmaps, and a Write-Ahead Log (WAL) for atomic writes and crash replay.
- An ELF64 loader that loads and runs user-space executables directly from disk.
- A preemptive Ring 3 scheduler with process cleanup/reaping and address-space/SHM teardown on exit with thread support.
- A `syscall`/`sysretq` interface with per-process file descriptors, filesystem ops (`open`, `read`, `write`, `close`, `mkdir`, `readdir`), process management (`spawn`, `wait`, `exit`, `yield`), userspace memory (`mmap`/`munmap`), Shared Memory (`shm_create`/`shm_map`), and message-passing IPC (`ipc_send`/`ipc_recv`).
- A **Ring 3 Desktop Compositor** (`desktop.elf`) with dirty-rectangle rendering, shared-memory window blitting, Z-ordering, draggable windows, taskbar, launcher menu, and power controls.
- A **First-Boot Profile Wizard & Login Manager** (`login.elf`) supporting multi-user profiles, optional hashed passwords, session persistence, and logging out/switching users.
- Standalone Ring 3 apps (**Terminal** and **File Manager**) built on a shared userspace GUI toolkit.
- Local APIC timer with I/O APIC.
- A user-level driver model (capability-gated MMIO, port I/O, and IRQ-to-IPC forwarding).
- Red screen of death (its very similar to the Windows BSOD in terms of its purpose, in fact it was inspired by the Windows Vista/7 BSOD).
- AC97 Driver
- Very clean UI library
- A start to libc
- Settings App
- TrueType fonts
- Themes

## Current Work In Progress
- Object Manager

## What I'm planning to add in the future (in no particular order)
- Session Manager
- A fat32 driver
- Finishing libc
- More built-in userspace apps (`Notes`, `Settings`, etc.).
- A USB HID driver for keyboards, mice, controllers, and such.
- UEFI boot support (written myself, of course).
- Network Interface Device drivers, TCP/IP, and HTTP/TLS support.
- Audio/video encoding and decoding.
- And more, as I think of things to add or get requests to add things.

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
#### Windows 10/11
Open PowerShell in the root of the repository:

- To compile the kernel, user-space apps, and generate the disk image:
  ```powershell
  ./build.ps1
  ```
- To build and immediately boot ComputiOS in QEMU:
  ```powershell
  ./build.ps1 -Run
  ```
`build.ps1` handles cleaning/rebuilding into the `build/` directory and formatting the raw disk image with CPFS (v2) automatically.

#### Linux or MacOS
Open a terminal window in the root of the repository:

- Run the following
  ```bash
  make -j # build disk.img
  make run # build (if needed) and boot in QEMU
  make clean # remove the build folder (build/)
  ```
