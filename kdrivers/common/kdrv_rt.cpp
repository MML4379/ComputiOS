#include <stdint.h>
#include <stddef.h>
#include <common/kdrv.hpp>

const kapi::KernelApi* g_kapi = nullptr;

extern "C" void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

extern "C" void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d < s) {
        for (size_t i = 0; i < n; ++i) d[i] = s[i];
    } else if (d > s) {
        for (size_t i = n; i > 0; --i) d[i - 1] = s[i - 1];
    }
    return dst;
}

extern "C" void* memset(void* dst, int v, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    for (size_t i = 0; i < n; ++i) d[i] = static_cast<uint8_t>(v);
    return dst;
}

extern "C" int memcmp(const void* a, const void* b, size_t n) {
    const auto* p = static_cast<const uint8_t*>(a);
    const auto* q = static_cast<const uint8_t*>(b);
    for (size_t i = 0; i < n; ++i) {
        if (p[i] != q[i]) return (int)p[i] - (int)q[i];
    }
    return 0;
}

void* operator new(size_t size) {
    return g_kapi ? g_kapi->kmalloc(size) : nullptr;
}

void* operator new[](size_t size) {
    return g_kapi ? g_kapi->kmalloc(size) : nullptr;
}

void operator delete(void* ptr) noexcept {
    if (g_kapi && ptr) g_kapi->kfree(ptr);
}

void operator delete[](void* ptr) noexcept {
    if (g_kapi && ptr) g_kapi->kfree(ptr);
}

void operator delete(void* ptr, size_t) noexcept {
    if (g_kapi && ptr) g_kapi->kfree(ptr);
}

void operator delete[](void* ptr, size_t) noexcept {
    if (g_kapi && ptr) g_kapi->kfree(ptr);
}