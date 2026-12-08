// Path 3: Outlines ON with active hover rings / 3D aim dot (View::caveB_0.z > 0.5).
// Combines scalar-SSA squared-length hover rejection with squared-dot world outline core and early discard.

#include "outline_common.hlsli"

float4 main(FsIn inp) : SV_Target0 {
    int2 p = int2(inp.pos.xy);
    float4 ndC = g_ndTex.Load(int3(p, 0));
    float lenSqC = dot(ndC.xyz, ndC.xyz);
    float4 outCol;
    if (dt_eval_hover_ring(inp.uv, inp.ndc, ndC.w, lenSqC, outCol))
        return outCol;
    if (dt_eval_world_outline_general(inp.uv, inp.ndc, ndC, lenSqC, outCol))
        return outCol;
    discard;
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}
