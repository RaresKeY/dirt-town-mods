// Path 2 (General): Outlines ON without active hover rings / 3D aim dot (View::caveB_0.z <= 0.5).
// Used at 1440p/4K and arbitrary outline widths: zero quad-shuffle overhead, squared-dot
// normal-crease fast reject (0 rsqrts on smooth surfaces), and early discard before fog/nbFade.

#include "outline_common.hlsli"

float4 main(FsIn inp) : SV_Target0 {
    int2 p = int2(inp.pos.xy);
    float4 ndC = g_ndTex.Load(int3(p, 0));
    float lenSqC = dot(ndC.xyz, ndC.xyz);
    float4 outCol;
    if (dt_eval_world_outline_general(inp.uv, inp.ndc, ndC, lenSqC, outCol))
        return outCol;
    discard;
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}
