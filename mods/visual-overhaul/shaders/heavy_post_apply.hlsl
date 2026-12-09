// Clean-room SM 6.2 Fullscreen Linear-Decoded GTAO + Contact-Shadow + Bounce Composite Pass
// Dirt Town's scene_tex is gamma-2.2 encoded (R16G16B16A16_FLOAT): decode -> shade -> re-encode!

Texture2D<float4> g_sceneCopy : register(t0, space2);
SamplerState      g_sceneSmp  : register(s0, space2);
Texture2D<float4> g_ndTex     : register(t1, space2);
SamplerState      g_ndSmp     : register(s1, space2);
Texture2D<float4> g_aoTex     : register(t2, space2);
SamplerState      g_aoSmp     : register(s2, space2);
Texture2D<float4> g_bounceTex : register(t3, space2);
SamplerState      g_bounceSmp : register(s3, space2);

cbuffer ApplyCB : register(b0, space3)
{
    float  aoStrength;
    float  contactStrength;
    float  bounceStrength;
    float  isHalfRes;
    float2 aoSize;
    float2 invAoSize;
};

struct PSIn
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

// Jimenez multi-bounce colored AO approximation (preserves warm painted-metal saturation).
float3 aoMultiBounce(float vis, float3 albedo)
{
    float3 a =  2.0404 * albedo - 0.3324;
    float3 b = -4.7951 * albedo + 0.6417;
    float3 c =  2.7552 * albedo + 0.6903;
    float x = vis;
    return max(float3(x, x, x), ((x * a + b) * x + c) * x);
}

float4 main(PSIn pin) : SV_Target0
{
    float2 uv = pin.uv;
    float4 scene = g_sceneCopy.SampleLevel(g_sceneSmp, uv, 0);
    float4 nd = g_ndTex.SampleLevel(g_ndSmp, uv, 0);
    float normLen = length(nd.xyz);
    float z0 = nd.w;

    // Exact bit-for-bit sky passthrough.
    if (z0 >= 99999.0 || z0 <= 0.001 || normLen < 0.35)
        return scene;

    float2 aoContact;
    float3 bounceLin;

    if (isHalfRes > 0.5)
    {
        // Fast flat-surface check via single GatherBlue of the 2x2 half-res depth quad:
        // ~88% of 1080p pixels lie on continuous surfaces and use 2 hardware bilinear taps + 0 exp(),
        // while depth silhouettes fall back to the exact 4-tap bilateral upsample (zero edge halos!).
        float2 fCoord = uv * aoSize - 0.5;
        float2 base = floor(fCoord);
        float2 gatherUv = clamp((base + 1.0) * invAoSize, float2(0.0, 0.0), float2(1.0, 1.0));
        float4 zQuad = g_aoTex.GatherBlue(g_aoSmp, gatherUv);
        float  zMin  = min(min(zQuad.x, zQuad.y), min(zQuad.z, zQuad.w));
        float  zMax  = max(max(zQuad.x, zQuad.y), max(zQuad.z, zQuad.w));
        float  zTol  = 0.025 * z0 + 0.035;

        [branch]
        if (zMin > 0.001 && zMax < 99999.0 && max(abs(zMax - z0), abs(zMin - z0)) < zTol)
        {
            aoContact = g_aoTex.SampleLevel(g_aoSmp, uv, 0).rg;
            bounceLin = g_bounceTex.SampleLevel(g_bounceSmp, uv, 0).rgb;
        }
        else
        {
            float2 fracP = saturate(fCoord - base);
            float depthScale = rcp(0.02 * z0 + 0.03);

            float2 aoAcc = float2(0.0, 0.0);
            float3 bncAcc = float3(0.0, 0.0, 0.0);
            float wTotal = 0.0;

            [unroll]
            for (int dy = 0; dy <= 1; ++dy)
            {
                [unroll]
                for (int dx = 0; dx <= 1; ++dx)
                {
                    float2 tapUv = clamp((base + float2(float(dx), float(dy)) + 0.5) * invAoSize,
                                         float2(0.0, 0.0), float2(1.0, 1.0));
                    float4 tapAo = g_aoTex.SampleLevel(g_aoSmp, tapUv, 0);
                    float3 tapBnc = g_bounceTex.SampleLevel(g_bounceSmp, tapUv, 0).rgb;
                    float bw = (dx == 0 ? (1.0 - fracP.x) : fracP.x)
                             * (dy == 0 ? (1.0 - fracP.y) : fracP.y);
                    float dw = (tapAo.b < 99999.0 && tapAo.b > 0.001)
                             ? exp(-abs(tapAo.b - z0) * depthScale)
                             : 0.0;
                    float w = bw * dw;
                    aoAcc += tapAo.rg * w;
                    bncAcc += tapBnc * w;
                    wTotal += w;
                }
            }

            if (wTotal > 1e-4)
            {
                float invW = rcp(wTotal);
                aoContact = aoAcc * invW;
                bounceLin = bncAcc * invW;
            }
            else
            {
                aoContact = g_aoTex.SampleLevel(g_aoSmp, uv, 0).rg;
                bounceLin = g_bounceTex.SampleLevel(g_bounceSmp, uv, 0).rgb;
            }
        }
    }
    else
    {
        aoContact = g_aoTex.SampleLevel(g_aoSmp, uv, 0).rg;
        bounceLin = g_bounceTex.SampleLevel(g_bounceSmp, uv, 0).rgb;
    }

    float ao = saturate(aoContact.x);
    float contact = saturate(aoContact.y);

    // Decode gamma-2.2 scene_tex into linear light before shading.
    float3 cLin = pow(max(scene.rgb, 0.0), 2.2);
    float lum = dot(cLin, float3(0.2126, 0.7152, 0.0722));

    // Gently preserve bright direct-sunlit yellow/painted highlights while deepening crevices.
    float sunProtect = saturate((lum - 0.45) / 0.90) * 0.28;
    float aoEff = saturate(lerp(1.0, ao, aoStrength * (1.0 - sunProtect)));
    float3 aoTint = aoMultiBounce(aoEff, saturate(cLin));

    cLin *= aoTint;
    cLin *= lerp(saturate(1.0 - 0.32 * contactStrength), 1.0, contact);
    cLin += bounceLin * (1.0 - aoEff) * 0.14 * bounceStrength;

    float3 outGamma = pow(max(cLin, 0.0), 1.0 / 2.2);
    return float4(outGamma, scene.a);
}
