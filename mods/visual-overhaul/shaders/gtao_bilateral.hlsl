// Clean-room SM 6.2 Separable 5-Tap Depth+Normal Cross-Bilateral Denoiser for GTAO + Bounce
// Cooperative groupshared LDS tile cache (12x8 H / 8x12 V = 96 texels, 3.84 KB LDS/group):
// cuts global texture traffic >3x vs per-pixel 5-tap fetches with identical math.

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

groupshared float4 s_ao[96];  // (ao, contact, linearZ, surfaceFlag)
groupshared float3 s_bnc[96]; // linear colored diffuse bounce
groupshared float3 s_nrm[96]; // unit view-space normal (zero when sky/invalid)

void loadTileSlot(uint slot, uint2 groupOrigin, bool isHoriz)
{
    int lx = isHoriz ? int(slot % 12u) : int(slot & 7u);
    int ly = isHoriz ? int(slot / 12u) : int(slot >> 3u);
    int2 coord = int2(groupOrigin) + (isHoriz ? int2(lx - 2, ly) : int2(lx, ly - 2));
    coord = clamp(coord, int2(0, 0), int2(texSize) - int2(1, 1));
    float2 uv = (float2(coord) + 0.5) * invTexSize;

    float4 aoV = g_inAo.SampleLevel(g_inAoSmp, uv, 0);
    float3 bncV = g_inBounce.SampleLevel(g_inBncSmp, uv, 0).rgb;
    float3 nrmV = float3(0.0, 0.0, 0.0);
    if (aoV.b > 0.001 && aoV.b < 99999.0)
    {
        float4 ndV = g_ndTex.SampleLevel(g_ndSmp, uv, 0);
        float lenN = length(ndV.xyz);
        if (lenN >= 0.35)
            nrmV = ndV.xyz * rcp(lenN);
    }
    s_ao[slot]  = aoV;
    s_bnc[slot] = bncV;
    s_nrm[slot] = nrmV;
}

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 gid : SV_GroupID)
{
    bool isHoriz = (stepDir.x > 0.5);
    uint2 groupOrigin = gid.xy * 8u;
    uint linearIdx = gtid.y * 8u + gtid.x;

    // 64 threads cooperatively populate all 96 tile+halo slots (1.5 fetches/thread vs 5/thread).
    loadTileSlot(linearIdx, groupOrigin, isHoriz);
    if (linearIdx < 32u)
        loadTileSlot(linearIdx + 64u, groupOrigin, isHoriz);

    GroupMemoryBarrierWithGroupSync();

    uint2 px = dtid.xy;
    if (px.x >= texSize.x || px.y >= texSize.y)
        return;

    uint centerSlot = isHoriz ? (gtid.y * 12u + (gtid.x + 2u)) : ((gtid.y + 2u) * 8u + gtid.x);
    int  slotStep   = isHoriz ? 1 : 8;

    float4 ao0  = s_ao[centerSlot];
    float3 bnc0 = s_bnc[centerSlot];
    float  z0   = ao0.b;

    // Preserve sky pixels untouched.
    if (z0 >= 99999.0 || z0 <= 0.001)
    {
        g_outAo[px] = ao0;
        g_outBounce[px] = float4(bnc0, 1.0);
        return;
    }

    float3 n0 = s_nrm[centerSlot];
    float depthScale = rcp(0.015 * z0 + 0.02);

    float2 aoAccum  = ao0.rg * kSpatialW[2];
    float3 bncAccum = bnc0 * kSpatialW[2];
    float  wSum     = kSpatialW[2];

    [unroll]
    for (int k = -2; k <= 2; ++k)
    {
        if (k == 0)
            continue;

        uint sIdx = uint(int(centerSlot) + k * slotStep);
        float4 aoI = s_ao[sIdx];
        float  zI  = aoI.b;
        float3 nI  = s_nrm[sIdx];
        if (zI >= 99999.0 || zI <= 0.001 || dot(nI, nI) < 0.25)
            continue;

        float wDepth = exp(-abs(zI - z0) * depthScale);
        float ndot   = saturate(dot(nI, n0));
        float ndot2  = ndot * ndot;
        float ndot4  = ndot2 * ndot2;
        float wNorm  = ndot4 * ndot4;

        float w = kSpatialW[k + 2] * wDepth * wNorm;
        aoAccum  += aoI.rg * w;
        bncAccum += s_bnc[sIdx] * w;
        wSum     += w;
    }

    float invW = rcp(max(wSum, 1e-5));
    g_outAo[px]     = float4(aoAccum * invW, z0, ao0.a);
    g_outBounce[px] = float4(bncAccum * invW, 1.0);
}
