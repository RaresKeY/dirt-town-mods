// Clean-room SM 6.2 Horizon-Based GTAO + Short-Range Sun Contact Shadows + Colored Diffuse Bounce
// SDL3 GPU D3D12 compute register layout:
//   t[n], s[n], space0 : sampled textures + samplers
//   u[n], space1       : read-write storage textures
//   b[n], space2       : uniform buffers

Texture2D<float4> g_ndTex    : register(t0, space0);
SamplerState      g_ndSmp    : register(s0, space0);
Texture2D<float4> g_sceneTex : register(t1, space0);
SamplerState      g_sceneSmp : register(s1, space0);
Texture2D<float4> g_noiseTex : register(t2, space0);
SamplerState      g_noiseSmp : register(s2, space0);

RWTexture2D<float4> g_outAo     : register(u0, space1); // r=ao, g=contact, b=linearZ, a=surfaceFlag
RWTexture2D<float4> g_outBounce : register(u1, space1); // rgb=linear colored diffuse bounce, a=1

cbuffer GtaoCB : register(b0, space2)
{
    uint2  outSize;
    uint2  fullSize;
    float2 invOutSize;
    float2 invFullSize;
    float4 projParams;  // (p00, p11, p02, p12)
    float4 invProj;     // (1/p00, 1/p11, p02/p00, p12/p11)
    float4 sunViewDir;    // xyz = normalized sun dir in view space, w = sliceCount (2 or 3)
    float4 aoParams;      // x = worldRadius (1.30), y = maxScreenPx (44.0), z = contactMaxDist (0.45), w = frameIndex
    float4 contactParams; // x = contactMaxZ (0/32/56/72 m), y = fadeStart, z = invFadeSpan, w = 0
};

static const float kPi = 3.14159265359;
static const float kHalfPi = 1.57079632679;

// Abramowitz & Stegun 4.4.45 minimax acos (max error < 7e-5 rad, pure FMA + sqrt, avoids SFU acos stalls).
float fastAcos(float x)
{
    float ax = saturate(abs(x));
    float res = -0.0187293;
    res = res * ax + 0.0742610;
    res = res * ax - 0.2121144;
    res = res * ax + 1.5707288;
    res *= sqrt(saturate(1.0 - ax));
    return (x < 0.0) ? (kPi - res) : res;
}

float3 reconstructViewPos(float2 uv, float linearZ)
{
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float vx = (ndc.x * invProj.x + invProj.z) * linearZ;
    float vy = (ndc.y * invProj.y + invProj.w) * linearZ;
    return float3(vx, vy, -linearZ);
}

bool projectViewPos(float3 qView, out float2 outUv, out float outLinearZ)
{
    outLinearZ = -qView.z;
    if (outLinearZ <= 0.05)
    {
        outUv = float2(-1.0, -1.0);
        return false;
    }
    float invZ = rcp(outLinearZ);
    float ndcX = (projParams.x * qView.x + projParams.z * qView.z) * invZ;
    float ndcY = (projParams.y * qView.y + projParams.w * qView.z) * invZ;
    outUv = float2(ndcX * 0.5 + 0.5, 0.5 - ndcY * 0.5);
    return (outUv.x >= 0.0 && outUv.x <= 1.0 && outUv.y >= 0.0 && outUv.y <= 1.0);
}

float gtaoHalfArc(float h, float n)
{
    return 0.25 * (-cos(2.0 * h - n) + cos(n) + 2.0 * h * sin(n));
}

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID)
{
    uint2 px = dtid.xy;
    if (px.x >= outSize.x || px.y >= outSize.y)
        return;

    float2 uv = (float2(px) + 0.5) * invOutSize;
    float4 nd = g_ndTex.SampleLevel(g_ndSmp, uv, 0);
    float normLen = length(nd.xyz);
    float linearZ = nd.w;

    // Skip sky and invalid background pixels completely.
    if (linearZ >= 99999.0 || linearZ <= 0.001 || normLen < 0.35)
    {
        g_outAo[px] = float4(1.0, 1.0, linearZ, 0.0);
        g_outBounce[px] = float4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float3 N = nd.xyz / max(normLen, 1e-5);
    bool isGrass = (normLen < 0.55);

    float3 P = reconstructViewPos(uv, linearZ);
    float3 V = normalize(-P);

    uint frame = uint(aoParams.w + 0.5);
    uint2 noisePx = (px + uint2(frame * 27u, frame * 43u)) & 63u;
    float2 noiseUv = (float2(noisePx) + 0.5) * (1.0 / 64.0);
    float2 noise = g_noiseTex.SampleLevel(g_noiseSmp, noiseUv, 0).rg;

    float worldRadius = aoParams.x;
    float maxScreenPx = aoParams.y;
    float screenRadius = clamp(0.5 * worldRadius * abs(projParams.y) * float(fullSize.y) / max(linearZ, 0.1),
                               3.0, maxScreenPx);

    int sliceCount = (sunViewDir.w > 2.5) ? 3 : 2;
    float visSum = 0.0;
    float2 bestBounceUv = uv;
    float bestBounceWeight = 0.0;

    [loop]
    for (int s = 0; s < sliceCount; ++s)
    {
        float phi = (kPi / float(sliceCount)) * (float(s) + noise.x);
        float2 omega = float2(cos(phi), sin(phi));
        // View +Y maps to UV -Y.
        float2 dirUv = float2(omega.x, -omega.y) * invFullSize;

        float3 dirV = float3(omega.x, omega.y, 0.0);
        float3 orthoDir = dirV - dot(dirV, V) * V;
        float3 axis = normalize(cross(orthoDir, V));
        float3 projN = N - axis * dot(N, axis);
        float projNLen = length(projN);
        float cosN = clamp(dot(projN, V) / max(projNLen, 1e-5), -1.0, 1.0);
        float3 tangent = cross(V, axis); // points along +omega inside the slice plane
        float nSign = (dot(projN, tangent) >= 0.0) ? 1.0 : -1.0;
        float nAngle = nSign * fastAcos(cosN);

        float maxCosPos = -1.0;
        float maxCosNeg = -1.0;

        [unroll]
        for (int step = 0; step < 4; ++step)
        {
            float t = (float(step) + 0.35 + 0.65 * noise.y) * 0.25;
            float r = max(1.5, t * t * screenRadius);

            // +omega direction
            float2 uvPos = uv + dirUv * r;
            if (uvPos.x >= 0.0 && uvPos.x <= 1.0 && uvPos.y >= 0.0 && uvPos.y <= 1.0)
            {
                float4 ndS = g_ndTex.SampleLevel(g_ndSmp, uvPos, 0);
                if (ndS.w > 0.001 && ndS.w < 99999.0)
                {
                    float3 S = reconstructViewPos(uvPos, ndS.w);
                    float3 D = S - P;
                    float dist2 = dot(D, D);
                    float invDist = rsqrt(max(dist2, 1e-6));
                    float dist = dist2 * invDist;
                    float falloff = saturate((worldRadius - dist) / (worldRadius * 0.65));
                    float cosH = dot(D, V) * invDist;
                    float h = lerp(-1.0, cosH, falloff);
                    if (h > maxCosPos)
                    {
                        maxCosPos = h;
                        float bw = falloff * saturate(dot(D * invDist, N));
                        if (bw > bestBounceWeight)
                        {
                            bestBounceWeight = bw;
                            bestBounceUv = uvPos;
                        }
                    }
                }
            }

            // -omega direction
            float2 uvNeg = uv - dirUv * r;
            if (uvNeg.x >= 0.0 && uvNeg.x <= 1.0 && uvNeg.y >= 0.0 && uvNeg.y <= 1.0)
            {
                float4 ndS = g_ndTex.SampleLevel(g_ndSmp, uvNeg, 0);
                if (ndS.w > 0.001 && ndS.w < 99999.0)
                {
                    float3 S = reconstructViewPos(uvNeg, ndS.w);
                    float3 D = S - P;
                    float dist2 = dot(D, D);
                    float invDist = rsqrt(max(dist2, 1e-6));
                    float dist = dist2 * invDist;
                    float falloff = saturate((worldRadius - dist) / (worldRadius * 0.65));
                    float cosH = dot(D, V) * invDist;
                    float h = lerp(-1.0, cosH, falloff);
                    if (h > maxCosNeg)
                    {
                        maxCosNeg = h;
                        float bw = falloff * saturate(dot(D * invDist, N));
                        if (bw > bestBounceWeight)
                        {
                            bestBounceWeight = bw;
                            bestBounceUv = uvNeg;
                        }
                    }
                }
            }
        }

        float hMaxPos = clamp(kHalfPi + nAngle, 0.0, kPi);
        float hMaxNeg = clamp(kHalfPi - nAngle, 0.0, kPi);
        float hPos = min(fastAcos(clamp(maxCosPos, -1.0, 1.0)), hMaxPos);
        float hNeg = min(fastAcos(clamp(maxCosNeg, -1.0, 1.0)), hMaxNeg);

        float occSlice = gtaoHalfArc(hPos, nAngle) + gtaoHalfArc(hNeg, -nAngle);
        float maxSlice = gtaoHalfArc(hMaxPos, nAngle) + gtaoHalfArc(hMaxNeg, -nAngle);
        // Normalize by exact unoccluded slice arc to eliminate grazing-angle 2-slice variance.
        visSum += saturate(occSlice / max(maxSlice, 1e-4));
    }

    float ao = saturate(visSum / float(sliceCount));
    if (isGrass)
        ao = lerp(1.0, ao, 0.35);

    // 1-tap colored diffuse bounce from strongest local occluder (decoded from gamma-2.2 scene_tex).
    float3 bounceLin = float3(0.0, 0.0, 0.0);
    if (bestBounceWeight > 0.02)
    {
        float3 occGamma = g_sceneTex.SampleLevel(g_sceneSmp, bestBounceUv, 0).rgb;
        float3 occLin = pow(max(occGamma, 0.0), 2.2);
        bounceLin = min(occLin, 1.6) * saturate(bestBounceWeight);
    }

    // 5-step short-range screen-space sun contact shadows (0.05..0.45 m along sunViewDir).
    float contact = 1.0;
    float3 L = sunViewDir.xyz;
    float NdotL = dot(N, L);
    if (contactParams.x > 0.1 && NdotL > 0.03 && linearZ < contactParams.x)
    {
        float maxDist = aoParams.z;
        float bias = 0.012 + 0.004 * linearZ;
        float thickness = 0.28 + 0.025 * linearZ;
        float maxOcc = 0.0;

        [unroll]
        for (int k = 0; k < 5; ++k)
        {
            float fracStep = (float(k) + 0.25 + 0.75 * noise.y) * 0.2;
            float dist = lerp(0.05, maxDist, fracStep);
            float3 Q = P + L * dist;
            float2 suv;
            float qz;
            if (!projectViewPos(Q, suv, qz))
                break;
            float sz = g_ndTex.SampleLevel(g_ndSmp, suv, 0).w;
            if (sz > 0.001 && sz < 99999.0)
            {
                float dz = qz - sz;
                if (dz > bias && dz < thickness)
                {
                    float enterW = saturate((dz - bias) / 0.03);
                    float exitW = 1.0 - saturate((dz - thickness * 0.65) / (thickness * 0.35));
                    float stepFade = 1.0 - float(k) * 0.14;
                    maxOcc = max(maxOcc, enterW * exitW * stepFade);
                }
            }
        }
        float distFade = 1.0 - saturate((linearZ - contactParams.y) * contactParams.z);
        contact = 1.0 - maxOcc * distFade;
    }

    g_outAo[px] = float4(ao, contact, linearZ, isGrass ? 0.5 : 1.0);
    g_outBounce[px] = float4(bounceLin, 1.0);
}
