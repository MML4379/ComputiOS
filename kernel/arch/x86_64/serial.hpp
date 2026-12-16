#pragma once
#include <stdint.h>
#include <stddef.h>

void serial_init();
void serial_register_device();
void serial_write_char(char c);
void serial_write_str(const char* s);
void serial_write_hex8(uint8_t v);
void serial_write_hex16(uint16_t v);
void serial_write_hex32(uint32_t v);
void serial_write_hex64(uint64_t v);