// Clean-room SM 6.2 Separable 5-Tap Depth+Normal Cross-Bilateral Denoiser for GTAO + Bounce
// Run twice: horizontal (stepDir = (1, 0)) then vertical (stepDir = (0, 1)).

Texture2D<float4> g_inAo     : register(t0, space0);
SamplerState      g_inAoSmp  : register(s0, space0);
Texture2D<float4> g_inBounce : register(t1, space0);
SamplerState      g_inBncSmp : register(s1, space0);
Texture2D<float4> g_ndTex    : register(t2, space0);
SamplerState      g_ndSmp    : register(s2, space0);

RWTexture2D<float4> g_outAo     : register(u0, space1);
RWTexture2D<float4> g_outBounce : register(u1, space1);

cbuffer BilateralCB : register(b0, space2)
{
    uint2  texSize;
    float2 invTexSize;
    float2 stepDir; // (1, 0) for H pass, (0, 1) for V pass
    float2 _pad0;
};

static const float kSpatialW[5] = { 0.12, 0.22, 0.32, 0.22, 0.12 };

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID)
{
    uint2 px = dtid.xy;
    if (px.x >= texSize.x || px.y >= texSize.y)
        return;

    float2 uv0 = (float2(px) + 0.5) * invTexSize;
    float4 ao0 = g_inAo.SampleLevel(g_inAoSmp, uv0, 0);
    float4 bnc0 = g_inBounce.SampleLevel(g_inBncSmp, uv0, 0);
    float z0 = ao0.b;

    // Preserve sky pixels untouched.
    if (z0 >= 99999.0 || z0 <= 0.001)
    {
        g_outAo[px] = ao0;
        g_outBounce[px] = bnc0;
        return;
    }

    float4 nd0 = g_ndTex.SampleLevel(g_ndSmp, uv0, 0);
    float3 n0 = nd0.xyz / max(length(nd0.xyz), 1e-5);
    float depthScale = rcp(0.015 * z0 + 0.02);

    float2 aoAccum = ao0.rg * kSpatialW[2];
    float3 bncAccum = bnc0.rgb * kSpatialW[2];
    float wSum = kSpatialW[2];

    [unroll]
    for (int k = -2; k <= 2; ++k)
    {
        if (k == 0)
            continue;

        float2 uvI = clamp(uv0 + stepDir * float(k) * invTexSize, float2(0.0, 0.0), float2(1.0, 1.0));
        float4 aoI = g_inAo.SampleLevel(g_inAoSmp, uvI, 0);
        float zI = aoI.b;
        if (zI >= 99999.0 || zI <= 0.001)
            continue;

        float4 ndI = g_ndTex.SampleLevel(g_ndSmp, uvI, 0);
        float lenI = length(ndI.xyz);
        if (lenI < 0.35)
            continue;
        float3 nI = ndI.xyz / lenI;

        float wDepth = exp(-abs(zI - z0) * depthScale);
        float ndot = saturate(dot(nI, n0));
        float ndot2 = ndot * ndot;
        float ndot4 = ndot2 * ndot2;
        float wNorm = ndot4 * ndot4; // pow(saturate(dot(N_i, N_0)), 8.0)

        float w = kSpatialW[k + 2] * wDepth * wNorm;
        aoAccum += aoI.rg * w;
        bncAccum += g_inBounce.SampleLevel(g_inBncSmp, uvI, 0).rgb * w;
        wSum += w;
    }

    float invW = rcp(max(wSum, 1e-5));
    g_outAo[px] = float4(aoAccum * invW, z0, ao0.a);
    g_outBounce[px] = float4(bncAccum * invW, 1.0);
}
