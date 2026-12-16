#pragma once
#include <stdint.h>
#include <stddef.h>

#define S_IFMT 0170000
#define S_IFREG 0100000
#define S_IFDIR 0040000

#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t mode_t;

struct stat {
    mode_t st_mode;
    int64_t st_size;
};

int stat(const char* path, struct stat* buf);
int mkdir(const char* path, mode_t mode);

#ifdef __cplusplus
}
#endif