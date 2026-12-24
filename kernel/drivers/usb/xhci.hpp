#pragma once
#include <stdint.h>

namespace xhci {
    void register_driver();
    void poll_hotplug();
}