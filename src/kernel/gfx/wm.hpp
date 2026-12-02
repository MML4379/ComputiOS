#pragma once
#include <kernel/gfx/graphics.hpp>
#include <kernel/libk/types.hpp>

namespace wm {
    using PaintFn = void(*)(const gfx::Rect& client);

    struct Window {
        gfx::Rect bounds;
        const char* title;
        gfx::Color body_bg;
        bool visible;
        PaintFn on_paint;
    };

    void init();
    int add_window(const Window& w);
    bool update();
    void render();
}