#pragma once
#include <stdint.h>
#include <stddef.h>

namespace cpos {
    struct GlyphCoverage {
        int width;
        int height;
        int xoff;
        int yoff;
        int advance;
        const uint8_t* alpha; // width * height coverage (0..255)
    };

    class TrueTypeFont {
    public:
        TrueTypeFont() = default;
        ~TrueTypeFont();

        TrueTypeFont(const TrueTypeFont&) = delete;
        TrueTypeFont& operator=(const TrueTypeFont&) = delete;

        bool load_from_memory(const uint8_t* data, size_t size);
        bool load_from_file(const char* path);
        bool valid() const { return stb_info_ != nullptr; }

        int line_height(float pixel_height) const;
        int measure_text(const char* text, float pixel_height) const;
        bool get_glyph(uint32_t codepoint, float pixel_height, GlyphCoverage* out);

    private:
        struct CacheSlot {
            bool used = false;
            uint32_t codepoint = 0;
            int height_q8 = 0;
            int width = 0;
            int height = 0;
            int xoff = 0;
            int yoff = 0;
            int advance = 0;
            uint8_t* alpha = nullptr;
        };

        static constexpr int CACHE_SLOTS = 256;

        uint8_t* font_bytes_ = nullptr;
        void* stb_info_ = nullptr;
        CacheSlot cache_[CACHE_SLOTS]{};
        int next_slot_ = 0;
    };
} // namespace cpos