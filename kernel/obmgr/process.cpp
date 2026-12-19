#include <obmgr/process.hpp>
#include <obmgr/namespace.hpp>
#include <obmgr/wait.hpp>

namespace obmgr {
    namespace {
        const ObjectType g_process_type = {
            "Process",
            ObjectTag::Process,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
        };

        const ObjectType g_thread_type = {
            "Thread",
            ObjectTag::Thread,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
        };

        bool format_id_path(char out[64], char name_out[16], const char* prefix, uint32_t id) {
            char digits[12];
            int len = 0;
            if (id == 0) {
                digits[len++] = '0';
            } else {
                while (id > 0 && len < 11) {
                    digits[len++] = static_cast<char>('0' + (id % 10));
                    id /= 10;
                }
            }

            int np = 0;
            for (int i = len - 1; i >= 0 && np < 15; i--) {
                name_out[np++] = digits[i];
            }
            name_out[np] = '\0';

            int pp = 0;
            for (int i = 0; prefix[i] && pp < 63; i++) {
                out[pp++] = prefix[i];
            }
            for (int i = 0; name_out[i] && pp < 63; i++) {
                out[pp++] = name_out[i];
            }
            out[pp] = '\0';
            return np > 0;
        }
    }

    ProcessObject* ob_register_process(uint32_t pid, const char* image_name, void* proc_ctx, uint32_t flags) {
        if (ob_root_dir() == nullptr) return nullptr;

        char path[64];
        char name[16];
        if (!format_id_path(path, name, "\\Processes\\", pid)) return nullptr;

        auto* proc = new ProcessObject();
        if (!proc) return nullptr;

        const char* base = image_name ? image_name : "unknown";
        for (const char* s = base; *s; ++s) {
            if (*s == '/' || *s == '\\') base = s + 1;
        }
        int ni = 0;
        for (; base[ni] && ni < 31; ++ni) {
            proc->image_name[ni] = base[ni];
        }

        ob_init_header(proc, &g_process_type, name, flags);
        ob_init_waitable(proc, WaitType::ManualReset, false);
        proc->pid = pid;
        proc->image_name[ni] = '\0';
        proc->proc_ctx = proc_ctx;

        if (!ob_insert(path, proc)) {
            ob_deref(proc);
            return nullptr;
        }

        ob_deref(proc);
        return proc;
    }

    bool ob_unregister_process(uint32_t pid) {
        if (ob_root_dir() == nullptr) return false;

        char path[64];
        char name[16];
        if (!format_id_path(path, name, "\\Processes\\", pid)) return false;

        return ob_remove(path);
    }

    ThreadObject* ob_register_thread(uint32_t tid, uint32_t pid, void* thread_ctx, uint32_t flags) {
        if (ob_root_dir() == nullptr) return nullptr;

        char path[64];
        char name[16];
        if (!format_id_path(path, name, "\\Threads\\", tid)) return nullptr;

        auto* t = new ThreadObject();
        if (!t) return nullptr;

        ob_init_header(t, &g_thread_type, name, flags);
        ob_init_waitable(t, WaitType::ManualReset, false);
        t->tid = tid;
        t->pid = pid;
        t->thread_ctx = thread_ctx;

        if (!ob_insert(path, t)) {
            ob_deref(t);
            return nullptr;
        }

        ob_deref(t);
        return t;
    }

    bool ob_unregister_thread(uint32_t tid) {
        if (ob_root_dir() == nullptr) return false;

        char path[64];
        char name[16];
        if (!format_id_path(path, name, "\\Threads\\", tid)) return false;

        return ob_remove(path);
    }
}