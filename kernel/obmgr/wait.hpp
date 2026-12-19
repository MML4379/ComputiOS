#pragma once

#include <obmgr/object.hpp>

namespace obmgr {
    constexpr int64_t WAIT_ERROR = -1;
    constexpr int64_t WAIT_TIMEOUT = -2;
    constexpr uint64_t WAIT_INFINITE = 0xFFFFFFFFFFFFFFFFULL;
    constexpr uint32_t MAX_WAIT_OBJECTS = 16;

    struct EventObject : ObjectHeader {};

    void ob_init_waitable(ObjectHeader* obj, WaitType type, bool initial_signaled = false);
    void ob_init_event(EventObject* ev, const char* name, bool manual_reset, bool initial_signaled, uint32_t flags = OB_FLAG_NONE);
    EventObject* ob_create_event(const char* name, bool manual_reset, bool initial_signaled);

    void ob_signal(ObjectHeader* obj);
    void ob_reset(ObjectHeader* obj);

    int64_t wait_one(ObjectHeader* obj, uint64_t timeout_ms = WAIT_INFINITE);
    int64_t wait_any(ObjectHeader** objs, uint32_t count, uint64_t timeout_ms = WAIT_INFINITE);

    void ob_check_wait_timeouts(uint64_t now_ms);
}