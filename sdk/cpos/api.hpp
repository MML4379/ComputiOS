#pragma once
#include <stdint.h>
#include <stddef.h>

namespace cpos {
    size_t strlen(const char* s);
    void print(const char* s);
    [[noreturn]] void exit(int code = 0);
}