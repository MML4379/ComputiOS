#pragma once
#include <libk/types.hpp>
#include <common/stop_codes.hpp>

[[noreturn]] void panic(const char* msg);
[[noreturn]] void panic_stop(uint32 code, const char* detail = nullptr, uint64 p1 = 0, uint64 p2 = 0, uint64 p3 = 0, uint64 p4 = 0);