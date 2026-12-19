#pragma once
#include <stdint.h>

namespace smp {
    void init();
    uint32_t online_cpus();
}