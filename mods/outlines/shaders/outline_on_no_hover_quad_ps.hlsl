// Path 2Q (1-px Quad Shuffle): Outlines ON without active hover rings when effective
// point-clamp offset is exactly +-1 px (0.51 < outline_0.x < 1.49 on even dims, e.g. 1080p & mirrors).
// Cuts nd_tex fetches 5 -> 3 via SM 6.2 QuadReadAcrossX/Y and falls back to general path for fade pixels.

#include "outline_common.hlsli"

float4 main(FsIn inp) : SV_Target0 {
    int2 p = int2(inp.pos.xy);
    float4 ndC = g_ndTex.Load(int3(p, 0));
    float lenSqC = dot(ndC.xyz, ndC.xyz);

    // Quad shuffles MUST execute while all 4 lanes in every 2x2 quad are converged.
    float4 ndX_in = QuadReadAcrossX(ndC);
    float4 ndY_in = QuadReadAcrossY(ndC);
    float lsqX_in = QuadReadAcrossX(lenSqC);
    float lsqY_in = QuadReadAcrossY(lenSqC);

    if (ndC.w >= kSkyDepth || lenSqC < kMinCenterLenSq || lenSqC >= kAimDotMinLenSq || u_outline.y <= 0.0f) {
        discard;
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    float4 outCol;
    bool isFade = (lenSqC > kFadeMinLenSq && lenSqC < kHoverMinLenSq);
    [branch]
    if (isFade) {
        if (dt_eval_world_outline_general(inp.uv, inp.ndc, ndC, lenSqC, outCol))
            return outCol;
        discard;
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    int maxX = (int)u_ringDiag.z;
    int maxY = (int)u_ringDiag.w;
    int ox = clamp(p.x + (((p.x & 1) != 0) ? 1 : -1), 0, maxX);
    int oy = clamp(p.y + (((p.y & 1) != 0) ? 1 : -1), 0, maxY);

    float4 ndX_out = g_ndTex.Load(int3(ox, p.y, 0));
    float4 ndY_out = g_ndTex.Load(int3(p.x, oy, 0));
    float lsqX_out = dot(ndX_out.xyz, ndX_out.xyz);
    float lsqY_out = dot(ndY_out.xyz, ndY_out.xyz);

    bool sXo = (lsqX_out < kMinTapLenSq && ndX_out.w < kSkyDepth);
    bool sXi = (lsqX_in  < kMinTapLenSq && ndX_in.w  < kSkyDepth);
    bool sYo = (lsqY_out < kMinTapLenSq && ndY_out.w < kSkyDepth);
    bool sYi = (lsqY_in  < kMinTapLenSq && ndY_in.w  < kSkyDepth);

    float dH = (sXo || sXi) ? 0.0f : abs(ndX_out.w - 2.0f * ndC.w + ndX_in.w);
    float dV = (sYo || sYi) ? 0.0f : abs(ndY_out.w - 2.0f * ndC.w + ndY_in.w);
    float depthDiff = (dH + dV) / max(ndC.w, 0.5f);

    bool isGrain = (lenSqC < kGrainMaxLenSq);
    float depthThresh = isGrain ? u_ink_grain.w : 0.004f;
    float depthEdge = saturate((depthDiff - depthThresh) * 60.0f * u_outline.z);

    float normalEdge = 0.0f;
    if (!isGrain && depthEdge < 1.0f) {
        float invLenC = (lenSqC > kHoverMinLenSq) ? rsqrt(lenSqC) : 1.0f;
        float3 nC = ndC.xyz * invLenC;
        normalEdge = dt_eval_normal_edge(nC,
                                         ndX_out.xyz, lsqX_out, sXo,
                                         ndX_in.xyz,  lsqX_in,  sXi,
                                         ndY_out.xyz, lsqY_out, sYo,
                                         ndY_in.xyz,  lsqY_in,  sYi);
    }

    if (dt_finish_world_outline(inp.ndc, ndC.w, max(depthEdge, normalEdge), false,
                                lsqX_out, lsqX_in, lsqY_out, lsqY_in, outCol))
        return outCol;
    discard;
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}
