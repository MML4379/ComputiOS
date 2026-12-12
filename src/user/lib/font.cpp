#include <cpos/font.hpp>
#include <cpos/api.hpp>
#include <cpos/syscall.hpp>
#include <math.h>

namespace {
    double cpos_fabs(double x) { return x < 0.0 ? -x : x; }

    double cpos_sqrt(double x) {
        if (x <= 0.0) return 0.0;
        double g = (x > 1.0) ? (x * 0.5) : x;
        for (int i = 0; i < 12; i++) {
            g = 0.5 * (g + x / g);
        }
        return g;
    }

    void* tt_alloc(size_t sz, void*) {
        if (sz == 0) return nullptr;
        uint64_t bytes = (sz + 4095ULL) & ~4095ULL;
        return cpos::sys::mmap(bytes);
    }

    void tt_free(void* ptr, void*) {
        (void)ptr;
    }
}

#define STBTT_malloc(x, u) tt_alloc((x), (u))
#define STBTT_free(x, u) tt_free((x), (u))
#define STBTT_assert(x) ((void)0)
#define STBTT_memcpy(d, s, n) __builtin_memcpy((d), (s), (n))
#define STBTT_memset(d, v, n) __builtin_memset((d), (v), (n))
#define STB_TRUETYPE_IMPLEMENTATION
#include <cpos/third_party/stb_truetype.h>

namespace cpos {
    TrueTypeFont::~TrueTypeFont() {
        if (stb_info_) {
            auto* info = static_cast<stbtt_fontinfo*>(stb_info_);
            tt_free(info, nullptr);
            stb_info_ = nullptr;
        }
        font_bytes_ = nullptr;
    }

    bool TrueTypeFont::load_from_memory(const uint8_t* data, size_t size) {
        if (!data || size < 16) return false;

        uint64_t alloc_sz = (size + 4095ULL) & ~4095ULL;
        auto* copy = static_cast<uint8_t*>(cpos::sys::mmap(alloc_sz));
        if (!copy) return false;
        __builtin_memcpy(copy, data, size);

        auto* info = static_cast<stbtt_fontinfo*>(tt_alloc(sizeof(stbtt_fontinfo), nullptr));
        if (!info) return false;

        if (!stbtt_InitFont(info, copy, stbtt_GetFontOffsetForIndex(copy, 0))) {
            tt_free(info, nullptr);
            return false;
        }

        font_bytes_ = copy;
        stb_info_ = info;
        return true;
    }

    bool TrueTypeFont::load_from_file(const char* path) {
        if (!path || !path[0]) return false;
        int64_t fd = cpos::sys::open(path, cpos::sys::O_READ);
        if (fd < 0) return false;

        uint64_t cap = 2ULL * 1024ULL * 1024ULL;
        auto* buf = static_cast<uint8_t*>(cpos::sys::mmap(cap));
        if (!buf) {
            cpos::sys::close((int)fd);
            return false;
        }

        size_t total = 0;
        while (total + 4096 <= cap) {
            int64_t n = cpos::sys::read((int)fd, buf + total, 4096);
            if (n <= 0) break;
            total += (size_t)n;
        }
        cpos::sys::close((int)fd);

        if (total < 16) return false;
        return load_from_memory(buf, total);
    }

    int TrueTypeFont::line_height(float pixel_height) const {
        if (!stb_info_ || pixel_height <= 0.0f) return 16;
        auto* info = static_cast<const stbtt_fontinfo*>(stb_info_);
        float scale = stbtt_ScaleForPixelHeight(info, pixel_height);
        int ascent = 0, descent = 0, line_gap = 0;
        stbtt_GetFontVMetrics(info, &ascent, &descent, &line_gap);
        int lh = (int)((float)(ascent - descent + line_gap) * scale + 0.5f);
        return lh > 0 ? lh : (int)pixel_height;
    }

    int TrueTypeFont::measure_text(const char* text, float pixel_height) const {
        if (!stb_info_ || !text || pixel_height <= 0.0f) return 0;
        auto* info = static_cast<const stbtt_fontinfo*>(stb_info_);
        float scale = stbtt_ScaleForPixelHeight(info, pixel_height);
        int x = 0;
        for (const char* p = text; *p; p++) {
            uint32_t cp = (uint8_t)*p;
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(info, (int)cp, &adv, &lsb);
            x += (int)((float)adv * scale + 0.5f);
            if (*(p + 1)) {
                int kern = stbtt_GetCodepointKernAdvance(info, (int)cp, (int)(uint8_t)*(p + 1));
                x += (int)((float)kern * scale + 0.5f);
            }
        }
        return x;
    }

    bool TrueTypeFont::get_glyph(uint32_t codepoint, float pixel_height, GlyphCoverage* out) {
        if (!stb_info_ || !out || pixel_height <= 0.0f) return false;
        int h_q8 = (int)(pixel_height * 256.0f + 0.5f);

        for (int i = 0; i < CACHE_SLOTS; i++) {
            CacheSlot& s = cache_[i];
            if (s.used && s.codepoint == codepoint && s.height_q8 == h_q8) {
                out->width = s.width;
                out->height = s.height;
                out->xoff = s.xoff;
                out->yoff = s.yoff;
                out->advance = s.advance;
                out->alpha = s.alpha;
                return true;
            }
        }

        auto* info = static_cast<const stbtt_fontinfo*>(stb_info_);
        float scale = stbtt_ScaleForPixelHeight(info, pixel_height);

        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(info, (int)codepoint, &adv, &lsb);

        int w = 0, h = 0, xoff = 0, yoff = 0;
        uint8_t* bmp = stbtt_GetCodepointBitmap(info, 0.0f, scale, (int)codepoint, &w, &h, &xoff, &yoff);

        CacheSlot& slot = cache_[next_slot_];
        next_slot_ = (next_slot_ + 1) % CACHE_SLOTS;

        if (w > 0 && h > 0 && bmp) {
            size_t need = (size_t)w * (size_t)h;
            uint64_t alloc_sz = (need + 4095ULL) & ~4095ULL;
            if (!slot.alpha || slot.width * slot.height < w * h) {
                slot.alpha = static_cast<uint8_t*>(cpos::sys::mmap(alloc_sz));
            }
            if (slot.alpha) {
                __builtin_memcpy(slot.alpha, bmp, need);
            }
            stbtt_FreeBitmap(bmp, nullptr);
        } else {
            w = 0;
            h = 0;
        }

        slot.used = true;
        slot.codepoint = codepoint;
        slot.height_q8 = h_q8;
        slot.width = w;
        slot.height = h;
        slot.xoff = xoff;
        slot.yoff = yoff;
        slot.advance = (int)((float)adv * scale + 0.5f);

        out->width = slot.width;
        out->height = slot.height;
        out->xoff = slot.xoff;
        out->yoff = slot.yoff;
        out->advance = slot.advance;
        out->alpha = (w > 0 && h > 0) ? slot.alpha : nullptr;
        return true;
    }
} // namespace cpos