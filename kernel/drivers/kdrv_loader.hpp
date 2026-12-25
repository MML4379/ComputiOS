#pragma once
#include <stdint.h>
#include <stddef.h>
#include <common/kdrv.hpp>

namespace kdrv {
    void init();
    const kapi::KernelApi* api();

    bool is_loaded(const char* name);
    bool load_image(const void* data, size_t size, const char* label = nullptr);
    uint32_t load_pack(uint64_t pack_phys, uint64_t pack_size);

    void register_loop_hook(kapi::IrqCallback fn, void* ctx);
    void poll_loop_hooks();
}