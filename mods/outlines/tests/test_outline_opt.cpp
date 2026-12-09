// Host ASan/UBSan parity oracle & -O2 microbenchmark for Dirt Town Outline Optimization.
// Verifies default-Off policy, config/env precedence, exhaustive route truth table,
// uniform packing, swap involution, and exact pixel-shader parity between stock outline_fs
// and optimized Paths 0..3 with premultiplied hardware blending across every pixel class.

#include "outline-toggle.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

namespace {

struct Vec3 {
    float x, y, z;
};

struct Vec4 {
    float x, y, z, w;
};

inline float dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float len3(Vec3 a) { return std::sqrt(dot3(a, a)); }
inline float sat(float x) { return std::clamp(x, 0.0f, 1.0f); }
inline float round_ne(float x) { return std::nearbyint(x); } // IEEE round-to-nearest-even (default FE_TONEAREST)

inline Vec3 norm3(Vec3 v) {
    float l = len3(v);
    return {v.x / l, v.y / l, v.z / l};
}

struct TestImage {
    int w = 0;
    int h = 0;
    std::vector<Vec4> lit;
    std::vector<Vec4> nd;

    Vec4 sample_point_clamp(const std::vector<Vec4>& buf, float u, float v) const {
        int ix = static_cast<int>(std::floor(u * static_cast<float>(w)));
        int iy = static_cast<int>(std::floor(v * static_cast<float>(h)));
        ix = std::clamp(ix, 0, w - 1);
        iy = std::clamp(iy, 0, h - 1);
        return buf[static_cast<size_t>(iy) * static_cast<size_t>(w) + static_cast<size_t>(ix)];
    }
};

// Literal transcription of stock outline_fs.dxil
Vec3 eval_stock_outline_pixel(const TestImage& img, const float* view, int px, int py) {
    const float fw = static_cast<float>(img.w);
    const float fh = static_cast<float>(img.h);
    const float u = (static_cast<float>(px) + 0.5f) / fw;
    const float v = (static_cast<float>(py) + 0.5f) / fh;
    const float ndc_x = u * 2.0f - 1.0f;
    const float ndc_y = 1.0f - v * 2.0f;

    const Vec4 lit4 = img.sample_point_clamp(img.lit, u, v);
    const Vec3 lit{lit4.x, lit4.y, lit4.z};
    const Vec4 ndC = img.sample_point_clamp(img.nd, u, v);
    const Vec3 nC_raw{ndC.x, ndC.y, ndC.z};
    const float dC = ndC.w;
    const float lenC = len3(nC_raw);
    const float tagC = (lenC > 1.25f) ? round_ne((lenC - 1.0f) * 2.0f) : 0.0f;

    auto compute_stock_fog = [&](float depth) -> float {
        const float* c0 = view + dt_outline::kViewInvVpCol0Index;
        const float* c1 = view + dt_outline::kViewInvVpCol1Index;
        const float* c3 = view + dt_outline::kViewInvVpCol3Index;
        const float wx = c0[0] * ndc_x + c1[0] * ndc_y + c3[0];
        const float wy = c0[1] * ndc_x + c1[1] * ndc_y + c3[1];
        const float wz = c0[2] * ndc_x + c1[2] * ndc_y + c3[2];
        const float ww = c0[3] * ndc_x + c1[3] * ndc_y + c3[3];
        const Vec3 ray = norm3({wx / ww, wy / ww, wz / ww});
        const Vec3 fwd{-view[dt_outline::kViewCamFwdXIndex],
                       -view[dt_outline::kViewCamFwdYIndex],
                       -view[dt_outline::kViewCamFwdZIndex]};
        const float t = depth / std::max(dot3(ray, fwd), 0.001f);
        const Vec3 delta{t * ray.x, t * ray.y, t * ray.z};
        const float dist = len3(delta);
        return std::exp2(dist * (-1.44269502f) * view[dt_outline::kViewFogDensityIndex]);
    };

    const float ink_r = view[dt_outline::kViewInkRgbIndex + 0];
    const float ink_g = view[dt_outline::kViewInkRgbIndex + 1];
    const float ink_b = view[dt_outline::kViewInkRgbIndex + 2];

    if (view[dt_outline::kViewHasHoverIndex] > 0.5f && tagC < 1.5f) {
        static constexpr float kRingTaps[8][2] = {
            {-1.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, -1.0f}, {0.0f, 1.0f},
            {-0.7071f, -0.7071f}, {0.7071f, -0.7071f}, {-0.7071f, 0.7071f}, {0.7071f, 0.7071f},
        };
        const float rx = (view[dt_outline::kViewOutlineWidthIndex] * 2.0f) / fw;
        const float ry = (view[dt_outline::kViewOutlineWidthIndex] * 2.0f) / fh;
        float bestPri = 0.0f;
        float minAimDepth = 100000.0f;
        for (int i = 0; i < 8; ++i) {
            const Vec4 tap = img.sample_point_clamp(img.nd, u + kRingTaps[i][0] * rx, v + kRingTaps[i][1] * ry);
            const float lt = len3({tap.x, tap.y, tap.z});
            const float tag = std::min(round_ne((lt - 1.0f) * 2.0f), 4.0f);
            bool ok = false;
            if (lt > 1.25f) {
                if (tagC < 0.5f)
                    ok = true;
                else if (tag > 1.5f && tag < 2.5f)
                    ok = true;
            }
            if (ok && dC > tap.w * 0.97f - 0.25f) {
                float pri = 0.0f;
                if (tag > 3.5f) pri = 0.25f;
                else if (tag > 2.5f) pri = 0.5f;
                else if (tag > 1.5f) pri = 1.0f;
                else if (tag > 0.5f) pri = 2.0f;
                bestPri = std::max(bestPri, pri);
                if (tag > 3.5f)
                    minAimDepth = std::min(minAimDepth, tap.w);
            }
        }
        if (bestPri > 0.4f) {
            if (bestPri > 1.5f)
                return {1.0f, 1.0f, 1.0f};
            if (bestPri > 0.75f)
                return {view[dt_outline::kViewToolRingIndex],
                        view[dt_outline::kViewToolRingIndex + 1],
                        view[dt_outline::kViewToolRingIndex + 2]};
            return {view[dt_outline::kViewGateRingIndex],
                    view[dt_outline::kViewGateRingIndex + 1],
                    view[dt_outline::kViewGateRingIndex + 2]};
        }
        if (bestPri > 0.0f) {
            const float fog = compute_stock_fog(minAimDepth);
            return {
                lit.x + ((ink_r + lit.x) * 0.35f - lit.x) * fog,
                lit.y + ((ink_g + lit.y) * 0.35f - lit.y) * fog,
                lit.z + ((ink_b + lit.z) * 0.35f - lit.z) * fog,
            };
        }
    }

    if (tagC > 3.5f)
        return lit;
    if (dC >= 100000.0f || lenC < 0.7f)
        return lit;

    const bool isFade = (lenC > 1.02f && lenC < 1.25f);
    const float bx = view[dt_outline::kViewOutlineWidthIndex] / fw;
    const float by = view[dt_outline::kViewOutlineWidthIndex] / fh;
    const float fadeScale = isFade ? (sat((lenC - 1.04f) * 6.2499967f) * 4.0f) : 1.0f;
    const float sx = isFade ? (fadeScale * bx) : bx;
    const float sy = isFade ? (fadeScale * by) : by;

    const Vec4 nd[4] = {
        img.sample_point_clamp(img.nd, u - sx, v),
        img.sample_point_clamp(img.nd, u + sx, v),
        img.sample_point_clamp(img.nd, u, v - sy),
        img.sample_point_clamp(img.nd, u, v + sy),
    };
    auto is_skip = [](Vec4 t) -> bool {
        return len3({t.x, t.y, t.z}) < 0.3f && t.w < 100000.0f;
    };
    const float dH = (is_skip(nd[0]) || is_skip(nd[1])) ? 0.0f : std::fabs(nd[0].w - 2.0f * dC + nd[1].w);
    const float dV = (is_skip(nd[2]) || is_skip(nd[3])) ? 0.0f : std::fabs(nd[2].w - 2.0f * dC + nd[3].w);
    float depthDiff = (dH + dV) / std::max(dC, 0.5f);
    const bool wideFade = isFade && (fadeScale > 1.0f);
    if (wideFade)
        depthDiff /= fadeScale;

    const bool isGrain = (lenC < 0.92f);
    const float dThresh = isGrain ? view[dt_outline::kViewGrainDepthThreshIndex] : 0.004f;
    const float depthEdge = sat((depthDiff - dThresh) * 60.0f * view[dt_outline::kViewOutlineWidthIndex + 2]);

    float ndiff = 0.0f;
    if (!isGrain) {
        const float invLenC = (lenC > 1.25f || isFade) ? (1.0f / lenC) : 1.0f;
        const Vec3 nC{nC_raw.x * invLenC, nC_raw.y * invLenC, nC_raw.z * invLenC};
        const float offs[4][2] = {{-bx, 0.0f}, {bx, 0.0f}, {0.0f, -by}, {0.0f, by}};
        for (int i = 0; i < 4; ++i) {
            const Vec4 t = wideFade ? img.sample_point_clamp(img.nd, u + offs[i][0], v + offs[i][1]) : nd[i];
            if (!is_skip(t)) {
                const Vec3 nt = norm3({t.x + 1e-6f, t.y + 1e-6f, t.z + 1e-6f});
                ndiff = std::max(ndiff, 1.0f - dot3(nC, nt));
            }
        }
    }

    float nbFade = -1.0f;
    if (!isFade) {
        for (int i = 0; i < 4; ++i) {
            const float lt = len3({nd[i].x, nd[i].y, nd[i].z});
            if (lt > 1.02f && lt < 1.25f)
                nbFade = std::max(nbFade, sat(sat((lt - 1.04f) * 6.2499967f) * 4.0f));
        }
    }

    const float normalEdge = sat((ndiff - 0.25f) * 3.0f * view[dt_outline::kViewOutlineWidthIndex + 3]);
    const float edge = std::max(depthEdge, normalEdge);
    float alpha = sat(view[dt_outline::kViewOutlineAlphaIndex] * edge);
    alpha *= compute_stock_fog(dC);
    if (nbFade >= 0.0f)
        alpha *= nbFade;

    return {
        lit.x + ((ink_r + lit.x) * 0.35f - lit.x) * alpha,
        lit.y + ((ink_g + lit.y) * 0.35f - lit.y) * alpha,
        lit.z + ((ink_b + lit.z) * 0.35f - lit.z) * alpha,
    };
}

// Literal transcription of our SM 6.2 outline_common.hlsli + hardware premul blend
struct OptPixelOut {
    Vec3 color;
    bool discarded;
};

OptPixelOut eval_opt_outline_pixel(const TestImage& img, const dt_outline::OutlineUniforms& cb,
                                   dt_outline::OutlinePassRoute route, int px, int py) {
    const float fw = static_cast<float>(img.w);
    const float fh = static_cast<float>(img.h);
    const float u = (static_cast<float>(px) + 0.5f) / fw;
    const float v = (static_cast<float>(py) + 0.5f) / fh;
    const float ndc_x = u * 2.0f - 1.0f;
    const float ndc_y = 1.0f - v * 2.0f;
    const Vec4 lit4 = img.sample_point_clamp(img.lit, u, v);
    const Vec3 lit{lit4.x, lit4.y, lit4.z};

    if (route == dt_outline::OutlinePassRoute::BypassSwap)
        return {lit, true};

    auto apply_hw_blend = [&](Vec4 premul) -> OptPixelOut {
        const float dst_w = 1.0f - premul.w;
        return {{premul.x + lit.x * dst_w, premul.y + lit.y * dst_w, premul.z + lit.z * dst_w}, false};
    };

    auto compute_fog = [&](float depth) -> float {
        const float wx = cb.inv_vp_c0[0] * ndc_x + cb.inv_vp_c1[0] * ndc_y + cb.inv_vp_c3[0];
        const float wy = cb.inv_vp_c0[1] * ndc_x + cb.inv_vp_c1[1] * ndc_y + cb.inv_vp_c3[1];
        const float wz = cb.inv_vp_c0[2] * ndc_x + cb.inv_vp_c1[2] * ndc_y + cb.inv_vp_c3[2];
        const float ww = cb.inv_vp_c0[3] * ndc_x + cb.inv_vp_c1[3] * ndc_y + cb.inv_vp_c3[3];
        const Vec3 ray = norm3({wx / ww, wy / ww, wz / ww});
        const Vec3 fwd{cb.cam_fwd_fog[0], cb.cam_fwd_fog[1], cb.cam_fwd_fog[2]};
        const float cosA = std::max(dot3(ray, fwd), 0.001f);
        const float dist = std::fabs(depth / cosA);
        return std::exp2(dist * (-1.44269502f) * cb.cam_fwd_fog[3]);
    };

    const Vec4 ndC = img.sample_point_clamp(img.nd, u, v);
    const float lenSqC = dot3({ndC.x, ndC.y, ndC.z}, {ndC.x, ndC.y, ndC.z});

    if (route == dt_outline::OutlinePassRoute::OffHoverInPlace
        || route == dt_outline::OutlinePassRoute::OnHoverInPlace) {
        if (lenSqC < 3.0625f) {
            const float rx = cb.steps[2], ry = cb.steps[3];
            const float dx = cb.ring_diag[0], dy = cb.ring_diag[1];
            const Vec4 taps[8] = {
                img.sample_point_clamp(img.nd, u - rx, v),
                img.sample_point_clamp(img.nd, u + rx, v),
                img.sample_point_clamp(img.nd, u, v - ry),
                img.sample_point_clamp(img.nd, u, v + ry),
                img.sample_point_clamp(img.nd, u - dx, v - dy),
                img.sample_point_clamp(img.nd, u + dx, v - dy),
                img.sample_point_clamp(img.nd, u - dx, v + dy),
                img.sample_point_clamp(img.nd, u + dx, v + dy),
            };
            float lsq[8];
            float maxLsq = 0.0f;
            for (int i = 0; i < 8; ++i) {
                lsq[i] = dot3({taps[i].x, taps[i].y, taps[i].z}, {taps[i].x, taps[i].y, taps[i].z});
                maxLsq = std::max(maxLsq, lsq[i]);
            }
            if (maxLsq > 1.5625f) {
                const bool centerIsTag1 = (lenSqC > 1.5625f);
                float bestPri = 0.0f;
                float minAimDepth = 100000.0f;
                for (int i = 0; i < 8; ++i) {
                    if (lsq[i] > 1.5625f && ndC.w > taps[i].w * 0.97f - 0.25f) {
                        const float tag = std::min(round_ne((std::sqrt(lsq[i]) - 1.0f) * 2.0f), 4.0f);
                        const bool ok = !centerIsTag1 || (tag > 1.5f && tag < 2.5f);
                        if (ok) {
                            const float pri = (tag > 3.5f) ? 0.25f
                                            : (tag > 2.5f) ? 0.5f
                                            : (tag > 1.5f) ? 1.0f
                                            : (tag > 0.5f) ? 2.0f : 0.0f;
                            bestPri = std::max(bestPri, pri);
                            if (tag > 3.5f)
                                minAimDepth = std::min(minAimDepth, taps[i].w);
                        }
                    }
                }
                if (bestPri > 0.4f) {
                    if (bestPri > 1.5f)
                        return apply_hw_blend({1.0f, 1.0f, 1.0f, 1.0f});
                    if (bestPri > 0.75f)
                        return apply_hw_blend({cb.tool_ring[0], cb.tool_ring[1], cb.tool_ring[2], 1.0f});
                    return apply_hw_blend({cb.gate_ring[0], cb.gate_ring[1], cb.gate_ring[2], 1.0f});
                }
                if (bestPri > 0.0f) {
                    const float fog = compute_fog(minAimDepth);
                    return apply_hw_blend({cb.ink_grain[0] * (0.35f * fog),
                                           cb.ink_grain[1] * (0.35f * fog),
                                           cb.ink_grain[2] * (0.35f * fog),
                                           0.65f * fog});
                }
            }
        }
        if (route == dt_outline::OutlinePassRoute::OffHoverInPlace)
            return {lit, true};
    }

    // World outline core (Paths 2 & 3): mirrors both the Quad-Shuffle 3-load symmetric path
    // and the squared-dot normal-crease fast reject (kNormalCosSqGuard = 0.564f).
    constexpr float kMinCenterLenSq = 0.7f * 0.7f;
    constexpr float kFadeMinLenSq = 1.02f * 1.02f;
    constexpr float kNormalCosSqGuard = 0.564f;
    if (ndC.w >= 100000.0f || lenSqC < kMinCenterLenSq || lenSqC >= 7.5625f || cb.outline[1] <= 0.0f)
        return {lit, true};

    auto eval_normal_edge = [&](Vec3 nC,
                                Vec3 n0, float lsq0, bool s0,
                                Vec3 n1, float lsq1, bool s1,
                                Vec3 n2, float lsq2, bool s2,
                                Vec3 n3, float lsq3, bool s3) -> float {
        const float d0 = dot3(nC, n0);
        const float d1 = dot3(nC, n1);
        const float d2 = dot3(nC, n2);
        const float d3 = dot3(nC, n3);
        const bool c0 = !s0 && (d0 <= 0.0f || d0 * d0 < kNormalCosSqGuard * lsq0);
        const bool c1 = !s1 && (d1 <= 0.0f || d1 * d1 < kNormalCosSqGuard * lsq1);
        const bool c2 = !s2 && (d2 <= 0.0f || d2 * d2 < kNormalCosSqGuard * lsq2);
        const bool c3 = !s3 && (d3 <= 0.0f || d3 * d3 < kNormalCosSqGuard * lsq3);
        if (!(c0 || c1 || c2 || c3))
            return 0.0f;
        float ndiff = 0.0f;
        auto one = [&](Vec3 n) {
            Vec3 vv{n.x + 1e-6f, n.y + 1e-6f, n.z + 1e-6f};
            ndiff = std::max(ndiff, 1.0f - dot3(nC, vv) / std::sqrt(dot3(vv, vv)));
        };
        if (c0) one(n0);
        if (c1) one(n1);
        if (c2) one(n2);
        if (c3) one(n3);
        return sat((ndiff - 0.25f) * 3.0f * cb.outline[3]);
    };

    const bool isFade = (lenSqC > kFadeMinLenSq && lenSqC < 1.5625f);
    const bool isGrain = (lenSqC < 0.8464f);
    const float depthThresh = isGrain ? cb.ink_grain[3] : 0.004f;

    float depthEdge = 0.0f;
    float normalEdge = 0.0f;
    float lsq0 = 0.0f, lsq1 = 0.0f, lsq2 = 0.0f, lsq3 = 0.0f;

    if (!isFade && cb.ring_diag[2] > 0.0f) {
        const int maxX = static_cast<int>(cb.ring_diag[2]);
        const int maxY = static_cast<int>(cb.ring_diag[3]);
        const int ix = px ^ 1;
        const int iy = py ^ 1;
        const int ox = std::clamp(px + ((px & 1) ? 1 : -1), 0, maxX);
        const int oy = std::clamp(py + ((py & 1) ? 1 : -1), 0, maxY);
        const Vec4 ndXi = img.nd[static_cast<size_t>(py) * static_cast<size_t>(img.w) + static_cast<size_t>(ix)];
        const Vec4 ndYi = img.nd[static_cast<size_t>(iy) * static_cast<size_t>(img.w) + static_cast<size_t>(px)];
        const Vec4 ndXo = img.nd[static_cast<size_t>(py) * static_cast<size_t>(img.w) + static_cast<size_t>(ox)];
        const Vec4 ndYo = img.nd[static_cast<size_t>(oy) * static_cast<size_t>(img.w) + static_cast<size_t>(px)];
        lsq0 = dot3({ndXo.x, ndXo.y, ndXo.z}, {ndXo.x, ndXo.y, ndXo.z});
        lsq1 = dot3({ndXi.x, ndXi.y, ndXi.z}, {ndXi.x, ndXi.y, ndXi.z});
        lsq2 = dot3({ndYo.x, ndYo.y, ndYo.z}, {ndYo.x, ndYo.y, ndYo.z});
        lsq3 = dot3({ndYi.x, ndYi.y, ndYi.z}, {ndYi.x, ndYi.y, ndYi.z});
        const bool sXo = (lsq0 < 0.09f && ndXo.w < 100000.0f);
        const bool sXi = (lsq1 < 0.09f && ndXi.w < 100000.0f);
        const bool sYo = (lsq2 < 0.09f && ndYo.w < 100000.0f);
        const bool sYi = (lsq3 < 0.09f && ndYi.w < 100000.0f);
        const float dH = (sXo || sXi) ? 0.0f : std::fabs(ndXo.w - 2.0f * ndC.w + ndXi.w);
        const float dV = (sYo || sYi) ? 0.0f : std::fabs(ndYo.w - 2.0f * ndC.w + ndYi.w);
        const float depthDiff = (dH + dV) / std::max(ndC.w, 0.5f);
        depthEdge = sat((depthDiff - depthThresh) * 60.0f * cb.outline[2]);
        if (!isGrain && depthEdge < 1.0f) {
            const float invLenC = (lenSqC > 1.5625f) ? (1.0f / std::sqrt(lenSqC)) : 1.0f;
            const Vec3 nC{ndC.x * invLenC, ndC.y * invLenC, ndC.z * invLenC};
            normalEdge = eval_normal_edge(nC,
                                          {ndXo.x, ndXo.y, ndXo.z}, lsq0, sXo,
                                          {ndXi.x, ndXi.y, ndXi.z}, lsq1, sXi,
                                          {ndYo.x, ndYo.y, ndYo.z}, lsq2, sYo,
                                          {ndYi.x, ndYi.y, ndYi.z}, lsq3, sYi);
        }
    } else {
        float fadeScale = 1.0f;
        float sx = cb.steps[0], sy = cb.steps[1];
        bool wideFade = false;
        if (isFade) {
            fadeScale = sat((std::sqrt(lenSqC) - 1.04f) * 6.2499967f) * 4.0f;
            sx = cb.steps[0] * fadeScale;
            sy = cb.steps[1] * fadeScale;
            wideFade = (fadeScale > 1.0f);
        }

        const Vec4 ndL = img.sample_point_clamp(img.nd, u - sx, v);
        const Vec4 ndR = img.sample_point_clamp(img.nd, u + sx, v);
        const Vec4 ndU = img.sample_point_clamp(img.nd, u, v - sy);
        const Vec4 ndD = img.sample_point_clamp(img.nd, u, v + sy);

        lsq0 = dot3({ndL.x, ndL.y, ndL.z}, {ndL.x, ndL.y, ndL.z});
        lsq1 = dot3({ndR.x, ndR.y, ndR.z}, {ndR.x, ndR.y, ndR.z});
        lsq2 = dot3({ndU.x, ndU.y, ndU.z}, {ndU.x, ndU.y, ndU.z});
        lsq3 = dot3({ndD.x, ndD.y, ndD.z}, {ndD.x, ndD.y, ndD.z});

        const bool skipL = (lsq0 < 0.09f && ndL.w < 100000.0f);
        const bool skipR = (lsq1 < 0.09f && ndR.w < 100000.0f);
        const bool skipU = (lsq2 < 0.09f && ndU.w < 100000.0f);
        const bool skipD = (lsq3 < 0.09f && ndD.w < 100000.0f);

        const float dH = (skipL || skipR) ? 0.0f : std::fabs(ndL.w - 2.0f * ndC.w + ndR.w);
        const float dV = (skipU || skipD) ? 0.0f : std::fabs(ndU.w - 2.0f * ndC.w + ndD.w);
        float depthDiff = (dH + dV) / std::max(ndC.w, 0.5f);
        if (wideFade)
            depthDiff /= fadeScale;
        depthEdge = sat((depthDiff - depthThresh) * 60.0f * cb.outline[2]);

        if (!isGrain && depthEdge < 1.0f) {
            const float invLenC = (lenSqC > 1.5625f || isFade) ? (1.0f / std::sqrt(lenSqC)) : 1.0f;
            const Vec3 nC{ndC.x * invLenC, ndC.y * invLenC, ndC.z * invLenC};
            Vec4 nL = ndL, nR = ndR, nU = ndU, nD = ndD;
            float nLsqL = lsq0, nLsqR = lsq1, nLsqU = lsq2, nLsqD = lsq3;
            bool sL = skipL, sR = skipR, sU = skipU, sD = skipD;
            if (wideFade) {
                nL = img.sample_point_clamp(img.nd, u - cb.steps[0], v);
                nR = img.sample_point_clamp(img.nd, u + cb.steps[0], v);
                nU = img.sample_point_clamp(img.nd, u, v - cb.steps[1]);
                nD = img.sample_point_clamp(img.nd, u, v + cb.steps[1]);
                nLsqL = dot3({nL.x, nL.y, nL.z}, {nL.x, nL.y, nL.z});
                nLsqR = dot3({nR.x, nR.y, nR.z}, {nR.x, nR.y, nR.z});
                nLsqU = dot3({nU.x, nU.y, nU.z}, {nU.x, nU.y, nU.z});
                nLsqD = dot3({nD.x, nD.y, nD.z}, {nD.x, nD.y, nD.z});
                sL = (nLsqL < 0.09f && nL.w < 100000.0f);
                sR = (nLsqR < 0.09f && nR.w < 100000.0f);
                sU = (nLsqU < 0.09f && nU.w < 100000.0f);
                sD = (nLsqD < 0.09f && nD.w < 100000.0f);
            }
            normalEdge = eval_normal_edge(nC,
                                          {nL.x, nL.y, nL.z}, nLsqL, sL,
                                          {nR.x, nR.y, nR.z}, nLsqR, sR,
                                          {nU.x, nU.y, nU.z}, nLsqU, sU,
                                          {nD.x, nD.y, nD.z}, nLsqD, sD);
        }
    }

    const float edge = std::max(depthEdge, normalEdge);
    float alpha = sat(cb.outline[1] * edge);
    if (alpha <= 0.0f)
        return {lit, true};

    alpha *= compute_fog(ndC.w);

    if (!isFade) {
        const float maxFadeLsq = std::max(
            std::max((lsq0 < 1.5625f) ? lsq0 : 0.0f, (lsq1 < 1.5625f) ? lsq1 : 0.0f),
            std::max((lsq2 < 1.5625f) ? lsq2 : 0.0f, (lsq3 < 1.5625f) ? lsq3 : 0.0f));
        if (maxFadeLsq > kFadeMinLenSq) {
            const float nbFade = sat(sat((std::sqrt(maxFadeLsq) - 1.04f) * 6.2499967f) * 4.0f);
            alpha *= nbFade;
        }
    }

    if (alpha <= 0.0f)
        return {lit, true};

    return apply_hw_blend({cb.ink_grain[0] * (0.35f * alpha),
                           cb.ink_grain[1] * (0.35f * alpha),
                           cb.ink_grain[2] * (0.35f * alpha),
                           0.65f * alpha});
}

void test_config_and_default_off() {
    // 1. Default policy is Off.
    assert(dt_outline::kDefaultOutlinesDisabled == true);
    assert(dt_outline::resolve_initial_disabled(false, false, false, false) == true);
    assert(dt_outline::resolve_initial_disabled(false, true, false, false) == true);

    // 2. Config file overrides default when env is unset.
    assert(dt_outline::resolve_initial_disabled(true, false, false, true) == false);
    assert(dt_outline::resolve_initial_disabled(true, true, false, false) == true);

    // 3. Env always overrides config and default.
    assert(dt_outline::resolve_initial_disabled(true, true, true, false) == false);
    assert(dt_outline::resolve_initial_disabled(true, false, true, true) == true);
    assert(dt_outline::resolve_initial_disabled(false, false, true, false) == false);

    // 4. Token parsing & config serialization round-trip.
    bool dis = false;
    assert(dt_outline::parse_outline_env("off", 3, dis) && dis == true);
    assert(dt_outline::parse_outline_env("  ON \n", 6, dis) && dis == false);
    assert(dt_outline::parse_outline_env("0", 1, dis) && dis == true);
    assert(dt_outline::parse_outline_env("1", 1, dis) && dis == false);
    assert(!dt_outline::parse_outline_env("maybe", 5, dis));

    bool opt_en = false;
    assert(dt_outline::parse_bool_toggle_env("off", 3, opt_en) && opt_en == false);
    assert(dt_outline::parse_bool_toggle_env("on", 2, opt_en) && opt_en == true);

    char buf[32]{};
    const size_t n_off = dt_outline::serialize_outline_config(true, buf, sizeof(buf));
    assert(n_off > 0);
    assert(dt_outline::parse_outline_config(buf, n_off, dis) && dis == true);

    const size_t n_on = dt_outline::serialize_outline_config(false, buf, sizeof(buf));
    assert(n_on > 0);
    assert(dt_outline::parse_outline_config(buf, n_on, dis) && dis == false);

    const char* commented = "# comment\n  dt_outlines_enabled = true # inline\n";
    assert(dt_outline::parse_outline_config(commented, std::strlen(commented), dis) && dis == false);

    // UTF-8 BOM tolerance for Windows Notepad-edited settings.outlines.toml
    const char* bom_on = "\xEF\xBB\xBF" "outlines = true\n";
    assert(dt_outline::parse_outline_config(bom_on, std::strlen(bom_on), dis) && dis == false);
}

void test_route_truth_table_and_helpers() {
    const float alphas[3] = {-0.1f, 0.0f, 1.0f};
    for (int dis = 0; dis <= 1; ++dis) {
        for (int opt = 0; opt <= 1; ++opt) {
            for (int heavy = 0; heavy <= 1; ++heavy) {
                for (int valid = 0; valid <= 1; ++valid) {
                    for (int pipes = 0; pipes <= 1; ++pipes) {
                        for (int hover = 0; hover <= 1; ++hover) {
                            for (float a : alphas) {
                                dt_outline::OutlineRouteInputs in{
                                    dis != 0, opt != 0, heavy != 0, valid != 0, pipes != 0, hover != 0, a,
                                };
                                const auto r = dt_outline::select_outline_route(in);
                                const bool world_active = (!in.outlines_disabled) && (a > 0.0f);

                                // Hover/aimDot MUST NEVER bypass.
                                if (in.has_hover)
                                    assert(r != dt_outline::OutlinePassRoute::BypassSwap);

                                // Opt off or invalid targets MUST use stock fallback.
                                if (!in.opt_enabled || !in.targets_valid) {
                                    assert(r == (in.outlines_disabled ? dt_outline::OutlinePassRoute::StockMuted
                                                                      : dt_outline::OutlinePassRoute::StockDirect));
                                    continue;
                                }

                                // Inactive world + no hover MUST bypass (even if heavy_shaders is loaded or pipes unbuilt!).
                                if (!world_active && !in.has_hover) {
                                    assert(r == dt_outline::OutlinePassRoute::BypassSwap);
                                    continue;
                                }

                                // Active world + heavy_shaders MUST preserve Editorial styling via StockDirect.
                                if (world_active && in.heavy_shaders_active) {
                                    assert(r == dt_outline::OutlinePassRoute::StockDirect);
                                    continue;
                                }

                                if (!world_active && in.has_hover && in.pipelines_ready)
                                    assert(r == dt_outline::OutlinePassRoute::OffHoverInPlace);
                                if (world_active && !in.heavy_shaders_active && in.pipelines_ready) {
                                    assert(r == (in.has_hover ? dt_outline::OutlinePassRoute::OnHoverInPlace
                                                              : dt_outline::OutlinePassRoute::OnNoHoverInPlace));
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Target swap involution, PostChainSwapGuard cross-frame invariance, & timer scopes.
    int a = 1, b = 2, r1 = 3, r2 = 4;
    void* lit = &a;
    void* out = &b;
    dt_outline::swap_render_targets(lit, out);
    assert(lit == &b && out == &a);
    dt_outline::swap_render_targets(lit, out);
    assert(lit == &a && out == &b);

    dt_outline::PostChainSwapGuard guard{};
    guard.apply_swap(&r1, lit, out);
    assert(lit == &b && out == &a);
    // Mismatched renderer does not restore
    assert(!guard.restore_if_swapped(&r2, lit, out));
    assert(lit == &b && out == &a);
    // Matching renderer restores lit/outlined before PostChain returns (DLSS/FSR invariant)
    assert(guard.restore_if_swapped(&r1, lit, out));
    assert(lit == &a && out == &b);
    // Second restore is a no-op
    assert(!guard.restore_if_swapped(&r1, lit, out));
    assert(lit == &a && out == &b);

    assert(dt_outline::outline_timer_scope(0) == 5u);
    assert(dt_outline::outline_timer_scope(1) == 3u);

    // Quad 1-px fast path boundary tests (0.51 < w < 1.49 on even dims >= 2).
    assert(!dt_outline::can_use_quad_1px_fast_path(0.50f, 1920u, 1080u));
    assert(dt_outline::can_use_quad_1px_fast_path(0.52f, 1920u, 1080u));
    assert(dt_outline::can_use_quad_1px_fast_path(1.00f, 1920u, 1080u));
    assert(dt_outline::can_use_quad_1px_fast_path(1.404f, 1920u, 1080u)); // live 1080p
    assert(dt_outline::can_use_quad_1px_fast_path(1.48f, 512u, 512u));    // mirrors
    assert(!dt_outline::can_use_quad_1px_fast_path(1.50f, 1920u, 1080u));
    assert(!dt_outline::can_use_quad_1px_fast_path(1.872f, 2560u, 1440u)); // live 1440p
    assert(!dt_outline::can_use_quad_1px_fast_path(2.808f, 3840u, 2160u)); // live 4K
    assert(!dt_outline::can_use_quad_1px_fast_path(1.404f, 1921u, 1080u)); // odd width
    assert(!dt_outline::can_use_quad_1px_fast_path(1.404f, 1920u, 1081u)); // odd height
    assert(!dt_outline::can_use_quad_1px_fast_path(1.00f, 0u, 1080u));

    // Quad fast pipeline & quad_fast_calls counter MUST apply ONLY to Path 2Q (OnNoHoverInPlace),
    // never to Path 1 (OffHoverInPlace) or Path 3 (OnHoverInPlace)!
    assert(dt_outline::should_use_quad_fast_pipeline(
        dt_outline::OutlinePassRoute::OnNoHoverInPlace, 1.404f, 1920u, 1080u));
    assert(!dt_outline::should_use_quad_fast_pipeline(
        dt_outline::OutlinePassRoute::OffHoverInPlace, 1.404f, 1920u, 1080u));
    assert(!dt_outline::should_use_quad_fast_pipeline(
        dt_outline::OutlinePassRoute::OnHoverInPlace, 1.404f, 1920u, 1080u));
    assert(!dt_outline::should_use_quad_fast_pipeline(
        dt_outline::OutlinePassRoute::BypassSwap, 1.404f, 1920u, 1080u));
    assert(!dt_outline::should_use_quad_fast_pipeline(
        dt_outline::OutlinePassRoute::StockDirect, 1.404f, 1920u, 1080u));
    assert(!dt_outline::should_use_quad_fast_pipeline(
        dt_outline::OutlinePassRoute::OnNoHoverInPlace, 2.808f, 3840u, 2160u));

    // Dynamic "dt.heavy_shaders" v1 service coexistence & legacy DLL fallback.
    static uint8_t s_polish_live = 1u;
    auto fake_polish = []() -> uint8_t { return s_polish_live; };
    DtHeavyShadersService live_svc{
        DT_HEAVY_SHADERS_ABI_VERSION,
        static_cast<uint32_t>(sizeof(DtHeavyShadersService)),
        fake_polish,
    };

    // 1. Service active (Master=On, Outline=Editorial): delegates Outlines=On to StockDirect.
    s_polish_live = 1u;
    assert(dt_outline::resolve_heavy_shaders_outline_active(&live_svc, true) == true);
    assert(dt_outline::select_outline_route({false, true,
        dt_outline::resolve_heavy_shaders_outline_active(&live_svc, true), true, true, false, 1.0f})
        == dt_outline::OutlinePassRoute::StockDirect);

    // 2. Service flips inactive (Master=Off or Outline=Stock): immediately restores Path 2 / Path 3!
    s_polish_live = 0u;
    assert(dt_outline::resolve_heavy_shaders_outline_active(&live_svc, true) == false);
    assert(dt_outline::select_outline_route({false, true,
        dt_outline::resolve_heavy_shaders_outline_active(&live_svc, true), true, true, false, 1.0f})
        == dt_outline::OutlinePassRoute::OnNoHoverInPlace);
    assert(dt_outline::select_outline_route({false, true,
        dt_outline::resolve_heavy_shaders_outline_active(&live_svc, true), true, true, true, 1.0f})
        == dt_outline::OutlinePassRoute::OnHoverInPlace);

    // 3. Older heavy_shaders.dll without service falls back to module-presence boolean.
    assert(dt_outline::resolve_heavy_shaders_outline_active(nullptr, true) == true);
    assert(dt_outline::resolve_heavy_shaders_outline_active(nullptr, false) == false);

    // 4. Undersized / null-fn service struct safely falls back to legacy boolean.
    DtHeavyShadersService bad_svc{DT_HEAVY_SHADERS_ABI_VERSION, 8u, fake_polish};
    assert(dt_outline::resolve_heavy_shaders_outline_active(&bad_svc, true) == true);
    DtHeavyShadersService null_fn_svc{DT_HEAVY_SHADERS_ABI_VERSION, sizeof(DtHeavyShadersService), nullptr};
    assert(dt_outline::resolve_heavy_shaders_outline_active(&null_fn_svc, false) == false);

    // 5. Lazy single-path PSO slot selection compiles ONLY the active route's PSO!
    assert(dt_outline::select_outline_pipe_slot(dt_outline::OutlinePassRoute::BypassSwap, 1.0f, 1920u, 1080u)
           == dt_outline::OutlinePipeSlot::None);
    assert(dt_outline::select_outline_pipe_slot(dt_outline::OutlinePassRoute::StockDirect, 1.0f, 1920u, 1080u)
           == dt_outline::OutlinePipeSlot::None);
    assert(dt_outline::select_outline_pipe_slot(dt_outline::OutlinePassRoute::StockMuted, 1.0f, 1920u, 1080u)
           == dt_outline::OutlinePipeSlot::None);
    assert(dt_outline::select_outline_pipe_slot(dt_outline::OutlinePassRoute::OffHoverInPlace, 1.404f, 1920u, 1080u)
           == dt_outline::OutlinePipeSlot::OffHover);
    assert(dt_outline::select_outline_pipe_slot(dt_outline::OutlinePassRoute::OnNoHoverInPlace, 1.404f, 1920u, 1080u)
           == dt_outline::OutlinePipeSlot::OnNoHoverQuad);
    assert(dt_outline::select_outline_pipe_slot(dt_outline::OutlinePassRoute::OnNoHoverInPlace, 2.808f, 3840u, 2160u)
           == dt_outline::OutlinePipeSlot::OnNoHover);
    assert(dt_outline::select_outline_pipe_slot(dt_outline::OutlinePassRoute::OnHoverInPlace, 1.404f, 1920u, 1080u)
           == dt_outline::OutlinePipeSlot::OnHover);
}

std::array<float, dt_outline::kViewFloatCount> make_test_view(float width, float alpha, bool has_hover) {
    std::array<float, dt_outline::kViewFloatCount> v{};
    // Non-trivial perspective inverse view-projection
    v[dt_outline::kViewInvVpCol0Index + 0] = 0.85f;
    v[dt_outline::kViewInvVpCol0Index + 1] = 0.05f;
    v[dt_outline::kViewInvVpCol0Index + 2] = -0.10f;
    v[dt_outline::kViewInvVpCol0Index + 3] = 0.0f;

    v[dt_outline::kViewInvVpCol1Index + 0] = -0.04f;
    v[dt_outline::kViewInvVpCol1Index + 1] = 0.48f;
    v[dt_outline::kViewInvVpCol1Index + 2] = 0.12f;
    v[dt_outline::kViewInvVpCol1Index + 3] = 0.0f;

    v[dt_outline::kViewInvVpCol3Index + 0] = 0.10f;
    v[dt_outline::kViewInvVpCol3Index + 1] = -0.15f;
    v[dt_outline::kViewInvVpCol3Index + 2] = 1.0f;
    v[dt_outline::kViewInvVpCol3Index + 3] = 1.0f;

    v[dt_outline::kViewCamFwdXIndex] = -0.1f;
    v[dt_outline::kViewCamFwdYIndex] = 0.15f;
    v[dt_outline::kViewCamFwdZIndex] = -0.9836f;
    v[dt_outline::kViewFogDensityIndex] = 0.0085f;

    v[dt_outline::kViewOutlineWidthIndex + 0] = width;
    v[dt_outline::kViewOutlineWidthIndex + 1] = alpha;
    v[dt_outline::kViewOutlineWidthIndex + 2] = 1.25f;
    v[dt_outline::kViewOutlineWidthIndex + 3] = 1.10f;

    v[dt_outline::kViewInkRgbIndex + 0] = 0.06f;
    v[dt_outline::kViewInkRgbIndex + 1] = 0.05f;
    v[dt_outline::kViewInkRgbIndex + 2] = 0.04f;

    v[dt_outline::kViewHasHoverIndex] = has_hover ? 1.0f : 0.0f;
    v[dt_outline::kViewGrainDepthThreshIndex] = 0.015f;

    v[dt_outline::kViewToolRingIndex + 0] = 0.95f;
    v[dt_outline::kViewToolRingIndex + 1] = 0.72f;
    v[dt_outline::kViewToolRingIndex + 2] = 0.15f;

    v[dt_outline::kViewGateRingIndex + 0] = 0.20f;
    v[dt_outline::kViewGateRingIndex + 1] = 0.85f;
    v[dt_outline::kViewGateRingIndex + 2] = 0.95f;
    return v;
}

TestImage build_synthetic_scene(int w, int h) {
    TestImage img;
    img.w = w;
    img.h = h;
    img.lit.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    img.nd.resize(static_cast<size_t>(w) * static_cast<size_t>(h));

    std::mt19937 rng(0xD1A70001u);
    std::uniform_real_distribution<float> u01(0.0f, 1.0f);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
            img.lit[idx] = {0.15f + 0.75f * u01(rng), 0.12f + 0.78f * u01(rng), 0.10f + 0.80f * u01(rng), 1.0f};

            // Band 0: Sky (depth >= 1e5)
            if (y < h / 6) {
                img.nd[idx] = {0.0f, 0.0f, 0.0f, 100000.0f};
                continue;
            }
            // Default flat ground with smooth normal
            Vec3 n = norm3({0.05f, 0.99f, 0.10f});
            float d = 14.0f + 0.02f * static_cast<float>(y);

            // Depth silhouette box
            if (x >= 10 && x <= 22 && y >= 16 && y <= 28) {
                n = norm3({0.0f, 0.2f, 0.98f});
                d = 6.5f;
            }
            // Sharp normal crease box (same depth, orthogonal normal)
            if (x >= 26 && x <= 38 && y >= 16 && y <= 28) {
                n = (x < 32) ? norm3({1.0f, 0.0f, 0.0f}) : norm3({0.0f, 0.0f, 1.0f});
                d = 10.0f;
            }
            // Grain region (len = 0.85 < 0.92)
            if (x >= 42 && x <= 54 && y >= 16 && y <= 28) {
                Vec3 u = norm3({0.3f, 0.8f, 0.5f});
                n = {u.x * 0.85f, u.y * 0.85f, u.z * 0.85f};
                d = (x == 48) ? 12.4f : 11.0f;
            }
            // Fade objects: zero fade (1.03), narrow fade (1.06), wide fade (1.18)
            if (x >= 8 && x <= 14 && y >= 34 && y <= 40) {
                Vec3 u = norm3({0.0f, 1.0f, 0.0f});
                n = {u.x * 1.03f, u.y * 1.03f, u.z * 1.03f};
                d = 8.0f;
            }
            if (x >= 18 && x <= 24 && y >= 34 && y <= 40) {
                Vec3 u = norm3({0.4f, 0.9f, 0.1f});
                n = {u.x * 1.06f, u.y * 1.06f, u.z * 1.06f};
                d = 7.5f;
            }
            if (x >= 28 && x <= 36 && y >= 34 && y <= 42) {
                Vec3 u = norm3({-0.6f, 0.7f, 0.3f});
                n = {u.x * 1.18f, u.y * 1.18f, u.z * 1.18f};
                d = 5.0f;
            }
            // Short normal skip region (len = 0.2 < 0.3) & glass (len = 0.55 < 0.7)
            if (x >= 42 && x <= 46 && y >= 34 && y <= 40) {
                n = {0.0f, 0.2f, 0.0f};
                d = 9.0f;
            }
            if (x >= 50 && x <= 54 && y >= 34 && y <= 40) {
                n = {0.0f, 0.55f, 0.0f};
                d = 9.0f;
            }
            // Hover tags: tag 1 (len=1.5), tag 2 (len=2.0) overlapping tag 1, tag 3 (len=2.5), tag 4 aimDot (len=3.0)
            if (x >= 10 && x <= 16 && y >= 48 && y <= 54) {
                Vec3 u = norm3({0.2f, 0.9f, 0.3f});
                n = {u.x * 1.5f, u.y * 1.5f, u.z * 1.5f};
                d = 6.0f;
            }
            if (x >= 15 && x <= 20 && y >= 50 && y <= 55) {
                Vec3 u = norm3({-0.2f, 0.9f, 0.3f});
                n = {u.x * 2.0f, u.y * 2.0f, u.z * 2.0f};
                d = 5.5f;
            }
            if (x >= 28 && x <= 33 && y >= 48 && y <= 54) {
                Vec3 u = norm3({0.0f, 0.6f, 0.8f});
                n = {u.x * 2.5f, u.y * 2.5f, u.z * 2.5f};
                d = 7.0f;
            }
            if (x >= 44 && x <= 48 && y >= 48 && y <= 52) {
                Vec3 u = norm3({0.0f, 1.0f, 0.0f});
                n = {u.x * 3.0f, u.y * 3.0f, u.z * 3.0f};
                d = 4.0f;
            }

            img.nd[idx] = {n.x, n.y, n.z, d};
        }
    }
    return img;
}

void verify_scene_parity(const TestImage& img, float width, bool outlines_on, bool has_hover) {
    auto view = make_test_view(width, outlines_on ? 0.92f : 0.0f, has_hover);
    dt_outline::OutlineUniforms cb{};
    dt_outline::pack_outline_uniforms(view.data(), static_cast<uint32_t>(img.w), static_cast<uint32_t>(img.h), cb);

    const dt_outline::OutlineRouteInputs ri{
        !outlines_on, true, false, true, true, has_hover, view[dt_outline::kViewOutlineAlphaIndex],
    };
    const auto route = dt_outline::select_outline_route(ri);

    float max_err = 0.0f;
    size_t discarded = 0;
    size_t blended = 0;
    for (int y = 0; y < img.h; ++y) {
        for (int x = 0; x < img.w; ++x) {
            const Vec3 ref = eval_stock_outline_pixel(img, view.data(), x, y);
            const OptPixelOut opt = eval_opt_outline_pixel(img, cb, route, x, y);
            if (opt.discarded)
                ++discarded;
            else
                ++blended;
            const float ex = std::fabs(ref.x - opt.color.x);
            const float ey = std::fabs(ref.y - opt.color.y);
            const float ez = std::fabs(ref.z - opt.color.z);
            max_err = std::max({max_err, ex, ey, ez});
        }
    }
    if (max_err >= 1e-5f) {
        std::fprintf(stderr, "PARITY FAIL width=%.2f on=%d hover=%d route=%u max_err=%.8g\n",
                     width, outlines_on ? 1 : 0, has_hover ? 1 : 0, static_cast<unsigned>(route), max_err);
        assert(false);
    }
    assert(discarded > 0);
    if (!outlines_on && !has_hover)
        assert(blended == 0);
    if (has_hover)
        assert(blended > 0);
    if (outlines_on) {
        assert(blended > 0);
        if (width <= 1.5f)
            assert(discarded > blended);
    }
}

void run_microbench() {
    const TestImage img = build_synthetic_scene(256, 256);
    struct Case {
        const char* label;
        bool on;
        bool hover;
    };
    const Case cases[4] = {
        {"Off / No Hover (Path 0 Bypass)", false, false},
        {"Off / Hover+AimDot (Path 1)", false, true},
        {"On  / No Hover (Path 2)", true, false},
        {"On  / Hover+AimDot (Path 3)", true, true},
    };
    constexpr int kIters = 12;
    volatile float sink = 0.0f;
    for (const auto& c : cases) {
        auto view = make_test_view(1.0f, c.on ? 0.92f : 0.0f, c.hover);
        dt_outline::OutlineUniforms cb{};
        dt_outline::pack_outline_uniforms(view.data(), 256u, 256u, cb);
        const dt_outline::OutlineRouteInputs ri{
            !c.on, true, false, true, true, c.hover, view[dt_outline::kViewOutlineAlphaIndex],
        };
        const auto route = dt_outline::select_outline_route(ri);

        const auto t0 = std::chrono::steady_clock::now();
        float acc_ref = 0.0f;
        for (int it = 0; it < kIters; ++it) {
            for (int y = 0; y < 256; ++y)
                for (int x = 0; x < 256; ++x)
                    acc_ref += eval_stock_outline_pixel(img, view.data(), x, y).x;
        }
        const auto t1 = std::chrono::steady_clock::now();
        float acc_opt = 0.0f;
        size_t disc_cnt = 0;
        for (int it = 0; it < kIters; ++it) {
            if (route == dt_outline::OutlinePassRoute::BypassSwap) {
                disc_cnt += 256u * 256u;
                continue;
            }
            for (int y = 0; y < 256; ++y) {
                for (int x = 0; x < 256; ++x) {
                    const auto o = eval_opt_outline_pixel(img, cb, route, x, y);
                    acc_opt += o.color.x;
                    if (o.discarded)
                        ++disc_cnt;
                }
            }
        }
        const auto t2 = std::chrono::steady_clock::now();
        sink = acc_ref + acc_opt;
        const double ms_ref = std::chrono::duration<double, std::milli>(t1 - t0).count() / kIters;
        const double ms_opt = std::chrono::duration<double, std::milli>(t2 - t1).count() / kIters;
        const double disc_pct = 100.0 * static_cast<double>(disc_cnt) / static_cast<double>(kIters * 256 * 256);
        std::printf("  [host -O2 256x256] %-32s stock=%.3f ms  opt=%.3f ms  speedup=%.2fx  discard=%.1f%%\n",
                    c.label, ms_ref, ms_opt, (ms_opt > 1e-6) ? (ms_ref / ms_opt) : 999.0, disc_pct);
    }
    (void)sink;
}

} // namespace

int main(int argc, char** argv) {
    test_config_and_default_off();
    test_route_truth_table_and_helpers();

    const TestImage scene_even = build_synthetic_scene(64, 64);
    const TestImage scene_odd = build_synthetic_scene(63, 63);
    for (const TestImage* sc : {&scene_even, &scene_odd}) {
        for (float w : {1.0f, 1.404f, 1.5f, 2.808f}) {
            verify_scene_parity(*sc, w, false, false);
            verify_scene_parity(*sc, w, false, true);
            verify_scene_parity(*sc, w, true, false);
            verify_scene_parity(*sc, w, true, true);
        }
    }

    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0)
        run_microbench();

    std::printf("ALL OUTLINE OPT UNIT & PARITY ORACLE TESTS PASSED!\n");
    return 0;
}
