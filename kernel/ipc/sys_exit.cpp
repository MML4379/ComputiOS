#include <libk/types.hpp>
#include <proc/scheduler.hpp>

extern "C" int64 sys_exit(uint64 status, uint64, uint64, uint64, uint64) {
    scheduler::exit_current((int64)status);
    return 0;
}