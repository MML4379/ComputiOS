#pragma once
#include <stdint.h>

namespace audio {
    constexpr const char* SERVICE_NAME = "audio";

    // IPC message types
    constexpr uint32_t MSG_TONE = 200; // a0 = freq_hz, a1 = duration_ms
    constexpr uint32_t MSG_PLAY_SHM = 201; // a0 = shm_id, a1 = byte_len (48kHz 16-bit stereo PCM)
}