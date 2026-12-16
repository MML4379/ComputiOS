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
    constexpr uint32_t NUM_DMA_BUFS = 4;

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

    void reset_pcm_out() {
        cpos::sys::port_out(g_nabmbar + NABM_PO_CR, 1, CR_RR);
        for (int i = 0; i < 10000; i++) {
            if ((cpos::sys::port_in(g_nabmbar + NABM_PO_CR, 1) & CR_RR) == 0) break;
        }
        cpos::sys::port_out(g_nabmbar + NABM_PO_SR, 2, 0x001C);
        cpos::sys::port_out(g_nabmbar + NABM_PO_BDBAR, 4, (uint32_t)g_bdl_phys);
    }

    bool init_ac97() {
        int64_t bdf = cpos::sys::pci_find(0x0401);
        if (bdf < 0) {
            log("AC97: no PCI audio device found (class 04:01)\n");
            return false;
        }

        // Enable I/O space (bit 0) and Bus Master (bit 2)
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

        // Reset mixer and unmute Master + PCM Out (~-6dB)
        cpos::sys::port_out(g_nambar + NAM_RESET, 2, 0x0000);
        cpos::sys::port_out(g_nambar + NAM_MASTER_VOL, 2, 0x0404);
        cpos::sys::port_out(g_nambar + NAM_PCM_VOL, 2, 0x0404);

        // Allocate BDL + 4 DMA PCM buffers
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

    void play_pcm_stream(const int16_t* samples, uint32_t total_frames) {
        if (!samples || total_frames == 0) return;

        reset_pcm_out();
        uint32_t frames_sent = 0;
        uint32_t bdl_idx = 0;
        bool started = false;

        while (frames_sent < total_frames) {
            // Wait if all 4 DMA slots are still queued ahead of CIV
            if (started) {
                while (true) {
                    uint32_t sr = cpos::sys::port_in(g_nabmbar + NABM_PO_SR, 2);
                    if (sr & SR_DCH) break;
                    uint32_t civ = cpos::sys::port_in(g_nabmbar + NABM_PO_CIV, 1) & 31u;
                    uint32_t in_flight = (bdl_idx - civ) & 31u;
                    if (in_flight < (NUM_DMA_BUFS - 1)) break;
                    yield_cpu();
                }
            }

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

            g_bdl[bdl_idx].samples = (uint16_t)(chunk_frames * 2);
            cpos::sys::port_out(g_nabmbar + NABM_PO_LVI, 1, bdl_idx);

            if (!started) {
                cpos::sys::port_out(g_nabmbar + NABM_PO_CR, 1, CR_RPBM);
                started = true;
            }

            frames_sent += chunk_frames;
            bdl_idx = (bdl_idx + 1) & 31u;
        }

        // Wait for DMA to finish the final buffer
        while ((cpos::sys::port_in(g_nabmbar + NABM_PO_SR, 2) & SR_DCH) == 0) {
            yield_cpu();
        }
        cpos::sys::port_out(g_nabmbar + NABM_PO_CR, 1, 0);
    }

    void play_tone(uint32_t freq_hz, uint32_t duration_ms) {
        if (freq_hz < 20 || freq_hz > 20000 || duration_ms == 0) return;

        reset_pcm_out();
        uint32_t total_frames = (SAMPLE_RATE * duration_ms) / 1000u;
        uint32_t phase = 0;
        uint32_t step = (uint32_t)(((uint64_t)freq_hz << 32) / SAMPLE_RATE);

        uint32_t frames_sent = 0;
        uint32_t bdl_idx = 0;
        bool started = false;

        while (frames_sent < total_frames) {
            if (started) {
                while (true) {
                    uint32_t sr = cpos::sys::port_in(g_nabmbar + NABM_PO_SR, 2);
                    if (sr & SR_DCH) break;
                    uint32_t civ = cpos::sys::port_in(g_nabmbar + NABM_PO_CIV, 1) & 31u;
                    uint32_t in_flight = (bdl_idx - civ) & 31u;
                    if (in_flight < (NUM_DMA_BUFS - 1)) break;
                    yield_cpu();
                }
            }

            uint32_t slot = bdl_idx % NUM_DMA_BUFS;
            uint32_t chunk_frames = total_frames - frames_sent;
            if (chunk_frames > BUF_FRAMES) chunk_frames = BUF_FRAMES;

            int16_t* dst = g_pcm_va[slot];
            for (uint32_t f = 0; f < chunk_frames; f++) {
                uint32_t pos = frames_sent + f;
                int32_t s = SIN_LUT[phase >> 26];
                phase += step;

                // Soft attack/release envelope to avoid speaker clicks
                if (pos < 256) {
                    s = (s * (int32_t)pos) >> 8;
                } else if (total_frames - pos < 1024) {
                    s = (s * (int32_t)(total_frames - pos)) >> 10;
                }

                dst[f * 2 + 0] = (int16_t)s;
                dst[f * 2 + 1] = (int16_t)s;
            }

            g_bdl[bdl_idx].samples = (uint16_t)(chunk_frames * 2);
            cpos::sys::port_out(g_nabmbar + NABM_PO_LVI, 1, bdl_idx);

            if (!started) {
                cpos::sys::port_out(g_nabmbar + NABM_PO_CR, 1, CR_RPBM);
                started = true;
            }

            frames_sent += chunk_frames;
            bdl_idx = (bdl_idx + 1) & 31u;
        }

        while ((cpos::sys::port_in(g_nabmbar + NABM_PO_SR, 2) & SR_DCH) == 0) {
            yield_cpu();
        }
        cpos::sys::port_out(g_nabmbar + NABM_PO_CR, 1, 0);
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

    cpos::sys::service_register(audio::SERVICE_NAME);
    play_boot_chime();

    AudioIpcMsg msg{};
    for (;;) {
        int64_t r = cpos::sys::syscall5(SYS_IPC_RECV, reinterpret_cast<uint64_t>(&msg));
        if (r > 0) {
            if (msg.type == audio::MSG_TONE) {
                play_tone((uint32_t)msg.a0, (uint32_t)msg.a1);
            } else if (msg.type == audio::MSG_PLAY_SHM) {
                int64_t ptr = cpos::sys::syscall5(SYS_SHM_MAP, msg.a0);
                if (ptr > 0 && msg.a1 >= 4) {
                    play_pcm_stream(reinterpret_cast<const int16_t*>(ptr), (uint32_t)(msg.a1 / 4));
                }
            }
        } else {
            yield_cpu();
        }
    }
    return 0;
}