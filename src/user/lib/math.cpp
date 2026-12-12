#include <math.h>
#include <stdint.h>

namespace {
    constexpr double PI = 3.14159265358979323846;
    constexpr double TWO_PI = 6.28318530717958647692;
    constexpr double HALF_PI = 1.57079632679489661923;
    constexpr double LN2 = 0.69314718055994530942;
    constexpr double INV_LN2 = 1.44269504088896340736;

    double wrap_pi(double x) {
        while (x > PI) x -= TWO_PI;
        while (x < -PI) x += TWO_PI;
        return x;
    }
}

extern "C" {
    double fabs(double x) {
        return x < 0.0 ? -x : x;
    }

    float fabsf(float x) {
        return x < 0.0f ? -x : x;
    }

    double floor(double x) {
        int64_t i = (int64_t)x;
        return (x < (double)i) ? (double)(i - 1) : (double)i;
    }

    float floorf(float x) {
        int64_t i = (int64_t)x;
        return (x < (float)i) ? (float)(i - 1) : (float)i;
    }

    double ceil(double x) {
        int64_t i = (int64_t)x;
        return (x > (double)i) ? (double)(i + 1) : (double)i;
    }

    float ceilf(float x) {
        int64_t i = (int64_t)x;
        return (x > (float)i) ? (float)(i + 1) : (float)i;
    }

    double sqrt(double x) {
        if (x <= 0.0) return 0.0;
        double g = (x > 1.0) ? (x * 0.5) : x;
        for (int i = 0; i < 16; i++) {
            g = 0.5 * (g + x / g);
        }
        return g;
    }

    float sqrtf(float x) {
        return (float)sqrt((double)x);
    }

    double exp(double x) {
        if (x < -40.0) return 0.0;
        if (x > 40.0) x = 40.0;
        int64_t k = (int64_t)(x * INV_LN2 + (x >= 0.0 ? 0.5 : -0.5));
        double r = x - (double)k * LN2;

        double term = 1.0;
        double sum = 1.0;
        for (int n = 1; n <= 18; n++) {
            term *= r / (double)n;
            sum += term;
        }

        double scale = 1.0;
        double base = (k >= 0) ? 2.0 : 0.5;
        uint64_t ak = (k >= 0) ? (uint64_t)k : (uint64_t)(-k);
        while (ak > 0) {
            if (ak & 1ULL) scale *= base;
            base *= base;
            ak >>= 1;
        }
        return sum * scale;
    }

    double log(double x) {
        if (x <= 0.0) return 0.0;
        int exp2 = 0;
        while (x >= 2.0) { x *= 0.5; exp2++; }
        while (x < 1.0) { x *= 2.0; exp2--; }

        double u = x - 1.0;
        double term = u;
        double sum = 0.0;
        for (int n = 1; n <= 24; n++) {
            sum += ((n & 1) ? term : -term) / (double)n;
            term *= u;
        }
        return (double)exp2 * LN2 + sum;
    }

    double pow(double base, double e) {
        if (e == 0.0) return 1.0;
        if (base <= 0.0) return 0.0;
        return exp(e * log(base));
    }

    double sin(double x) {
        x = wrap_pi(x);
        double x2 = x * x;
        double term = x;
        double sum = x;
        for (int n = 1; n <= 12; n++) {
            term *= -x2 / (double)((2 * n) * (2 * n + 1));
            sum += term;
        }
        return sum;
    }

    double cos(double x) {
        x = wrap_pi(x);
        double x2 = x * x;
        double term = 1.0;
        double sum = 1.0;
        for (int n = 1; n <= 12; n++) {
            term *= -x2 / (double)((2 * n - 1) * (2 * n));
            sum += term;
        }
        return sum;
    }

    double acos(double x) {
        if (x >= 1.0) return 0.0;
        if (x <= -1.0) return PI;
        double x2 = x * x;
        double term = x;
        double sum = x;
        for (int n = 1; n <= 14; n++) {
            term *= x2 * (double)((2 * n - 1) * (2 * n - 1)) / (double)((2 * n) * (2 * n + 1));
            sum += term;
        }
        return HALF_PI - sum;
    }

    double fmod(double x, double y) {
        if (y == 0.0) return 0.0;
        double q = (double)(int64_t)(x / y);
        return x - q * y;
    }

    float fmodf(float x, float y) {
        if (y == 0.0f) return 0.0f;
        float q = (float)(int64_t)(x / y);
        return x - q * y;
    }
} // extern "C"