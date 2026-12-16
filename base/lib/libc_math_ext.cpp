#include <math.h>

extern "C" double trunc(double x) {
    return (x >= 0.0) ? floor(x) : ceil(x);
}

extern "C" float truncf(float x) {
    return static_cast<float>(trunc(static_cast<double>(x)));
}

extern "C" double round(double x) {
    return (x >= 0.0) ? floor(x + 0.5) : ceil(x - 0.5);
}

extern "C" float roundf(float x) {
    return static_cast<float>(round(static_cast<double>(x)));
}

extern "C" float expf(float x) { return static_cast<float>(exp(static_cast<double>(x))); }
extern "C" float logf(float x) { return static_cast<float>(log(static_cast<double>(x))); }

extern "C" double log10(double x) {
    return log(x) * 0.43429448190325182765;
}

extern "C" float log10f(float x) {
    return static_cast<float>(log10(static_cast<double>(x)));
}

extern "C" float powf(float b, float e) {
    return static_cast<float>(pow(static_cast<double>(b), static_cast<double>(e)));
}

extern "C" float sinf(float x) { return static_cast<float>(sin(static_cast<double>(x))); }
extern "C" float cosf(float x) { return static_cast<float>(cos(static_cast<double>(x))); }

extern "C" double tan(double x) {
    return sin(x) / cos(x);
}

extern "C" float tanf(float x) {
    return static_cast<float>(tan(static_cast<double>(x)));
}

extern "C" double atan(double x) {
    if (isnan(x)) return x;
    bool neg = false;
    if (x < 0.0) {
        neg = true;
        x = -x;
    }

    bool inv = false;
    if (x > 1.0) {
        inv = true;
        x = 1.0 / x;
    }

    constexpr double TAN_PI_12 = 0.26794919243112270647;
    constexpr double SQRT3 = 1.73205080756887729353;
    constexpr double PI_6 = 0.52359877559829887308;

    bool shifted = false;
    if (x > TAN_PI_12) {
        x = (x * SQRT3 - 1.0) / (x + SQRT3);
        shifted = true;
    }

    double x2 = x * x;
    double res = x * (1.0 - x2 * (1.0 / 3.0 - x2 * (1.0 / 5.0 - x2 * (1.0 / 7.0 - x2 * (1.0 / 9.0 - x2 * (1.0 / 11.0 - x2 * (1.0 / 13.0)))))));

    if (shifted) res += PI_6;
    if (inv) res = M_PI_2 - res;
    return neg ? -res : res;
}

extern "C" float atanf(float x) {
    return static_cast<float>(atan(static_cast<double>(x)));
}

extern "C" double atan2(double y, double x) {
    if (x > 0.0) return atan(y / x);
    if (x < 0.0) return (y >= 0.0) ? (atan(y / x) + M_PI) : (atan(y / x) - M_PI);
    if (y > 0.0) return M_PI_2;
    if (y < 0.0) return -M_PI_2;
    return 0.0;
}

extern "C" float atan2f(float y, float x) {
    return static_cast<float>(atan2(static_cast<double>(y), static_cast<double>(x)));
}

extern "C" double asin(double x) {
    if (x <= -1.0) return -M_PI_2;
    if (x >= 1.0) return M_PI_2;
    return atan2(x, sqrt(1.0 - x * x));
}

extern "C" float asinf(float x) {
    return static_cast<float>(asin(static_cast<double>(x)));
}

extern "C" float acosf(float x) {
    return static_cast<float>(acos(static_cast<double>(x)));
}