#include <cpos/api.hpp>
#include <cpos/syscall.hpp>

namespace cpos {
    size_t strlen(const char* s) {
        if (!s) return 0;
        size_t n = 0;
        while (s[n] != '\0') {
            n++;
        }
        return n;
    }

    void print(const char* s) {
        if (!s) return;
        sys::write(1, s, strlen(s));
    }

    [[noreturn]] void exit(int code) {
        sys::exit(code);
    }   
}

extern "C" void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

extern "C" void* memset(void* dst, int val, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    for (size_t i = 0; i < n; i++) d[i] = static_cast<uint8_t>(val);
    return dst;
}