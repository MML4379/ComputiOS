#pragma once

#include <obmgr/object.hpp>

namespace obmgr {
    struct DirEntry {
        ObjectHeader* obj;
        DirEntry* next;
    };

    struct DirectoryObject : ObjectHeader {
        DirEntry* head;
        uint32_t entry_count;
    };

    // Initializes the root namespace ("\") and default system directories:
    // \Devices, \Ports, \Sections, \Processes
    void ob_init_namespace();

    // Returns the root directory object (does not increment ref_count)
    DirectoryObject* ob_root_dir();

    // Creates a new DirectoryObject at the given absolute path (e.g. "\Devices\Storage").
    // Returns the created directory with ref_count incremented for the caller, or nullptr on failure.
    DirectoryObject* ob_create_dir(const char* path, uint32_t flags = OB_FLAG_PERMANENT);

    // Inserts an existing object at the given absolute path (e.g. "\Devices\Framebuffer0").
    // The namespace takes a reference (ob_ref) and updates obj->name and obj->parent.
    bool ob_insert(const char* path, ObjectHeader* obj);

    // Looks up an object by absolute path.
    // Returns the object with ref_count incremented (caller must call ob_deref), or nullptr if not found.
    ObjectHeader* ob_lookup(const char* path);

    // Removes an object from the namespace and releases the namespace's reference.
    bool ob_remove(const char* path);

    // Copies up to max_entries child names from a directory into out_names.
    // Returns the number of entries written.
    uint32_t ob_list_dir(DirectoryObject* dir, char out_names[][64], uint32_t max_entries);
}