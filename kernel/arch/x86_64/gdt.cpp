#include "gdt.hpp"
#include "cpu_local.hpp"
#include <libk/kprint.hpp>

void gdt_init() {
    cpu_init_bsp();
    kputs("CPOSKRNL: Per-CPU GDT, TSS & GS loaded");
}