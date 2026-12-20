#include <stdint.h>
#include <stddef.h>
#include <kernel/arch/x86_64/cpu_local.hpp>
#include <kernel/mm/memory_manager.hpp>
#include <kernel/proc/elf.hpp>
#include <kernel/proc/scheduler.hpp>

namespace {
    constexpr uint64_t USER_ADDR_LIMIT = 0x0000800000000000ULL;

    struct CpuStat {
        uint32_t cpu_id;
        uint32_t lapic_id;
        uint32_t online;
        uint32_t _pad;
        uint64_t total_ticks;
        uint64_t idle_ticks;
    };

    struct MemStats {
        uint64_t total_ram;
        uint64_t managed_frames;
        uint64_t free_frames;
        uint64_t frame_size;
    };

    bool is_user_range(uint64_t addr, size_t len) {
        if (addr == 0 || addr >= USER_ADDR_LIMIT) return false;
        if (len > USER_ADDR_LIMIT - addr) return false;
        return true;
    }

    bool copy_user_path(uint64_t uaddr, char* dst, size_t max_len) {
        if (uaddr == 0 || uaddr >= USER_ADDR_LIMIT || max_len < 2) return false;
        const char* src = reinterpret_cast<const char*>(uaddr);
        for (size_t i = 0; i < max_len - 1; i++) {
            if (uaddr + i >= USER_ADDR_LIMIT) return false;
            dst[i] = src[i];
            if (src[i] == '\0') return i > 0;
        }
        return false;
    }
}

extern "C" int64_t sys_spawn(uint64_t path_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    char path[128] = {};
    if (!copy_user_path(path_ptr, path, sizeof(path))) return -1;
    return elf::spawn(path);
}

extern "C" int64_t sys_wait(uint64_t pid, uint64_t status_ptr, uint64_t, uint64_t, uint64_t) {
    int64_t status = 0;
    int ret = scheduler::wait_pid((int)pid, &status);
    if (ret < 0) return -1;

    if (status_ptr != 0) {
        if (!is_user_range(status_ptr, sizeof(int64_t))) return -1;
        *reinterpret_cast<int64_t*>(status_ptr) = status;
    }

    return ret;
}

extern "C" int64_t sys_thread_create(uint64_t entry_rip, uint64_t arg0, uint64_t arg1, uint64_t user_rsp, uint64_t) {
    if (entry_rip == 0 || entry_rip >= USER_ADDR_LIMIT) return -1;
    if (user_rsp != 0 && (user_rsp < 0x1000 || user_rsp >= USER_ADDR_LIMIT)) return -1;
    return scheduler::create_thread(entry_rip, arg0, arg1, user_rsp);
}

extern "C" int64_t sys_thread_exit(uint64_t status, uint64_t, uint64_t, uint64_t, uint64_t) {
    scheduler::exit_current_thread((int64_t)status);
    return 0;
}

extern "C" int64_t sys_gettid(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) {
    return (int64_t)scheduler::current_tid();
}

extern "C" int64_t sys_thread_join(uint64_t tid, uint64_t status_ptr, uint64_t, uint64_t, uint64_t) {
    int64_t status = 0;
    int ret = scheduler::join_thread((int)tid, &status);
    if (ret < 0) return -1;

    if (status_ptr != 0) {
        if (!is_user_range(status_ptr, sizeof(int64_t))) return -1;
        *reinterpret_cast<int64_t*>(status_ptr) = status;
    }

    return ret;
}

extern "C" int64_t sys_cpu_stats(uint64_t out_ptr, uint64_t max_cpus, uint64_t, uint64_t, uint64_t) {
    if (max_cpus == 0) return -1;
    if (max_cpus > MAX_CPUS) max_cpus = MAX_CPUS;
    if (!is_user_range(out_ptr, static_cast<size_t>(max_cpus) * sizeof(CpuStat))) return -1;

    auto* out = reinterpret_cast<CpuStat*>(out_ptr);
    uint32_t total = cpu_count();
    if (total > max_cpus) total = static_cast<uint32_t>(max_cpus);

    for (uint32_t i = 0; i < total; i++) {
        CpuLocal* c = cpu_by_id(i);
        if (!c) break;
        out[i].cpu_id = c->cpu_id;
        out[i].lapic_id = c->lapic_id;
        out[i].online = __atomic_load_n(&c->online, __ATOMIC_ACQUIRE) ? 1u : 0u;
        out[i]._pad = 0;
        out[i].total_ticks = __atomic_load_n(&c->total_ticks, __ATOMIC_RELAXED);
        out[i].idle_ticks = __atomic_load_n(&c->idle_ticks, __ATOMIC_RELAXED);
    }

    return static_cast<int64_t>(total);
}

extern "C" int64_t sys_proc_list(uint64_t out_ptr, uint64_t max_procs, uint64_t, uint64_t, uint64_t) {
    if (max_procs == 0) return -1;
    if (max_procs > 64) max_procs = 64;
    if (!is_user_range(out_ptr, static_cast<size_t>(max_procs) * sizeof(scheduler::ProcStatInfo))) return -1;

    auto* out = reinterpret_cast<scheduler::ProcStatInfo*>(out_ptr);
    return scheduler::list_processes(out, static_cast<uint32_t>(max_procs));
}

extern "C" int64_t sys_kill(uint64_t pid, uint64_t status, uint64_t, uint64_t, uint64_t) {
    return scheduler::kill_process(static_cast<int>(pid), static_cast<int64_t>(status));
}

extern "C" int64_t sys_mem_stats(uint64_t out_ptr, uint64_t, uint64_t, uint64_t, uint64_t) {
    if (!is_user_range(out_ptr, sizeof(MemStats))) return -1;
    auto* out = reinterpret_cast<MemStats*>(out_ptr);
    out->total_ram = pmm::total_memory();
    out->managed_frames = pmm::total_frames();
    out->free_frames = pmm::free_frames();
    out->frame_size = 4096;
    return 0;
}