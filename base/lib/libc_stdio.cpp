#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <cpos/syscall.hpp>

struct __cpos_file {
    int fd;
    bool used;
    bool can_read;
    bool can_write;
    bool append;
    bool eof;
    bool err;
    int buf_mode;
    bool has_ungetc;
    unsigned char ungetc_ch;
    size_t rpos;
    size_t rlen;
    size_t wlen;
    unsigned char buf[BUFSIZ];
};

namespace {
    constexpr int MAX_STREAMS = 32;
    __cpos_file g_streams[MAX_STREAMS] = {};

    __cpos_file g_stdin = { 0, true, true, false, false, false, false, _IONBF, false, 0, 0, 0, 0, {} };
    __cpos_file g_stdout = { 1, true, false, true, false, false, false, _IOLBF, false, 0, 0, 0, 0, {} };
    __cpos_file g_stderr = { 2, true, false, true, false, false, false, _IONBF, false, 0, 0, 0, 0, {} };

    bool parse_mode(const char* mode, uint32_t* out_flags, bool* can_r, bool* can_w, bool* app) {
        if (!mode || !mode[0]) return false;
        bool plus = false;
        for (const char* p = mode + 1; *p; ++p) {
            if (*p == '+') plus = true;
        }

        *can_r = false;
        *can_w = false;
        *app = false;
        *out_flags = 0;

        if (mode[0] == 'r') {
            *can_r = true;
            *can_w = plus;
            *out_flags = cpos::sys::O_READ | (plus ? cpos::sys::O_WRITE : 0);
            return true;
        }
        if (mode[0] == 'w') {
            *can_r = plus;
            *can_w = true;
            *out_flags = cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC | (plus ? cpos::sys::O_READ : 0);
            return true;
        }
        if (mode[0] == 'a') {
            *can_r = plus;
            *can_w = true;
            *app = true;
            *out_flags = cpos::sys::O_WRITE | cpos::sys::O_CREATE | (plus ? cpos::sys::O_READ : 0);
            return true;
        }
        return false;
    }

    int flush_stream(FILE* f) {
        if (!f || !f->used) return EOF;
        if (f->wlen == 0) return 0;

        if (f->append && f->fd >= 3) {
            cpos::sys::lseek(static_cast<uint64_t>(f->fd), 0, SEEK_END);
        }

        size_t sent = 0;
        while (sent < f->wlen) {
            int64_t n = cpos::sys::write(static_cast<uint64_t>(f->fd), f->buf + sent, f->wlen - sent);
            if (n <= 0) {
                f->err = true;
                errno = EIO;
                return EOF;
            }
            sent += static_cast<size_t>(n);
        }
        f->wlen = 0;
        return 0;
    }

    struct OutSink {
        char* dst;
        size_t cap;
        size_t len;

        void put(char c) {
            if (dst && len + 1 < cap) dst[len] = c;
            len++;
        }

        void repeat(char c, int count) {
            for (int i = 0; i < count; ++i) put(c);
        }

        void write(const char* s, size_t n) {
            for (size_t i = 0; i < n; ++i) put(s[i]);
        }
    };

    size_t format_uint(uint64_t v, unsigned base, bool upper, char* tmp) {
        const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
        char rev[32];
        size_t n = 0;
        if (v == 0) {
            rev[n++] = '0';
        } else {
            while (v > 0) {
                rev[n++] = digits[v % base];
                v /= base;
            }
        }
        for (size_t i = 0; i < n; ++i) tmp[i] = rev[n - 1 - i];
        return n;
    }

    void emit_padded(OutSink& out, const char* prefix, size_t plen, const char* body, size_t blen, int width, bool left, bool zero_pad) {
        size_t total = plen + blen;
        int pad = (width > static_cast<int>(total)) ? (width - static_cast<int>(total)) : 0;

        if (!left && !zero_pad) out.repeat(' ', pad);
        out.write(prefix, plen);
        if (!left && zero_pad) out.repeat('0', pad);
        out.write(body, blen);
        if (left) out.repeat(' ', pad);
    }
}

FILE* stdin = &g_stdin;
FILE* stdout = &g_stdout;
FILE* stderr = &g_stderr;

extern "C" void __libc_flush_all_streams() {
    flush_stream(stdout);
    flush_stream(stderr);
    for (int i = 0; i < MAX_STREAMS; ++i) {
        if (g_streams[i].used) flush_stream(&g_streams[i]);
    }
}

extern "C" FILE* fdopen(int fd, const char* mode) {
    uint32_t flags = 0;
    bool can_r = false, can_w = false, app = false;
    if (fd < 0 || !parse_mode(mode, &flags, &can_r, &can_w, &app)) {
        errno = EINVAL;
        return nullptr;
    }

    for (int i = 0; i < MAX_STREAMS; ++i) {
        if (!g_streams[i].used) {
            FILE* f = &g_streams[i];
            memset(f, 0, sizeof(*f));
            f->fd = fd;
            f->used = true;
            f->can_read = can_r;
            f->can_write = can_w;
            f->append = app;
            f->buf_mode = _IOFBF;
            return f;
        }
    }
    errno = EMFILE;
    return nullptr;
}

extern "C" FILE* fopen(const char* path, const char* mode) {
    uint32_t flags = 0;
    bool can_r = false, can_w = false, app = false;
    if (!path || !parse_mode(mode, &flags, &can_r, &can_w, &app)) {
        errno = EINVAL;
        return nullptr;
    }

    int64_t fd = cpos::sys::open(path, flags);
    if (fd < 0) {
        errno = ENOENT;
        return nullptr;
    }

    if (app) {
        cpos::sys::lseek(static_cast<uint64_t>(fd), 0, SEEK_END);
    }

    FILE* f = fdopen(static_cast<int>(fd), mode);
    if (!f) {
        cpos::sys::close(static_cast<uint64_t>(fd));
        return nullptr;
    }
    return f;
}

extern "C" int fflush(FILE* stream) {
    if (!stream) {
        __libc_flush_all_streams();
        return 0;
    }
    return flush_stream(stream);
}

extern "C" int fclose(FILE* stream) {
    if (!stream || !stream->used) return EOF;
    int rc = flush_stream(stream);
    if (stream->fd >= 3) {
        if (cpos::sys::close(static_cast<uint64_t>(stream->fd)) < 0) rc = EOF;
    }
    if (stream != stdin && stream != stdout && stream != stderr) {
        memset(stream, 0, sizeof(*stream));
    }
    return rc;
}

extern "C" size_t fread(void* ptr, size_t size, size_t nmemb, FILE* stream) {
    if (!ptr || !stream || !stream->used || !stream->can_read || size == 0 || nmemb == 0) return 0;
    if (stream->wlen > 0) flush_stream(stream);

    size_t total = size * nmemb;
    auto* dst = static_cast<unsigned char*>(ptr);
    size_t got = 0;

    if (stream->has_ungetc && got < total) {
        dst[got++] = stream->ungetc_ch;
        stream->has_ungetc = false;
    }

    while (got < total) {
        if (stream->rpos < stream->rlen) {
            size_t avail = stream->rlen - stream->rpos;
            size_t take = (total - got < avail) ? (total - got) : avail;
            memcpy(dst + got, stream->buf + stream->rpos, take);
            stream->rpos += take;
            got += take;
            continue;
        }

        if (total - got >= BUFSIZ) {
            int64_t n = cpos::sys::read(static_cast<uint64_t>(stream->fd), dst + got, total - got);
            if (n < 0) {
                stream->err = true;
                errno = EIO;
                break;
            }
            if (n == 0) {
                stream->eof = true;
                break;
            }
            got += static_cast<size_t>(n);
        } else {
            int64_t n = cpos::sys::read(static_cast<uint64_t>(stream->fd), stream->buf, BUFSIZ);
            if (n < 0) {
                stream->err = true;
                errno = EIO;
                break;
            }
            if (n == 0) {
                stream->eof = true;
                break;
            }
            stream->rpos = 0;
            stream->rlen = static_cast<size_t>(n);
        }
    }

    return got / size;
}

extern "C" size_t fwrite(const void* ptr, size_t size, size_t nmemb, FILE* stream) {
    if (!ptr || !stream || !stream->used || !stream->can_write || size == 0 || nmemb == 0) return 0;

    if (stream->rpos < stream->rlen || stream->has_ungetc) {
        long unread = static_cast<long>(stream->rlen - stream->rpos) + (stream->has_ungetc ? 1 : 0);
        if (stream->fd >= 3 && unread > 0) {
            cpos::sys::lseek(static_cast<uint64_t>(stream->fd), -unread, SEEK_CUR);
        }
        stream->rpos = 0;
        stream->rlen = 0;
        stream->has_ungetc = false;
    }

    size_t total = size * nmemb;
    const auto* src = static_cast<const unsigned char*>(ptr);
    size_t sent = 0;

    while (sent < total) {
        size_t space = BUFSIZ - stream->wlen;
        size_t chunk = (total - sent < space) ? (total - sent) : space;
        memcpy(stream->buf + stream->wlen, src + sent, chunk);
        stream->wlen += chunk;
        sent += chunk;

        bool need_flush = (stream->wlen == BUFSIZ) || (stream->buf_mode == _IONBF);
        if (!need_flush && stream->buf_mode == _IOLBF) {
            if (memchr(stream->buf + stream->wlen - chunk, '\n', chunk) != nullptr) need_flush = true;
        }
        if (need_flush && flush_stream(stream) == EOF) break;
    }

    return sent / size;
}

extern "C" int fseek(FILE* stream, long offset, int whence) {
    if (!stream || !stream->used || stream->fd < 3) {
        errno = ESPIPE;
        return -1;
    }
    if (flush_stream(stream) == EOF) return -1;

    if (whence == SEEK_CUR) {
        long unread = static_cast<long>(stream->rlen - stream->rpos) + (stream->has_ungetc ? 1 : 0);
        offset -= unread;
    }

    stream->rpos = 0;
    stream->rlen = 0;
    stream->has_ungetc = false;
    stream->eof = false;

    int64_t pos = cpos::sys::lseek(static_cast<uint64_t>(stream->fd), offset, static_cast<uint32_t>(whence));
    if (pos < 0) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

extern "C" long ftell(FILE* stream) {
    if (!stream || !stream->used || stream->fd < 3) {
        errno = ESPIPE;
        return -1L;
    }
    int64_t pos = cpos::sys::lseek(static_cast<uint64_t>(stream->fd), 0, SEEK_CUR);
    if (pos < 0) return -1L;
    pos += static_cast<int64_t>(stream->wlen);
    pos -= static_cast<int64_t>(stream->rlen - stream->rpos);
    if (stream->has_ungetc) pos -= 1;
    return static_cast<long>(pos);
}

extern "C" void rewind(FILE* stream) {
    if (!stream) return;
    fseek(stream, 0, SEEK_SET);
    stream->err = false;
}

extern "C" int feof(FILE* stream) { return (stream && stream->eof) ? 1 : 0; }
extern "C" int ferror(FILE* stream) { return (stream && stream->err) ? 1 : 0; }
extern "C" void clearerr(FILE* stream) { if (stream) { stream->eof = false; stream->err = false; } }
extern "C" int fileno(FILE* stream) { return (stream && stream->used) ? stream->fd : -1; }

extern "C" int fgetc(FILE* stream) {
    unsigned char ch = 0;
    if (fread(&ch, 1, 1, stream) != 1) return EOF;
    return ch;
}

extern "C" int getc(FILE* stream) { return fgetc(stream); }
extern "C" int getchar(void) { return fgetc(stdin); }

extern "C" int ungetc(int c, FILE* stream) {
    if (c == EOF || !stream || !stream->used || stream->has_ungetc) return EOF;
    stream->ungetc_ch = static_cast<unsigned char>(c);
    stream->has_ungetc = true;
    stream->eof = false;
    return stream->ungetc_ch;
}

extern "C" char* fgets(char* s, int size, FILE* stream) {
    if (!s || size <= 0 || !stream) return nullptr;
    int i = 0;
    while (i + 1 < size) {
        int c = fgetc(stream);
        if (c == EOF) {
            if (i == 0) return nullptr;
            break;
        }
        s[i++] = static_cast<char>(c);
        if (c == '\n') break;
    }
    s[i] = '\0';
    return s;
}

extern "C" int fputc(int c, FILE* stream) {
    unsigned char ch = static_cast<unsigned char>(c);
    if (fwrite(&ch, 1, 1, stream) != 1) return EOF;
    return ch;
}

extern "C" int putc(int c, FILE* stream) { return fputc(c, stream); }
extern "C" int putchar(int c) { return fputc(c, stdout); }

extern "C" int fputs(const char* s, FILE* stream) {
    if (!s || !stream) return EOF;
    size_t n = strlen(s);
    return (fwrite(s, 1, n, stream) == n) ? 0 : EOF;
}

extern "C" int puts(const char* s) {
    if (fputs(s, stdout) == EOF) return EOF;
    return (fputc('\n', stdout) == EOF) ? EOF : 0;
}

extern "C" int remove(const char* pathname) {
    if (!pathname) {
        errno = EINVAL;
        return -1;
    }
    if (cpos::sys::unlink(pathname) < 0) {
        errno = ENOENT;
        return -1;
    }
    return 0;
}

extern "C" int rename(const char*, const char*) {
    errno = ENOSYS;
    return -1;
}

extern "C" void perror(const char* s) {
    if (s && s[0]) fprintf(stderr, "%s: %s\n", s, strerror(errno));
    else fprintf(stderr, "%s\n", strerror(errno));
}

extern "C" int vsnprintf(char* str, size_t size, const char* fmt, va_list ap) {
    OutSink out{ str, size, 0 };
    if (!fmt) fmt = "";

    for (const char* p = fmt; *p; ++p) {
        if (*p != '%') {
            out.put(*p);
            continue;
        }
        ++p;
        if (*p == '%') {
            out.put('%');
            continue;
        }

        bool left = false, plus = false, space = false, alt = false, zero = false;
        while (*p) {
            if (*p == '-') left = true;
            else if (*p == '+') plus = true;
            else if (*p == ' ') space = true;
            else if (*p == '#') alt = true;
            else if (*p == '0') zero = true;
            else break;
            ++p;
        }

        int width = 0;
        if (*p == '*') {
            width = va_arg(ap, int);
            if (width < 0) {
                left = true;
                width = -width;
            }
            ++p;
        } else {
            while (isdigit(static_cast<unsigned char>(*p))) {
                width = width * 10 + (*p - '0');
                ++p;
            }
        }

        int prec = -1;
        if (*p == '.') {
            ++p;
            prec = 0;
            if (*p == '*') {
                prec = va_arg(ap, int);
                if (prec < 0) prec = -1;
                ++p;
            } else {
                while (isdigit(static_cast<unsigned char>(*p))) {
                    prec = prec * 10 + (*p - '0');
                    ++p;
                }
            }
        }

        int len_mod = 0; // 0=int, -2=hh, -1=h, 1=l, 2=ll/z/t/j
        if (*p == 'h') {
            len_mod = (p[1] == 'h') ? (p += 2, -2) : (p += 1, -1);
        } else if (*p == 'l') {
            len_mod = (p[1] == 'l') ? (p += 2, 2) : (p += 1, 1);
        } else if (*p == 'z' || *p == 't' || *p == 'j') {
            len_mod = 2;
            ++p;
        }

        char spec = *p;
        if (!spec) break;

        if (spec == 'c') {
            char ch = static_cast<char>(va_arg(ap, int));
            emit_padded(out, "", 0, &ch, 1, width, left, false);
        } else if (spec == 's') {
            const char* s = va_arg(ap, const char*);
            if (!s) s = "(null)";
            size_t slen = (prec >= 0) ? strnlen(s, static_cast<size_t>(prec)) : strlen(s);
            emit_padded(out, "", 0, s, slen, width, left, false);
        } else if (spec == 'd' || spec == 'i') {
            int64_t val = 0;
            if (len_mod == 2) val = va_arg(ap, long long);
            else if (len_mod == 1) val = va_arg(ap, long);
            else if (len_mod == -1) val = static_cast<short>(va_arg(ap, int));
            else if (len_mod == -2) val = static_cast<signed char>(va_arg(ap, int));
            else val = va_arg(ap, int);

            char prefix[2];
            size_t plen = 0;
            uint64_t mag = 0;
            if (val < 0) {
                prefix[plen++] = '-';
                mag = static_cast<uint64_t>(-(val + 1)) + 1ULL;
            } else {
                if (plus) prefix[plen++] = '+';
                else if (space) prefix[plen++] = ' ';
                mag = static_cast<uint64_t>(val);
            }

            char digits[64];
            size_t dlen = (prec == 0 && mag == 0) ? 0 : format_uint(mag, 10, false, digits);
            char body[96];
            size_t blen = 0;
            while (prec > 0 && static_cast<int>(blen + dlen) < prec && blen + dlen < sizeof(body)) {
                body[blen++] = '0';
            }
            memcpy(body + blen, digits, dlen);
            blen += dlen;
            emit_padded(out, prefix, plen, body, blen, width, left, zero && prec < 0);
        } else if (spec == 'u' || spec == 'x' || spec == 'X' || spec == 'o' || spec == 'p') {
            uint64_t val = 0;
            if (spec == 'p') {
                val = reinterpret_cast<uintptr_t>(va_arg(ap, void*));
                alt = true;
            } else if (len_mod == 2) val = va_arg(ap, unsigned long long);
            else if (len_mod == 1) val = va_arg(ap, unsigned long);
            else if (len_mod == -1) val = static_cast<unsigned short>(va_arg(ap, unsigned int));
            else if (len_mod == -2) val = static_cast<unsigned char>(va_arg(ap, unsigned int));
            else val = va_arg(ap, unsigned int);

            unsigned base = (spec == 'o') ? 8 : ((spec == 'u') ? 10 : 16);
            bool upper = (spec == 'X');

            char prefix[2];
            size_t plen = 0;
            if (alt && (spec == 'p' || val != 0)) {
                if (spec == 'o') {
                    prefix[plen++] = '0';
                } else if (spec == 'x' || spec == 'X' || spec == 'p') {
                    prefix[plen++] = '0';
                    prefix[plen++] = upper ? 'X' : 'x';
                }
            }

            char digits[64];
            size_t dlen = (prec == 0 && val == 0 && spec != 'p') ? 0 : format_uint(val, base, upper, digits);
            char body[96];
            size_t blen = 0;
            while (prec > 0 && static_cast<int>(blen + dlen) < prec && blen + dlen < sizeof(body)) {
                body[blen++] = '0';
            }
            memcpy(body + blen, digits, dlen);
            blen += dlen;
            emit_padded(out, prefix, plen, body, blen, width, left, zero && prec < 0);
        } else if (spec == 'f' || spec == 'F' || spec == 'g' || spec == 'G' || spec == 'e' || spec == 'E') {
            double v = va_arg(ap, double);
            bool neg = (v < 0.0);
            if (neg) v = -v;

            char prefix[2];
            size_t plen = 0;
            if (neg) prefix[plen++] = '-';
            else if (plus) prefix[plen++] = '+';
            else if (space) prefix[plen++] = ' ';

            if (isnan(v)) {
                emit_padded(out, prefix, plen, "nan", 3, width, left, false);
            } else if (isinf(v)) {
                emit_padded(out, prefix, plen, "inf", 3, width, left, false);
            } else {
                int p_dig = (prec < 0) ? 6 : (prec > 9 ? 9 : prec);
                double scale = 1.0;
                for (int i = 0; i < p_dig; ++i) scale *= 10.0;

                double scaled = v * scale + 0.5;
                uint64_t whole = static_cast<uint64_t>(scaled / scale);
                uint64_t frac = static_cast<uint64_t>(scaled - static_cast<double>(whole) * scale);

                char body[96];
                size_t blen = format_uint(whole, 10, false, body);
                if (p_dig > 0) {
                    body[blen++] = '.';
                    char fbuf[32];
                    size_t flen = format_uint(frac, 10, false, fbuf);
                    for (int i = static_cast<int>(flen); i < p_dig; ++i) body[blen++] = '0';
                    memcpy(body + blen, fbuf, flen);
                    blen += flen;
                    if (spec == 'g' || spec == 'G') {
                        while (blen > 0 && body[blen - 1] == '0') blen--;
                        if (blen > 0 && body[blen - 1] == '.') blen--;
                    }
                }
                emit_padded(out, prefix, plen, body, blen, width, left, zero);
            }
        } else if (spec == 'n') {
            int* nptr = va_arg(ap, int*);
            if (nptr) *nptr = static_cast<int>(out.len);
        } else {
            out.put('%');
            out.put(spec);
        }
    }

    if (str && size > 0) {
        str[(out.len < size) ? out.len : (size - 1)] = '\0';
    }
    return static_cast<int>(out.len);
}

extern "C" int snprintf(char* str, size_t size, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(str, size, fmt, ap);
    va_end(ap);
    return r;
}

extern "C" int vsprintf(char* str, const char* fmt, va_list ap) {
    return vsnprintf(str, static_cast<size_t>(-1) >> 1, fmt, ap);
}

extern "C" int sprintf(char* str, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsprintf(str, fmt, ap);
    va_end(ap);
    return r;
}

extern "C" int vfprintf(FILE* stream, const char* fmt, va_list ap) {
    char stack_buf[512];
    va_list ap_copy;
    va_copy(ap_copy, ap);
    int needed = vsnprintf(stack_buf, sizeof(stack_buf), fmt, ap);
    if (needed < 0) {
        va_end(ap_copy);
        return -1;
    }

    if (static_cast<size_t>(needed) < sizeof(stack_buf)) {
        va_end(ap_copy);
        return (fwrite(stack_buf, 1, static_cast<size_t>(needed), stream) == static_cast<size_t>(needed)) ? needed : -1;
    }

    char* dyn = static_cast<char*>(malloc(static_cast<size_t>(needed) + 1));
    if (!dyn) {
        va_end(ap_copy);
        return -1;
    }
    vsnprintf(dyn, static_cast<size_t>(needed) + 1, fmt, ap_copy);
    va_end(ap_copy);

    size_t wrote = fwrite(dyn, 1, static_cast<size_t>(needed), stream);
    free(dyn);
    return (wrote == static_cast<size_t>(needed)) ? needed : -1;
}

extern "C" int fprintf(FILE* stream, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(stream, fmt, ap);
    va_end(ap);
    return r;
}

extern "C" int vprintf(const char* fmt, va_list ap) {
    return vfprintf(stdout, fmt, ap);
}

extern "C" int printf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return r;
}

extern "C" int vsscanf(const char* str, const char* fmt, va_list ap) {
    if (!str || !fmt) return 0;
    const char* s = str;
    int assigned = 0;

    for (const char* f = fmt; *f; ++f) {
        if (isspace(static_cast<unsigned char>(*f))) {
            while (isspace(static_cast<unsigned char>(*s))) ++s;
            continue;
        }
        if (*f != '%') {
            if (*s != *f) break;
            ++s;
            continue;
        }
        ++f;
        if (*f == '%') {
            if (*s != '%') break;
            ++s;
            continue;
        }

        bool suppress = false;
        if (*f == '*') {
            suppress = true;
            ++f;
        }

        int width = 0;
        while (isdigit(static_cast<unsigned char>(*f))) {
            width = width * 10 + (*f - '0');
            ++f;
        }

        int len_mod = 0;
        if (*f == 'l') len_mod = (f[1] == 'l') ? (f += 2, 2) : (f += 1, 1);
        else if (*f == 'h') len_mod = (f[1] == 'h') ? (f += 2, -2) : (f += 1, -1);

        char spec = *f;
        if (!spec) break;

        if (spec == 'n') {
            if (!suppress) *va_arg(ap, int*) = static_cast<int>(s - str);
            continue;
        }

        if (spec == 'c') {
            int count = (width > 0) ? width : 1;
            char* dst = suppress ? nullptr : va_arg(ap, char*);
            int i = 0;
            for (; i < count && *s; ++i, ++s) {
                if (dst) dst[i] = *s;
            }
            if (i < count) break;
            if (!suppress) assigned++;
            continue;
        }

        while (isspace(static_cast<unsigned char>(*s))) ++s;
        if (!*s) break;

        if (spec == 's') {
            char* dst = suppress ? nullptr : va_arg(ap, char*);
            int i = 0;
            while (*s && !isspace(static_cast<unsigned char>(*s)) && (width == 0 || i < width)) {
                if (dst) dst[i] = *s;
                ++i;
                ++s;
            }
            if (i == 0) break;
            if (dst) dst[i] = '\0';
            if (!suppress) assigned++;
        } else if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'x' || spec == 'X' || spec == 'o') {
            char tmp[64];
            size_t tlen = 0;
            size_t max_w = (width > 0 && width < 63) ? static_cast<size_t>(width) : 63;
            while (tlen < max_w && s[tlen] && !isspace(static_cast<unsigned char>(s[tlen]))) {
                tmp[tlen] = s[tlen];
                tlen++;
            }
            tmp[tlen] = '\0';

            int base = (spec == 'i') ? 0 : ((spec == 'x' || spec == 'X') ? 16 : ((spec == 'o') ? 8 : 10));
            char* end = nullptr;
            if (spec == 'd' || spec == 'i') {
                long long v = strtoll(tmp, &end, base);
                if (end == tmp) break;
                s += (end - tmp);
                if (!suppress) {
                    if (len_mod == 2) *va_arg(ap, long long*) = v;
                    else if (len_mod == 1) *va_arg(ap, long*) = static_cast<long>(v);
                    else if (len_mod == -1) *va_arg(ap, short*) = static_cast<short>(v);
                    else *va_arg(ap, int*) = static_cast<int>(v);
                    assigned++;
                }
            } else {
                unsigned long long v = strtoull(tmp, &end, base);
                if (end == tmp) break;
                s += (end - tmp);
                if (!suppress) {
                    if (len_mod == 2) *va_arg(ap, unsigned long long*) = v;
                    else if (len_mod == 1) *va_arg(ap, unsigned long*) = static_cast<unsigned long>(v);
                    else if (len_mod == -1) *va_arg(ap, unsigned short*) = static_cast<unsigned short>(v);
                    else *va_arg(ap, unsigned int*) = static_cast<unsigned int>(v);
                    assigned++;
                }
            }
        } else if (spec == 'f' || spec == 'g' || spec == 'e') {
            char* end = nullptr;
            double v = strtod(s, &end);
            if (end == s) break;
            s = end;
            if (!suppress) {
                if (len_mod >= 1) *va_arg(ap, double*) = v;
                else *va_arg(ap, float*) = static_cast<float>(v);
                assigned++;
            }
        } else {
            break;
        }
    }

    return assigned;
}

extern "C" int sscanf(const char* str, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsscanf(str, fmt, ap);
    va_end(ap);
    return r;
}