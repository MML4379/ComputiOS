#include <stdint.h>
#include <cpos/syscall.hpp>
#include <cpos/audio.hpp>
#include <cpos_driver_abi.hpp>

namespace {
    // Syscall numbers from kernel table[]
    constexpr uint64_t SYS_WRITE = 1;
    constexpr uint64_t SYS_SHM_MAP = 19;
    constexpr uint64_t SYS_IPC_RECV = 21;
    constexpr uint64_t SYS_YIELD = 23;

    // AC97 Mixer (BAR0 / NAMBAR) registers
    constexpr uint16_t NAM_RESET = 0x00;
    constexpr uint16_t NAM_MASTER_VOL = 0x02;
    constexpr uint16_t NAM_PCM_VOL = 0x18;
    constexpr uint16_t NAM_EXT_AUDIO_CTRL = 0x2A;
    constexpr uint16_t NAM_FRONT_DAC_RATE = 0x2C;

    // AC97 Bus Master (BAR1 / NABMBAR) registers
    constexpr uint16_t NABM_PO_BDBAR = 0x10;
    constexpr uint16_t NABM_PO_CIV = 0x14;
    constexpr uint16_t NABM_PO_LVI = 0x15;
    constexpr uint16_t NABM_PO_SR = 0x16;
    constexpr uint16_t NABM_PO_CR = 0x1B;
    constexpr uint16_t NABM_GLOB_CNT = 0x2C;

    constexpr uint16_t SR_DCH = 1u << 0; // DMA controller halted
    constexpr uint8_t CR_RPBM = 1u << 0; // Run/Pause bus master
    constexpr uint8_t CR_RR = 1u << 1; // Reset registers

    constexpr uint32_t SAMPLE_RATE = 48000;
    constexpr uint32_t BUF_BYTES = 4096;
    constexpr uint32_t BUF_SAMPLES = BUF_BYTES / 2; // 2048 16-bit samples
    constexpr uint32_t BUF_FRAMES = BUF_BYTES / 4; // 1024 stereo frames
    constexpr uint32_t NUM_DMA_BUFS = 12; // 12 pages

    struct Ac97BdlEntry {
        uint32_t phys_addr;
        uint16_t samples;
        uint16_t flags;
    } __attribute__((packed));

    struct AudioIpcMsg {
        uint32_t sender_pid;
        uint32_t type;
        uint64_t a0;
        uint64_t a1;
        uint64_t a2;
        uint64_t a3;
    };

    struct ShmCacheEntry {
        uint64_t shm_id;
        const int16_t* ptr;
        bool used;
    };

    // 64-entry integer sine table (amplitude 14000, no FPU/SSE needed)
    constexpr int16_t SIN_LUT[64] = {
        0, 1372, 2731, 4064, 5358, 6600, 7778, 8881,
        9899, 10822, 11641, 12347, 12934, 13397, 13731, 13933,
        14000, 13933, 13731, 13397, 12934, 12347, 11641, 10822,
        9899, 8881, 7778, 6600, 5358, 4064, 2731, 1372,
        0, -1372, -2731, -4064, -5358, -6600, -7778, -8881,
        -9899, -10822, -11641, -12347, -12934, -13397, -13731, -13933,
        -14000, -13933, -13731, -13397, -12934, -12347, -11641, -10822,
        -9899, -8881, -7778, -6600, -5358, -4064, -2731, -1372
    };

    uint16_t g_nambar = 0;
    uint16_t g_nabmbar = 0;
    Ac97BdlEntry* g_bdl = nullptr;
    uint64_t g_bdl_phys = 0;
    int16_t* g_pcm_va[NUM_DMA_BUFS] = {};
    uint64_t g_pcm_phys[NUM_DMA_BUFS] = {};

    // Persistent streaming ring state
    uint32_t g_bdl_head = 0;
    bool g_dma_active = false;

    int32_t g_volume = 75;
    bool g_muted = false;

    void apply_mixer_volume() {
        if (g_nambar == 0) return;
        if (g_muted || g_volume <= 0) {
            // Bit 15 = Mute, 0x1F1F = max attenuation
            cpos::sys::port_out(g_nambar + NAM_MASTER_VOL, 2, 0x9F1Fu);
            return;
        }
        int32_t vol = (g_volume > 100) ? 100 : g_volume;
        uint16_t att = (uint16_t)(((100 - vol) * 31 + 50) / 100);
        uint16_t reg = (uint16_t)((att << 8) | att);
        cpos::sys::port_out(g_nambar + NAM_MASTER_VOL, 2, reg);
    }

    void load_initial_audio_cfg() {
        int64_t fd = cpos::sys::open("1:/cpos/system/audio.cfg", cpos::sys::O_READ);
        if (fd < 0) return;
        char buf[64] = {};
        int64_t n = cpos::sys::read((uint64_t)fd, buf, sizeof(buf) - 1);
        cpos::sys::close((uint64_t)fd);
        if (n <= 0) return;
        buf[n] = '\0';

        g_muted = (buf[0] == '0');
        for (int i = 0; buf[i]; i++) {
            if (buf[i] == 'v' && buf[i + 1] == 'o' && buf[i + 2] == 'l' && buf[i + 3] == '=') {
                int32_t v = 0;
                const char* p = buf + i + 4;
                if (*p >= '0' && *p <= '9') {
                    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
                    if (v < 0) v = 0;
                    if (v > 100) v = 100;
                    g_volume = v;
                }
                break;
            }
        }
    }

    constexpr int SHM_CACHE_SIZE = 32;
    ShmCacheEntry g_shm_cache[SHM_CACHE_SIZE] = {};
    int g_shm_cache_evict = 0;

    static const CposUdmHeader g_udm_meta CPOS_UDM_SECTION = {
        CPOS_UDM_MAGIC, CPOS_UDM_ABI_VERSION, 2, "ac97", {
            cpos_udm_pci_vid_did(0x8086, 0x2415, 10), // t2 - Intel 82801AA (QEMU)
            cpos_udm_pci_class(0x04, 0x01, CPOS_PCI_ANY_CLASS, 0), // t4 - Generic AC97 audio
        }
    };

    void log(const char* s) {
        uint64_t len = 0;
        while (s[len]) len++;
        cpos::sys::syscall5(SYS_WRITE, 1, reinterpret_cast<uint64_t>(s), len);
    }

    void yield_cpu() {
        cpos::sys::syscall5(SYS_YIELD);
    }

    const int16_t* map_shm_cached(uint64_t shm_id) {
        for (int i = 0; i < SHM_CACHE_SIZE; ++i) {
            if (g_shm_cache[i].used && g_shm_cache[i].shm_id == shm_id) {
                return g_shm_cache[i].ptr;
            }
        }
        int64_t ptr = cpos::sys::syscall5(SYS_SHM_MAP, shm_id);
        if (ptr <= 0) return nullptr;

        int slot = -1;
        for (int i = 0; i < SHM_CACHE_SIZE; ++i) {
            if (!g_shm_cache[i].used) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            slot = g_shm_cache_evict;
            g_shm_cache_evict = (g_shm_cache_evict + 1) % SHM_CACHE_SIZE;
        }
        g_shm_cache[slot] = { shm_id, reinterpret_cast<const int16_t*>(ptr), true };
        return g_shm_cache[slot].ptr;
    }

    void reset_pcm_out() {
        cpos::sys::port_out(g_nabmbar + NABM_PO_CR, 1, 0);
        cpos::sys::port_out(g_nabmbar + NABM_PO_CR, 1, CR_RR);
        for (int i = 0; i < 10000; i++) {
            if ((cpos::sys::port_in(g_nabmbar + NABM_PO_CR, 1) & CR_RR) == 0) break;
        }
        cpos::sys::port_out(g_nabmbar + NABM_PO_SR, 2, 0x001C);
        cpos::sys::port_out(g_nabmbar + NABM_PO_BDBAR, 4, (uint32_t)g_bdl_phys);
        g_bdl_head = 0;
        g_dma_active = false;
    }

    bool init_ac97() {
        int64_t bdf = cpos::sys::pci_find(0x0401);
        if (bdf < 0) {
            log("AC97: no PCI audio device found (class 04:01)\n");
            return false;
        }

        uint32_t cmd = (uint32_t)cpos::sys::pci_cfg_read((uint64_t)bdf, 0x04, 2);
        cpos::sys::pci_cfg_write((uint64_t)bdf, 0x04, 2, cmd | 0x0005u);

        uint32_t bar0 = (uint32_t)cpos::sys::pci_cfg_read((uint64_t)bdf, 0x10, 4);
        uint32_t bar1 = (uint32_t)cpos::sys::pci_cfg_read((uint64_t)bdf, 0x14, 4);
        g_nambar = (uint16_t)(bar0 & ~0x3u);
        g_nabmbar = (uint16_t)(bar1 & ~0x3u);

        if (g_nambar == 0 || g_nabmbar == 0) {
            log("AC97: invalid PCI BARs\n");
            return false;
        }

        // Cold reset AC97 link
        cpos::sys::port_out(g_nabmbar + NABM_GLOB_CNT, 4, 0x00000002u);
        for (volatile int i = 0; i < 200000; i++) {}

        // Reset mixer, lock 48 kHz Front DAC rate, unmute Master + PCM Out
        cpos::sys::port_out(g_nambar + NAM_RESET, 2, 0x0000);
        cpos::sys::port_out(g_nambar + NAM_EXT_AUDIO_CTRL, 2, 0x0001);
        cpos::sys::port_out(g_nambar + NAM_FRONT_DAC_RATE, 2, SAMPLE_RATE);
        cpos::sys::port_out(g_nambar + NAM_MASTER_VOL, 2, 0x0202);
        cpos::sys::port_out(g_nambar + NAM_PCM_VOL, 2, 0x0404);

        g_bdl = reinterpret_cast<Ac97BdlEntry*>(cpos::sys::alloc_dma_page(&g_bdl_phys));
        if (!g_bdl || g_bdl_phys >= 0x100000000ULL) {
            log("AC97: failed to allocate BDL DMA page\n");
            return false;
        }

        for (uint32_t i = 0; i < NUM_DMA_BUFS; i++) {
            g_pcm_va[i] = reinterpret_cast<int16_t*>(cpos::sys::alloc_dma_page(&g_pcm_phys[i]));
            if (!g_pcm_va[i] || g_pcm_phys[i] >= 0x100000000ULL) {
                log("AC97: failed to allocate PCM DMA page\n");
                return false;
            }
        }

        for (uint32_t i = 0; i < 32; i++) {
            g_bdl[i].phys_addr = (uint32_t)g_pcm_phys[i % NUM_DMA_BUFS];
            g_bdl[i].samples = (uint16_t)BUF_SAMPLES;
            g_bdl[i].flags = 0;
        }

        reset_pcm_out();
        log("AC97: initialized cleanly\n");
        return true;
    }

    // Gapless non-blocking queue onto the live AC97 BDL ring!
    void queue_pcm_frames(const int16_t* samples, uint32_t total_frames) {
        if (!samples || total_frames == 0) return;

        uint32_t sr = cpos::sys::port_in(g_nabmbar + NABM_PO_SR, 2);
        if (!g_dma_active || (sr & SR_DCH) != 0) {
            reset_pcm_out();
        }

        uint32_t frames_sent = 0;
        while (frames_sent < total_frames) {
            if (g_dma_active) {
                while (true) {
                    uint32_t cur_sr = cpos::sys::port_in(g_nabmbar + NABM_PO_SR, 2);
                    if (cur_sr & SR_DCH) {
                        // Controller hit LVI while we were preparing; cleanly reset ring
                        reset_pcm_out();
                        break;
                    }
                    uint32_t civ = cpos::sys::port_in(g_nabmbar + NABM_PO_CIV, 1) & 31u;
                    // Keep at most (NUM_DMA_BUFS - 2) buffers ahead so we never touch
                    // the physical page CIV is actively reading!
                    uint32_t in_flight = ((g_bdl_head - civ) & 31u);
                    if (in_flight < (NUM_DMA_BUFS - 2)) break;
                    yield_cpu();
                }
            }

            uint32_t bdl_idx = g_bdl_head;
            uint32_t slot = bdl_idx % NUM_DMA_BUFS;
            uint32_t chunk_frames = total_frames - frames_sent;
            if (chunk_frames > BUF_FRAMES) chunk_frames = BUF_FRAMES;

            int16_t* dst = g_pcm_va[slot];
            for (uint32_t f = 0; f < chunk_frames; f++) {
                dst[f * 2 + 0] = samples[(frames_sent + f) * 2 + 0];
                dst[f * 2 + 1] = samples[(frames_sent + f) * 2 + 1];
            }
            for (uint32_t f = chunk_frames; f < BUF_FRAMES; f++) {
                dst[f * 2 + 0] = 0;
                dst[f * 2 + 1] = 0;
            }

            g_bdl[bdl_idx].phys_addr = (uint32_t)g_pcm_phys[slot];
            g_bdl[bdl_idx].samples = (uint16_t)(chunk_frames * 2);
            g_bdl[bdl_idx].flags = 0;

            cpos::sys::port_out(g_nabmbar + NABM_PO_LVI, 1, (uint8_t)bdl_idx);

            // Re-check SR_DCH AFTER writing LVI: if CIV hit the old LVI right before our
            // port_out, AC97 halted with CIV sitting on the previous entry—kick RPBM back on!
            uint32_t post_sr = cpos::sys::port_in(g_nabmbar + NABM_PO_SR, 2);
            if (!g_dma_active || (post_sr & SR_DCH) != 0) {
                cpos::sys::port_out(g_nabmbar + NABM_PO_SR, 2, 0x001C);
                cpos::sys::port_out(g_nabmbar + NABM_PO_CR, 1, CR_RPBM);
                g_dma_active = true;
            }

            frames_sent += chunk_frames;
            g_bdl_head = (bdl_idx + 1) & 31u;
        }
    }

    void play_tone(uint32_t freq_hz, uint32_t duration_ms) {
        if (freq_hz < 20 || freq_hz > 20000 || duration_ms == 0) return;

        uint32_t total_frames = (SAMPLE_RATE * duration_ms) / 1000u;
        uint32_t phase = 0;
        uint32_t step = (uint32_t)(((uint64_t)freq_hz << 32) / SAMPLE_RATE);

        int16_t temp[BUF_FRAMES * 2];
        uint32_t frames_sent = 0;

        while (frames_sent < total_frames) {
            uint32_t chunk_frames = total_frames - frames_sent;
            if (chunk_frames > BUF_FRAMES) chunk_frames = BUF_FRAMES;

            for (uint32_t f = 0; f < chunk_frames; f++) {
                uint32_t pos = frames_sent + f;
                int32_t s = SIN_LUT[phase >> 26];
                phase += step;

                if (pos < 256) {
                    s = (s * (int32_t)pos) >> 8;
                } else if (total_frames - pos < 1024) {
                    s = (s * (int32_t)(total_frames - pos)) >> 10;
                }

                temp[f * 2 + 0] = (int16_t)s;
                temp[f * 2 + 1] = (int16_t)s;
            }

            queue_pcm_frames(temp, chunk_frames);
            frames_sent += chunk_frames;
        }
    }

    void play_boot_chime() {
        play_tone(523, 120); // C5
        play_tone(659, 120); // E5
        play_tone(784, 220); // G5
    }
}

int main() {
    if (!init_ac97()) {
        return 1;
    }

    load_initial_audio_cfg();
    apply_mixer_volume();

    cpos::sys::service_register(audio::SERVICE_NAME);
    if (!g_muted && g_volume > 0) {
        play_boot_chime();
    }

    cpos::sys::IpcMessage msg{};
    for (;;) {
        int64_t r = cpos::sys::ipc_recv(&msg, false);
        if (r > 0) {
            if (msg.type == audio::MSG_TONE) {
                if (!g_muted && g_volume > 0) {
                    play_tone((uint32_t)msg.a0, (uint32_t)msg.a1);
                }
            } else if (msg.type == audio::MSG_PLAY_SHM) {
                const int16_t* ptr = map_shm_cached(msg.a0);
                if (ptr && msg.a1 >= 4) {
                    queue_pcm_frames(ptr, (uint32_t)(msg.a1 / 4));
                }
            } else if (msg.type == audio::MSG_SET_VOLUME) {
                int32_t v = (int32_t)msg.a0;
                if (v < 0) v = 0;
                if (v > 100) v = 100;
                g_volume = v;
                apply_mixer_volume();
            } else if (msg.type == audio::MSG_SET_MUTE) {
                g_muted = (msg.a0 != 0);
                apply_mixer_volume();
            } else if (msg.type == audio::MSG_PING) {
                cpos::sys::IpcMessage rep{};
                rep.type = audio::MSG_PONG;
                rep.a0 = (uint64_t)g_volume;
                rep.a1 = g_muted ? 1ULL : 0ULL;
                cpos::sys::ipc_send(msg.sender_pid, &rep);
            }
        } else {
            yield_cpu();
        }
    }
    return 0;
}