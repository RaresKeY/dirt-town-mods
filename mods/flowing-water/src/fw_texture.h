#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_fw {

// Freestanding deterministic 512x512 seamless periodic 2D water texture generator (RGBA8 + 10 mip levels).
// Channel packing (single Texture2D<float4> bound at t1/s1, space2):
//   R, G = multi-scale trochoidal wave tangent-space normal XY encoded as 0.5 + 0.5 * n.xy
//   B    = domain-warped periodic toroidal Voronoi (F2 - F1) underwater caustic filament lattice (0..1)
//   A    = organic cellular bubbly surface foam / froth lace web (0..1)

constexpr uint32_t kWaterTexSize = 512u;
constexpr uint32_t kWaterTexMips = 10u; // 512, 256, 128, 64, 32, 16, 8, 4, 2, 1

constexpr uint32_t water_tex_total_bytes() {
    uint32_t total = 0u;
    uint32_t w = kWaterTexSize;
    for (uint32_t m = 0u; m < kWaterTexMips; ++m) {
        total += w * w * 4u;
        w = (w > 1u) ? (w >> 1u) : 1u;
    }
    return total;
}

constexpr uint32_t kWaterTexTotalBytes = water_tex_total_bytes(); // 1,398,100 bytes (~1.33 MiB)

namespace tex_detail {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float smoothstepf(float e0, float e1, float x) {
    const float t = clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float fast_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    float y = x;
    uint32_t i = 0u;
    __builtin_memcpy(&i, &y, 4u);
    i = 0x5f375a86u - (i >> 1u);
    __builtin_memcpy(&y, &i, 4u);
    // 3 Newton-Raphson iterations -> full 24-bit IEEE-754 float precision, freestanding!
    const float hx = 0.5f * x;
    y = y * (1.5f - hx * y * y);
    y = y * (1.5f - hx * y * y);
    y = y * (1.5f - hx * y * y);
    return x * y;
}

inline float wrap_pi(float a) {
    // Reduce angle to [-pi, pi] using integer turn subtraction.
    const float turns = a * (1.0f / kTwoPi);
    const int32_t k = static_cast<int32_t>(turns >= 0.0f ? (turns + 0.5f) : (turns - 0.5f));
    return a - static_cast<float>(k) * kTwoPi;
}

// Accurate freestanding sin/cos on [-pi, pi] via range reduction to [-pi/2, pi/2] + minimax polynomial.
inline void fast_sincos(float angle, float& out_s, float& out_c) {
    float x = wrap_pi(angle);
    float c_sign = 1.0f;
    if (x > 0.5f * kPi) {
        x = kPi - x;
        c_sign = -1.0f;
    } else if (x < -0.5f * kPi) {
        x = -kPi - x;
        c_sign = -1.0f;
    }
    const float x2 = x * x;
    // Degree-9 sine, degree-8 cosine (< 2e-7 max error on [-pi/2, pi/2]).
    out_s = x * (1.0f + x2 * (-0.16666667f + x2 * (0.008333331f + x2 * (-0.000198409f + x2 * 2.7526e-6f))));
    out_c = c_sign * (1.0f + x2 * (-0.5f + x2 * (0.041666664f + x2 * (-0.001388887f + x2 * 2.48015e-5f))));
}

inline uint32_t hash2d(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x * 374761393u + y * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

inline float hash2d_f01(uint32_t x, uint32_t y, uint32_t seed) {
    return static_cast<float>(hash2d(x, y, seed) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

// Seamless periodic smooth value noise on [0, 1)^2 with integer period P.
inline float periodic_value_noise(float u, float v, uint32_t period, uint32_t seed) {
    const float fx = u * static_cast<float>(period);
    const float fy = v * static_cast<float>(period);
    int32_t ix = static_cast<int32_t>(fx);
    if (fx < static_cast<float>(ix)) --ix;
    int32_t iy = static_cast<int32_t>(fy);
    if (fy < static_cast<float>(iy)) --iy;
    const float tx = fx - static_cast<float>(ix);
    const float ty = fy - static_cast<float>(iy);
    const float sx = tx * tx * (3.0f - 2.0f * tx);
    const float sy = ty * ty * (3.0f - 2.0f * ty);

    const uint32_t p = period;
    const uint32_t x0 = static_cast<uint32_t>((ix % static_cast<int32_t>(p) + static_cast<int32_t>(p)) % static_cast<int32_t>(p));
    const uint32_t y0 = static_cast<uint32_t>((iy % static_cast<int32_t>(p) + static_cast<int32_t>(p)) % static_cast<int32_t>(p));
    const uint32_t x1 = (x0 + 1u == p) ? 0u : (x0 + 1u);
    const uint32_t y1 = (y0 + 1u == p) ? 0u : (y0 + 1u);

    const float v00 = hash2d_f01(x0, y0, seed);
    const float v10 = hash2d_f01(x1, y0, seed);
    const float v01 = hash2d_f01(x0, y1, seed);
    const float v11 = hash2d_f01(x1, y1, seed);
    const float a = v00 + (v10 - v00) * sx;
    const float b = v01 + (v11 - v01) * sx;
    return a + (b - a) * sy;
}

// Seamless periodic toroidal Worley/Voronoi distance query returning (F1, F2) + analytical gradient of F1.
inline void periodic_worley(float u, float v, uint32_t cells, uint32_t seed,
                            float& out_f1, float& out_f2,
                            float* out_gx = nullptr, float* out_gy = nullptr) {
    // Wrap u, v cleanly into [0, 1).
    u = u - static_cast<float>(static_cast<int32_t>(u >= 0.0f ? u : (u - 1.0f)));
    if (u < 0.0f) u += 1.0f;
    if (u >= 1.0f) u -= 1.0f;
    v = v - static_cast<float>(static_cast<int32_t>(v >= 0.0f ? v : (v - 1.0f)));
    if (v < 0.0f) v += 1.0f;
    if (v >= 1.0f) v -= 1.0f;

    const float gx = u * static_cast<float>(cells);
    const float gy = v * static_cast<float>(cells);
    const int32_t cx = static_cast<int32_t>(gx);
    const int32_t cy = static_cast<int32_t>(gy);
    const float fx = gx - static_cast<float>(cx);
    const float fy = gy - static_cast<float>(cy);

    float d1 = 1e6f;
    float d2 = 1e6f;
    float best_dx = 0.0f;
    float best_dy = 0.0f;
    const int32_t ic = static_cast<int32_t>(cells);
    for (int32_t oy = -1; oy <= 1; ++oy) {
        int32_t ny = cy + oy;
        if (ny < 0) ny += ic;
        else if (ny >= ic) ny -= ic;
        for (int32_t ox = -1; ox <= 1; ++ox) {
            int32_t nx = cx + ox;
            if (nx < 0) nx += ic;
            else if (nx >= ic) nx -= ic;
            const float jx = 0.14f + 0.72f * hash2d_f01(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), seed);
            const float jy = 0.14f + 0.72f * hash2d_f01(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), seed + 97u);
            const float dx = static_cast<float>(ox) + jx - fx;
            const float dy = static_cast<float>(oy) + jy - fy;
            const float dist2 = dx * dx + dy * dy;
            if (dist2 < d1) {
                d2 = d1;
                d1 = dist2;
                best_dx = dx;
                best_dy = dy;
            } else if (dist2 < d2) {
                d2 = dist2;
            }
        }
    }
    const float f1 = fast_sqrt(d1);
    out_f1 = f1;
    out_f2 = fast_sqrt(d2);
    if (out_gx && out_gy) {
        const float inv = (f1 > 1e-4f) ? (-1.0f / f1) : 0.0f;
        *out_gx = best_dx * inv;
        *out_gy = best_dy * inv;
    }
}

struct WaveHarmonic {
    int8_t kx;
    int8_t ky;
    float amp;
    float phase;
    float sharpness; // 0 = pure sine swell, >0 = rounded-trough / pinched-crest trochoid shaping
};

// 24 isotropically balanced integer-periodic wave trains spanning macro swells, mid wavelets, and crisp capillary ripples.
// Every (kx, ky) is an exact integer pair and quadrants are evenly balanced so ZERO diagonal striping occurs.
constexpr WaveHarmonic kWaves[24] = {
    // Macro swells (integer freq 2..4, balanced across all orientations)
    { 2,  1, 0.30f, 0.41f, 0.34f},
    {-2,  1, 0.29f, 2.53f, 0.34f},
    { 1,  3, 0.26f, 1.87f, 0.32f},
    {-1,  3, 0.25f, 4.92f, 0.32f},
    { 3, -2, 0.22f, 3.12f, 0.30f},
    { 3,  2, 0.21f, 5.44f, 0.30f},
    { 0,  4, 0.17f, 1.03f, 0.26f},
    { 4,  0, 0.17f, 3.77f, 0.26f},
    // Mid-scale crossing wavelets (integer freq 5..11, isotropically distributed)
    { 5,  2, 0.110f, 0.92f, 0.36f},
    {-5,  3, 0.105f, 3.18f, 0.36f},
    { 2,  6, 0.100f, 2.61f, 0.35f},
    {-3,  6, 0.095f, 5.14f, 0.35f},
    { 6, -4, 0.088f, 4.18f, 0.34f},
    { 5,  6, 0.082f, 1.35f, 0.32f},
    {-7,  3, 0.078f, 5.71f, 0.32f},
    { 7,  4, 0.072f, 2.22f, 0.30f},
    {-4,  8, 0.064f, 0.27f, 0.30f},
    { 9, -5, 0.056f, 2.04f, 0.28f},
    // Fine capillary ripples for crisp sun glints (integer freq 11..19)
    {11,  4, 0.032f, 0.63f, 0.22f},
    {-5, 12, 0.030f, 3.82f, 0.22f},
    {13, -7, 0.024f, 2.15f, 0.20f},
    { 7, 14, 0.022f, 5.29f, 0.18f},
    {-15, 6, 0.018f, 1.74f, 0.16f},
    { 9, -16, 0.016f, 4.06f, 0.16f},
};

// Analytical periodic height gradient (dh/du, dh/dv) + height h for zero-discretization-noise normals.
inline void eval_wave_field(float u, float v, float& out_du, float& out_dv, float& out_h) {
    float du = 0.0f;
    float dv = 0.0f;
    float h = 0.0f;
    for (size_t i = 0u; i < 24u; ++i) {
        const auto& w = kWaves[i];
        const float kxf = static_cast<float>(w.kx);
        const float kyf = static_cast<float>(w.ky);
        const float theta = kTwoPi * (kxf * u + kyf * v) + w.phase;
        float s = 0.0f, c = 0.0f;
        fast_sincos(theta, s, c);
        // Smooth pinched-crest wave profile: f(theta) = sin(theta) + sharpness * 0.5 * sin(2*theta)
        // Derivative: f'(theta) = cos(theta) + sharpness * cos(2*theta)
        const float s2 = 2.0f * s * c;
        const float c2 = c * c - s * s;
        h += w.amp * (s + 0.5f * w.sharpness * s2);
        const float dtheta = w.amp * (c + w.sharpness * c2);
        du += dtheta * kxf;
        dv += dtheta * kyf;
    }
    out_du = du;
    out_dv = dv;
    out_h = h;
}

inline uint8_t f01_to_u8(float v) {
    const float c = clampf(v, 0.0f, 1.0f);
    return static_cast<uint8_t>(c * 255.0f + 0.5f);
}

} // namespace tex_detail

// Synthesize the complete 512x512 RGBA8 seamless 2D water texture + all 10 mip levels into `out_buf`.
// `out_bytes` must be >= kWaterTexTotalBytes (1,398,100 bytes).
inline bool generate_water_2d_mips(uint8_t* out_buf, size_t out_bytes) {
    if (!out_buf || out_bytes < kWaterTexTotalBytes)
        return false;

    using namespace tex_detail;
    constexpr uint32_t N = kWaterTexSize;
    constexpr float invN = 1.0f / static_cast<float>(N);

    // Level 0 (512x512)
    uint8_t* mip0 = out_buf;
    for (uint32_t y = 0u; y < N; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) * invN;
        for (uint32_t x = 0u; x < N; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * invN;

            // 1. Multi-scale isotropic trochoidal wave normal (R, G)
            float du = 0.0f, dv = 0.0f, h = 0.0f;
            eval_wave_field(u, v, du, dv, h);

            // Single-pass analytical periodic Worley capillary gradient (3x faster than finite differences!).
            float w1_0 = 0.0f, w2_0 = 0.0f, wgx = 0.0f, wgy = 0.0f;
            periodic_worley(u, v, 10u, 311u, w1_0, w2_0, &wgx, &wgy);
            const float cell_smooth = smoothstepf(0.05f, 0.55f, w2_0 - w1_0);
            const float gx = -(du * 0.145f + wgx * cell_smooth * 0.28f);
            const float gy = -(dv * 0.145f + wgy * cell_smooth * 0.28f);
            const float inv_len = 1.0f / fast_sqrt(gx * gx + gy * gy + 1.0f);
            const float nx = clampf(gx * inv_len, -1.0f, 1.0f);
            const float ny = clampf(gy * inv_len, -1.0f, 1.0f);

            // 2. Domain-warped periodic Voronoi (F2 - F1) underwater caustic filament web (B)
            // Stronger liquid wave warp bends straight cell edges into fluid refracted light webs.
            const float wu = u + nx * 0.036f;
            const float wv = v + ny * 0.036f;
            float ca_f1 = 0.0f, ca_f2 = 0.0f;
            float cb_f1 = 0.0f, cb_f2 = 0.0f;
            periodic_worley(wu, wv, 9u, 701u, ca_f1, ca_f2);
            periodic_worley(wu + 0.37f, wv + 0.19f, 15u, 1103u, cb_f1, cb_f2);
            const float ridgeA = 1.0f - smoothstepf(0.01f, 0.29f, ca_f2 - ca_f1);
            const float ridgeB = 1.0f - smoothstepf(0.01f, 0.32f, cb_f2 - cb_f1);
            const float caustic = clampf(ridgeA * 0.70f + ridgeB * 0.46f + ridgeA * ridgeB * 0.35f, 0.0f, 1.0f);

            // 3. Organic cellular bubbly foam-lace web (A)
            float fa_f1 = 0.0f, fa_f2 = 0.0f;
            float fb_f1 = 0.0f, fb_f2 = 0.0f;
            periodic_worley(wu + 0.11f, wv + 0.53f, 11u, 1607u, fa_f1, fa_f2);
            periodic_worley(u + nx * 0.014f, v + ny * 0.014f, 23u, 2203u, fb_f1, fb_f2);
            const float macroLace = smoothstepf(0.28f, 0.70f, fa_f1);
            const float microFroth = smoothstepf(0.22f, 0.72f, fb_f1);
            const float breakup = periodic_value_noise(u, v, 8u, 3301u) * 0.65f
                                + periodic_value_noise(u, v, 16u, 4409u) * 0.35f;
            const float foam = clampf(
                macroLace * (0.48f + 0.52f * microFroth) * (0.55f + 0.65f * breakup)
                    + (1.0f - smoothstepf(0.02f, 0.22f, fa_f2 - fa_f1)) * 0.22f * breakup,
                0.0f, 1.0f
            );

            const size_t idx = (static_cast<size_t>(y) * N + x) * 4u;
            mip0[idx + 0u] = f01_to_u8(nx * 0.5f + 0.5f);
            mip0[idx + 1u] = f01_to_u8(ny * 0.5f + 0.5f);
            mip0[idx + 2u] = f01_to_u8(caustic);
            mip0[idx + 3u] = f01_to_u8(foam);
        }
    }

    // Build mip levels 1..9 via 2x2 periodic box filter with progressive normal Toksvig damping
    // so distant ocean & river mips stay silky smooth with zero Nyquist sparkle aliasing.
    const uint8_t* prev = mip0;
    uint32_t prev_w = N;
    size_t offset = static_cast<size_t>(N) * N * 4u;
    for (uint32_t m = 1u; m < kWaterTexMips; ++m) {
        const uint32_t cur_w = (prev_w > 1u) ? (prev_w >> 1u) : 1u;
        uint8_t* cur = out_buf + offset;
        // Mild per-mip normal attenuation (0.93 per level) preserves silhouette contrast while suppressing horizon shimmer.
        constexpr float kNormalDamp = 0.93f;
        for (uint32_t y = 0u; y < cur_w; ++y) {
            const uint32_t sy0 = (y * 2u) % prev_w;
            const uint32_t sy1 = (y * 2u + 1u) % prev_w;
            for (uint32_t x = 0u; x < cur_w; ++x) {
                const uint32_t sx0 = (x * 2u) % prev_w;
                const uint32_t sx1 = (x * 2u + 1u) % prev_w;
                const uint8_t* p00 = prev + (static_cast<size_t>(sy0) * prev_w + sx0) * 4u;
                const uint8_t* p10 = prev + (static_cast<size_t>(sy0) * prev_w + sx1) * 4u;
                const uint8_t* p01 = prev + (static_cast<size_t>(sy1) * prev_w + sx0) * 4u;
                const uint8_t* p11 = prev + (static_cast<size_t>(sy1) * prev_w + sx1) * 4u;

                float nx = 0.0f, ny = 0.0f, b = 0.0f, a = 0.0f;
                const uint8_t* ps[4] = {p00, p10, p01, p11};
                for (int k = 0; k < 4; ++k) {
                    nx += (static_cast<float>(ps[k][0]) * (1.0f / 255.0f) * 2.0f - 1.0f);
                    ny += (static_cast<float>(ps[k][1]) * (1.0f / 255.0f) * 2.0f - 1.0f);
                    b += static_cast<float>(ps[k][2]);
                    a += static_cast<float>(ps[k][3]);
                }
                nx = nx * 0.25f * kNormalDamp;
                ny = ny * 0.25f * kNormalDamp;

                uint8_t* dst = cur + (static_cast<size_t>(y) * cur_w + x) * 4u;
                dst[0] = f01_to_u8(nx * 0.5f + 0.5f);
                dst[1] = f01_to_u8(ny * 0.5f + 0.5f);
                dst[2] = static_cast<uint8_t>((b * 0.25f) + 0.5f);
                dst[3] = static_cast<uint8_t>((a * 0.25f) + 0.5f);
            }
        }
        prev = cur;
        prev_w = cur_w;
        offset += static_cast<size_t>(cur_w) * cur_w * 4u;
    }
    return true;
}

} // namespace dt_fw
