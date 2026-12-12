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