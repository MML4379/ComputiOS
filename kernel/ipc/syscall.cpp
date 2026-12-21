#include "syscall.hpp"
#include <stdint.h>
#include <stddef.h>

extern "C" int64_t sys_write(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_exit(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_open(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_read(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_close(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_spawn(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_wait(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_mkdir(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_readdir(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_unlink(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_mmap(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_munmap(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_fb_info(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_fb_map(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_input_poll(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_get_time(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_power(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_shm_create(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_shm_map(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ipc_send(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ipc_recv(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_getpid(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_yield(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_sysinfo(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_pci_find(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_pci_cfg(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_port_io(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_map_mmio(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_alloc_dma(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_irq_ctl(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_service_reg(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_service_find(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_statfs(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_set_time(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_fb_set_mode(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ob_open(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ob_close(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ob_read(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ob_write(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ob_ioctl(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ob_list(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ob_stat(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_lseek(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_stat(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_uptime_ms(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_thread_create(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_thread_exit(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_gettid(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_thread_join(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_wait_one(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_wait_any(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_event_create(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_event_set(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_event_reset(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ipc_port_create(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ipc_port_send(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ipc_port_recv(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_ipc_inbox_handle(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_cpu_stats(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_proc_list(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_kill(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_mem_stats(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_clipboard_set(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_clipboard_get(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" int64_t sys_shm_unmap(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

static syscall_fn table[SYS_MAX] = {
    nullptr,
    sys_write,
    sys_exit,
    sys_open,
    sys_read,
    sys_close,
    sys_spawn,
    sys_wait,
    sys_mkdir,
    sys_readdir,
    sys_unlink,
    sys_mmap,
    sys_munmap,
    sys_fb_info,
    sys_fb_map,
    sys_input_poll,
    sys_get_time,
    sys_power,
    sys_shm_create,
    sys_shm_map,
    sys_ipc_send,
    sys_ipc_recv,
    sys_getpid,
    sys_yield,
    sys_sysinfo,
    sys_pci_find,
    sys_pci_cfg,
    sys_port_io,
    sys_map_mmio,
    sys_alloc_dma,
    sys_irq_ctl,
    sys_service_reg,
    sys_service_find,
    sys_statfs,
    sys_set_time,
    sys_fb_set_mode,
    sys_ob_open,
    sys_ob_close,
    sys_ob_read,
    sys_ob_write,
    sys_ob_ioctl,
    sys_ob_list,
    sys_ob_stat,
    sys_lseek,
    sys_stat,
    sys_uptime_ms,
    sys_thread_create,
    sys_thread_exit,
    sys_gettid,
    sys_thread_join,
    sys_wait_one,
    sys_wait_any,
    sys_event_create,
    sys_event_set,
    sys_event_reset,
    sys_ipc_port_create,
    sys_ipc_port_send,
    sys_ipc_port_recv,
    sys_ipc_inbox_handle,
    sys_cpu_stats,
    sys_proc_list,
    sys_kill,
    sys_mem_stats,
    sys_clipboard_set,
    sys_clipboard_get,
    sys_shm_unmap
};

extern "C" int64_t syscall_dispatch(uint64_t num, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e) {
    if (num >= SYS_MAX || !table[num]) return -1;

    return table[num](a, b, c, d, e);
}