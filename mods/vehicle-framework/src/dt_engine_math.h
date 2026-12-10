#pragma once
// Freestanding math utilities for Dirt Town vehicle/engine simulation & audio mixing.
// Zero CRT/STL dependency — compiles cleanly under both Win64 clang++ (/nodefaultlib) and host C++20.

#include <stdint.h>

namespace dt_eng {

static constexpr float kPi = 3.14159265358979323846f;
static constexpr float kTau = 6.28318530717958647692f;
static constexpr float kHalfPi = 1.57079632679489661923f;

inline bool isfinite_f(float x) {
    uint32_t u = 0;
    __builtin_memcpy(&u, &x, sizeof(u));
    return (u & 0x7F800000u) != 0x7F800000u;
}
inline float absf(float x) { return x < 0.0f ? -x : x; }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline float clampf(float x, float lo, float hi) {
    if (!(x >= lo)) return lo;
    if (x > hi) return hi;
    return x;
}
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

inline float smoothstep(float e0, float e1, float x) {
    if (e1 <= e0) return x >= e1 ? 1.0f : 0.0f;
    float t = clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float move_toward(float cur, float target, float max_delta) {
    float d = target - cur;
    if (absf(d) <= max_delta) return target;
    return cur + (d > 0.0f ? max_delta : -max_delta);
}

inline float sqrtf_fast(float x) {
    if (!(x > 0.0f) || !isfinite_f(x)) return 0.0f;
#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
    float out;
    __asm__("sqrtss %1, %0" : "=x"(out) : "x"(x));
    return out;
#else
    float g = x * 0.5f + 0.5f;
    for (int i = 0; i < 6; ++i) g = 0.5f * (g + x / g);
    return g;
#endif
}

inline float wrap_pi(float a) {
    if (!isfinite_f(a) || absf(a) > 1e6f) return 0.0f;
    const float k = a * (1.0f / kTau);
    const int64_t n = static_cast<int64_t>(k >= 0.0f ? (k + 0.5f) : (k - 0.5f));
    a -= static_cast<float>(n) * kTau;
    if (a > kPi) a -= kTau;
    else if (a < -kPi) a += kTau;
    return a;
}

inline float sinf_fast(float x) {
    x = wrap_pi(x);
    if (x > kHalfPi) x = kPi - x;
    else if (x < -kHalfPi) x = -kPi - x;
    float x2 = x * x;
    return x * (1.0f + x2 * (-0.16666667f + x2 * (0.008333331f + x2 * (-0.000198409f + x2 * 2.7526e-6f))));
}

inline float cosf_fast(float x) {
    return sinf_fast(x + kHalfPi);
}

inline float atan2f_fast(float y, float x) {
    if (!isfinite_f(x) || !isfinite_f(y)) return 0.0f;
    if (x == 0.0f && y == 0.0f) return 0.0f;
    const float ax = absf(x);
    const float ay = absf(y);
    const float mn = minf(ax, ay);
    const float mx = maxf(ax, ay);
    const float z = mn / (mx + 1e-12f);
    const float z2 = z * z;
    float a = z * (0.9998660f + z2 * (-0.3302995f + z2 * (0.1801410f + z2 * (-0.0851330f + z2 * 0.0208351f))));
    if (ay > ax) a = kHalfPi - a;
    if (x < 0.0f) a = kPi - a;
    if (y < 0.0f) a = -a;
    return a;
}

inline float expf_fast(float x) {
    x = clampf(x, -20.0f, 20.0f);
    float t = x * 1.4426950408889634f;
    int k = static_cast<int>(t >= 0.0f ? (t + 0.5f) : (t - 0.5f));
    float f = (t - static_cast<float>(k)) * 0.6931471805599453f;
    float p = 1.0f + f * (1.0f + f * (0.5f + f * (0.16666667f + f * (0.04166667f + f * 0.00833333f))));
    int32_t exp_bits = (k + 127) << 23;
    float scale = 1.0f;
    uint32_t u = static_cast<uint32_t>(exp_bits);
    __builtin_memcpy(&scale, &u, sizeof(scale));
    return p * scale;
}

// Fast natural logarithm using IEEE-754 mantissa decomposition + odd-series approximation.
inline float logf_fast(float x) {
    if (x <= 1e-12f) return -27.63102f;
    uint32_t bits = 0;
    __builtin_memcpy(&bits, &x, sizeof(bits));
    int32_t exp2 = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127;
    uint32_t man_bits = (bits & 0x007FFFFFu) | (127u << 23);
    float m = 1.0f;
    __builtin_memcpy(&m, &man_bits, sizeof(m));
    // Normalize m into [sqrt(0.5), sqrt(2)] for tight series convergence
    if (m > 1.41421356f) {
        m *= 0.5f;
        exp2 += 1;
    }
    float y = (m - 1.0f) / (m + 1.0f);
    float y2 = y * y;
    float ln_m = 2.0f * y * (1.0f + y2 * (0.33333333f + y2 * (0.20000000f + y2 * 0.14285714f)));
    return ln_m + static_cast<float>(exp2) * 0.69314718f;
}

inline float exp_smooth(float a, float b, float rate, float dt) {
    return lerpf(a, b, 1.0f - expf_fast(-rate * dt));
}

} // namespace dt_eng
