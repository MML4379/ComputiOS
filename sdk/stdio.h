#pragma once
#include <stddef.h>
#include <stdarg.h>

#define EOF (-1)
#define BUFSIZ 4096
#define FILENAME_MAX 256

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2

#ifdef __cplusplus
extern "C" {
#endif

typedef struct __cpos_file FILE;

extern FILE* stdin;
extern FILE* stdout;
extern FILE* stderr;

FILE* fopen(const char* path, const char* mode);
FILE* fdopen(int fd, const char* mode);
int fclose(FILE* stream);
int fflush(FILE* stream);

size_t fread(void* ptr, size_t size, size_t nmemb, FILE* stream);
size_t fwrite(const void* ptr, size_t size, size_t nmemb, FILE* stream);

int fseek(FILE* stream, long offset, int whence);
long ftell(FILE* stream);
void rewind(FILE* stream);

int feof(FILE* stream);
int ferror(FILE* stream);
void clearerr(FILE* stream);
int fileno(FILE* stream);

int fgetc(FILE* stream);
int getc(FILE* stream);
int getchar(void);
int ungetc(int c, FILE* stream);
char* fgets(char* s, int size, FILE* stream);

int fputc(int c, FILE* stream);
int putc(int c, FILE* stream);
int putchar(int c);
int fputs(const char* s, FILE* stream);
int puts(const char* s);

int remove(const char* pathname);
int rename(const char* oldpath, const char* newpath);
void perror(const char* s);

int vsnprintf(char* str, size_t size, const char* fmt, va_list ap);
int snprintf(char* str, size_t size, const char* fmt, ...);
int vsprintf(char* str, const char* fmt, va_list ap);
int sprintf(char* str, const char* fmt, ...);
int vfprintf(FILE* stream, const char* fmt, va_list ap);
int fprintf(FILE* stream, const char* fmt, ...);
int vprintf(const char* fmt, va_list ap);
int printf(const char* fmt, ...);

int vsscanf(const char* str, const char* fmt, va_list ap);
int sscanf(const char* str, const char* fmt, ...);

#ifdef __cplusplus
}
#endif