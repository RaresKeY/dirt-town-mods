// Clean-room SM 6.2 shared constants, uniforms, and core helpers for Dirt Town Outlines.
// Renders in-place onto lit_tex with premultiplied hardware blending:
//   SRC_RGB = ONE, DST_RGB = ONE_MINUS_SRC_ALPHA, OP = ADD
//   SRC_A   = ZERO, DST_A  = ONE,                 OP = ADD
// Algebraic parity with stock outline pass:
//   lerp(lit, (ink + lit) * 0.35, a) == (0.35 * a) * ink + (1.0 - 0.65 * a) * lit
//   -> shader outputs float4(ink * (0.35 * a), 0.65 * a).
// Non-edge / non-ring pixels discard, eliminating lit_tex reads and ROP writes.

Texture2D<float4> g_ndTex : register(t0, space2);
SamplerState g_ndSmp : register(s0, space2);

cbuffer OutlineCB : register(b0, space3) {
    float4 u_invVP_c0;     // View::invViewProj col 0
    float4 u_invVP_c1;     // View::invViewProj col 1
    float4 u_invVP_c3;     // View::invViewProj col 3
    float4 u_camFwd_fog;   // xyz = -view row 2 (camera forward), w = fog density
    float4 u_outline;      // x = width, y = alpha, z = depth_sens, w = normal_sens
    float4 u_ink_grain;    // xyz = ink rgb, w = grain depth edge threshold
    float4 u_steps;        // xy = width/res, zw = (2*width)/res
    float4 u_ringDiag;     // xy = (2*width*0.7071)/res, zw = maxX/maxY
    float4 u_toolRing;     // xyz = toolRing rgb
    float4 u_gateRing;     // xyz = gateRing rgb
};

struct FsIn {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
    float2 ndc : TEXCOORD1;
};

static const float kSkyDepth = 100000.0f;
static const float kMinCenterLenSq = 0.7f * 0.7f;    // exact float32 0x3efae147
static const float kMinTapLenSq = 0.3f * 0.3f;
static const float kGrainMaxLenSq = 0.92f * 0.92f;
static const float kFadeMinLenSq = 1.02f * 1.02f;    // exact float32 0x3f852bd3
static const float kHoverMinLenSq = 1.25f * 1.25f;
static const float kTag1MaxLenSq = 1.75f * 1.75f;
static const float kAimDotMinLenSq = 2.75f * 2.75f;
// Conservative squared cosine threshold (0.751^2 > 0.75^2 = 0.5625) covering the +1e-6f normal bias.
static const float kNormalCosSqGuard = 0.564f;
static const float kFadeSlope = 6.2499967f;          // exact stock 1/(1.20-1.04) constant
static const float kNegLog2E = -1.44269502f;

float dt_compute_fog(float2 ndc, float depth) {
    float4 wp = u_invVP_c0 * ndc.x + u_invVP_c1 * ndc.y + u_invVP_c3;
    float3 ray = normalize(wp.xyz / wp.w);
    float cosA = max(dot(ray, u_camFwd_fog.xyz), 0.001f);
    float dist = abs(depth / cosA);
    return exp2(dist * kNegLog2E * u_camFwd_fog.w);
}

void dt_eval_ring_tap(float l, float d, float dC, bool centerIsTag1, inout float bestPri, inout float minAimDepth) {
    if (l > kHoverMinLenSq && dC > d * 0.97f - 0.25f) {
        float tag = min(round((sqrt(l) - 1.0f) * 2.0f), 4.0f);
        bool ok = !centerIsTag1 || (tag > 1.5f && tag < 2.5f);
        if (ok) {
            float pri = (tag > 3.5f) ? 0.25f
                      : (tag > 2.5f) ? 0.5f
                      : (tag > 1.5f) ? 1.0f
                      : (tag > 0.5f) ? 2.0f : 0.0f;
            bestPri = max(bestPri, pri);
            if (tag > 3.5f)
                minAimDepth = min(minAimDepth, d);
        }
    }
}

bool dt_eval_hover_ring(float2 uv, float2 ndc, float dC, float lenSqC, out float4 outPremul) {
    outPremul = float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (lenSqC >= kTag1MaxLenSq)
        return false;

    float2 rStep = u_steps.zw;
    float2 dStep = u_ringDiag.xy;

    // Scalar SSA taps keep zero indexable-temp allocas/stores on the >99% fast-reject path.
    float4 t0 = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x - rStep.x, uv.y), 0.0f);
    float4 t1 = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x + rStep.x, uv.y), 0.0f);
    float4 t2 = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x, uv.y - rStep.y), 0.0f);
    float4 t3 = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x, uv.y + rStep.y), 0.0f);
    float4 t4 = g_ndTex.SampleLevel(g_ndSmp, uv + float2(-dStep.x, -dStep.y), 0.0f);
    float4 t5 = g_ndTex.SampleLevel(g_ndSmp, uv + float2( dStep.x, -dStep.y), 0.0f);
    float4 t6 = g_ndTex.SampleLevel(g_ndSmp, uv + float2(-dStep.x,  dStep.y), 0.0f);
    float4 t7 = g_ndTex.SampleLevel(g_ndSmp, uv + float2( dStep.x,  dStep.y), 0.0f);

    float l0 = dot(t0.xyz, t0.xyz);
    float l1 = dot(t1.xyz, t1.xyz);
    float l2 = dot(t2.xyz, t2.xyz);
    float l3 = dot(t3.xyz, t3.xyz);
    float l4 = dot(t4.xyz, t4.xyz);
    float l5 = dot(t5.xyz, t5.xyz);
    float l6 = dot(t6.xyz, t6.xyz);
    float l7 = dot(t7.xyz, t7.xyz);

    // Single wave-coherent gate: skips all sqrt/round/priority work on >99% of pixels.
    float maxLsq = max(max(max(l0, l1), max(l2, l3)), max(max(l4, l5), max(l6, l7)));
    [branch]
    if (maxLsq <= kHoverMinLenSq)
        return false;

    bool centerIsTag1 = (lenSqC > kHoverMinLenSq);
    float bestPri = 0.0f;
    float minAimDepth = kSkyDepth;

    dt_eval_ring_tap(l0, t0.w, dC, centerIsTag1, bestPri, minAimDepth);
    dt_eval_ring_tap(l1, t1.w, dC, centerIsTag1, bestPri, minAimDepth);
    dt_eval_ring_tap(l2, t2.w, dC, centerIsTag1, bestPri, minAimDepth);
    dt_eval_ring_tap(l3, t3.w, dC, centerIsTag1, bestPri, minAimDepth);
    dt_eval_ring_tap(l4, t4.w, dC, centerIsTag1, bestPri, minAimDepth);
    dt_eval_ring_tap(l5, t5.w, dC, centerIsTag1, bestPri, minAimDepth);
    dt_eval_ring_tap(l6, t6.w, dC, centerIsTag1, bestPri, minAimDepth);
    dt_eval_ring_tap(l7, t7.w, dC, centerIsTag1, bestPri, minAimDepth);

    if (bestPri > 0.4f) {
        float3 col = (bestPri > 1.5f) ? float3(1.0f, 1.0f, 1.0f)
                   : (bestPri > 0.75f) ? u_toolRing.rgb
                   : u_gateRing.rgb;
        outPremul = float4(col, 1.0f);
        return true;
    }
    if (bestPri > 0.0f) {
        float fog = dt_compute_fog(ndc, minAimDepth);
        outPremul = float4(u_ink_grain.rgb * (0.35f * fog), 0.65f * fog);
        return true;
    }
    return false;
}

// Fast squared-dot normal-crease evaluator: skips all 4 rsqrts on smooth surfaces (dot >= 0.751)
// and computes exact stock 1 - dot(nC, normalize(n + 1e-6f)) only when a crease is possible.
float dt_eval_normal_edge(float3 nC,
                          float3 n0, float lsq0, bool s0,
                          float3 n1, float lsq1, bool s1,
                          float3 n2, float lsq2, bool s2,
                          float3 n3, float lsq3, bool s3) {
    float d0 = dot(nC, n0);
    float d1 = dot(nC, n1);
    float d2 = dot(nC, n2);
    float d3 = dot(nC, n3);

    bool c0 = !s0 && (d0 <= 0.0f || d0 * d0 < kNormalCosSqGuard * lsq0);
    bool c1 = !s1 && (d1 <= 0.0f || d1 * d1 < kNormalCosSqGuard * lsq1);
    bool c2 = !s2 && (d2 <= 0.0f || d2 * d2 < kNormalCosSqGuard * lsq2);
    bool c3 = !s3 && (d3 <= 0.0f || d3 * d3 < kNormalCosSqGuard * lsq3);

    [branch]
    if (!(c0 || c1 || c2 || c3))
        return 0.0f;

    float ndiff = 0.0f;
    if (c0) {
        float3 v = n0 + 1e-6f;
        ndiff = max(ndiff, 1.0f - dot(nC, v) * rsqrt(dot(v, v)));
    }
    if (c1) {
        float3 v = n1 + 1e-6f;
        ndiff = max(ndiff, 1.0f - dot(nC, v) * rsqrt(dot(v, v)));
    }
    if (c2) {
        float3 v = n2 + 1e-6f;
        ndiff = max(ndiff, 1.0f - dot(nC, v) * rsqrt(dot(v, v)));
    }
    if (c3) {
        float3 v = n3 + 1e-6f;
        ndiff = max(ndiff, 1.0f - dot(nC, v) * rsqrt(dot(v, v)));
    }
    return saturate((ndiff - 0.25f) * 3.0f * u_outline.w);
}

bool dt_finish_world_outline(float2 ndc, float dC, float edge, bool isFade,
                             float lsq0, float lsq1, float lsq2, float lsq3,
                             out float4 outPremul) {
    outPremul = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float alpha = saturate(u_outline.y * edge);
    [branch]
    if (alpha <= 0.0f)
        return false;

    alpha *= dt_compute_fog(ndc, dC);

    if (!isFade) {
        // Monotonicity of fade(sqrt(lsq)) collapses 4 neighbor sqrts into at most 1.
        float maxFadeLsq = max(
            max((lsq0 < kHoverMinLenSq) ? lsq0 : 0.0f, (lsq1 < kHoverMinLenSq) ? lsq1 : 0.0f),
            max((lsq2 < kHoverMinLenSq) ? lsq2 : 0.0f, (lsq3 < kHoverMinLenSq) ? lsq3 : 0.0f));
        [branch]
        if (maxFadeLsq > kFadeMinLenSq) {
            float nbFade = saturate(saturate((sqrt(maxFadeLsq) - 1.04f) * kFadeSlope) * 4.0f);
            alpha *= nbFade;
        }
    }

    if (alpha <= 0.0f)
        return false;

    outPremul = float4(u_ink_grain.rgb * (0.35f * alpha), 0.65f * alpha);
    return true;
}

bool dt_eval_world_outline_general(float2 uv, float2 ndc, float4 ndC, float lenSqC, out float4 outPremul) {
    outPremul = float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (ndC.w >= kSkyDepth || lenSqC < kMinCenterLenSq || lenSqC >= kAimDotMinLenSq || u_outline.y <= 0.0f)
        return false;

    bool isFade = (lenSqC > kFadeMinLenSq && lenSqC < kHoverMinLenSq);
    float fadeScale = 1.0f;
    float2 stepUV = u_steps.xy;
    bool wideFade = false;
    [branch]
    if (isFade) {
        fadeScale = saturate((sqrt(lenSqC) - 1.04f) * kFadeSlope) * 4.0f;
        stepUV = u_steps.xy * fadeScale;
        wideFade = (fadeScale > 1.0f);
    }

    float4 ndL = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x - stepUV.x, uv.y), 0.0f);
    float4 ndR = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x + stepUV.x, uv.y), 0.0f);
    float4 ndU = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x, uv.y - stepUV.y), 0.0f);
    float4 ndD = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x, uv.y + stepUV.y), 0.0f);

    float lsqL = dot(ndL.xyz, ndL.xyz);
    float lsqR = dot(ndR.xyz, ndR.xyz);
    float lsqU = dot(ndU.xyz, ndU.xyz);
    float lsqD = dot(ndD.xyz, ndD.xyz);

    bool skipL = (lsqL < kMinTapLenSq && ndL.w < kSkyDepth);
    bool skipR = (lsqR < kMinTapLenSq && ndR.w < kSkyDepth);
    bool skipU = (lsqU < kMinTapLenSq && ndU.w < kSkyDepth);
    bool skipD = (lsqD < kMinTapLenSq && ndD.w < kSkyDepth);

    float dH = (skipL || skipR) ? 0.0f : abs(ndL.w - 2.0f * ndC.w + ndR.w);
    float dV = (skipU || skipD) ? 0.0f : abs(ndU.w - 2.0f * ndC.w + ndD.w);
    float depthDiff = (dH + dV) / max(ndC.w, 0.5f);
    if (wideFade)
        depthDiff /= fadeScale;

    bool isGrain = (lenSqC < kGrainMaxLenSq);
    float depthThresh = isGrain ? u_ink_grain.w : 0.004f;
    float depthEdge = saturate((depthDiff - depthThresh) * 60.0f * u_outline.z);

    float normalEdge = 0.0f;
    if (!isGrain && depthEdge < 1.0f) {
        float invLenC = (lenSqC > kHoverMinLenSq || isFade) ? rsqrt(lenSqC) : 1.0f;
        float3 nC = ndC.xyz * invLenC;

        float4 nL = ndL, nR = ndR, nU = ndU, nD = ndD;
        float nLsqL = lsqL, nLsqR = lsqR, nLsqU = lsqU, nLsqD = lsqD;
        bool sL = skipL, sR = skipR, sU = skipU, sD = skipD;
        [branch]
        if (wideFade) {
            nL = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x - u_steps.x, uv.y), 0.0f);
            nR = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x + u_steps.x, uv.y), 0.0f);
            nU = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x, uv.y - u_steps.y), 0.0f);
            nD = g_ndTex.SampleLevel(g_ndSmp, float2(uv.x, uv.y + u_steps.y), 0.0f);
            nLsqL = dot(nL.xyz, nL.xyz);
            nLsqR = dot(nR.xyz, nR.xyz);
            nLsqU = dot(nU.xyz, nU.xyz);
            nLsqD = dot(nD.xyz, nD.xyz);
            sL = (nLsqL < kMinTapLenSq && nL.w < kSkyDepth);
            sR = (nLsqR < kMinTapLenSq && nR.w < kSkyDepth);
            sU = (nLsqU < kMinTapLenSq && nU.w < kSkyDepth);
            sD = (nLsqD < kMinTapLenSq && nD.w < kSkyDepth);
        }

        normalEdge = dt_eval_normal_edge(nC,
                                         nL.xyz, nLsqL, sL,
                                         nR.xyz, nLsqR, sR,
                                         nU.xyz, nLsqU, sU,
                                         nD.xyz, nLsqD, sD);
    }

    return dt_finish_world_outline(ndc, ndC.w, max(depthEdge, normalEdge), isFade,
                                   lsqL, lsqR, lsqU, lsqD, outPremul);
}
