# Building Graphical Apps & Games

ComputiOS gives graphical applications direct CPU access to a shared-memory 32-bit pixel buffer (`0xAARRGGBB`) managed by the desktop compositor, paired with non-blocking IPC input events, 1 ms monotonic timing, and an AC'97 audio service.

---

## 1. Creating a Window & Drawing Pixels

Include `<cpos/window.hpp>` (or `<cpos.h>`). `cpos::gui::Window::create(title, width, height)` allocates a shared-memory framebuffer (`w * h * 4` bytes), maps it into your process, and registers the window with the compositor (`cpos::sys::IPC_COMPOSITOR`).

```cpp
cpos::gui::Window win;
if (!win.create("My Game", 640, 480)) {
    return 1;
}
```

### Direct Pixel Access & Built-In `Surface` Primitives

`win.surface` exposes:
* `uint32_t* pixels` — Linear row-major pixel array in **`0xFFRRGGBB`** format (`pixels[y * win.surface.stride + x]`).
* `int32_t w, h, stride` — Dimensions in pixels (`stride == w`).
* `surface.clear(0xFF10141C)` — Fills the surface (respecting clipping bounds).
* `surface.fill_rect(x, y, rw, rh, 0xFF2F80ED)` — Clipped solid rectangle.
* `surface.draw_rect(x, y, rw, rh, 0xFFFFFFFF)` — 1px rectangle outline.
* `surface.draw_text(x, y, "SCORE: 100", 0xFFFFFFFF, scale)` — Fast built-in 5x7 bitmap font renderer (`6 * scale` px advance per character).
* `surface.set_clip(x0, y0, x1, y1)` — Restricts subsequent drawing calls to a sub-rectangle.

After rendering a frame into `win.surface.pixels`, flush it to the desktop compositor with:

```cpp
win.present();
```

---

## 2. Theme System, Widgets & TrueType Fonts (`cpos::ui`)

For desktop utilities that match the native ComputiOS look and feel, include `<cpos/ui.hpp>`:

```cpp
#include <cpos/ui.hpp>

cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
cpos::ui::load_appearance(&mode, &accent);
cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

// Draw themed cards, buttons, alpha-blended overlays, and list rows:
cpos::ui::draw_card(win.surface, nullptr, pal, 16, 16, 300, 180, "Status");
cpos::ui::draw_button(win.surface, nullptr, pal, 32, 140, 110, 32, "Launch", hovered, active);
cpos::ui::fill_alpha(win.surface, 0, 0, win.surface.w, 28, pal.bar_bg, 220);
```

 System TrueType fonts live at:
* UI proportional font: `1:/cpos/system/fonts/ui.ttf`
* Monospace font: `1:/cpos/system/fonts/terminal.ttf`

Pass a loaded `cpos::TrueTypeFont*` to `cpos::ui::draw_label()` / `measure_label()` (or `nullptr` to fall back to the built-in bitmap font).

---

## 3. Handling Input Events

The compositor delivers keyboard, mouse, and window-close messages to your process's IPC queue.

* **GUI Apps (event-driven):** Call `cpos::sys::ipc_recv(&msg, true)` to sleep until input arrives.
* **Real-Time Games (60 FPS loop):** Call `cpos::sys::ipc_recv(&msg, false)` in a `while` loop to drain all pending input without blocking.

### Event Payload Reference

| `msg.type` | Fields | Description |
| --- | --- | --- |
| `MSG_WIN_CLOSE` (`4`) | `a0 = win_id` | User clicked the window's close button (`X`). Exit cleanly. |
| `MSG_KEY_EVENT` (`5`) | `a0 = scancode`, `a1 = pressed` | PS/2 Set 1 make scancode (`pressed`: `1` = down, `0` = released). |
| `MSG_MOUSE_EVENT` (`6`) | `a0 = local_x`, `a1 = local_y`, `a2 = buttons`, `a3 = clicked` | Window-local cursor coordinates (`int32_t`), held button bitmask (`bit 0` = left, `bit 1` = right), and click edge flag. |

### Common PS/2 Set 1 Scancodes & Text Input

Translate typing scancodes to ASCII with `cpos::gui::scancode_to_ascii(code, shift_held)`, or track raw key state in a boolean array (`bool keys[256]`) for games:

* **Movement:** `W` = `0x11`, `A` = `0x1E`, `S` = `0x1F`, `D` = `0x20`
* **Arrows:** `Up` = `0x48`, `Left` = `0x4B`, `Right` = `0x4D`, `Down` = `0x50`
* **Actions:** `Space` = `0x39`, `Enter` = `0x1C`, `Esc` = `0x01`, `Backspace` = `0x0E`, `LShift` = `0x2A`, `RShift` = `0x36`

---

## 4. Real-Time Game Loop & Frame Pacing

Use `cpos::sys::uptime_ms()` (or standard C `clock()` / `usleep()` from `<time.h>` and `<unistd.h>`) for smooth 1 ms-granularity delta timing:

```cpp
uint64_t prev_ms = cpos::sys::uptime_ms();
constexpr uint64_t FRAME_MS = 16; // ~60 FPS

bool running = true;
while (running) {
    cpos::sys::IpcMessage ev{};
    while (cpos::sys::ipc_recv(&ev, false) > 0) {
        if (ev.type == cpos::sys::MSG_WIN_CLOSE) running = false;
        if (ev.type == cpos::sys::MSG_KEY_EVENT && ev.a0 < 256) {
            keys[ev.a0] = (ev.a1 != 0);
        }
    }

    uint64_t now_ms = cpos::sys::uptime_ms();
    float dt = (now_ms - prev_ms) * 0.001f;
    if (dt > 0.1f) dt = 0.1f; // clamp spiral of death
    prev_ms = now_ms;

    update_game(dt);
    render_game(win.surface);
    win.present();

    uint64_t elapsed = cpos::sys::uptime_ms() - now_ms;
    if (elapsed < FRAME_MS) {
        usleep((useconds_t)((FRAME_MS - elapsed) * 1000));
    } else {
        cpos::sys::yield();
    }
}
```

---

## 5. Playing Sound Effects & PCM Audio

Include `<cpos/audio.hpp>`. Look up the userspace audio driver PID once via `cpos::sys::service_find(audio::SERVICE_NAME)`:

### Quick Synth Tone (`audio::MSG_TONE`)
```cpp
int64_t audio_pid = cpos::sys::service_find(audio::SERVICE_NAME);
if (audio_pid > 0) {
    cpos::sys::IpcMessage sfx{};
    sfx.type = audio::MSG_TONE;
    sfx.a0 = 440; // Frequency in Hz
    sfx.a1 = 80;  // Duration in milliseconds
    cpos::sys::ipc_send((uint32_t)audio_pid, &sfx);
}
```

### Streaming Custom Audio Buffers (`audio::MSG_PLAY_SHM`)
For music, `.wav` samples, or software mixers, allocate a shared memory buffer containing **48,000 Hz, 16-bit signed little-endian stereo PCM** (`int16_t` interleaved `L, R, L, R`):

```cpp
size_t pcm_bytes = num_frames * 2 * sizeof(int16_t);
int64_t pcm_shm = cpos::sys::shm_create(pcm_bytes);
auto* samples = static_cast<int16_t*>(cpos::sys::shm_map(pcm_shm));

// Fill samples[0..num_frames*2 - 1] ...

if (audio_pid > 0) {
    cpos::sys::IpcMessage play{};
    play.type = audio::MSG_PLAY_SHM;
    play.a0 = (uint64_t)pcm_shm;
    play.a1 = (uint64_t)pcm_bytes;
    cpos::sys::ipc_send((uint32_t)audio_pid, &play);
}
```
