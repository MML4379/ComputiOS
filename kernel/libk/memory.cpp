#include "memory.hpp"

extern "C" {
    void* memset(void* dst, int value, size_t count) {
        uint8_t* d = (uint8_t*)dst;
        uint8_t v = (uint8_t)value;
        for (uint64_t i = 0; i < count; ++i) {
            d[i] = v;
        }
        return dst;
    }

    void* memcpy(void* dst, const void* src, size_t count) {
        uint8_t* d = (uint8_t*)dst;
        const uint8_t* s = (const uint8_t*)src;
        for (uint64_t i = 0; i < count; ++i) {
            d[i] = s[i];
        }
        return dst;
    }

    void* memmove(void* dst, const void* src, size_t count) {
        uint8_t* d = (uint8_t*)dst;
        const uint8_t* s = (const uint8_t*)src;

        if (d == s || count == 0) {
            return dst;
        }

        if (d < s) {
            // safe to copy forward
            for (uint64_t i = 0; i < count; ++i) {
                d[i] = s[i];
            }
        } else {
            // overlapping, copy backwards
            for (uint64_t i = count; i > 0; --i) {
                d[i-1] = s[i-1];
            }
        }

        return dst;
    }

    int memcmp(const void* a, const void* b, size_t count) {
        const uint8_t* p1 = (const uint8_t*)a;
        const uint8_t* p2 = (const uint8_t*)b;
        
        for (uint64_t i = 0; i < count; ++i) {
            if (p1[i] < p2[i]) return -1;
            if (p1[i] > p2[i]) return 1;
        }
        return 0;
    }
} // extern "C"