#include <libk/types.hpp>
#include <proc/scheduler.hpp>

extern "C" int64 sys_exit(uint64 status, uint64, uint64, uint64, uint64) {
    (void)status;
    scheduler::exit_current();
    return 0;
}