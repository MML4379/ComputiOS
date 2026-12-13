section .text.entry
global start_stage2
global bios_read_block
global enter_long_mode
extern cposload_main

E820_BUFFER_SEG equ 0x9000
E820_ENTRY_SIZE equ 20
FB_INFO_PHYS equ 0x0008F000
VBE_CTRL_PHYS equ 0x0008D000
VBE_MODE_PHYS equ 0x0008E000

[bits 16]
start_stage2:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00

    mov [boot_drive], dl

    ; Enable Fast A20
    in  al, 0x92
    or  al, 2
    out 0x92, al

    call vbe_set_best_mode
    call collect_e820

    lgdt [gdt_descriptor]

    mov eax, cr0
    or  eax, 1
    mov cr0, eax
    jmp 0x08:pm32_entry

vbe_best_mode: dw 0xFFFF
vbe_best_rank: dw 0

vbe_set_best_mode:
    pusha
    push ds
    push es

    mov word [cs:vbe_best_mode], 0xFFFF
    mov word [cs:vbe_best_rank], 0

    mov ax, VBE_CTRL_PHYS >> 4
    mov es, ax
    xor di, di
    mov dword [es:di], 0x32454256    ; 'VBE2'

    mov ax, 0x4F00
    int 0x10
    cmp ax, 0x004F
    jne .fail

    mov bx, [es:di + 0x0E]
    mov cx, [es:di + 0x10]
    mov ds, cx
    mov si, bx

.next_mode:
    lodsw
    cmp ax, 0xFFFF
    je .apply_best

    push ax
    mov cx, ax

    mov ax, VBE_MODE_PHYS >> 4
    mov es, ax
    xor di, di
    mov ax, 0x4F01
    int 0x10
    cmp ax, 0x004F
    jne .pop_and_continue

    mov ax, [es:di + 0x00]
    test ax, 1
    jz .pop_and_continue
    test ax, (1 << 7)
    jz .pop_and_continue
    cmp byte [es:di + 0x19], 32
    jne .pop_and_continue
    cmp byte [es:di + 0x1B], 6
    jne .pop_and_continue

    mov ax, [es:di + 0x12]
    mov bx, [es:di + 0x14]
    xor dx, dx

    cmp ax, 1920
    jne .chk_1600
    cmp bx, 1080
    jne .chk_1600
    mov dx, 5
    jmp .rank_done

.chk_1600:
    cmp ax, 1600
    jne .chk_1440
    cmp bx, 900
    jne .chk_1440
    mov dx, 4
    jmp .rank_done

.chk_1440:
    cmp ax, 1440
    jne .chk_1280
    cmp bx, 900
    jne .chk_1280
    mov dx, 3
    jmp .rank_done

.chk_1280:
    cmp ax, 1280
    jne .chk_1024
    cmp bx, 720
    jne .chk_1024
    mov dx, 2
    jmp .rank_done

.chk_1024:
    cmp ax, 1024
    jne .rank_done
    cmp bx, 768
    jne .rank_done
    mov dx, 1

.rank_done:
    cmp dx, [cs:vbe_best_rank]
    jbe .pop_and_continue

    mov [cs:vbe_best_rank], dx
    pop ax
    mov [cs:vbe_best_mode], ax
    jmp .next_mode

.pop_and_continue:
    pop ax
    jmp .next_mode

.apply_best:
    mov cx, [cs:vbe_best_mode]
    cmp cx, 0xFFFF
    je .fail

    mov ax, VBE_MODE_PHYS >> 4
    mov es, ax
    xor di, di
    mov ax, 0x4F01
    int 0x10
    cmp ax, 0x004F
    jne .fail

    mov bx, cx
    or  bx, 0x4000
    mov ax, 0x4F02
    int 0x10
    cmp ax, 0x004F
    jne .fail

    mov ax, FB_INFO_PHYS >> 4
    mov ds, ax
    xor si, si

    mov eax, [es:di + 0x28]
    mov [ds:si + 0], eax
    mov dword [ds:si + 4], 0

    movzx eax, word [es:di + 0x12]
    mov [ds:si + 8], eax
    movzx eax, word [es:di + 0x14]
    mov [ds:si + 12], eax
    movzx eax, word [es:di + 0x10]
    mov [ds:si + 16], eax
    movzx eax, byte [es:di + 0x19]
    mov [ds:si + 20], eax
    mov dword [ds:si + 24], 0

.fail:
    pop es
    pop ds
    popa
    ret

collect_e820:
    mov ax, E820_BUFFER_SEG
    mov es, ax
    xor eax, eax
    mov [es:0], eax
    mov di, 0x0010
    xor ebx, ebx
    mov edx, 0x534D4150
.e820_next:
    mov eax, 0xE820
    mov ecx, E820_ENTRY_SIZE
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    cmp ecx, 20
    jb .skip_store
    inc dword [es:0]
    add di, E820_ENTRY_SIZE
.skip_store:
    test ebx, ebx
    jne .e820_next
.e820_done:
    ret

; 32-bit Protected Mode Entry
[bits 32]
pm32_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x9FC00

    call cposload_main
.halt:
    cli
    hlt
    jmp .halt

; uint32_t bios_read_block(uint32_t lba_lo, uint32_t lba_hi)
; Reads 8 sectors (4096 bytes) into physical 0x20000. Returns 0 on success.
bios_read_block:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi

    mov eax, [ebp + 8]
    mov [dap_lba_low], eax
    mov eax, [ebp + 12]
    mov [dap_lba_high], eax
    mov word [dap_num_sectors], 8
    mov word [dap_buffer_offset], 0x0000
    mov word [dap_buffer_segment], 0x2000
    mov byte [bios_err], 0

    mov [saved_pm_esp], esp
    jmp 0x20:.pm16

[bits 16]
.pm16:
    mov ax, 0x28
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    mov eax, cr0
    and eax, ~1
    mov cr0, eax
    jmp 0x0000:.rm16

.rm16:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov sp, 0x7C00

    lidt [rm_idt_desc]
    sti

    mov si, disk_address_packet
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13
    jnc .ok
    mov byte [bios_err], 1
.ok:
    cli
    lgdt [gdt_descriptor]
    mov eax, cr0
    or  eax, 1
    mov cr0, eax
    jmp 0x08:.pm32

[bits 32]
.pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, [saved_pm_esp]

    movzx eax, byte [bios_err]
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; void enter_long_mode(uint32_t p4_phys, uint32_t kernel_entry, uint32_t fb_info_phys)
enter_long_mode:
    cli
    mov eax, [esp + 4] ; p4_phys
    mov esi, [esp + 8] ; kernel_entry
    mov edi, [esp + 12] ; fb_info_phys

    mov cr3, eax

    mov eax, cr4
    or  eax, 1 << 5      ; PAE
    mov cr4, eax

    mov ecx, 0xC0000080 ; IA32_EFER
    rdmsr
    or  eax, 1 << 8 ; LME
    wrmsr

    mov eax, cr0
    or  eax, 1 << 31 ; PG
    mov cr0, eax

    jmp 0x18:long_mode_entry

[bits 64]
long_mode_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax
    mov rsp, 0x9F000

    mov edi, edi ; zero-extend fb_info_phys -> rdi
    mov eax, esi ; zero-extend kernel_entry -> rax
    jmp rax

; --- Data & GDT ---
align 4
disk_address_packet:
    db 16
    db 0
dap_num_sectors:    dw 0
dap_buffer_offset:  dw 0
dap_buffer_segment: dw 0
dap_lba_low:        dd 0
dap_lba_high:       dd 0

boot_drive:   db 0
bios_err:     db 0
saved_pm_esp: dd 0

rm_idt_desc:
    dw 0x03FF
    dd 0x00000000

align 8
gdt_start:
    dq 0                 ; 0x00: null
    ; 0x08: 32-bit code
    dw 0xFFFF, 0x0000
    db 0x00, 10011010b, 11001111b, 0x00
    ; 0x10: 32-bit data
    dw 0xFFFF, 0x0000
    db 0x00, 10010010b, 11001111b, 0x00
    ; 0x18: 64-bit code
    dw 0x0000, 0x0000
    db 0x00, 10011010b, 00100000b, 0x00
    ; 0x20: 16-bit code
    dw 0xFFFF, 0x0000
    db 0x00, 10011010b, 00000000b, 0x00
    ; 0x28: 16-bit data
    dw 0xFFFF, 0x0000
    db 0x00, 10010010b, 00000000b, 0x00
gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start