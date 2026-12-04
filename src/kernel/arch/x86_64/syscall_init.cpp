#include "msr.hpp"
#include <libk/types.hpp>

extern "C" void syscall_entry();

extern "C" void syscall_init() {
    uint64 efer = rdmsr(0xC0000080);
    efer |= 1ull;
    wrmsr(0xC0000080, efer);

    uint64 star =
        ((uint64)0x08 << 32) |
        ((uint64)0x10 << 48);

    wrmsr(MSR_STAR, star);
    wrmsr(MSR_LSTAR, (uint64)syscall_entry);

    wrmsr(MSR_SFMASK, 0x200);
}