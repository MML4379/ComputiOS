#pragma once
#include <stdint.h>

namespace audio {
    constexpr const char* SERVICE_NAME = "audio";

    // IPC message types
    constexpr uint32_t MSG_TONE = 200; // a0 = freq_hz, a1 = duration_ms
    constexpr uint32_t MSG_PLAY_SHM = 201; // a0 = shm_id, a1 = byte_len (48kHz 16-bit stereo PCM)
    constexpr uint32_t MSG_SET_VOLUME = 0x4102; // a0 = volume (0..100)
    constexpr uint32_t MSG_SET_MUTE = 0x4103; // a0 = 1 (muted) or 0 (unmuted)
    constexpr uint32_t MSG_PING = 0x4104; // request status heartbeat
    constexpr uint32_t MSG_PONG = 0x4105; // reply: a0 = volume (0..100), a1 = muted (0/1)
}