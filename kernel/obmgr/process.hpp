#pragma once

#include <obmgr/object.hpp>

namespace obmgr {
    struct ProcessObject : ObjectHeader {
        uint32_t pid;
        char image_name[32];
        void* proc_ctx;
    };

    struct ThreadObject : ObjectHeader {
        uint32_t tid;
        uint32_t pid;
        void* thread_ctx;
    };

    ProcessObject* ob_register_process(uint32_t pid, const char* image_name = nullptr, void* proc_ctx = nullptr, uint32_t flags = OB_FLAG_NONE);
    bool ob_unregister_process(uint32_t pid);

    ThreadObject* ob_register_thread(uint32_t tid, uint32_t pid, void* thread_ctx = nullptr, uint32_t flags = OB_FLAG_NONE);
    bool ob_unregister_thread(uint32_t tid);
}