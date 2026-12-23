#pragma once
#include <stdint.h>
#include <stddef.h>

void serial_init();
bool serial_is_present();
void serial_register_device();
void serial_write_char(char c);
void serial_write_str(const char* s);
void serial_panic_write(const char* s);
void serial_write_hex8(uint8_t v);
void serial_write_hex16(uint16_t v);
void serial_write_hex32(uint32_t v);
void serial_write_hex64(uint64_t v);
const char* serial_get_klog();
size_t serial_get_klog_len();