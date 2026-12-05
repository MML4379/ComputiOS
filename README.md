# ComputiOS
Computer Operating System, something I work on in the free time I have.
I don't have any idea where the name (more so the "i" in ComputiOS) came from, but it clicks.

## My goals for this OS
I want this operating system to be able to play Crab Rave on YouTube, while rendering a nice looking UI. This goal is definitely more than ambitious, but I believe with enough time I can meet that goal. It will be a 64-bit OS, targeted towards real, modern hardware.

## What I've built so far
- A custom BIOS bootloader that sets up long mode, paging, video, and loads the kernel.
- A 64-bit higher-half kernel with GDT, TSS, IDT, exception handling, COM1 serial logging, and a PIC tick system.
- Physical memory manager (E820-based), virtual memory manager with per-process address spaces, and a 256 MiB kernel heap.
- A device/driver manager (KDM) with PCI bus scanning that binds devices to drivers on boot.
- An AHCI SATA DMA driver for reading and writing disks (`disk0`, etc.), plus PS/2 keyboard and mouse drivers.
- A Virtual Filesystem (VFS) layer and CPFS v1, a custom journaling filesystem with a Write-Ahead Log (WAL) for atomic writes and crash replay.
- An ELF64 loader that loads and runs user-space executables directly from disk.
- A preemptive Ring 3 scheduler with process cleanup/reaping and address-space teardown on exit.
- A `syscall`/`sysretq` interface with per-process file descriptors (`open`, `read`, `write`, `close`, `spawn`, `wait`, `exit`).
- A 32-bit framebuffer software GUI renderer with basic draggable windows.

## What I'm planning to add in the future (in no particular order)
- CPFS v2 with real directory trees, long filenames/paths, block bitmaps, and large file/volume support.
- A Ring 3 window/desktop manager and user-level driver support.
- A FAT32 driver, userspace memory allocation (`mmap`), and a standard `libc` for porting existing apps.
- Thread support in the scheduler and an upgraded tick system using the APIC.
- A USB HID driver for keyboards, mice, controllers, and such.
- UEFI boot support (written myself, of course).
- Network Interface Device drivers, TCP/IP, and HTTP/TLS support.
- Audio/video encoding and decoding.
- And more, as I think of things to add or get requests to add things.

## How to build and run (Windows)

### Prerequisites
Make sure the following tools are installed and available in your system `PATH`:
- **LLVM / Clang** (`clang++` and `ld.lld` targeting `x86_64-unknown-none-elf`)
- **NASM** (`nasm`) for assembling the bootloader and kernel assembly files
- **QEMU** (`qemu-system-x86_64`) for running the OS image
- **PowerShell** (included with Windows)

### Building and Running
Open PowerShell in the root of the repository:

- To compile the kernel, user-space apps, and generate the disk image:
  ```powershell
  ./build.ps1
  ```
- To build and immediately boot ComputiOS in QEMU:
  ```powershell
  ./build.ps1 -Run
  ```
`build.ps1` handles cleaning/rebuilding into the `build/` directory and formatting the raw disk image with CPFS automatically.

Linux/MacOS build instructions are coming soon, but I am more focused on getting the OS closer and closer to the goal. When I get CPFS v2 and the desktop manager going, I will start publishing compiled releases that you can run in a VM or on a USB drive with a legacy BIOS-supported computer.
