#pragma once
#include <stdint.h>
#include <stddef.h>

void pic_remap();
void pic_unmask();
void pic_send_eoi(uint8_t irq);