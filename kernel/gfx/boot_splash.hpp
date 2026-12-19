#pragma once
#include <stdint.h>

namespace boot_splash {
    // Clears screen to black, draws the centered logo, and draws the empty progress bar.
    // pitch_bytes is the framebuffer scanline stride in bytes.
    void init(uint32_t* lfb, uint32_t width, uint32_t height, uint32_t pitch_bytes);

    // Updates the progress bar fill (0..100) without redrawing the screen or logo.
    void set_progress(uint32_t percent);
}