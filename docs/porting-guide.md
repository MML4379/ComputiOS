# Porting Existing C/C++ Software to ComputiOS

ComputiOS v0.3.0 is designed so portable single-threaded C and C++ codebases (such as `doomgeneric`, retro emulators, Lua, `stb_*` single-header libraries, and custom 2D engines) compile with minimal platform glue.

---

## 1. Compiler Setup for Cross-Compiling Ports

Point the project's `Makefile` or build script at the ComputiOS SDK:

```makefile
SDK     := /path/to/ComputiOS/build/sdk
CC      := clang
CXX     := clang++
LD      := ld.lld

COMMON_FLAGS := --target=x86_64-unknown-none-elf -ffreestanding \
                -mstackrealign -mno-red-zone -fPIE -O2 \
                -D__computios__ -I$(SDK)/include

CFLAGS   := $(COMMON_FLAGS) -std=gnu11
CXXFLAGS := $(COMMON_FLAGS) -std=gnu++17 -fno-exceptions -fno-rtti
LDFLAGS  := -T $(SDK)/lib/user.ld
```

Link object files in order: `$(SDK)/lib/crt0.o <your_objs.o>$(SDK)/lib/libc.a`.

---

## 2. Platform Mapping Cheat Sheet (e.g., `doomgeneric` / SDL1 Shims)

When porting a game or engine that asks for 5–6 platform callbacks, map them as follows:

| Engine Callback | ComputiOS Equivalent |
| --- | --- |
| `Init(w, h)` | `win.create("Title", w, h)` |
| `DrawFrame(argb_buf)` | `memcpy(win.surface.pixels, argb_buf, w * h * 4); win.present();` |
| `GetTicksMs()` | `cpos::sys::uptime_ms()` (or `clock()`) |
| `SleepMs(ms)` | `usleep(ms * 1000)` |
| `PollKey(&key, &down)` | `cpos::sys::ipc_recv(&msg, false)` checking `MSG_KEY_EVENT` (`msg.a0`, `msg.a1`) and `MSG_WIN_CLOSE` |
| `SubmitAudio(pcm48k)` | Copy 48 kHz 16-bit stereo frames into SHM and send `audio::MSG_PLAY_SHM` to `service_find("audio")` |

---

## 3. Known Environment Differences & Tips

1. **Always use explicit volume paths (`1:/` or `2:/`) for assets:**
   ComputiOS does not maintain a mutable per-process working directory (`getcwd`/`chdir`). If a port opens `"doom1.wad"` or `"assets/level1.dat"`, prefix it with `"2:/"` (e.g., `"2:/doom1.wad"`) or provide a tiny path helper before calling `fopen()`.
2. **File rename:**
   `rename()` currently returns `ENOSYS`. To atomically update a save file, open and overwrite it directly with `"wb"`.
3. **Single-threaded process model:**
   Each `.elf` runs as a single thread of execution (`fork()` and `pthread_create()` are not supported; spawn helper processes with `cpos::sys::spawn()` and communicate via SHM + IPC).
4. **C++ Exceptions, RTTI & STL:**
   Compile C++ ports with `-fno-exceptions -fno-rtti`. The C library and `<c*>` C++ headers (`<cstdio>`, `<cstdlib>`, `<cmath>`, `<cstring>`, etc.) are included, while heavy hosted STL containers (`<vector>`, `<iostream>`) are omitted—use custom arenas, C arrays, or header-only freestanding containers.
5. **Serial Debugging:**
   `printf(...)` and `fprintf(stderr, ...)` write straight to `COM1` (`-serial stdio` in QEMU), making `printf` debugging effortless even while a graphical window is running full speed.
