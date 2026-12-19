bits 64
default rel

global syscall_entry
extern syscall_dispatch

section .text

syscall_entry:
    swapgs
    mov [gs:0], rsp
    mov rsp, [gs:8]

    push qword [gs:0]
    push rcx
    push r11

    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15

    push rdi
    push rsi
    push rdx
    push r8
    push r9
    push r10

    mov r9, r8
    mov r8, r10
    mov rcx, rdx
    mov rdx, rsi
    mov rsi, rdi
    mov rdi, rax

    sub rsp, 8
    call syscall_dispatch
    add rsp, 8

    cli

    pop r10
    pop r9
    pop r8
    pop rdx
    pop rsi
    pop rdi

    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp

    pop r11
    pop rcx
    pop rsp

    swapgs
    o64 sysret