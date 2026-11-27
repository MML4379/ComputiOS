[bits 64]

global kernel_entry
extern kernel_main
extern kernel_stack_top

section .start

kernel_entry:
    cli
    xor rbp, rbp
    mov rsp, [rel kernel_stack_top] ; 16-byte aligned top of kernel_stack

    call kernel_main                ; pushes 8-byte return addr -> SysV ABI compliant

.hang:
    cli
    hlt
    jmp .hang