#pragma once

#define M_E 2.71828182845904523536
#define M_PI 3.14159265358979323846
#define M_PI_2 1.57079632679489661923
#define M_PI_4 0.78539816339744830962
#define M_SQRT2 1.41421356237309504880

#define HUGE_VAL (__builtin_huge_val())
#define HUGE_VALF (__builtin_huge_valf())
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))

#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)

#ifdef __cplusplus
extern "C" {
#endif

double fabs(double x);
float fabsf(float x);

double floor(double x);
float floorf(float x);

double ceil(double x);
float ceilf(float x);

double trunc(double x);
float truncf(float x);

double round(double x);
float roundf(float x);

double sqrt(double x);
float sqrtf(float x);

double exp(double x);
float expf(float x);

double log(double x);
float logf(float x);

double log10(double x);
float log10f(float x);

double pow(double base, double exp);
float powf(float base, float exp);

double sin(double x);
float sinf(float x);

double cos(double x);
float cosf(float x);

double tan(double x);
float tanf(float x);

double asin(double x);
float asinf(float x);

double acos(double x);
float acosf(float x);

double atan(double x);
float atanf(float x);

double atan2(double y, double x);
float atan2f(float y, float x);

double fmod(double x, double y);
float fmodf(float x, float y);

#ifdef __cplusplus
}
#endif