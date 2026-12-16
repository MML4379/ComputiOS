# Getting Started with the ComputiOS SDK (v0.3.0)

ComputiOS provides a self-contained userspace SDK consisting of a C99/POSIX-subset standard library (`libc.a`), C++ wrapper headers (`<cstdio>`, `<cstdlib>`, `<cmath>`, etc.), and native C++ headers (`<cpos.h>`) for windowing, graphics, UI theming, TrueType fonts, audio, and system calls.

---

## 1. Prerequisites

Install LLVM/Clang and LLD on Windows, macOS, or Linux:
* **`clang`** / **`clang++`** (x86_64 ELF target support is built into stock LLVM)
* **`ld.lld`** (LLVM ELF linker)
* **`llvm-ar`** (only required when building the OS itself)

Build ComputiOS once from the repository root to generate the standalone SDK distribution in `build/sdk/` and the persistent FAT32 data drive in `build/fat32.vhd`:

```bash
python3 build.py
```

This produces the following SDK layout:

```text
build/sdk/
├── include/            # Standard C, C++, POSIX shim, and cpos/* headers
└── lib/
    ├── crt0.o          # Startup runtime (_start, .init_array, main dispatch)
    ├── libc.a          # Standard C library + ComputiOS UI/Font/API runtime
    └── user.ld         # Userspace ELF linker script (base 0x0000008000000000)
```

---

## 2. Writing Your First App

Both plain C (`int main(int argc, char** argv)`) and C++ (`int main()` or `int main(int argc, char** argv)`) entry points are supported automatically by `crt0.o`.

Create `hello.cpp`:

```cpp
#include <cstdio>
#include <cpos.h>

int main() {
    std::printf("Hello from ComputiOS PID %lld! Uptime: %llu ms\n",
                (long long)cpos::sys::getpid(),
                (unsigned long long)cpos::sys::uptime_ms());

    cpos::gui::Window win;
    if (!win.create("Hello ComputiOS", 360, 140)) {
        return 1;
    }

    win.surface.clear(0xFF141820);
    win.surface.draw_rect(12, 12, 336, 116, 0xFF2F80ED);
    win.surface.draw_text(28, 56, "Hello, ComputiOS 0.3.0!", 0xFFE6EDF3, 2);
    win.present();

    cpos::sys::IpcMessage ev{};
    for (;;) {
        while (cpos::sys::ipc_recv(&ev, true) > 0) {
            if (ev.type == cpos::sys::MSG_WIN_CLOSE) {
                return 0;
            }
        }
    }
}
```

---

## 3. Required Compiler & Linker Flags

ComputiOS userspace runs in 64-bit long mode (`x86_64-unknown-none-elf`) without a red zone. Compile and link against `build/sdk/`:

```bash
# Compile C++ source (for plain .c files, use clang with -std=gnu11 and omit -fno-exceptions -fno-rtti)
clang++ --target=x86_64-unknown-none-elf \
  -std=gnu++17 -ffreestanding -fno-exceptions -fno-rtti \
  -mstackrealign -mno-red-zone -fPIE -O2 \
  -Ibuild/sdk/include \
  -c hello.cpp -o hello.o

# Link standalone ELF binary
ld.lld -T build/sdk/lib/user.ld \
  build/sdk/lib/crt0.o hello.o build/sdk/lib/libc.a \
  -o hello.elf
```

| Flag | Purpose |
| --- | --- |
| `--target=x86_64-unknown-none-elf` | Targets bare-metal 64-bit System V ELF ABI (even when compiling on Windows or macOS). |
| `-ffreestanding` | Prevents host OS headers/runtime assumptions from leaking into the binary. |
| `-fno-exceptions -fno-rtti` | C++ only; ComputiOS does not link `libcxxabi` stack unwinding tables. |
| `-mno-red-zone` | Mandatory on x86_64 ComputiOS to keep stack frames safe across interrupts/syscalls. |
| `-mstackrealign` | Guarantees 16-byte SSE stack alignment across entry points and callbacks. |
| `-fPIE` | Generates position-independent code matching the `user.ld` memory layout. |

---

## 4. Sideloading & Running Without Rebuilding the OS

You do **not** need to rebuild `disk.img` to test your app. ComputiOS mounts `build/fat32.vhd` as drive **`2:/`**:

1. **Mount `build/fat32.vhd` on your host OS:**
   * **Windows:** Double-click `build\fat32.vhd` in File Explorer (or run `Mount-DiskImage -ImagePath ".\build\fat32.vhd"` in PowerShell). Copy `hello.elf` onto the `CPOSDATA` drive, then **right-click → Eject** the drive before starting QEMU.
   * **Linux / macOS:** Mount partition 1 (offset `2048 * 512 = 1048576` bytes) or use `mcopy -i build/fat32.vhd@@1M hello.elf ::/hello.elf`.
2. **Boot ComputiOS:**
   ```bash
   python3 build.py --run
   ```
3. **Launch your binary:** Open **File Manager**, select **`New Volume (2:/)`**, and open `hello.elf` (or spawn `2:/hello.elf` from Terminal / `cpos::sys::spawn("2:/hello.elf")`).

> **Bundling built-in apps:** If you are developing inside the ComputiOS source tree, placing `base/apps/<your_app>/main.cpp` will automatically compile, link, and pack it into `1:/apps/ComputiOS/<YourApp>/<your_app>.elf` on the next `python3 build.py`.
