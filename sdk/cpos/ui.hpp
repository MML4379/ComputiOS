#pragma once
#include <cpos/window.hpp>
#include <cpos/font.hpp>
#include <stdint.h>

namespace cpos::ui {
    enum class ThemeMode : uint8_t {
        Dark = 0,
        Light = 1
    };

    enum class AccentColor : uint8_t {
        Blue = 0,
        Red = 1,
        Green = 2,
        Purple = 3,
        Orange = 4,
        Teal = 5,
        Pink = 6,
        Gold = 7
    };

    struct Palette {
        ThemeMode mode;
        AccentColor accent;

        uint32_t wall_top;
        uint32_t wall_bot;
        uint32_t bar_bg;
        uint32_t bar_border;
        uint32_t win_bg;
        uint32_t sidebar_bg;
        uint32_t card_bg;
        uint32_t row_hover;
        uint32_t row_selected;
        uint32_t border;
        uint32_t accent_primary;
        uint32_t accent_hover;
        uint32_t accent_text;
        uint32_t text_primary;
        uint32_t text_secondary;
        uint32_t danger;
    };

    struct CursorImage {
        uint32_t* pixels = nullptr; // ARGB (0xAARRGGBB)
        int32_t width = 0;
        int32_t height = 0;
        int32_t hot_x = 0;
        int32_t hot_y = 0;

        bool valid() const {
            return pixels != nullptr && width > 0 && height > 0;
        }
    };

    struct Bitmap {
        uint32_t* pixels = nullptr; // ARGB (0xAARRGGBB), top-down
        int32_t width = 0;
        int32_t height = 0;

        bool valid() const {
            return pixels != nullptr && width > 0 && height > 0;
        }
    };

    struct BlurBuffers {
        uint32_t* a = nullptr;
        uint32_t* b = nullptr;
        uint64_t bytes = 0;
        int32_t max_w = 0;
        int32_t max_h = 0;
    };

    bool load_bmp(const char* path, Bitmap* out, bool magenta_key = false);
    void free_bmp(Bitmap* bmp);
    void draw_bitmap(gui::Surface& cv, const Bitmap& bmp, int32_t dx, int32_t dy);
    void draw_bitmap_scaled(gui::Surface& cv, const Bitmap& bmp,
                            int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                            int32_t clip_radius = 0, uint8_t alpha = 255);
    bool load_cursor_bmp(const char* path, CursorImage* out);
    void draw_cursor_image(gui::Surface& cv, const CursorImage& cur, int32_t mx, int32_t my);

    Palette make_palette(ThemeMode mode, AccentColor accent);
    bool load_appearance(ThemeMode* out_mode, AccentColor* out_accent);
    bool save_appearance(ThemeMode mode, AccentColor accent);
    bool load_wallpaper_config(char* out_path, int max_len);
    bool save_wallpaper_config(const char* path);

    bool load_user_avatar(const char* user, char* out_path, int max_len);
    bool save_user_avatar(const char* user, const char* path);

    bool load_time_config(int32_t* out_tz_minutes, bool* out_use_24h);
    bool save_time_config(int32_t tz_minutes, bool use_24h);
    void apply_tz_offset(sys::RtcTime* t, int32_t tz_minutes);
    void format_clock_str(const sys::RtcTime& utc_time, int32_t tz_minutes, bool use_24h, char* out);
    int cal_day_of_week(int y, int m, int d);
    int cal_days_in_month(int y, int m);
    void format_time_only(const sys::RtcTime& loc, bool use_24h, bool show_sec, char* out, int cap);
    void format_long_date(const sys::RtcTime& loc, char* out, int cap);

    bool load_audio_config(bool* out_enabled, int32_t* out_volume);
    bool save_audio_config(bool enabled, int32_t volume);

    uint32_t blend_rgb(uint32_t fg, uint32_t bg, uint8_t alpha);
    void fill_alpha(gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                    uint32_t col, uint8_t alpha);

    // Shared Aero-Glass & ComputiOS 0.5.0 Shell Primitives
    bool alloc_blur_buffers(BlurBuffers& bb, int32_t w, int32_t h);
    void free_blur_buffers(BlurBuffers& bb);
    int rounded_pixel_zone(int32_t lx, int32_t ly, int32_t w, int32_t h,
                           int32_t r, bool round_top, bool round_bot);
    void draw_aero_glass(gui::Surface& cv, BlurBuffers& bb,
                         int32_t x, int32_t y, int32_t w, int32_t h,
                         uint32_t tint_col, uint8_t tint_alpha,
                         int32_t radius, bool round_top, bool round_bot,
                         bool glossy_split, bool diagonal_sheen, bool has_border);
    void draw_aero_pill(gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                        uint32_t top_col, uint32_t mid_col, uint32_t bot_col,
                        uint32_t border_col, uint8_t alpha, int32_t radius = 5);
    void draw_soft_shadow(gui::Surface& cv, int32_t x, int32_t y, int32_t w, int32_t h,
                          bool strong, int32_t radius = 12);
    void draw_c_orb(gui::Surface& cv, int32_t cx, int32_t cy, int32_t radius,
                    bool glowing, uint8_t glow_boost = 0, uint8_t alpha = 255);
    void draw_profile_tile(gui::Surface& cv, int32_t x, int32_t y, int32_t size,
                           int32_t radius, const Bitmap* img,
                           bool selected = false, bool hovered = false);
    void build_wallpaper(uint32_t* wall_buf, int32_t w, int32_t h, int32_t stride,
                         ThemeMode mode, const Palette& pal,
                         const char* wall_id, const Bitmap& wall_bmp);
    void build_blurred_wallpaper(uint32_t* dst, const uint32_t* src,
                                 int32_t w, int32_t h, int32_t stride,
                                 BlurBuffers& bb, uint8_t dim_alpha = 65);
    void blit_wallpaper(gui::Surface& cv, const uint32_t* wall_buf);

    void draw_label(gui::Surface& cv, TrueTypeFont* font, int32_t x, int32_t y,
                    const char* text, uint32_t fg, float px_size = 15.0f,
                    int32_t fallback_scale = 2);
    void draw_label_alpha(gui::Surface& cv, TrueTypeFont* font, int32_t x, int32_t y,
                          const char* text, uint32_t fg, uint8_t alpha,
                          float px_size = 15.0f, int32_t fallback_scale = 2);
    void draw_shadow_label(gui::Surface& cv, TrueTypeFont* font, int32_t x, int32_t y,
                           const char* text, uint32_t fg, float px_size = 15.0f,
                           int32_t fallback_scale = 2);

    int32_t measure_label(TrueTypeFont* font, const char* text, float px_size = 15.0f,
                          int32_t fallback_scale = 2);

    void draw_button(gui::Surface& cv, TrueTypeFont* font, const Palette& pal,
                     int32_t x, int32_t y, int32_t w, int32_t h,
                     const char* label, bool hovered = false, bool active = false);

    void draw_card(gui::Surface& cv, TrueTypeFont* font, const Palette& pal,
                   int32_t x, int32_t y, int32_t w, int32_t h, const char* title = nullptr);

    void draw_list_row(gui::Surface& cv, TrueTypeFont* font, const Palette& pal,
                       int32_t x, int32_t y, int32_t w, int32_t h,
                       uint32_t badge_col, const char* title, const char* meta,
                       bool hovered = false, bool selected = false);
} // namespace cpos::ui