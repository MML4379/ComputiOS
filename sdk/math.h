#pragma once

#ifdef __cplusplus
extern "C" {
#endif

double fabs(double x);
float fabsf(float x);

double floor(double x);
float floorf(float x);

double ceil(double x);
float ceilf(float x);

double sqrt(double x);
float sqrtf(float x);

double exp(double x);
double log(double x);
double pow(double base, double exp);

double sin(double x);
double cos(double x);
double acos(double x);

double fmod(double x, double y);
float fmodf(float x, float y);

#ifdef __cplusplus
}
#endif