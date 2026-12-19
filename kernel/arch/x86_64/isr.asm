bits 64
default rel

global idt_flush
global isr_stub_table
global isr_spurious

extern exception_dispatch
extern irq_dispatch
extern scheduler_post_switch

idt_flush:
    lidt [rdi]
    ret

%macro PUSH_REGS 0
    push rax
    push rcx
    push rdx
    push rbx
    push rbp
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
%endmacro

%macro POP_REGS 0
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    pop rdx
    pop rcx
    pop rax
%endmacro

; InterruptFrame::cs is at offset 144 (15 GP regs + vector + error + rip = 18 * 8)
isr_common_exception:
    PUSH_REGS
    test qword [rsp + 144], 3
    jz .from_kernel
    swapgs
.from_kernel:
    cld
    mov rdi, rsp
    call exception_dispatch
    cli
    test qword [rsp + 144], 3
    jz .to_kernel
    swapgs
.to_kernel:
    POP_REGS
    add rsp, 16
    iretq

isr_common_irq:
    PUSH_REGS
    test qword [rsp + 144], 3
    jz .from_kernel
    swapgs
.from_kernel:
    cld
    mov rdi, rsp
    call irq_dispatch
    cli
    mov rsp, rax
    call scheduler_post_switch
    test qword [rsp + 144], 3
    jz .to_kernel
    swapgs
.to_kernel:
    POP_REGS
    add rsp, 16
    iretq

%macro ISR_NOERR 1
isr%1:
    push 0
    push %1
    jmp isr_common_exception
%endmacro

%macro ISR_ERR 1
isr%1:
    push %1
    jmp isr_common_exception
%endmacro

%macro IRQ 1
isr%1:
    push 0
    push %1
    jmp isr_common_irq
%endmacro

isr_spurious:
    iretq

%assign i 0
%rep 32
    %if i == 8 || i == 10 || i == 11 || i == 12 || i == 13 || i == 14 || i == 17 || i == 21
        ISR_ERR i
    %else
        ISR_NOERR i
    %endif
    %assign i i+1
%endrep

%assign i 32
%rep 48
    IRQ i
    %assign i i+1
%endrep

section .data
isr_stub_table:
%assign i 0
%rep 80
    dq isr%+i
    %assign i i+1
%endrep