#pragma once
// Freestanding pure C++20 3D math utilities for RIDGE 10 Hang Glider (zero CRT/STL).

#include <stdint.h>

namespace r10 {

static constexpr float kPi = 3.14159265358979323846f;
static constexpr float kTwoPi = 6.28318530717958647692f;
static constexpr float kHalfPi = 1.57079632679489661923f;
static constexpr float kDeg2Rad = kPi / 180.0f;
static constexpr float kRad2Deg = 180.0f / kPi;

inline float absf(float x) { return x < 0.0f ? -x : x; }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float smoothstep(float e0, float e1, float x) {
    const float span = e1 - e0;
    if (absf(span) < 1e-6f) return (x >= e1) ? 1.0f : 0.0f;
    const float t = clampf((x - e0) / span, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
inline bool isfinite_f(float x) {
    uint32_t u = 0u;
    __builtin_memcpy_inline(&u, &x, 4u);
    return (u & 0x7F800000u) != 0x7F800000u;
}
inline bool isfinite_d(double x) {
    uint64_t u = 0u;
    __builtin_memcpy_inline(&u, &x, 8u);
    return (u & 0x7FF0000000000000ull) != 0x7FF0000000000000ull;
}

inline float sqrtf_fast(float x) {
    if (x <= 0.0f) return 0.0f;
#if defined(__SSE2__)
    float r = 0.0f;
    __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x));
    return r;
#else
    float g = x * 0.5f + 0.5f;
    for (int i = 0; i < 6; ++i) g = 0.5f * (g + x / g);
    return g;
#endif
}

inline float wrap_pi(float a) {
    if (!isfinite_f(a)) return 0.0f;
    if (a >= -kPi && a <= kPi) return a;
    constexpr float kInvTwoPi = 1.0f / kTwoPi;
    const float turns = (a + kPi) * kInvTwoPi;
    const int32_t k = static_cast<int32_t>(turns) - ((turns < 0.0f && turns != static_cast<float>(static_cast<int32_t>(turns))) ? 1 : 0);
    a -= static_cast<float>(k) * kTwoPi;
    if (a > kPi) a -= kTwoPi;
    if (a < -kPi) a += kTwoPi;
    return a;
}

inline float sinf_fast(float x) {
    x = wrap_pi(x);
    if (x > kHalfPi) x = kPi - x;
    else if (x < -kHalfPi) x = -kPi - x;
    const float x2 = x * x;
    return x * (1.0f + x2 * (-0.16666667f + x2 * (0.0083333338f + x2 * (-0.0001984127f + x2 * 2.7557319e-6f))));
}

inline float cosf_fast(float x) {
    return sinf_fast(x + kHalfPi);
}

inline float tanf_fast(float x) {
    const float c = cosf_fast(x);
    return sinf_fast(x) / (absf(c) < 1e-4f ? (c >= 0.0f ? 1e-4f : -1e-4f) : c);
}

inline float atan2f_fast(float y, float x) {
    if (absf(x) < 1e-12f && absf(y) < 1e-12f) return 0.0f;
    const float ax = absf(x);
    const float ay = absf(y);
    const bool swap = ay > ax;
    const float z = swap ? (ax / ay) : (ay / ax);
    const float z2 = z * z;
    // Minimax rational/poly approximation on [0, 1] accurate to < 2e-5 rad
    float a = z * (0.9998660f + z2 * (-0.3302995f + z2 * (0.1801410f + z2 * (-0.0851330f + z2 * 0.0208351f))));
    if (swap) a = kHalfPi - a;
    if (x < 0.0f) a = kPi - a;
    if (y < 0.0f) a = -a;
    return a;
}

inline float asinf_fast(float x) {
    x = clampf(x, -1.0f, 1.0f);
    return atan2f_fast(x, sqrtf_fast(maxf(0.0f, 1.0f - x * x)));
}

inline float acosf_fast(float x) {
    x = clampf(x, -1.0f, 1.0f);
    return atan2f_fast(sqrtf_fast(maxf(0.0f, 1.0f - x * x)), x);
}

inline float lerp_angle(float a, float b, float t) {
    return wrap_pi(a + wrap_pi(b - a) * t);
}

inline float expf_fast(float x) {
    x = clampf(x, -20.0f, 20.0f);
    // 2^(x / ln2) via range reduction
    constexpr float kInvLn2 = 1.4426950408889634f;
    constexpr float kLn2 = 0.6931471805599453f;
    const int n = static_cast<int>(x * kInvLn2 + (x >= 0.0f ? 0.5f : -0.5f));
    const float r = x - static_cast<float>(n) * kLn2;
    const float p = 1.0f + r * (1.0f + r * (0.5f + r * (0.16666667f + r * (0.041666668f + r * 0.008333334f))));
    const int32_t exp_bits = (n + 127) << 23;
    float pow2 = 1.0f;
    __builtin_memcpy_inline(&pow2, &exp_bits, 4u);
    return p * pow2;
}

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(float s, const Vec3& a) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3d operator+(const Vec3d& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3d& a, const Vec3d& b) {
    return {static_cast<float>(a.x - b.x), static_cast<float>(a.y - b.y), static_cast<float>(a.z - b.z)};
}

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length_sq(const Vec3& v) { return dot(v, v); }
inline float length(const Vec3& v) { return sqrtf_fast(length_sq(v)); }
inline Vec3 normalize_or(const Vec3& v, const Vec3& fallback) {
    const float len = length(v);
    return (len > 1e-6f) ? (v * (1.0f / len)) : fallback;
}
inline Vec3 lerpv(const Vec3& a, const Vec3& b, float t) {
    return {lerpf(a.x, b.x, t), lerpf(a.y, b.y, t), lerpf(a.z, b.z, t)};
}
inline Vec3d lerp_vec3d(const Vec3d& a, const Vec3d& b, float t) {
    const double td = static_cast<double>(clampf(t, 0.0f, 1.0f));
    return {a.x + (b.x - a.x) * td, a.y + (b.y - a.y) * td, a.z + (b.z - a.z) * td};
}

inline Quat quat_normalize(Quat q) {
    const float n = sqrtf_fast(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n <= 1e-6f) return {0.0f, 0.0f, 0.0f, 1.0f};
    const float inv = 1.0f / n;
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

inline Quat quat_slerp(Quat a, Quat b, float t) {
    t = clampf(t, 0.0f, 1.0f);
    a = quat_normalize(a);
    b = quat_normalize(b);
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0.0f) {
        d = -d;
        b = {-b.x, -b.y, -b.z, -b.w};
    }
    if (d > 0.9995f) {
        return quat_normalize({
            lerpf(a.x, b.x, t),
            lerpf(a.y, b.y, t),
            lerpf(a.z, b.z, t),
            lerpf(a.w, b.w, t),
        });
    }
    const float theta = acosf_fast(clampf(d, -1.0f, 1.0f));
    const float sin_t = sinf_fast(theta);
    if (absf(sin_t) < 1e-6f) return a;
    const float w0 = sinf_fast((1.0f - t) * theta) / sin_t;
    const float w1 = sinf_fast(t * theta) / sin_t;
    return quat_normalize({
        a.x * w0 + b.x * w1,
        a.y * w0 + b.y * w1,
        a.z * w0 + b.z * w1,
        a.w * w0 + b.w * w1,
    });
}

// Column-basis 3x3 rotation matrix:
//   c0 = local +X in parent/world
//   c1 = local +Y in parent/world
//   c2 = local +Z in parent/world
struct Mat3 {
    Vec3 c0{1.0f, 0.0f, 0.0f};
    Vec3 c1{0.0f, 1.0f, 0.0f};
    Vec3 c2{0.0f, 0.0f, 1.0f};

    Vec3 mul(const Vec3& v) const {
        return c0 * v.x + c1 * v.y + c2 * v.z;
    }
    Vec3 mul_transpose(const Vec3& v) const {
        return {dot(c0, v), dot(c1, v), dot(c2, v)};
    }
    Mat3 mul_mat(const Mat3& r) const {
        return {mul(r.c0), mul(r.c1), mul(r.c2)};
    }
    Vec3 right() const { return c0; }
    Vec3 up() const { return c1; }
    Vec3 forward() const { return -c2; } // Glider & glTF 2.0 forward = -Z
};

// Build right-handed glider basis from Dirt Town yaw (+RIGHT), pitch (+NOSE UP), bank (+RIGHT WING DOWN).
inline Mat3 basis_from_ypb(float yaw, float pitch, float bank) {
    const float sy = sinf_fast(yaw);
    const float cy = cosf_fast(yaw);
    const float sp = sinf_fast(pitch);
    const float cp = cosf_fast(pitch);
    const float sb = sinf_fast(bank);
    const float cb = cosf_fast(bank);

    // Yaw frame: fwd0 = (+sy, 0, -cy), c0_y = (+cy, 0, +sy), c1_y = (0, 1, 0), c2_y = (-sy, 0, +cy)
    const Vec3 c0_y{cy, 0.0f, sy};
    const Vec3 c1_y{0.0f, 1.0f, 0.0f};
    const Vec3 c2_y{-sy, 0.0f, cy};

    // Pitch (+pitch raises nose -c2 toward +c1, so c2 tilts down and c1 tilts aft)
    const Vec3 c1_p = c1_y * cp + c2_y * sp;
    const Vec3 c2_p = c2_y * cp - c1_y * sp;

    // Roll (+bank drops right wing +c0 toward -c1, leans kingpost +c1 toward +c0)
    Mat3 m;
    m.c0 = c0_y * cb - c1_p * sb;
    m.c1 = c0_y * sb + c1_p * cb;
    m.c2 = c2_p;
    return m;
}

inline Mat3 rot_x(float a) {
    const float c = cosf_fast(a);
    const float s = sinf_fast(a);
    return {{1.0f, 0.0f, 0.0f}, {0.0f, c, s}, {0.0f, -s, c}};
}

inline Mat3 rot_z(float a) {
    const float c = cosf_fast(a);
    const float s = sinf_fast(a);
    return {{c, s, 0.0f}, {-s, c, 0.0f}, {0.0f, 0.0f, 1.0f}};
}

// Convert orthonormal right-handed column-basis Mat3 to unit quaternion (Shepperd's method).
inline Quat quat_from_mat3(const Mat3& m) {
    const float m00 = m.c0.x, m01 = m.c1.x, m02 = m.c2.x;
    const float m10 = m.c0.y, m11 = m.c1.y, m12 = m.c2.y;
    const float m20 = m.c0.z, m21 = m.c1.z, m22 = m.c2.z;
    const float tr = m00 + m11 + m22;
    Quat q{};
    if (tr > 0.0f) {
        const float s = sqrtf_fast(tr + 1.0f) * 2.0f;
        const float inv = (s > 1e-6f) ? (1.0f / s) : 0.0f;
        q = {(m21 - m12) * inv, (m02 - m20) * inv, (m10 - m01) * inv, 0.25f * s};
    } else if (m00 > m11 && m00 > m22) {
        const float s = sqrtf_fast(maxf(0.0f, 1.0f + m00 - m11 - m22)) * 2.0f;
        const float inv = (s > 1e-6f) ? (1.0f / s) : 0.0f;
        q = {0.25f * s, (m01 + m10) * inv, (m02 + m20) * inv, (m21 - m12) * inv};
    } else if (m11 > m22) {
        const float s = sqrtf_fast(maxf(0.0f, 1.0f + m11 - m00 - m22)) * 2.0f;
        const float inv = (s > 1e-6f) ? (1.0f / s) : 0.0f;
        q = {(m01 + m10) * inv, 0.25f * s, (m12 + m21) * inv, (m02 - m20) * inv};
    } else {
        const float s = sqrtf_fast(maxf(0.0f, 1.0f + m22 - m00 - m11)) * 2.0f;
        const float inv = (s > 1e-6f) ? (1.0f / s) : 0.0f;
        q = {(m02 + m20) * inv, (m12 + m21) * inv, 0.25f * s, (m10 - m01) * inv};
    }
    return quat_normalize(q);
}

inline Mat3 mat3_from_quat(Quat q) {
    q = quat_normalize(q);
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    return {
        {1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz),        2.0f * (xz - wy)},
        {2.0f * (xy - wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx)},
        {2.0f * (xz + wy),        2.0f * (yz - wx),        1.0f - 2.0f * (xx + yy)},
    };
}

inline Mat3 mat3_slerp(const Mat3& a, const Mat3& b, float t) {
    return mat3_from_quat(quat_slerp(quat_from_mat3(a), quat_from_mat3(b), t));
}

inline float damp_factor(float rate_hz, float dt) {
    return 1.0f - expf_fast(-maxf(rate_hz, 0.0f) * maxf(dt, 0.0f));
}

inline bool is_aligned_user_ptr(uintptr_t addr, uintptr_t align = 8u) {
    const uintptr_t mask = (align > 1u) ? (align - 1u) : 0ull;
    return addr >= 0x10000ull && addr < 0x00007FFFFFFFFFFFull && ((addr & mask) == 0ull);
}
inline bool is_aligned_user_ptr(const void* p, uintptr_t align = 8u) {
    return is_aligned_user_ptr(reinterpret_cast<uintptr_t>(p), align);
}

} // namespace r10
