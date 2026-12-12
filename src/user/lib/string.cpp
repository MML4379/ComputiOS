#include <string.h>
#include <stdint.h>

extern "C" {

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; i++) {
        d[i] = s[i];
    }
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d == s || n == 0) return dst;
    if (d < s) {
        for (size_t i = 0; i < n; i++) d[i] = s[i];
    } else {
        for (size_t i = n; i > 0; i--) d[i - 1] = s[i - 1];
    }
    return dst;
}

void* memset(void* dst, int val, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    uint8_t b = static_cast<uint8_t>(val);
    for (size_t i = 0; i < n; i++) {
        d[i] = b;
    }
    return dst;
}

int memcmp(const void* a, const void* b, size_t n) {
    const auto* p1 = static_cast<const uint8_t*>(a);
    const auto* p2 = static_cast<const uint8_t*>(b);
    for (size_t i = 0; i < n; i++) {
        if (p1[i] != p2[i]) {
            return (p1[i] < p2[i]) ? -1 : 1;
        }
    }
    return 0;
}

size_t strlen(const char* s) {
    size_t len = 0;
    while (s && s[len]) len++;
    return len;
}

char* strcpy(char* dst, const char* src) {
    char* out = dst;
    while ((*dst++ = *src++) != '\0') {}
    return out;
}

char* strncpy(char* dst, const char* src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i] != '\0'; i++) {
        dst[i] = src[i];
    }
    for (; i < n; i++) {
        dst[i] = '\0';
    }
    return dst;
}

int strcmp(const char* a, const char* b) {
    while (*a && (*a == *b)) {
        a++;
        b++;
    }
    return static_cast<unsigned char>(*a) - static_cast<unsigned char>(*b);
}

int strncmp(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char c1 = static_cast<unsigned char>(a[i]);
        unsigned char c2 = static_cast<unsigned char>(b[i]);
        if (c1 != c2) return (c1 < c2) ? -1 : 1;
        if (c1 == '\0') return 0;
    }
    return 0;
}

char* strchr(const char* s, int ch) {
    if (!s) return nullptr;
    unsigned char target = static_cast<unsigned char>(ch);
    for (; *s != '\0'; s++) {
        if (static_cast<unsigned char>(*s) == target) {
            return const_cast<char*>(s);
        }
    }
    return (target == '\0') ? const_cast<char*>(s) : nullptr;
}

} // extern "C"