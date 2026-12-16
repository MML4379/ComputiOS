#pragma once
#include <stddef.h>
#include <stdint.h>

#define CLOCKS_PER_SEC 1000

#ifdef __cplusplus
extern "C" {
#endif

typedef int64_t time_t;
typedef int64_t clock_t;

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};

time_t time(time_t* tloc);
clock_t clock(void);
double difftime(time_t time1, time_t time0);
time_t mktime(struct tm* tm);
struct tm* gmtime(const time_t* timer);
struct tm* localtime(const time_t* timer);

#ifdef __cplusplus
}
#endif