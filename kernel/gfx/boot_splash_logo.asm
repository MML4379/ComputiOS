section .rodata
align 16

global cpos_splash_bmp_start
global cpos_splash_bmp_end

cpos_splash_bmp_start:
    incbin "assets/icons/cpos-256.bmp"
cpos_splash_bmp_end: