#pragma once
#include <stdint.h>
#include <stddef.h>

void kputc(char c);
void kputs(const char* s);
void kprintf(const char* fmt, ...);