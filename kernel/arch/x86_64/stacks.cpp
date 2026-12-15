#include <stdint.h>
#include <stddef.h>

alignas(16) static uint8_t kernel_stack[16 * 1024];
alignas(16) static uint8_t ist_df_stack[16 * 1024];

extern "C" uint8_t* const kernel_stack_top = kernel_stack + sizeof(kernel_stack);
extern "C" uint8_t* const ist_df_stack_top = ist_df_stack + sizeof(ist_df_stack);