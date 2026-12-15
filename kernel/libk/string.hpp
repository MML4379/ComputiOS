#pragma once
#include <stdint.h>
#include <stddef.h>

extern "C" {
    uint64_t strlen(const char* s);
    int strcmp(const char* a, const char* b);
    int strncmp(const char* a, const char* b, uint64_t n);
    char* strcpy(char* dst, const char* src);
    char* strncpy(char* dst, const char* src, uint64_t n);
    bool streq(const char* a, const char* b);
    char* strdup(const char* s);
}