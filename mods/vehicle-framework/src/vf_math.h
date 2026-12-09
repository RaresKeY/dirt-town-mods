#pragma once
/* Dirt Town Vehicle Framework — Freestanding 3D Math & Geometry Primitives (vf_math.h)
 * Zero CRT / STL dependencies. Shared 1:1 between vehicle_framework.dll and host tests.
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_vf {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kHalfPi = 1.57079632679489661923f;
constexpr float kDegToRad = kPi / 180.0f;

inline bool isfinite_f(float x) {
    uint32_t bits = 0u;
    __builtin_memcpy(&bits, &x, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}
inline bool isfinite_d(double x) {
    uint64_t bits = 0u;
    __builtin_memcpy(&bits, &x, sizeof(bits));
    return (bits & 0x7FF0000000000000ULL) != 0x7FF0000000000000ULL;
}

inline float absf(float x) { return x < 0.0f ? -x : x; }
inline double absd(double x) { return x < 0.0 ? -x : x; }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline float clampf(float x, float lo, float hi) {
    if (!isfinite_f(x)) return lo;
    return x < lo ? lo : (x > hi ? hi : x);
}
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

inline float sqrtf_fast(float x) {
    if (!isfinite_f(x) || x <= 0.0f) return 0.0f;
#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
    float out;
    __asm__("sqrtss %1, %0" : "=x"(out) : "x"(x));
    return out;
#else
    float g = x;
    uint32_t bits = 0u;
    __builtin_memcpy(&bits, &x, sizeof(bits));
    bits = (bits >> 1) + 0x1FC00000u;
    __builtin_memcpy(&g, &bits, sizeof(g));
    g = 0.5f * (g + x / g);
    g = 0.5f * (g + x / g);
    g = 0.5f * (g + x / g);
    return g;
#endif
}

inline double floor_d_fast(double x) {
    if (!isfinite_d(x)) return 0.0;
    if (x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;
    const int64_t i = static_cast<int64_t>(x);
    const double fi = static_cast<double>(i);
    return (x < fi) ? (fi - 1.0) : fi;
}

/* O(1) periodic modulo into [0, period) — guaranteed finite, never loops on large/Inf inputs. */
inline float wrap_mod(float x, float period) {
    if (!isfinite_f(x) || !isfinite_f(period) || period <= 1e-6f) return 0.0f;
    const double dx = static_cast<double>(x);
    const double dp = static_cast<double>(period);
    const double q = floor_d_fast(dx / dp);
    double r = dx - q * dp;
    if (r < 0.0) r += dp;
    if (r >= dp) r -= dp;
    return static_cast<float>(r);
}

/* O(1) angle reduction into [-pi, pi] — guaranteed finite, never hangs on Inf/huge inputs. */
inline float wrap_pi(float a) {
    if (!isfinite_f(a)) return 0.0f;
    constexpr double kPiD = 3.14159265358979323846;
    constexpr double kTwoPiD = 6.28318530717958647692;
    const double q = floor_d_fast((static_cast<double>(a) + kPiD) / kTwoPiD);
    double r = static_cast<double>(a) - q * kTwoPiD;
    if (r > kPiD) r -= kTwoPiD;
    if (r < -kPiD) r += kTwoPiD;
    return static_cast<float>(r);
}

inline float sinf_fast(float x) {
    x = wrap_pi(x);
    if (x > kHalfPi) x = kPi - x;
    else if (x < -kHalfPi) x = -kPi - x;
    const float x2 = x * x;
    return x * (1.0f + x2 * (-1.0f / 6.0f + x2 * (1.0f / 120.0f - x2 / 5040.0f)));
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

inline float acosf_fast(float x) {
    x = clampf(x, -1.0f, 1.0f);
    return atan2f_fast(sqrtf_fast(maxf(0.0f, 1.0f - x * x)), x);
}

inline float expf_fast(float x) {
    x = clampf(x, -20.0f, 20.0f);
    constexpr float kInvLn2 = 1.4426950408889634f;
    constexpr float kLn2 = 0.6931471805599453f;
    const float kf = x * kInvLn2;
    const int ki = static_cast<int>(kf >= 0.0f ? (kf + 0.5f) : (kf - 0.5f));
    const float r = x - static_cast<float>(ki) * kLn2;
    const float p = 1.0f + r * (1.0f + r * (0.5f + r * (1.0f / 6.0f + r * (1.0f / 24.0f + r / 120.0f))));
    int exp_bits = (ki + 127);
    if (exp_bits < 1) return 0.0f;
    if (exp_bits > 254) exp_bits = 254;
    const uint32_t u = static_cast<uint32_t>(exp_bits) << 23;
    float pow2 = 1.0f;
    __builtin_memcpy(&pow2, &u, sizeof(pow2));
    return p * pow2;
}

inline float exp_smooth(float cur, float target, float rate, float dt) {
    return cur + (target - cur) * (1.0f - expf_fast(-rate * dt));
}

inline double exp_smooth_d(double cur, double target, float rate, float dt) {
    const double k = static_cast<double>(1.0f - expf_fast(-rate * dt));
    return cur + (target - cur) * k;
}

inline float exp_smooth_angle(float cur, float target, float rate, float dt) {
    const float diff = wrap_pi(target - cur);
    return wrap_pi(cur + diff * (1.0f - expf_fast(-rate * dt)));
}

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
};

struct Vec3d {
    double x = 0.0, y = 0.0, z = 0.0;
    Vec3d operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3d operator+(const Vec3d& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3d& o) const {
        return {static_cast<float>(x - o.x), static_cast<float>(y - o.y), static_cast<float>(z - o.z)};
    }
};

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length_sq(const Vec3& v) { return dot(v, v); }
inline float length(const Vec3& v) { return sqrtf_fast(length_sq(v)); }
inline Vec3 normalize_or(const Vec3& v, const Vec3& fb = {0.0f, 1.0f, 0.0f}) {
    const float l = length(v);
    return (l > 1e-6f) ? (v * (1.0f / l)) : fb;
}

struct Quat {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
};

inline Quat quat_identity() { return {0.0f, 0.0f, 0.0f, 1.0f}; }

inline Quat quat_normalize(const Quat& q) {
    const float l = sqrtf_fast(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (l < 1e-6f) return quat_identity();
    const float inv = 1.0f / l;
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

inline Quat quat_mul(const Quat& a, const Quat& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

inline Quat quat_from_axis_angle(const Vec3& axis, float rad) {
    const Vec3 a = normalize_or(axis, {0.0f, 1.0f, 0.0f});
    const float h = rad * 0.5f;
    const float s = sinf_fast(h);
    return {a.x * s, a.y * s, a.z * s, cosf_fast(h)};
}

inline Quat quat_from_euler_yxz(float yaw, float pitch, float roll) {
    const Quat qy = quat_from_axis_angle({0.0f, 1.0f, 0.0f}, yaw);
    const Quat qx = quat_from_axis_angle({1.0f, 0.0f, 0.0f}, pitch);
    const Quat qz = quat_from_axis_angle({0.0f, 0.0f, 1.0f}, roll);
    return quat_normalize(quat_mul(quat_mul(qy, qx), qz));
}

inline Vec3 quat_rotate(const Quat& q, const Vec3& v) {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}

inline Quat quat_conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }

inline Vec3d lerp_vec3d(const Vec3d& a, const Vec3d& b, float t) {
    const double td = static_cast<double>(clampf(t, 0.0f, 1.0f));
    return {
        a.x + (b.x - a.x) * td,
        a.y + (b.y - a.y) * td,
        a.z + (b.z - a.z) * td,
    };
}

/* Shortest-arc normalized quaternion interpolation (fast small-angle path). */
inline Quat quat_nlerp(const Quat& a, const Quat& b, float t) {
    const float tc = clampf(t, 0.0f, 1.0f);
    const float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    const float sign = (d < 0.0f) ? -1.0f : 1.0f;
    return quat_normalize({
        a.x + (b.x * sign - a.x) * tc,
        a.y + (b.y * sign - a.y) * tc,
        a.z + (b.z * sign - a.z) * tc,
        a.w + (b.w * sign - a.w) * tc,
    });
}

/* Exact shortest-arc spherical linear interpolation matching Dirt Town's World::interpolate_for_render. */
inline Quat quat_slerp(Quat a, Quat b, float t) {
    const float tc = clampf(t, 0.0f, 1.0f);
    a = quat_normalize(a);
    b = quat_normalize(b);
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0.0f) {
        d = -d;
        b = {-b.x, -b.y, -b.z, -b.w};
    }
    if (d > 0.9995f) return quat_nlerp(a, b, tc);
    const float theta = acosf_fast(clampf(d, -1.0f, 1.0f));
    const float sin_t = sinf_fast(theta);
    if (absf(sin_t) < 1e-6f) return a;
    const float w0 = sinf_fast((1.0f - tc) * theta) / sin_t;
    const float w1 = sinf_fast(tc * theta) / sin_t;
    return quat_normalize({
        a.x * w0 + b.x * w1,
        a.y * w0 + b.y * w1,
        a.z * w0 + b.z * w1,
        a.w * w0 + b.w * w1,
    });
}

struct Mat3 {
    // Row-major 3x3 basis
    float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

    Vec3 mul(const Vec3& v) const {
        return {
            m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z,
        };
    }

    Vec3 mul_transpose(const Vec3& v) const {
        return {
            m[0] * v.x + m[3] * v.y + m[6] * v.z,
            m[1] * v.x + m[4] * v.y + m[7] * v.z,
            m[2] * v.x + m[5] * v.y + m[8] * v.z,
        };
    }

    Vec3 right() const { return {m[0], m[3], m[6]}; }
    Vec3 up() const { return {m[1], m[4], m[7]}; }
    Vec3 forward() const { return {m[2], m[5], m[8]}; }
};

inline Mat3 quat_to_mat3(const Quat& q_in) {
    const Quat q = quat_normalize(q_in);
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    Mat3 r{};
    r.m[0] = 1.0f - 2.0f * (yy + zz); r.m[1] = 2.0f * (xy - wz);        r.m[2] = 2.0f * (xz + wy);
    r.m[3] = 2.0f * (xy + wz);        r.m[4] = 1.0f - 2.0f * (xx + zz); r.m[5] = 2.0f * (yz - wx);
    r.m[6] = 2.0f * (xz - wy);        r.m[7] = 2.0f * (yz + wx);        r.m[8] = 1.0f - 2.0f * (xx + yy);
    return r;
}

inline Quat mat3_to_quat(const Mat3& m) {
    const float tr = m.m[0] + m.m[4] + m.m[8];
    Quat q{};
    if (tr > 0.0f) {
        const float s = sqrtf_fast(tr + 1.0f) * 2.0f;
        if (s < 1e-6f) return quat_identity();
        q.w = 0.25f * s;
        q.x = (m.m[7] - m.m[5]) / s;
        q.y = (m.m[2] - m.m[6]) / s;
        q.z = (m.m[3] - m.m[1]) / s;
    } else if (m.m[0] > m.m[4] && m.m[0] > m.m[8]) {
        const float s = sqrtf_fast(1.0f + m.m[0] - m.m[4] - m.m[8]) * 2.0f;
        if (s < 1e-6f) return quat_identity();
        q.w = (m.m[7] - m.m[5]) / s;
        q.x = 0.25f * s;
        q.y = (m.m[1] + m.m[3]) / s;
        q.z = (m.m[2] + m.m[6]) / s;
    } else if (m.m[4] > m.m[8]) {
        const float s = sqrtf_fast(1.0f + m.m[4] - m.m[0] - m.m[8]) * 2.0f;
        if (s < 1e-6f) return quat_identity();
        q.w = (m.m[2] - m.m[6]) / s;
        q.x = (m.m[1] + m.m[3]) / s;
        q.y = 0.25f * s;
        q.z = (m.m[5] + m.m[7]) / s;
    } else {
        const float s = sqrtf_fast(1.0f + m.m[8] - m.m[0] - m.m[4]) * 2.0f;
        if (s < 1e-6f) return quat_identity();
        q.w = (m.m[3] - m.m[1]) / s;
        q.x = (m.m[2] + m.m[6]) / s;
        q.y = (m.m[5] + m.m[7]) / s;
        q.z = 0.25f * s;
    }
    return quat_normalize(q);
}

struct Transform {
    Vec3 pos{};
    Quat rot = quat_identity();
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

inline Transform combine_transform(const Transform& parent, const Transform& local) {
    Transform out{};
    const Vec3 scaled{local.pos.x * parent.scale.x, local.pos.y * parent.scale.y, local.pos.z * parent.scale.z};
    out.pos = parent.pos + quat_rotate(parent.rot, scaled);
    out.rot = quat_normalize(quat_mul(parent.rot, local.rot));
    out.scale = {parent.scale.x * local.scale.x, parent.scale.y * local.scale.y, parent.scale.z * local.scale.z};
    return out;
}

struct Aabb {
    Vec3 min_pt{};
    Vec3 max_pt{};
};

inline bool aabb_overlaps(const Aabb& a, const Aabb& b) {
    return a.min_pt.x <= b.max_pt.x && a.max_pt.x >= b.min_pt.x &&
           a.min_pt.y <= b.max_pt.y && a.max_pt.y >= b.min_pt.y &&
           a.min_pt.z <= b.max_pt.z && a.max_pt.z >= b.min_pt.z;
}

// String helpers (zero-CRT)
inline bool cstr_eq(const char* a, const char* b) {
    if (!a || !b) return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return false;
        ++i;
    }
    return a[i] == b[i];
}

inline void cstr_copy(char* dst, size_t cap, const char* src) {
    if (!cap) return;
    size_t i = 0;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

inline uint32_t fnv1a_32(const void* data, size_t len, uint32_t seed = 2166136261u) {
    const auto* p = static_cast<const uint8_t*>(data);
    uint32_t h = seed;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint32_t>(p[i]);
        h *= 16777619u;
    }
    return h;
}

inline uint32_t fnv1a_str(const char* s) {
    if (!s) return 0u;
    size_t n = 0;
    while (s[n]) ++n;
    return fnv1a_32(s, n);
}

} // namespace dt_vf
