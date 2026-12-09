#pragma once
// Freestanding math & 3D transform utilities for the private Dirt Town QH-400 plugin.
// Compiles cleanly under both freestanding Win64 clang++ (/nodefaultlib) and host Linux g++/clang++.

#include <stdint.h>

namespace qh {

static constexpr float kPi = 3.14159265358979323846f;
static constexpr float kTau = 6.28318530717958647692f;
static constexpr float kHalfPi = 1.57079632679489661923f;
static constexpr float kDegToRad = kPi / 180.0f;
static constexpr float kRadToDeg = 180.0f / kPi;

inline float absf(float x) { return x < 0.0f ? -x : x; }
inline double absd(double x) { return x < 0.0 ? -x : x; }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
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
    if (x <= 0.0f) return 0.0f;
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
    while (a > kPi) a -= kTau;
    while (a < -kPi) a += kTau;
    return a;
}

inline float fposmod(float x, float m) {
    if (m <= 0.0f) return 0.0f;
    int q = static_cast<int>(x / m);
    float r = x - static_cast<float>(q) * m;
    if (r < 0.0f) r += m;
    if (r >= m) r -= m;
    return r;
}

// Accurate minimax sin/cos (max error < 1e-6 across all angles)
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

inline float tanf_fast(float x) {
    float c = cosf_fast(x);
    return absf(c) < 1e-5f ? (sinf_fast(x) >= 0.0f ? 1e5f : -1e5f) : (sinf_fast(x) / c);
}

inline float atanf_fast(float z) {
    // Range reduction to [0, 1]
    bool neg = z < 0.0f;
    if (neg) z = -z;
    bool inv = z > 1.0f;
    if (inv) z = 1.0f / z;
    float z2 = z * z;
    // Degree-9 Chebyshev minimax approximation (< 1.5e-5 error)
    float r = z * (0.9998660f + z2 * (-0.3302995f + z2 * (0.1801410f + z2 * (-0.0851330f + z2 * 0.0208351f))));
    if (inv) r = kHalfPi - r;
    return neg ? -r : r;
}

inline float atan2f_fast(float y, float x) {
    if (x > 0.0f) return atanf_fast(y / x);
    if (x < 0.0f) return y >= 0.0f ? atanf_fast(y / x) + kPi : atanf_fast(y / x) - kPi;
    if (y > 0.0f) return kHalfPi;
    if (y < 0.0f) return -kHalfPi;
    return 0.0f;
}

inline float asinf_fast(float x) {
    x = clampf(x, -1.0f, 1.0f);
    float d = sqrtf_fast(maxf(0.0f, 1.0f - x * x));
    return atan2f_fast(x, d);
}

inline float acosf_fast(float x) {
    x = clampf(x, -1.0f, 1.0f);
    return atan2f_fast(sqrtf_fast(maxf(0.0f, 1.0f - x * x)), x);
}

inline float lerp_angle(float a, float b, float t) {
    return wrap_pi(a + wrap_pi(b - a) * clampf(t, 0.0f, 1.0f));
}

inline float expf_fast(float x) {
    x = clampf(x, -20.0f, 20.0f);
    // e^x = 2^(x / ln2)
    float t = x * 1.4426950408889634f;
    int k = static_cast<int>(t >= 0.0f ? (t + 0.5f) : (t - 0.5f));
    float f = (t - static_cast<float>(k)) * 0.6931471805599453f;
    float p = 1.0f + f * (1.0f + f * (0.5f + f * (0.16666667f + f * (0.04166667f + f * 0.00833333f))));
    // Multiply by 2^k via IEEE-754 exponent adjustment
    int32_t exp_bits = (k + 127) << 23;
    float scale = 1.0f;
    uint32_t u = static_cast<uint32_t>(exp_bits);
    __builtin_memcpy(&scale, &u, sizeof(scale));
    return p * scale;
}

inline float exp_smooth(float a, float b, float rate, float dt) {
    return lerpf(a, b, 1.0f - expf_fast(-rate * dt));
}

struct Vec3 {
    float x, y, z;
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
};

struct Vec3d {
    double x, y, z;
    Vec3d operator+(const Vec3d& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3d operator-(const Vec3d& o) const { return {x - o.x, y - o.y, z - o.z}; }
};

inline Vec3d lerp_vec3d(const Vec3d& a, const Vec3d& b, float t) {
    const double td = static_cast<double>(clampf(t, 0.0f, 1.0f));
    return {a.x + (b.x - a.x) * td, a.y + (b.y - a.y) * td, a.z + (b.z - a.z) * td};
}

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(const Vec3& v) { return sqrtf_fast(dot(v, v)); }
inline Vec3 normalize(const Vec3& v) {
    float l = length(v);
    return l > 1e-6f ? (v * (1.0f / l)) : Vec3{0.0f, 1.0f, 0.0f};
}

// Column-major 3x3 rotation matrix (columns c0=right, c1=up, c2=back/+Z)
struct Mat3 {
    Vec3 c0, c1, c2;

    static constexpr Mat3 identity() { return {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; }

    Vec3 mul(const Vec3& v) const {
        return {
            c0.x * v.x + c1.x * v.y + c2.x * v.z,
            c0.y * v.x + c1.y * v.y + c2.y * v.z,
            c0.z * v.x + c1.z * v.y + c2.z * v.z,
        };
    }

    Vec3 mul_transpose(const Vec3& v) const {
        return {dot(c0, v), dot(c1, v), dot(c2, v)};
    }

    Mat3 mul(const Mat3& o) const {
        return {mul(o.c0), mul(o.c1), mul(o.c2)};
    }

    static Mat3 rot_x(float a) {
        float c = cosf_fast(a), s = sinf_fast(a);
        return {{1, 0, 0}, {0, c, s}, {0, -s, c}};
    }

    static Mat3 rot_y(float a) {
        float c = cosf_fast(a), s = sinf_fast(a);
        return {{c, 0, -s}, {0, 1, 0}, {s, 0, c}};
    }

    static Mat3 rot_z(float a) {
        float c = cosf_fast(a), s = sinf_fast(a);
        return {{c, s, 0}, {-s, c, 0}, {0, 0, 1}};
    }

    static Mat3 rot_axis(const Vec3& axis_in, float a) {
        Vec3 u = normalize(axis_in);
        float c = cosf_fast(a), s = sinf_fast(a), t = 1.0f - c;
        return {
            {t * u.x * u.x + c, t * u.x * u.y + s * u.z, t * u.x * u.z - s * u.y},
            {t * u.x * u.y - s * u.z, t * u.y * u.y + c, t * u.y * u.z + s * u.x},
            {t * u.x * u.z + s * u.y, t * u.y * u.z - s * u.x, t * u.z * u.z + c},
        };
    }

    void orthonormalize() {
        Vec3 x = normalize(c0);
        Vec3 z = normalize(cross(x, c1));
        Vec3 y = normalize(cross(z, x));
        c0 = x; c1 = y; c2 = z;
    }
};

// Column-major 4x4 matrix stored as 16 floats: col j starts at m[j*4]
struct Mat4 {
    float m[16];

    static Mat4 from_rt(const Mat3& r, const Vec3& t) {
        Mat4 out{};
        out.m[0] = r.c0.x; out.m[1] = r.c0.y; out.m[2] = r.c0.z; out.m[3] = 0.0f;
        out.m[4] = r.c1.x; out.m[5] = r.c1.y; out.m[6] = r.c1.z; out.m[7] = 0.0f;
        out.m[8] = r.c2.x; out.m[9] = r.c2.y; out.m[10] = r.c2.z; out.m[11] = 0.0f;
        out.m[12] = t.x;   out.m[13] = t.y;   out.m[14] = t.z;   out.m[15] = 1.0f;
        return out;
    }

    static Mat4 mul(const float a[16], const float b[16]) {
        Mat4 r{};
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                r.m[col * 4 + row] =
                    a[0 * 4 + row] * b[col * 4 + 0] +
                    a[1 * 4 + row] * b[col * 4 + 1] +
                    a[2 * 4 + row] * b[col * 4 + 2] +
                    a[3 * 4 + row] * b[col * 4 + 3];
            }
        }
        return r;
    }
};

inline void mat3_to_quat(const Mat3& r, float out_q[4]) {
    float tr = r.c0.x + r.c1.y + r.c2.z;
    if (tr > 0.0f) {
        float s = sqrtf_fast(tr + 1.0f) * 2.0f;
        out_q[0] = (r.c1.z - r.c2.y) / s;
        out_q[1] = (r.c2.x - r.c0.z) / s;
        out_q[2] = (r.c0.y - r.c1.x) / s;
        out_q[3] = 0.25f * s;
    } else if (r.c0.x > r.c1.y && r.c0.x > r.c2.z) {
        float s = sqrtf_fast(1.0f + r.c0.x - r.c1.y - r.c2.z) * 2.0f;
        out_q[0] = 0.25f * s;
        out_q[1] = (r.c1.x + r.c0.y) / s;
        out_q[2] = (r.c2.x + r.c0.z) / s;
        out_q[3] = (r.c1.z - r.c2.y) / s;
    } else if (r.c1.y > r.c2.z) {
        float s = sqrtf_fast(1.0f + r.c1.y - r.c0.x - r.c2.z) * 2.0f;
        out_q[0] = (r.c1.x + r.c0.y) / s;
        out_q[1] = 0.25f * s;
        out_q[2] = (r.c2.y + r.c1.z) / s;
        out_q[3] = (r.c2.x - r.c0.z) / s;
    } else {
        float s = sqrtf_fast(1.0f + r.c2.z - r.c0.x - r.c1.y) * 2.0f;
        out_q[0] = (r.c2.x + r.c0.z) / s;
        out_q[1] = (r.c2.y + r.c1.z) / s;
        out_q[2] = 0.25f * s;
        out_q[3] = (r.c0.y - r.c1.x) / s;
    }
    float len = sqrtf_fast(out_q[0]*out_q[0] + out_q[1]*out_q[1] + out_q[2]*out_q[2] + out_q[3]*out_q[3]);
    if (len > 1e-6f) {
        float inv = 1.0f / len;
        out_q[0] *= inv; out_q[1] *= inv; out_q[2] *= inv; out_q[3] *= inv;
    } else {
        out_q[0] = 0.0f; out_q[1] = 0.0f; out_q[2] = 0.0f; out_q[3] = 1.0f;
    }
}

inline Mat3 quat_to_mat3(const float q_in[4]) {
    float len = sqrtf_fast(q_in[0]*q_in[0] + q_in[1]*q_in[1] + q_in[2]*q_in[2] + q_in[3]*q_in[3]);
    if (len < 1e-6f) return Mat3::identity();
    float inv = 1.0f / len;
    float x = q_in[0] * inv, y = q_in[1] * inv, z = q_in[2] * inv, w = q_in[3] * inv;
    float xx = x * x, yy = y * y, zz = z * z;
    float xy = x * y, xz = x * z, yz = y * z;
    float wx = w * x, wy = w * y, wz = w * z;
    Mat3 r{
        {1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz),        2.0f * (xz - wy)},
        {2.0f * (xy - wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx)},
        {2.0f * (xz + wy),        2.0f * (yz - wx),        1.0f - 2.0f * (xx + yy)},
    };
    r.orthonormalize();
    return r;
}

// Shortest-arc quaternion SLERP matching Dirt Town's World::interpolate_for_render.
inline void quat_slerp(const float a[4], const float b[4], float t, float out[4]) {
    float tc = clampf(t, 0.0f, 1.0f);
    float b0 = b[0], b1 = b[1], b2 = b[2], b3 = b[3];
    float d = a[0] * b0 + a[1] * b1 + a[2] * b2 + a[3] * b3;
    if (d < 0.0f) {
        d = -d;
        b0 = -b0; b1 = -b1; b2 = -b2; b3 = -b3;
    }
    if (d > 0.9995f) {
        out[0] = lerpf(a[0], b0, tc);
        out[1] = lerpf(a[1], b1, tc);
        out[2] = lerpf(a[2], b2, tc);
        out[3] = lerpf(a[3], b3, tc);
    } else {
        float theta = acosf_fast(clampf(d, -1.0f, 1.0f));
        float st = sinf_fast(theta);
        if (absf(st) < 1e-6f) {
            out[0] = a[0]; out[1] = a[1]; out[2] = a[2]; out[3] = a[3];
            return;
        }
        float w0 = sinf_fast((1.0f - tc) * theta) / st;
        float w1 = sinf_fast(tc * theta) / st;
        out[0] = a[0] * w0 + b0 * w1;
        out[1] = a[1] * w0 + b1 * w1;
        out[2] = a[2] * w0 + b2 * w1;
        out[3] = a[3] * w0 + b3 * w1;
    }
    float len = sqrtf_fast(out[0]*out[0] + out[1]*out[1] + out[2]*out[2] + out[3]*out[3]);
    if (len > 1e-6f) {
        float inv = 1.0f / len;
        out[0] *= inv; out[1] *= inv; out[2] *= inv; out[3] *= inv;
    }
}

inline Mat3 mat3_slerp(const Mat3& a, const Mat3& b, float t) {
    float qa[4]{}, qb[4]{}, qo[4]{};
    mat3_to_quat(a, qa);
    mat3_to_quat(b, qb);
    quat_slerp(qa, qb, t, qo);
    return quat_to_mat3(qo);
}

} // namespace qh
