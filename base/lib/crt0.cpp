#include <cpos/api.hpp>

using InitFn = void(*)();

extern "C" InitFn __init_array_start[];
extern "C" InitFn __init_array_end[];

namespace {
    constexpr int UNHANDLED_MAIN = 0x7F00C905;
}

extern "C" {
    __attribute__((weak)) void __libc_run_atexit() {}

    __attribute__((weak)) int __cpos_main_cpp_args(int, char**) asm("_Z4mainiPPc");
    __attribute__((weak)) int __cpos_main_cpp_args(int, char**) {
        return UNHANDLED_MAIN;
    }

    __attribute__((weak)) int __cpos_main_cpp_void() asm("_Z4mainv");
    __attribute__((weak)) int __cpos_main_cpp_void() {
        return UNHANDLED_MAIN;
    }

    __attribute__((weak)) int __cpos_main_c(int, char**) asm("main");
    __attribute__((weak)) int __cpos_main_c(int, char**) {
        return 0;
    }
}

static char g_default_prog[] = "app";
static char* g_default_argv[] = { g_default_prog, nullptr };

extern "C" __attribute__((section(".text.start"))) void _start() {
    for (InitFn* fn = __init_array_start; fn < __init_array_end; ++fn) {
        if (*fn) (*fn)();
    }

    int code = __cpos_main_cpp_args(1, g_default_argv);
    if (code == UNHANDLED_MAIN) {
        code = __cpos_main_cpp_void();
    }
    if (code == UNHANDLED_MAIN) {
        code = __cpos_main_c(1, g_default_argv);
    }

    __libc_run_atexit();
    cpos::exit(code);
}