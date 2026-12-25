[org 0x7c00]

start:
    cli
    jmp 0x0000:.cs_ok
.cs_ok:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00

    mov [boot_drive], dl

    mov si, msg_stage1
    call print_string

    mov word [dap_num_sectors], 60
    mov word [dap_buffer_offset], 0x0000
    mov word [dap_buffer_segment], 0x0800
    mov dword [dap_lba_low], 1
    mov dword [dap_lba_high], 0

    mov si, disk_address_packet
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13
    jc disk_error

    mov dl, [boot_drive]
    xor dh, dh
    jmp 0x0000:0x8000

disk_error:
    mov si, msg_disk_error
    call print_string
hang:
    hlt
    jmp hang

print_string:
    pusha
.print_loop:
    lodsb
    test al, al
    jz .done
    mov ah, 0x0E
    mov bh, 0
    mov bl, 0x07
    int 0x10
    jmp .print_loop
.done:
    popa
    ret

disk_address_packet:
    db 16
    db 0
dap_num_sectors: dw 0
dap_buffer_offset: dw 0
dap_buffer_segment: dw 0
dap_lba_low: dd 0
dap_lba_high: dd 0

boot_drive: db 0
msg_stage1: db "Starting ComputiOS...", 0x0D, 0x0A, 0
msg_disk_error: db "Startup Error: Disk read error!", 0

times 446 - ($-$$) db 0
times 64 db 0
dw 0xAA55