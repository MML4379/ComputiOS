#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <cpos.h>
#include <cpos/audio.hpp>

namespace {
    constexpr int WIN_W = 520;
    constexpr int WIN_H = 340;

    constexpr int PAD_W = 10;
    constexpr int PAD_H = 56;
    constexpr int BALL_SZ = 10;

    constexpr uint8_t KEY_W = 0x11;
    constexpr uint8_t KEY_S = 0x1F;
    constexpr uint8_t KEY_UP = 0x48;
    constexpr uint8_t KEY_DOWN = 0x50;
    constexpr uint8_t KEY_ESC = 0x01;

    void play_beep(int64_t audio_pid, uint64_t freq_hz, uint64_t dur_ms) {
        if (audio_pid <= 0) return;
        cpos::sys::IpcMessage msg{};
        msg.type = audio::MSG_TONE;
        msg.a0 = freq_hz;
        msg.a1 = dur_ms;
        cpos::sys::ipc_send(static_cast<uint32_t>(audio_pid), &msg);
    }
}

int main() {
    cpos::gui::Window win;
    if (!win.create("ComputiOS Pong (SDK Demo)", WIN_W, WIN_H)) {
        return 1;
    }

    int64_t audio_pid = cpos::sys::service_find(audio::SERVICE_NAME);
    bool keys[256] = {};

    float player_y = (WIN_H - PAD_H) * 0.5f;
    float cpu_y = (WIN_H - PAD_H) * 0.5f;
    float ball_x = WIN_W * 0.5f;
    float ball_y = WIN_H * 0.5f;
    float ball_vx = 210.0f;
    float ball_vy = 145.0f;

    int score_player = 0;
    int score_cpu = 0;

    uint64_t prev_ms = cpos::sys::uptime_ms();
    bool running = true;

    while (running) {
        cpos::sys::IpcMessage ev{};
        while (cpos::sys::ipc_recv(&ev, false) > 0) {
            if (ev.type == cpos::sys::MSG_WIN_CLOSE) {
                running = false;
            } else if (ev.type == cpos::sys::MSG_KEY_EVENT && ev.a0 < 256) {
                keys[ev.a0] = (ev.a1 != 0);
                if (ev.a0 == KEY_ESC && ev.a1 != 0) running = false;
            } else if (ev.type == cpos::sys::MSG_MOUSE_EVENT) {
                int32_t my = static_cast<int32_t>(ev.a1);
                player_y = static_cast<float>(my - PAD_H / 2);
            }
        }

        uint64_t now_ms = cpos::sys::uptime_ms();
        float dt = static_cast<float>(now_ms - prev_ms) * 0.001f;
        if (dt > 0.05f) dt = 0.05f;
        prev_ms = now_ms;

        if (keys[KEY_W] || keys[KEY_UP]) player_y -= 260.0f * dt;
        if (keys[KEY_S] || keys[KEY_DOWN]) player_y += 260.0f * dt;
        if (player_y < 36.0f) player_y = 36.0f;
        if (player_y > WIN_H - PAD_H - 8.0f) player_y = WIN_H - PAD_H - 8.0f;

        float cpu_target = ball_y - PAD_H * 0.5f;
        if (cpu_y + 4.0f < cpu_target) cpu_y += 190.0f * dt;
        else if (cpu_y - 4.0f > cpu_target) cpu_y -= 190.0f * dt;
        if (cpu_y < 36.0f) cpu_y = 36.0f;
        if (cpu_y > WIN_H - PAD_H - 8.0f) cpu_y = WIN_H - PAD_H - 8.0f;

        ball_x += ball_vx * dt;
        ball_y += ball_vy * dt;

        if (ball_y < 36.0f) {
            ball_y = 36.0f;
            ball_vy = -ball_vy;
            play_beep(audio_pid, 330, 25);
        } else if (ball_y + BALL_SZ > WIN_H - 8.0f) {
            ball_y = WIN_H - 8.0f - BALL_SZ;
            ball_vy = -ball_vy;
            play_beep(audio_pid, 330, 25);
        }

        // Player paddle collision (left)
        if (ball_vx < 0.0f && ball_x <= 20.0f + PAD_W && ball_x >= 16.0f &&
            ball_y + BALL_SZ >= player_y && ball_y <= player_y + PAD_H) {
            ball_x = 20.0f + PAD_W;
            ball_vx = -ball_vx * 1.04f;
            play_beep(audio_pid, 520, 35);
        }

        // CPU paddle collision (right)
        if (ball_vx > 0.0f && ball_x + BALL_SZ >= WIN_W - 20.0f - PAD_W &&
            ball_x + BALL_SZ <= WIN_W - 16.0f &&
            ball_y + BALL_SZ >= cpu_y && ball_y <= cpu_y + PAD_H) {
            ball_x = WIN_W - 20.0f - PAD_W - BALL_SZ;
            ball_vx = -ball_vx * 1.04f;
            play_beep(audio_pid, 440, 35);
        }

        // Scoring
        if (ball_x < 0.0f || ball_x > WIN_W) {
            if (ball_x < 0.0f) score_cpu++;
            else score_player++;
            play_beep(audio_pid, (ball_x < 0.0f) ? 180 : 660, 90);
            ball_x = WIN_W * 0.5f;
            ball_y = WIN_H * 0.5f;
            ball_vx = (ball_x < 0.0f) ? 210.0f : -210.0f;
        }

        // Render
        win.surface.clear(0xFF0F141D);
        win.surface.fill_rect(0, 0, WIN_W, 30, 0xFF182030);

        char hud[64];
        std::snprintf(hud, sizeof(hud), "YOU %d  -  %d CPU   [W/S or Mouse]", score_player, score_cpu);
        win.surface.draw_text(16, 8, hud, 0xFFE6EDF3, 2);

        for (int y = 38; y < WIN_H - 10; y += 16) {
            win.surface.fill_rect(WIN_W / 2 - 1, y, 2, 8, 0xFF2B3548);
        }

        win.surface.fill_rect(20, static_cast<int32_t>(player_y), PAD_W, PAD_H, 0xFF2F80ED);
        win.surface.fill_rect(WIN_W - 20 - PAD_W, static_cast<int32_t>(cpu_y), PAD_W, PAD_H, 0xFFEB5757);
        win.surface.fill_rect(static_cast<int32_t>(ball_x), static_cast<int32_t>(ball_y), BALL_SZ, BALL_SZ, 0xFFF2C94C);
        win.present();

        uint64_t frame_time = cpos::sys::uptime_ms() - now_ms;
        if (frame_time < 16) {
            usleep(static_cast<useconds_t>((16 - frame_time) * 1000));
        } else {
            cpos::sys::yield();
        }
    }

    return 0;
}
