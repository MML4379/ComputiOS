#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <time.h>
#include <errno.h>
#include <cpos/syscall.hpp>

namespace {
    int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
        y -= (m <= 2) ? 1 : 0;
        int64_t era = (y >= 0 ? y : y - 399) / 400;
        unsigned yoe = static_cast<unsigned>(y - era * 400);
        unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + static_cast<int64_t>(doe) - 719468;
    }

    void civil_from_days(int64_t z, int& y_out, int& m_out, int& d_out, int& yday_out) {
        z += 719468;
        int64_t era = (z >= 0 ? z : z - 146096) / 146097;
        unsigned doe = static_cast<unsigned>(z - era * 146097);
        unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        int64_t y = static_cast<int64_t>(yoe) + era * 400;
        unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        unsigned mp = (5 * doy + 2) / 153;
        unsigned d = doy - (153 * mp + 2) / 5 + 1;
        unsigned m = mp + (mp < 10 ? 3 : -9);
        y += (m <= 2) ? 1 : 0;

        y_out = static_cast<int>(y);
        m_out = static_cast<int>(m);
        d_out = static_cast<int>(d);

        int64_t jan1 = days_from_civil(y, 1, 1);
        yday_out = static_cast<int>(days_from_civil(y, m, d) - jan1);
    }

    struct tm g_tm = {};
}

extern "C" int open(const char* path, int flags, ...) {
    if (!path) {
        errno = EINVAL;
        return -1;
    }

    uint32_t kflags = 0;
    int acc = flags & O_ACCMODE;
    if (acc == O_RDONLY || acc == O_RDWR) kflags |= cpos::sys::OPEN_READ;
    if (acc == O_WRONLY || acc == O_RDWR) kflags |= cpos::sys::OPEN_WRITE;
    if (flags & O_CREAT) kflags |= cpos::sys::OPEN_CREATE;
    if (flags & O_TRUNC) kflags |= cpos::sys::OPEN_TRUNC;

    int64_t fd = cpos::sys::open(path, kflags);
    if (fd < 0) {
        errno = ENOENT;
        return -1;
    }
    if (flags & O_APPEND) {
        cpos::sys::lseek(static_cast<uint64_t>(fd), 0, SEEK_END);
    }
    return static_cast<int>(fd);
}

extern "C" ssize_t read(int fd, void* buf, size_t count) {
    int64_t r = cpos::sys::read(static_cast<uint64_t>(fd), buf, count);
    if (r < 0) {
        errno = EBADF;
        return -1;
    }
    return r;
}

extern "C" ssize_t write(int fd, const void* buf, size_t count) {
    int64_t r = cpos::sys::write(static_cast<uint64_t>(fd), buf, count);
    if (r < 0) {
        errno = EBADF;
        return -1;
    }
    return r;
}

extern "C" int close(int fd) {
    if (cpos::sys::close(static_cast<uint64_t>(fd)) < 0) {
        errno = EBADF;
        return -1;
    }
    return 0;
}

extern "C" off_t lseek(int fd, off_t offset, int whence) {
    int64_t r = cpos::sys::lseek(static_cast<uint64_t>(fd), offset, static_cast<uint32_t>(whence));
    if (r < 0) {
        errno = EINVAL;
        return -1;
    }
    return r;
}

extern "C" int unlink(const char* pathname) {
    if (cpos::sys::unlink(pathname) < 0) {
        errno = ENOENT;
        return -1;
    }
    return 0;
}

extern "C" int rmdir(const char* pathname) {
    return unlink(pathname);
}

extern "C" int isatty(int fd) {
    return (fd >= 0 && fd <= 2) ? 1 : 0;
}

extern "C" pid_t getpid(void) {
    return static_cast<pid_t>(cpos::sys::getpid());
}

extern "C" int stat(const char* path, struct stat* buf) {
    if (!path || !buf) {
        errno = EINVAL;
        return -1;
    }
    cpos::sys::FileInfo info{};
    if (cpos::sys::stat(path, &info) < 0) {
        errno = ENOENT;
        return -1;
    }
    buf->st_size = static_cast<int64_t>(info.size);
    buf->st_mode = (info.flags == cpos::sys::TYPE_DIR) ? (S_IFDIR | 0755) : (S_IFREG | 0644);
    return 0;
}

extern "C" int mkdir(const char* path, mode_t) {
    if (!path) {
        errno = EINVAL;
        return -1;
    }
    if (cpos::sys::mkdir(path) < 0) {
        errno = EEXIST;
        return -1;
    }
    return 0;
}

extern "C" time_t time(time_t* tloc) {
    cpos::sys::RtcTime rt{};
    if (cpos::sys::get_time(&rt) < 0) return -1;

    int64_t days = days_from_civil(rt.year, rt.month, rt.day);
    time_t secs = days * 86400LL + rt.hour * 3600LL + rt.minute * 60LL + rt.second;
    if (tloc) *tloc = secs;
    return secs;
}

extern "C" double difftime(time_t time1, time_t time0) {
    return static_cast<double>(time1 - time0);
}

extern "C" time_t mktime(struct tm* tm) {
    if (!tm) return -1;
    int64_t days = days_from_civil(tm->tm_year + 1900, static_cast<unsigned>(tm->tm_mon + 1), static_cast<unsigned>(tm->tm_mday));
    return days * 86400LL + tm->tm_hour * 3600LL + tm->tm_min * 60LL + tm->tm_sec;
}

extern "C" struct tm* gmtime(const time_t* timer) {
    if (!timer) return nullptr;
    int64_t t = *timer;
    int64_t days = (t >= 0) ? (t / 86400LL) : ((t - 86399LL) / 86400LL);
    int64_t rem = t - days * 86400LL;

    int y = 0, m = 0, d = 0, yday = 0;
    civil_from_days(days, y, m, d, yday);

    g_tm.tm_year = y - 1900;
    g_tm.tm_mon = m - 1;
    g_tm.tm_mday = d;
    g_tm.tm_yday = yday;
    g_tm.tm_wday = static_cast<int>(((days + 4) % 7 + 7) % 7);
    g_tm.tm_hour = static_cast<int>(rem / 3600LL);
    g_tm.tm_min = static_cast<int>((rem % 3600LL) / 60LL);
    g_tm.tm_sec = static_cast<int>(rem % 60LL);
    g_tm.tm_isdst = 0;
    return &g_tm;
}

extern "C" struct tm* localtime(const time_t* timer) {
    return gmtime(timer);
}

extern "C" clock_t clock(void) {
    return static_cast<clock_t>(cpos::sys::uptime_ms());
}

extern "C" unsigned int sleep(unsigned int seconds) {
    uint64_t target = cpos::sys::uptime_ms() + static_cast<uint64_t>(seconds) * 1000ULL;
    while (cpos::sys::uptime_ms() < target) {
        cpos::sys::yield();
    }
    return 0;
}

extern "C" int usleep(useconds_t usec) {
    uint64_t ms = (static_cast<uint64_t>(usec) + 999ULL) / 1000ULL;
    if (ms == 0) {
        cpos::sys::yield();
        return 0;
    }
    uint64_t target = cpos::sys::uptime_ms() + ms;
    while (cpos::sys::uptime_ms() < target) {
        cpos::sys::yield();
    }
    return 0;
}