#pragma once
#include <stdint.h>
#include <stddef.h>
#include <common/stop_codes.hpp>

[[noreturn]] void panic(const char* msg);
[[noreturn]] void panic_stop(uint32_t code, const char* detail = nullptr, uint64_t p1 = 0, uint64_t p2 = 0, uint64_t p3 = 0, uint64_t p4 = 0);