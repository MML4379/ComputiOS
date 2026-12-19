#include "tss.hpp"
#include "cpu_local.hpp"

void tss_set_rsp0(uint64_t rsp0) {
    CpuLocal* cpu = cpu_local();
    cpu->tss.rsp0 = rsp0;
    cpu->kernel_stack_top = rsp0;
}