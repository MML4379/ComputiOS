#pragma once

#include <obmgr/object.hpp>

namespace obmgr {
    struct ProcessObject : ObjectHeader {
        uint32_t pid;
        char image_name[32];
        void* proc_ctx; // optional pointer to scheduler/PCB entry
    };

    // Creates and inserts "\Processes\<pid>" into the object namespace.
    // The namespace holds a reference (ref_count = 1); returns nullptr on failure.
    ProcessObject* ob_register_process(uint32_t pid, const char* image_name = nullptr, void* proc_ctx = nullptr, uint32_t flags = OB_FLAG_NONE);

    // Removes "\Processes\<pid>" from the namespace and releases the namespace's reference.
    bool ob_unregister_process(uint32_t pid);

}