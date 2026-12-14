#include "syscall.hpp"
#include <libk/types.hpp>

extern "C" int64 sys_write(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_exit(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_open(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_read(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_close(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_spawn(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_wait(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_mkdir(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_readdir(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_unlink(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_mmap(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_munmap(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_fb_info(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_fb_map(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_input_poll(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_get_time(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_power(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_shm_create(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_shm_map(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_ipc_send(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_ipc_recv(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_getpid(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_yield(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_sysinfo(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_pci_find(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_pci_cfg(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_port_io(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_map_mmio(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_alloc_dma(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_irq_ctl(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_service_reg(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_service_find(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_statfs(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_set_time(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_fb_set_mode(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_ob_open(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_ob_close(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_ob_read(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_ob_write(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_ob_ioctl(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_ob_list(uint64, uint64, uint64, uint64, uint64);
extern "C" int64 sys_ob_stat(uint64, uint64, uint64, uint64, uint64);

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
    sys_ob_stat
};

extern "C" int64 syscall_dispatch(uint64 num, uint64 a, uint64 b, uint64 c, uint64 d, uint64 e) {
    if (num >= SYS_MAX || !table[num]) return -1;

    return table[num](a, b, c, d, e);
}