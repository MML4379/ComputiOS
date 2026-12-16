#include <obmgr/process.hpp>
#include <obmgr/namespace.hpp>

namespace obmgr {
    namespace {
        const ObjectType g_process_type = {
            "Process",
            ObjectTag::Process,
            nullptr, // on_close
            nullptr, // on_delete (ProcessObject itself is freed when ref_count hits 0)
            nullptr, // on_read
            nullptr, // on_write
            nullptr, // on_ioctl
        };

        bool format_process_path(char out[64], char name_out[16], uint32_t pid) {
            char digits[12];
            int len = 0;
            if (pid == 0) {
                digits[len++] = '0';
            } else {
                while (pid > 0 && len < 11) {
                    digits[len++] = static_cast<char>('0' + (pid % 10));
                    pid /= 10;
                }
            }

            int np = 0;
            for (int i = len - 1; i >= 0 && np < 15; i--) {
                name_out[np++] = digits[i];
            }
            name_out[np] = '\0';

            const char* prefix = "\\Processes\\";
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

    ProcessObject* ob_register_process( uint32_t pid, const char* image_name, void* proc_ctx, uint32_t flags) {
        if (ob_root_dir() == nullptr) return nullptr;

        char path[64];
        char name[16];
        if (!format_process_path(path, name, pid)) return nullptr;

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
        proc->pid = pid;
        proc->image_name[ni] = '\0';
        proc->proc_ctx = proc_ctx;

        if (!ob_insert(path, proc)) {
            ob_deref(proc);
            return nullptr;
        }

        // Namespace now owns the initial reference (ref_count drops from 2 to 1)
        ob_deref(proc);
        return proc;
    }

    bool ob_unregister_process(uint32_t pid) {
        if (ob_root_dir() == nullptr) return false;

        char path[64];
        char name[16];
        if (!format_process_path(path, name, pid)) return false;

        return ob_remove(path);
    }
}