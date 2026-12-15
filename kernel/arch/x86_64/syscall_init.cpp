#include "msr.hpp"
#include <stdint.h>
#include <stddef.h>

extern "C" void syscall_entry();

extern "C" void syscall_init() {
    uint64_t efer = rdmsr(0xC0000080);
    efer |= 1ull;
    wrmsr(0xC0000080, efer);

    uint64_t star =
        ((uint64_t)0x08 << 32) |
        ((uint64_t)0x13 << 48);

    wrmsr(MSR_STAR, star);
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);

    wrmsr(MSR_SFMASK, 0x200);
}