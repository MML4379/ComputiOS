#include <stdint.h>
#include <stddef.h>
#include <proc/scheduler.hpp>

extern "C" int64_t sys_exit(uint64_t status, uint64_t, uint64_t, uint64_t, uint64_t) {
    scheduler::exit_current((int64_t)status);
    return 0;
}