#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <cpos/syscall.hpp>

extern "C" __attribute__((weak)) void __libc_flush_all_streams() {}

namespace {
    constexpr uint32_t BLOCK_MAGIC = 0x43504D41u;
    constexpr uint32_t FLAG_FREE = 1u << 0;
    constexpr uint32_t FLAG_MMAP = 1u << 1;

    constexpr size_t ALIGN = 16;
    constexpr size_t LARGE_THRESHOLD = 128 * 1024;
    constexpr size_t ARENA_CHUNK = 256 * 1024;

    struct BlockHeader {
        size_t size;
        BlockHeader* next;
        BlockHeader* prev;
        uint32_t flags;
        uint32_t magic;
    };

    static_assert(sizeof(BlockHeader) == 32, "BlockHeader must be 16-byte aligned");

    BlockHeader* g_heap_head = nullptr;
    BlockHeader* g_heap_tail = nullptr;

    size_t align_up(size_t n, size_t a) {
        return (n + a - 1) & ~(a - 1);
    }

    bool blocks_adjacent(BlockHeader* a, BlockHeader* b) {
        if (!a || !b) return false;
        auto* a_end = reinterpret_cast<uint8_t*>(a) + sizeof(BlockHeader) + a->size;
        return a_end == reinterpret_cast<uint8_t*>(b);
    }

    BlockHeader* request_arena(size_t min_payload) {
        size_t total = align_up(sizeof(BlockHeader) + min_payload, 4096);
        if (total < ARENA_CHUNK) total = ARENA_CHUNK;

        void* mem = cpos::sys::mmap(total);
        if (!mem) return nullptr;

        auto* blk = reinterpret_cast<BlockHeader*>(mem);
        blk->size = total - sizeof(BlockHeader);
        blk->next = nullptr;
        blk->prev = g_heap_tail;
        blk->flags = FLAG_FREE;
        blk->magic = BLOCK_MAGIC;

        if (g_heap_tail) g_heap_tail->next = blk;
        else g_heap_head = blk;
        g_heap_tail = blk;
        return blk;
    }

    void split_block(BlockHeader* blk, size_t want) {
        if (blk->size < want + sizeof(BlockHeader) + ALIGN) return;

        auto* rem = reinterpret_cast<BlockHeader*>(reinterpret_cast<uint8_t*>(blk) + sizeof(BlockHeader) + want);
        rem->size = blk->size - want - sizeof(BlockHeader);
        rem->flags = FLAG_FREE;
        rem->magic = BLOCK_MAGIC;
        rem->prev = blk;
        rem->next = blk->next;

        if (blk->next) blk->next->prev = rem;
        else g_heap_tail = rem;

        blk->next = rem;
        blk->size = want;
    }

    uint64_t g_rand_state = 1;

    constexpr int MAX_ATEXIT = 32;
    void (*g_atexit_fns[MAX_ATEXIT])(void) = {};
    int g_atexit_count = 0;

    void swap_bytes(uint8_t* a, uint8_t* b, size_t size) {
        for (size_t i = 0; i < size; ++i) {
            uint8_t t = a[i];
            a[i] = b[i];
            b[i] = t;
        }
    }

    void sift_down(uint8_t* base, size_t start, size_t end, size_t size, int (*compar)(const void*, const void*)) {
        size_t root = start;
        while (root * 2 + 1 <= end) {
            size_t child = root * 2 + 1;
            size_t swap_idx = root;
            if (compar(base + swap_idx * size, base + child * size) < 0) swap_idx = child;
            if (child + 1 <= end && compar(base + swap_idx * size, base + (child + 1) * size) < 0) swap_idx = child + 1;
            if (swap_idx == root) return;
            swap_bytes(base + root * size, base + swap_idx * size, size);
            root = swap_idx;
        }
    }

    int digit_value(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'z') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'Z') return 10 + (c - 'A');
        return -1;
    }

    unsigned long long parse_int_core(const char* nptr, char** endptr, int base, bool is_signed, bool* out_neg, bool* out_overflow) {
        const char* p = nptr;
        while (isspace(static_cast<unsigned char>(*p))) ++p;

        bool neg = false;
        if (*p == '-') {
            neg = true;
            ++p;
        } else if (*p == '+') {
            ++p;
        }

        if (base == 0) {
            if (*p == '0') {
                if (p[1] == 'x' || p[1] == 'X') {
                    base = 16;
                    p += 2;
                } else {
                    base = 8;
                }
            } else {
                base = 10;
            }
        } else if (base == 16 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            p += 2;
        }

        if (base < 2 || base > 36) {
            errno = EINVAL;
            if (endptr) *endptr = const_cast<char*>(nptr);
            *out_neg = false;
            *out_overflow = false;
            return 0;
        }

        const char* digits_start = p;
        unsigned long long acc = 0;
        bool overflow = false;
        unsigned long long limit = is_signed
            ? (neg ? (static_cast<unsigned long long>(LLONG_MAX) + 1ULL) : static_cast<unsigned long long>(LLONG_MAX))
            : ULLONG_MAX;
        unsigned long long cutoff = limit / static_cast<unsigned long long>(base);
        unsigned long long cutlim = limit % static_cast<unsigned long long>(base);

        while (*p) {
            int d = digit_value(*p);
            if (d < 0 || d >= base) break;
            if (acc > cutoff || (acc == cutoff && static_cast<unsigned long long>(d) > cutlim)) {
                overflow = true;
            } else {
                acc = acc * static_cast<unsigned long long>(base) + static_cast<unsigned long long>(d);
            }
            ++p;
        }

        if (p == digits_start) {
            if (endptr) *endptr = const_cast<char*>(nptr);
            *out_neg = false;
            *out_overflow = false;
            return 0;
        }

        if (endptr) *endptr = const_cast<char*>(p);
        *out_neg = neg;
        *out_overflow = overflow;
        return acc;
    }
}

extern "C" void* malloc(size_t size) {
    if (size == 0) size = 1;
    size_t want = align_up(size, ALIGN);

    if (want >= LARGE_THRESHOLD) {
        size_t total = align_up(sizeof(BlockHeader) + want, 4096);
        void* mem = cpos::sys::mmap(total);
        if (!mem) {
            errno = ENOMEM;
            return nullptr;
        }
        auto* blk = reinterpret_cast<BlockHeader*>(mem);
        blk->size = total - sizeof(BlockHeader);
        blk->next = nullptr;
        blk->prev = nullptr;
        blk->flags = FLAG_MMAP;
        blk->magic = BLOCK_MAGIC;
        return reinterpret_cast<uint8_t*>(blk) + sizeof(BlockHeader);
    }

    for (BlockHeader* cur = g_heap_head; cur; cur = cur->next) {
        if ((cur->flags & FLAG_FREE) && cur->size >= want) {
            split_block(cur, want);
            cur->flags &= ~FLAG_FREE;
            return reinterpret_cast<uint8_t*>(cur) + sizeof(BlockHeader);
        }
    }

    BlockHeader* arena = request_arena(want);
    if (!arena) {
        errno = ENOMEM;
        return nullptr;
    }
    split_block(arena, want);
    arena->flags &= ~FLAG_FREE;
    return reinterpret_cast<uint8_t*>(arena) + sizeof(BlockHeader);
}

extern "C" void* calloc(size_t nmemb, size_t size) {
    if (nmemb != 0 && size > SIZE_MAX / nmemb) {
        errno = ENOMEM;
        return nullptr;
    }
    size_t total = nmemb * size;
    void* ptr = malloc(total);
    if (ptr) memset(ptr, 0, total);
    return ptr;
}

extern "C" void free(void* ptr) {
    if (!ptr) return;
    auto* blk = reinterpret_cast<BlockHeader*>(reinterpret_cast<uint8_t*>(ptr) - sizeof(BlockHeader));
    if (blk->magic != BLOCK_MAGIC) return;

    if (blk->flags & FLAG_MMAP) {
        size_t total = sizeof(BlockHeader) + blk->size;
        blk->magic = 0;
        cpos::sys::munmap(blk, total);
        return;
    }

    blk->flags |= FLAG_FREE;

    if (blk->next && (blk->next->flags & FLAG_FREE) && blocks_adjacent(blk, blk->next)) {
        BlockHeader* nxt = blk->next;
        blk->size += sizeof(BlockHeader) + nxt->size;
        blk->next = nxt->next;
        if (blk->next) blk->next->prev = blk;
        else g_heap_tail = blk;
    }

    if (blk->prev && (blk->prev->flags & FLAG_FREE) && blocks_adjacent(blk->prev, blk)) {
        BlockHeader* prv = blk->prev;
        prv->size += sizeof(BlockHeader) + blk->size;
        prv->next = blk->next;
        if (prv->next) prv->next->prev = prv;
        else g_heap_tail = prv;
    }
}

extern "C" void* realloc(void* ptr, size_t size) {
    if (!ptr) return malloc(size);
    if (size == 0) {
        free(ptr);
        return nullptr;
    }

    auto* blk = reinterpret_cast<BlockHeader*>(reinterpret_cast<uint8_t*>(ptr) - sizeof(BlockHeader));
    if (blk->magic != BLOCK_MAGIC) return nullptr;
    if (blk->size >= size) return ptr;

    void* next_ptr = malloc(size);
    if (!next_ptr) return nullptr;
    memcpy(next_ptr, ptr, blk->size);
    free(ptr);
    return next_ptr;
}

extern "C" char* strdup(const char* s) {
    size_t n = strlen(s);
    char* copy = static_cast<char*>(malloc(n + 1));
    if (!copy) return nullptr;
    memcpy(copy, s, n + 1);
    return copy;
}

extern "C" char* strndup(const char* s, size_t n) {
    size_t len = strnlen(s, n);
    char* copy = static_cast<char*>(malloc(len + 1));
    if (!copy) return nullptr;
    memcpy(copy, s, len);
    copy[len] = '\0';
    return copy;
}

extern "C" long long strtoll(const char* nptr, char** endptr, int base) {
    bool neg = false;
    bool overflow = false;
    unsigned long long v = parse_int_core(nptr, endptr, base, true, &neg, &overflow);
    if (overflow) {
        errno = ERANGE;
        return neg ? LLONG_MIN : LLONG_MAX;
    }
    if (neg) {
        if (v == static_cast<unsigned long long>(LLONG_MAX) + 1ULL) return LLONG_MIN;
        return -static_cast<long long>(v);
    }
    return static_cast<long long>(v);
}

extern "C" unsigned long long strtoull(const char* nptr, char** endptr, int base) {
    bool neg = false;
    bool overflow = false;
    unsigned long long v = parse_int_core(nptr, endptr, base, false, &neg, &overflow);
    if (overflow) {
        errno = ERANGE;
        return ULLONG_MAX;
    }
    return neg ? static_cast<unsigned long long>(-static_cast<long long>(v)) : v;
}

extern "C" long strtol(const char* nptr, char** endptr, int base) {
    return static_cast<long>(strtoll(nptr, endptr, base));
}

extern "C" unsigned long strtoul(const char* nptr, char** endptr, int base) {
    return static_cast<unsigned long>(strtoull(nptr, endptr, base));
}

extern "C" int atoi(const char* s) { return static_cast<int>(strtol(s, nullptr, 10)); }
extern "C" long atol(const char* s) { return strtol(s, nullptr, 10); }
extern "C" long long atoll(const char* s) { return strtoll(s, nullptr, 10); }

extern "C" double strtod(const char* nptr, char** endptr) {
    const char* p = nptr;
    while (isspace(static_cast<unsigned char>(*p))) ++p;

    bool neg = false;
    if (*p == '-') {
        neg = true;
        ++p;
    } else if (*p == '+') {
        ++p;
    }

    double val = 0.0;
    bool any = false;
    while (isdigit(static_cast<unsigned char>(*p))) {
        val = val * 10.0 + (*p - '0');
        any = true;
        ++p;
    }

    if (*p == '.') {
        ++p;
        double scale = 0.1;
        while (isdigit(static_cast<unsigned char>(*p))) {
            val += (*p - '0') * scale;
            scale *= 0.1;
            any = true;
            ++p;
        }
    }

    if (!any) {
        if (endptr) *endptr = const_cast<char*>(nptr);
        return 0.0;
    }

    if (*p == 'e' || *p == 'E') {
        const char* exp_pos = p++;
        bool exp_neg = false;
        if (*p == '-') {
            exp_neg = true;
            ++p;
        } else if (*p == '+') {
            ++p;
        }
        int exp_val = 0;
        bool exp_any = false;
        while (isdigit(static_cast<unsigned char>(*p))) {
            if (exp_val < 1000) exp_val = exp_val * 10 + (*p - '0');
            exp_any = true;
            ++p;
        }
        if (!exp_any) {
            p = exp_pos;
        } else {
            double pow10 = 1.0;
            double factor = exp_neg ? 0.1 : 10.0;
            for (int i = 0; i < exp_val; ++i) pow10 *= factor;
            val *= pow10;
        }
    }

    if (endptr) *endptr = const_cast<char*>(p);
    return neg ? -val : val;
}

extern "C" float strtof(const char* nptr, char** endptr) {
    return static_cast<float>(strtod(nptr, endptr));
}

extern "C" double atof(const char* s) {
    return strtod(s, nullptr);
}

extern "C" int abs(int j) { return j < 0 ? -j : j; }
extern "C" long labs(long j) { return j < 0 ? -j : j; }
extern "C" long long llabs(long long j) { return j < 0 ? -j : j; }

extern "C" div_t div(int numer, int denom) {
    div_t r{ numer / denom, numer % denom };
    return r;
}

extern "C" ldiv_t ldiv(long numer, long denom) {
    ldiv_t r{ numer / denom, numer % denom };
    return r;
}

extern "C" void srand(unsigned int seed) {
    g_rand_state = seed;
}

extern "C" int rand(void) {
    g_rand_state = g_rand_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<int>((g_rand_state >> 33) & RAND_MAX);
}

extern "C" void qsort(void* base, size_t nmemb, size_t size, int (*compar)(const void*, const void*)) {
    if (!base || nmemb < 2 || size == 0 || !compar) return;
    auto* bytes = static_cast<uint8_t*>(base);

    for (size_t i = nmemb / 2; i > 0; --i) {
        sift_down(bytes, i - 1, nmemb - 1, size, compar);
    }
    for (size_t end = nmemb - 1; end > 0; --end) {
        swap_bytes(bytes, bytes + end * size, size);
        sift_down(bytes, 0, end - 1, size, compar);
    }
}

extern "C" void* bsearch(const void* key, const void* base, size_t nmemb, size_t size, int (*compar)(const void*, const void*)) {
    if (!key || !base || size == 0 || !compar) return nullptr;
    const auto* bytes = static_cast<const uint8_t*>(base);
    size_t lo = 0;
    size_t hi = nmemb;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const void* elem = bytes + mid * size;
        int cmp = compar(key, elem);
        if (cmp == 0) return const_cast<void*>(elem);
        if (cmp < 0) hi = mid;
        else lo = mid + 1;
    }
    return nullptr;
}

extern "C" int atexit(void (*func)(void)) {
    if (!func || g_atexit_count >= MAX_ATEXIT) return -1;
    g_atexit_fns[g_atexit_count++] = func;
    return 0;
}

extern "C" void __libc_run_atexit() {
    while (g_atexit_count > 0) {
        void (*fn)(void) = g_atexit_fns[--g_atexit_count];
        if (fn) fn();
    }
    if (__libc_flush_all_streams) __libc_flush_all_streams();
}

extern "C" void exit(int status) {
    __libc_run_atexit();
    cpos::sys::exit(status);
}

extern "C" void _Exit(int status) {
    cpos::sys::exit(status);
}

extern "C" void abort(void) {
    if (__libc_flush_all_streams) __libc_flush_all_streams();
    cpos::sys::exit(134);
}

extern "C" char* getenv(const char*) {
    return nullptr;
}