section .rodata
align 16

global user_test_app_start
global user_test_app_end

user_test_app_start:
    incbin "build/user/test_app.bin"
user_test_app_end: