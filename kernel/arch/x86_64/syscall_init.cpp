#include "msr.hpp"
#include <stdint.h>
#include <stddef.h>

extern "C" void syscall_entry();

extern "C" void syscall_init() {
    uint64_t efer = rdmsr(MSR_EFER);
    efer |= 1ull;
    wrmsr(MSR_EFER, efer);

    uint64_t star =
        ((uint64_t)0x08 << 32) |
        ((uint64_t)0x13 << 48);

    wrmsr(MSR_STAR, star);
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);

    // Clear TF (0x100), IF (0x200), and DF (0x400) on syscall entry
    wrmsr(MSR_SFMASK, 0x700);
}