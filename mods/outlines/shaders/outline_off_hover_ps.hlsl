// Path 1: Outlines OFF with active hover rings / 3D aim dot (View::caveB_0.z > 0.5).
// Reads only nd_tex, skips all world outline detection, and discards ~99.5% of pixels.

#include "outline_common.hlsli"

float4 main(FsIn inp) : SV_Target0 {
    float4 ndC = g_ndTex.SampleLevel(g_ndSmp, inp.uv, 0.0f);
    float lenSqC = dot(ndC.xyz, ndC.xyz);
    float4 outCol;
    if (dt_eval_hover_ring(inp.uv, inp.ndc, ndC.w, lenSqC, outCol))
        return outCol;
    discard;
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}
