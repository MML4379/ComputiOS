#include <cpos/api.hpp>

extern int main();

extern "C" __attribute__((section(".text.start"))) void _start() {
    int code = main();
    cpos::exit(code);
}