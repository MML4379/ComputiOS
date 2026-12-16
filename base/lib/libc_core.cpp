#include <ctype.h>
#include <errno.h>
#include <string.h>

static int g_errno = 0;

extern "C" int* __cpos_errno_location(void) {
    return &g_errno;
}

extern "C" int iscntrl(int c) { return (c >= 0 && c <= 0x1F) || c == 0x7F; }
extern "C" int isblank(int c) { return c == ' ' || c == '\t'; }
extern "C" int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
extern "C" int isdigit(int c) { return c >= '0' && c <= '9'; }
extern "C" int isupper(int c) { return c >= 'A' && c <= 'Z'; }
extern "C" int islower(int c) { return c >= 'a' && c <= 'z'; }
extern "C" int isalpha(int c) { return isupper(c) || islower(c); }
extern "C" int isalnum(int c) { return isalpha(c) || isdigit(c); }
extern "C" int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
extern "C" int isprint(int c) { return c >= 0x20 && c <= 0x7E; }
extern "C" int isgraph(int c) { return c >= 0x21 && c <= 0x7E; }
extern "C" int ispunct(int c) { return isgraph(c) && !isalnum(c); }
extern "C" int tolower(int c) { return isupper(c) ? (c + ('a' - 'A')) : c; }
extern "C" int toupper(int c) { return islower(c) ? (c - ('a' - 'A')) : c; }

extern "C" void* memchr(const void* ptr, int ch, size_t n) {
    const unsigned char* p = static_cast<const unsigned char*>(ptr);
    unsigned char target = static_cast<unsigned char>(ch);
    for (size_t i = 0; i < n; ++i) {
        if (p[i] == target) return const_cast<unsigned char*>(p + i);
    }
    return nullptr;
}

extern "C" size_t strnlen(const char* s, size_t maxlen) {
    size_t n = 0;
    while (n < maxlen && s[n] != '\0') ++n;
    return n;
}

extern "C" char* strcat(char* dst, const char* src) {
    char* p = dst;
    while (*p) ++p;
    while ((*p++ = *src++) != '\0') {}
    return dst;
}

extern "C" char* strncat(char* dst, const char* src, size_t n) {
    char* p = dst;
    while (*p) ++p;
    size_t i = 0;
    for (; i < n && src[i] != '\0'; ++i) p[i] = src[i];
    p[i] = '\0';
    return dst;
}

extern "C" int strcasecmp(const char* a, const char* b) {
    while (*a && *b) {
        int ca = tolower(static_cast<unsigned char>(*a));
        int cb = tolower(static_cast<unsigned char>(*b));
        if (ca != cb) return ca - cb;
        ++a;
        ++b;
    }
    return tolower(static_cast<unsigned char>(*a)) - tolower(static_cast<unsigned char>(*b));
}

extern "C" int strncasecmp(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        int ca = tolower(static_cast<unsigned char>(a[i]));
        int cb = tolower(static_cast<unsigned char>(b[i]));
        if (ca != cb || ca == 0) return ca - cb;
    }
    return 0;
}

extern "C" char* strrchr(const char* s, int ch) {
    const char* last = nullptr;
    char target = static_cast<char>(ch);
    for (;; ++s) {
        if (*s == target) last = s;
        if (*s == '\0') break;
    }
    return const_cast<char*>(last);
}

extern "C" char* strstr(const char* haystack, const char* needle) {
    if (*needle == '\0') return const_cast<char*>(haystack);
    for (const char* h = haystack; *h; ++h) {
        const char* p = h;
        const char* q = needle;
        while (*p && *q && *p == *q) {
            ++p;
            ++q;
        }
        if (*q == '\0') return const_cast<char*>(h);
    }
    return nullptr;
}

extern "C" size_t strspn(const char* s, const char* accept) {
    size_t n = 0;
    while (s[n] && strchr(accept, s[n]) != nullptr) ++n;
    return n;
}

extern "C" size_t strcspn(const char* s, const char* reject) {
    size_t n = 0;
    while (s[n] && strchr(reject, s[n]) == nullptr) ++n;
    return n;
}

extern "C" char* strpbrk(const char* s, const char* accept) {
    for (; *s; ++s) {
        if (strchr(accept, *s) != nullptr) return const_cast<char*>(s);
    }
    return nullptr;
}

extern "C" char* strtok_r(char* str, const char* delim, char** saveptr) {
    char* p = str ? str : *saveptr;
    if (!p) return nullptr;
    p += strspn(p, delim);
    if (*p == '\0') {
        *saveptr = nullptr;
        return nullptr;
    }
    char* tok = p;
    p += strcspn(p, delim);
    if (*p != '\0') {
        *p = '\0';
        *saveptr = p + 1;
    } else {
        *saveptr = nullptr;
    }
    return tok;
}

extern "C" char* strtok(char* str, const char* delim) {
    static char* s_save = nullptr;
    return strtok_r(str, delim, &s_save);
}

extern "C" const char* strerror(int errnum) {
    switch (errnum) {
        case 0: return "Success";
        case EPERM: return "Operation not permitted";
        case ENOENT: return "No such file or directory";
        case ESRCH: return "No such process";
        case EINTR: return "Interrupted system call";
        case EIO: return "I/O error";
        case EBADF: return "Bad file descriptor";
        case EAGAIN: return "Try again";
        case ENOMEM: return "Out of memory";
        case EACCES: return "Permission denied";
        case EFAULT: return "Bad address";
        case EBUSY: return "Device or resource busy";
        case EEXIST: return "File exists";
        case ENOTDIR: return "Not a directory";
        case EISDIR: return "Is a directory";
        case EINVAL: return "Invalid argument";
        case EMFILE: return "Too many open files";
        case ENOSPC: return "No space left on device";
        case ESPIPE: return "Illegal seek";
        case EROFS: return "Read-only file system";
        case ERANGE: return "Result out of range";
        case ENAMETOOLONG: return "File name too long";
        case ENOSYS: return "Function not implemented";
        case ENOTEMPTY: return "Directory not empty";
        default: return "Unknown error";
    }
}