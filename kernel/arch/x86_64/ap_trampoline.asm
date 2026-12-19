section .rodata

global ap_trampoline_start
global ap_trampoline_end

TRAMP_BASE equ 0x8000
%define TRAMP_ADDR(lbl) (TRAMP_BASE + ((lbl) - ap_trampoline_start))

align 16
ap_trampoline_start:
bits 16
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax

    lgdt [TRAMP_ADDR(gdt_desc)]

    mov eax, cr0
    or eax, 1
    mov cr0, eax

    jmp dword 0x08:TRAMP_ADDR(pm32_entry)

bits 32
pm32_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax

    ; Enable PAE (CR4.PAE = bit 5)
    mov eax, cr4
    or eax, (1 << 5)
    mov cr4, eax

    ; Load kernel PML4 physical address from mailbox [0x8F00]
    mov eax, [0x8F00]
    mov cr3, eax

    ; Enable Long Mode (IA32_EFER.LME = bit 8)
    mov ecx, 0xC0000080
    rdmsr
    or eax, (1 << 8)
    wrmsr

    ; Enable Paging (CR0.PG = bit 31)
    mov eax, cr0
    or eax, (1 << 31) | (1 << 0)
    mov cr0, eax

    jmp 0x18:TRAMP_ADDR(lm64_entry)

bits 64
lm64_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor eax, eax
    mov fs, ax
    mov gs, ax

    mov rsp, [0x8F08]
    and rsp, -16
    mov edi, [0x8F18]
    mov esi, [0x8F1C]
    mov rax, [0x8F10]
    call rax

.halt:
    cli
    hlt
    jmp .halt

align 8
gdt_start:
    dq 0x0000000000000000 ; 0x00: null
    dq 0x00CF9A000000FFFF ; 0x08: 32-bit code
    dq 0x00CF92000000FFFF ; 0x10: 32/64-bit data
    dq 0x00209A0000000000 ; 0x18: 64-bit code
gdt_end:

gdt_desc:
    dw gdt_end - gdt_start - 1
    dd TRAMP_ADDR(gdt_start)

ap_trampoline_end: