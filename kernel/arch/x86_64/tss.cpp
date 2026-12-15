#include "tss.hpp"
#include <stdint.h>
#include <stddef.h>

extern "C" uint8_t* const kernel_stack_top;
extern "C" uint8_t* const ist_df_stack_top;

TSS tss;

void tss_init() {
    for (uint64_t i = 0; i < sizeof(TSS); i++) {
        ((uint8_t*)&tss)[i] = 0;
    }

    tss.rsp0 = (uint64_t)kernel_stack_top;
    tss.ist1 = (uint64_t)ist_df_stack_top;
    tss.io_map = sizeof(TSS);
}

void tss_set_rsp0(uint64_t rsp0) {
    tss.rsp0 = rsp0;
}