// Quartz QH-400 Utility Helicopter — Dirt Town-Calibrated D3D12 HLSL SM 6.2 Shaders
// Drives the CAD/PBR Quartz QH-400 airframe with Dirt Town's native 3-band vehicle lighting
// (View::band_0, warm_0, mach_0, ambSky_0, ambGround_0, atmospheric sky-fog) and dual-MRT
// SV_Target1 normal_depth encoding for native Sobel ink outlines & hover highlights.

cbuffer PartVS : register(b0, space1)
{
    float4 mvp[4];      // Column-major camera-relative MVP
    float4 model[4];    // Column-major camera-relative Model (col 3 = part origin - camWorld)
    float4 viewRot[4];  // Dirt Town View::view (camera-relative view rotation + translation)
};

cbuffer LightPS : register(b0, space3)
{
    float4 sunDirInt;    // View::light_0     (xyz = sun dir, w = shadow weight)
    float4 bandParam;    // View::band_0      (x = shadeCut, y = litCut, z = rimAmt, w = rimWidth)
    float4 sunColor;     // View::sun_0       (rgb = sun HDR color, w = night factor)
    float4 ambSky;       // View::ambSky_0    (rgb = sky ambient, w = ambient strength)
    float4 ambGround;    // View::ambGround_0 (rgb = ground ambient, w = ground_0.x fog density)
    float4 skyHorizon;   // View::skyLow_0    (rgb = sky horizon, w = fxMode: 0=glass, 1=rotorBlur, 2=lightFx, 3=shadow)
    float4 skyZenith;    // View::skyHigh_0   (rgb = sky zenith, w = rotorPhase)
    float4 machParam;    // View::mach_0      (x = specStrength, y = specPow, z = emissiveScale, w = alphaScale)
    float4 warmTint;     // View::warm_0      (rgb = warm sun-side tint, w = outlineNormalScale)
    float4 airTint;      // View::air_0       (rgb = atmosphere tint, w = cabFillBoost)
    float4 domeLightPos; // xyz = cabin dome pos (cam-relative), w = domeEnergy
    float4 gaugeParam;   // x = pitch_rad, y = bank_rad, z = slip, w = gaugeMode (0=mesh, 1=Attitude, 2=TurnCoord)
    float4 paintPrimary; // rgb = primary zone sRGB override, w = active weight [0..1]
    float4 paintAccent;  // rgb = accent/secondary zone sRGB override, w = active weight [0..1]
    float4 paintDetail;  // rgb = detail/skids-mast zone sRGB override, w = active weight [0..1]
    float4 paintMode;    // x = mode (0..4), y = modVisualBoost [0..1], z = avionicsPower [0..1], w = reserved
};

#ifdef QH400_ENABLE_CSM_SHADOW
Texture2D<float> g_shadowAtlas : register(t0, space2);
SamplerState     g_shadowSamp  : register(s0, space2);

cbuffer ShadowPS : register(b1, space3)
{
    float4 lightViewProj[4];    // View_0 +0x080 (col-major, camera-relative world_pos - cam_pos)
    float4 cabLightViewProj[4]; // View_0 +0x5F0 (col-major)
    float4 farLightViewProj[4]; // View_0 +0x650 (col-major)
    float4 shadowParams;        // x=main_const_bias, y=main_slope_bias, z=texel_step (+0x11C), w=shadow_strength (+0x12C)
    float4 cabShadow;           // View_0 +0x630 (x=main_u_scale, y=cab_enabled, z=cab_const_bias, w=cab_slope_bias)
    float4 cabShadowB;          // View_0 +0x640 (x=cab_z_center, y=cab_z_half_range, z=cab_main_extra_bias, w=reserved)
    float4 farShadow;           // View_0 +0x690 (x=far_enabled, y=far_const_bias, z=far_slope_bias, w=far_u_scale)
};
#endif

struct VSInput
{
    float3 pos    : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 rgba   : TEXCOORD2;
    float4 pbr    : TEXCOORD3; // x=ao, y=roughness, z=metallic, w=((em_8x << 1) | isCabBit)
};

struct VSOutput
{
    float4 clipPos   : SV_Position;
    float3 relPos    : TEXCOORD0;
    float3 worldNrm  : TEXCOORD1;
    float3 viewNrm   : TEXCOORD2;
    float  linDepth  : TEXCOORD3;
    float4 rgba      : TEXCOORD4;
    float4 pbr       : TEXCOORD5;
    float3 localPos  : TEXCOORD6;
    float3 localNrm  : TEXCOORD7;
};

static const float kPi = 3.14159265;

float3 srgbToLinear(float3 c)
{
    return pow(max(c, 0.0), 2.2);
}

// Fast smooth 2D hash & triplanar procedural surface micro-detail (pure ALU, zero UV seams, zero swim)
float qhHash2(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float qhNoise2(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = qhHash2(i + float2(0.0, 0.0));
    float b = qhHash2(i + float2(1.0, 0.0));
    float c = qhHash2(i + float2(0.0, 1.0));
    float d = qhHash2(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float qhFbm2(float2 p)
{
    float v = qhNoise2(p) * 0.62;
    v += qhNoise2(p * 2.13 + float2(17.3, 9.1)) * 0.26;
    v += qhNoise2(p * 4.41 + float2(5.7, 23.4)) * 0.12;
    return v;
}

float qhTriplanarField(float3 lp, float3 triW, float2 scale, float2 aniso)
{
    float nx = qhFbm2(float2(lp.z * aniso.x, lp.y * aniso.y) * scale + float2(0.43, 0.19));
    float ny = qhFbm2(float2(lp.x * aniso.x, lp.z * aniso.y) * scale + float2(1.13, 0.67));
    float nz = qhFbm2(float2(lp.x * aniso.x, lp.y * aniso.y) * scale + float2(0.17, 0.31));
    return nx * triW.x + ny * triW.y + nz * triW.z;
}

float qhD_GGX(float NoH, float rough)
{
    float a  = max(rough * rough, 0.008);
    float a2 = a * a;
    float d  = (NoH * a2 - NoH) * NoH + 1.0;
    return a2 / (kPi * d * d + 1e-6);
}

float qhV_SmithGGX(float NoV, float NoL, float rough)
{
    float a  = max(rough * rough, 0.008);
    float a2 = a * a;
    float gv = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);
    float gl = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-5);
}

float3 qhF_Schlick(float VoH, float3 F0)
{
    float f = pow(saturate(1.0 - VoH), 5.0);
    return F0 + (1.0 - F0) * f;
}

float3 qhF_SchlickRough(float NoV, float3 F0, float rough)
{
    float f = pow(saturate(1.0 - NoV), 5.0);
    float3 maxF = max(float3(1.0 - rough, 1.0 - rough, 1.0 - rough), F0);
    return F0 + (maxF - F0) * f;
}

float3 qhAOMultiBounce(float ao, float3 albedo)
{
    float3 a =  2.0404 * albedo - 0.3324;
    float3 b = -4.7951 * albedo + 0.6417;
    float3 c =  2.7552 * albedo + 0.6903;
    return max(float3(ao, ao, ao), ((ao * a + b) * ao + c) * ao);
}

float3 qhEvalSkyEnv(float3 R, float rough, float3 sHigh, float3 sLow, float3 ambGnd, float3 L, float3 sunCol)
{
    float  blur    = saturate(rough * 1.15);
    float3 sky     = lerp(sLow, sHigh, pow(saturate(R.y), lerp(0.55, 1.10, blur)));
    float3 gnd     = lerp(ambGnd * 0.72, sLow * 0.55, 0.32);
    float  horz    = exp(-abs(R.y) * lerp(9.0, 2.5, blur));
    float3 env     = lerp(gnd, sky, smoothstep(-0.18 - blur * 0.25, 0.20 + blur * 0.30, R.y));
    env += sLow * (horz * 0.22 * (1.0 - blur * 0.55));
    float  sunSpot = pow(saturate(dot(R, L)), lerp(64.0, 6.0, blur)) * lerp(0.55, 0.08, blur);
    env += sunCol * sunSpot;
    return max(env, 0.0);
}

#ifdef QH400_ENABLE_CSM_SHADOW
// Column-major matrix-vector multiply matching vs_main (mvp[0]*x + mvp[1]*y + mvp[2]*z + mvp[3]).
float4 qhMulColMat4(float4 m[4], float3 p)
{
    float4 r = m[0] * p.x;
    r = mad(m[1], p.y, r);
    r = mad(m[2], p.z, r);
    return r + m[3];
}

// 2x2 bilinear PCF over Dirt Town's non-reversed-Z [0, 1] shadow atlas (lit when sampled_depth > zRef).
float qhSampleCascadePcf2x2(float2 uv, float zRef, float stepUv, float uOffset, float uScale, float vOffset, float vScale)
{
    float2 tc = uv / stepUv - 0.5;
    float2 f = frac(tc);
    float2 base = floor(tc) + 0.5;
    float halfStep = stepUv * 0.5;
    float vis = 0.0;
    [unroll]
    for (int y = 0; y < 2; ++y)
    {
        float wy = (y == 0) ? (1.0 - f.y) : f.y;
        [unroll]
        for (int x = 0; x < 2; ++x)
        {
            float wx = (x == 0) ? (1.0 - f.x) : f.x;
            float2 suv = clamp((base + float2((float)x, (float)y)) * stepUv, halfStep, 1.0 - halfStep);
            float2 auv = float2(uOffset + suv.x * uScale, vOffset + suv.y * vScale);
            float d = g_shadowAtlas.SampleLevel(g_shadowSamp, auv, 0.0);
            vis += (d > zRef) ? (wx * wy) : 0.0;
        }
    }
    return vis;
}

float qhEvalFarCascade(float3 relPos, float slope, float texel, float mainUScale)
{
    if (farShadow.x <= 0.5 || farShadow.w <= 0.01) return 1.0;
    float4 fc = qhMulColMat4(farLightViewProj, relPos);
    if (abs(fc.w) <= 1e-6) return 1.0;
    float3 ndc = fc.xyz / fc.w;
    float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    if (ndc.z < 0.0 || ndc.z > 1.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return 1.0;
    float farStep = max(texel * mainUScale / farShadow.w, 1.0 / 4096.0);
    float zRef = ndc.z - farShadow.y - farShadow.z * slope;
    float vis = qhSampleCascadePcf2x2(uv, zRef, farStep, 1.0 - farShadow.w, farShadow.w, 0.5, 0.5);
    float edge = smoothstep(0.90, 1.0, max(abs(ndc.x), abs(ndc.y)));
    return lerp(vis, 1.0, edge);
}

float qhEvalMainCascade(float3 relPos, float slope, float texel, float mainUScale, bool cabActive, out float outEdge, out bool outValid)
{
    outEdge = 1.0;
    outValid = false;
    float4 mc = qhMulColMat4(lightViewProj, relPos);
    if (abs(mc.w) <= 1e-6) return 1.0;
    float3 ndc = mc.xyz / mc.w;
    float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    if (ndc.z < 0.0 || ndc.z > 1.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return 1.0;
    outValid = true;
    outEdge = max(abs(ndc.x), abs(ndc.y));
    float extraBias = cabActive ? cabShadowB.z : 0.0;
    float zRef = ndc.z - shadowParams.x - extraBias - shadowParams.y * slope;
    return qhSampleCascadePcf2x2(uv, zRef, texel, 0.0, mainUScale, 0.0, 1.0);
}

// Evaluate Dirt Town 3-cascade CSM (Cab -> Main -> Far) returning direct-sun visibility [1-strength .. 1].
float qhEvalCsmShadow(float3 relPos, float NoL_geo)
{
    float shadowStrength = saturate(shadowParams.w);
    if (shadowStrength <= 0.001 || shadowParams.z <= 1e-7) return 1.0;

    float slope = clamp(sqrt(saturate(1.0 - NoL_geo * NoL_geo)) / max(NoL_geo, 0.15), 0.0, 8.0);
    float texel = max(shadowParams.z, 1.0 / 4096.0);
    float mainUScale = (cabShadow.x > 0.01) ? cabShadow.x : 0.5;
    bool cabActive = (cabShadow.y > 0.5);

    // 1) Cab high-resolution cascade (atlas U in [mainUScale, 2 * mainUScale], V in [0, 1])
    if (cabActive)
    {
        float4 cc = qhMulColMat4(cabLightViewProj, relPos);
        if (abs(cc.w) > 1e-6)
        {
            float3 ndc = cc.xyz / cc.w;
            float dz = abs(ndc.z - cabShadowB.x) / max(cabShadowB.y, 1e-4);
            float cabEdge = max(max(abs(ndc.x), abs(ndc.y)), dz);
            if (cabEdge < 1.0 && ndc.z >= 0.0 && ndc.z <= 1.0)
            {
                float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
                float zRef = ndc.z - cabShadow.z - cabShadow.w * slope;
                float vis = qhSampleCascadePcf2x2(uv, zRef, texel, mainUScale, mainUScale, 0.0, 1.0);
                if (cabEdge > 0.85)
                {
                    float mainEdge = 1.0;
                    bool mainValid = false;
                    float mainVis = qhEvalMainCascade(relPos, slope, texel, mainUScale, true, mainEdge, mainValid);
                    if (!mainValid) mainVis = qhEvalFarCascade(relPos, slope, texel, mainUScale);
                    vis = lerp(vis, mainVis, smoothstep(0.85, 1.0, cabEdge));
                }
                return lerp(1.0, vis, shadowStrength);
            }
        }
    }

    // 2) Main cascade (atlas U in [0, mainUScale], V in [0, 1]) with smooth border blend to Far
    float mainEdge = 1.0;
    bool mainValid = false;
    float mainVis = qhEvalMainCascade(relPos, slope, texel, mainUScale, cabActive, mainEdge, mainValid);
    if (mainValid)
    {
        float vis = mainVis;
        if (mainEdge > 0.90)
        {
            float farVis = qhEvalFarCascade(relPos, slope, texel, mainUScale);
            vis = lerp(mainVis, farVis, smoothstep(0.90, 1.0, mainEdge));
        }
        return lerp(1.0, vis, shadowStrength);
    }

    // 3) Far cascade (atlas U in [1 - farUScale, 1], V in [0.5, 1.0])
    float farVis = qhEvalFarCascade(relPos, slope, texel, mainUScale);
    return lerp(1.0, farVis, shadowStrength);
}
#endif

// Live Vehicle Framework multi-zone paint remapping (zero-op when all active weights == 0).
float3 applyAirframePaint(float3 srgbCol, float3 localPos, float rough, float metal, float isCab, float emissiveRaw)
{
    if (paintPrimary.w + paintAccent.w + paintDetail.w <= 0.001) return srgbCol;
    if (isCab > 0.5 || emissiveRaw > 0.01) return srgbCol;

    float mode = paintMode.x;

    // Mode 4: Whole structural sub-part (belly cargo hook = area 4, skid tie-down eyes = area 2)
    if (mode > 3.5)
    {
        float luma = dot(srgbCol, float3(0.299, 0.587, 0.114));
        float shadeScale = clamp(luma / 0.24, 0.65, 1.25);
        float3 repainted = saturate(paintPrimary.rgb * shadeScale);
        return lerp(srgbCol, repainted, saturate(paintPrimary.w));
    }

    // Stock CAD exterior livery colors in qh400_mesh.qh4m (strictly glossy non-metal):
    //   Primary red-orange: (200,  52,  22) -> (0.7843, 0.2039, 0.0863)
    //   Accent gold stripe: (220, 152,  34) -> (0.8627, 0.5961, 0.1333)
    //   Accent cream stripe:(236, 226, 206) -> (0.9255, 0.8863, 0.8078)
    float isGlossPaint = (1.0 - smoothstep(0.40, 0.48, rough)) * (1.0 - smoothstep(0.22, 0.34, metal));
    float mRed   = smoothstep(0.24, 0.12, length(srgbCol - float3(0.7843, 0.2039, 0.0863))) * isGlossPaint;
    float mGold  = smoothstep(0.24, 0.12, length(srgbCol - float3(0.8627, 0.5961, 0.1333))) * isGlossPaint;
    float mCream = smoothstep(0.24, 0.12, length(srgbCol - float3(0.9255, 0.8863, 0.8078))) * isGlossPaint;

    float3 outCol = srgbCol;

    // Mode 3: Tail rotor (outer red-orange blade tips -> area 3 rotor_tips)
    if (mode > 2.5)
    {
        outCol = lerp(outCol, paintPrimary.rgb, mRed * saturate(paintPrimary.w));
        return outCol;
    }

    // Mode 2: Main rotor (red-orange hub cap -> area 0 fuselage; amber-gold blade tips -> area 3 rotor_tips)
    if (mode > 1.5)
    {
        outCol = lerp(outCol, paintPrimary.rgb, mRed * saturate(paintPrimary.w));
        outCol = lerp(outCol, paintAccent.rgb,  mGold * saturate(paintAccent.w));
        return outCol;
    }

    // Mode 0 (Fuselage body) & Mode 1 (Left/Right doors):
    //   paintPrimary (area 0) -> primary hull & doors
    //   paintAccent  (area 1) -> cream chevron stripe + harmonized lower gold pinstripe
    outCol = lerp(outCol, paintPrimary.rgb, mRed * saturate(paintPrimary.w));
    float3 goldHarm = saturate(paintAccent.rgb * 0.86 + 0.02);
    outCol = lerp(outCol, paintAccent.rgb, mCream * saturate(paintAccent.w));
    outCol = lerp(outCol, goldHarm,        mGold  * saturate(paintAccent.w));

    // Mode 0 only: paintDetail (area 2 skids_mast) -> landing skids/cross-tubes + upper rotor mast pylon
    if (mode < 0.5 && paintDetail.w > 0.001)
    {
        float inSkids = (1.0 - smoothstep(0.64, 0.72, localPos.y))
                      * (1.0 - smoothstep(1.75, 1.95, abs(localPos.z)));
        float inMast  = smoothstep(2.48, 2.58, localPos.y)
                      * (1.0 - smoothstep(0.40, 0.50, abs(localPos.x)))
                      * (1.0 - smoothstep(0.50, 0.62, abs(localPos.z)));
        float luma = dot(srgbCol, float3(0.299, 0.587, 0.114));
        float isStructMetal = (1.0 - smoothstep(0.58, 0.70, rough))
                            * (1.0 - smoothstep(0.45, 0.56, luma))
                            * (1.0 - saturate(mRed + mGold + mCream));
        float mSkidMast = saturate(max(inSkids, inMast)) * isStructMetal;
        float shadeScale = clamp(luma / 0.28, 0.72, 1.20);
        outCol = lerp(outCol, saturate(paintDetail.rgb * shadeScale), mSkidMast * saturate(paintDetail.w));
    }

    return outCol;
}

VSOutput vs_main(VSInput inp)
{
    VSOutput o;
    float4 clip = mvp[0] * inp.pos.x;
    clip = mad(mvp[1], inp.pos.y, clip);
    clip = mad(mvp[2], inp.pos.z, clip);
    o.clipPos = clip + mvp[3];

    float3 rel = model[0].xyz * inp.pos.x + model[1].xyz * inp.pos.y + model[2].xyz * inp.pos.z + model[3].xyz;
    float3 wn = normalize(model[0].xyz * inp.normal.x + model[1].xyz * inp.normal.y + model[2].xyz * inp.normal.z);
    float3 vn = normalize(viewRot[0].xyz * wn.x + viewRot[1].xyz * wn.y + viewRot[2].xyz * wn.z);
    float vz = viewRot[0].z * rel.x + viewRot[1].z * rel.y + viewRot[2].z * rel.z;

    o.relPos = rel;
    o.worldNrm = wn;
    o.viewNrm = vn;
    o.linDepth = max(-vz, 0.05);
    o.rgba = inp.rgba;
    o.pbr = inp.pbr;
    o.localPos = inp.pos;
    o.localNrm = normalize(inp.normal);
    return o;
}

struct OpaqueOut
{
    float4 scene       : SV_Target0;
    float4 normalDepth : SV_Target1;
};

float4 attitudeFace(float2 p, float pitch_rad, float bank_rad)
{
    float radius = length(p);
    float aa = max(fwidth(radius), 0.002);
    float rim = 1.0 - smoothstep(0.985 - aa, 0.985 + aa, radius);
    float c = cos(bank_rad);
    float s = sin(bank_rad);
    float2 level = float2(c * p.x + s * p.y, -s * p.x + c * p.y);
    float altitude = level.y + clamp(pitch_rad / 0.70, -0.92, 0.92);

    float3 sky = lerp(float3(0.18, 0.45, 0.62), float3(0.08, 0.25, 0.40), saturate(altitude * 0.95));
    float3 ground = lerp(float3(0.42, 0.27, 0.16), float3(0.24, 0.14, 0.08), saturate(-altitude * 1.15));
    float3 base = lerp(ground, sky, smoothstep(-aa, aa, altitude));

    float horizon = 1.0 - smoothstep(0.015, 0.015 + aa, abs(altitude));
    float m1 = abs(altitude + 0.14 - 0.28 * floor((altitude + 0.14) / 0.28) - 0.14);
    float m2 = abs(altitude + 0.07 - 0.14 * floor((altitude + 0.07) / 0.14) - 0.07);
    float major_rung = (1.0 - smoothstep(0.009, 0.009 + aa, m1))
        * (1.0 - smoothstep(0.22, 0.22 + aa, abs(level.x))) * step(0.08, abs(altitude));
    float minor_rung = (1.0 - smoothstep(0.007, 0.007 + aa, m2))
        * (1.0 - smoothstep(0.11, 0.11 + aa, abs(level.x))) * step(0.04, abs(altitude));
    base = lerp(base, float3(0.90, 0.90, 0.84), max(horizon, max(major_rung * 0.88, minor_rung * 0.65)));

    float well_shadow = smoothstep(0.56, 0.79, radius) * 0.34;
    base *= (1.0 - well_shadow);
    base = lerp(base, float3(0.065, 0.075, 0.085), smoothstep(0.77 - aa, 0.77 + aa, radius));
    float inner_ring = 1.0 - smoothstep(0.009, 0.009 + aa, abs(radius - 0.775));
    base = lerp(base, float3(0.22, 0.25, 0.28), inner_ring);

    float heading = atan2(p.x, p.y);
    float hmod = abs(heading + 0.13090 - 0.26180 * floor((heading + 0.13090) / 0.26180) - 0.13090);
    float ticks = (1.0 - smoothstep(0.016, 0.016 + aa, hmod))
        * step(0.79, radius) * step(radius, 0.93) * step(abs(heading), 1.07);
    float top_zero = step(0.79, p.y) * step(p.y, 0.93) * step(abs(p.x), (p.y - 0.78) * 0.70);
    base = lerp(base, float3(0.90, 0.90, 0.84), max(ticks, top_zero));

    float pointer = step(0.65, level.y) * step(level.y, 0.77) * step(abs(level.x), (0.77 - level.y) * 0.68);
    float bars = step(0.13, abs(p.x)) * step(abs(p.x), 0.52) * (1.0 - smoothstep(0.020, 0.020 + aa, abs(p.y)));
    float wings = step(abs(p.y + 0.044), 0.052) * (1.0 - smoothstep(0.018, 0.018 + aa, abs(abs(p.x) - 0.14)));
    float center_pip = 1.0 - smoothstep(0.032 - aa, 0.032 + aa, radius);
    float center_dot = 1.0 - smoothstep(0.014 - aa, 0.014 + aa, radius);
    base = lerp(base, float3(0.98, 0.68, 0.20), max(max(bars, wings), max(pointer, center_pip)));
    base = lerp(base, float3(0.06, 0.07, 0.08), center_dot);
    return float4(base, rim);
}

float4 turnCoordFace(float2 p, float bank_rad, float slip)
{
    float radius = length(p);
    float aa = max(fwidth(radius), 0.002);
    float mask = 1.0 - smoothstep(0.985 - aa, 0.985 + aa, radius);

    float3 col = lerp(float3(0.075, 0.088, 0.104), float3(0.052, 0.062, 0.074), smoothstep(0.55, 0.90, radius));
    float outer_rim = smoothstep(0.91 - aa, 0.91 + aa, radius);
    col = lerp(col, float3(0.125, 0.145, 0.168), outer_rim);
    float rim_line = 1.0 - smoothstep(0.010, 0.010 + aa, abs(radius - 0.88));
    col = lerp(col, float3(0.18, 0.21, 0.24), rim_line);

    float level_idx = step(0.60, abs(p.x)) * step(abs(p.x), 0.82) * (1.0 - smoothstep(0.024, 0.024 + aa, abs(p.y - 0.08)));
    float rate_idx = step(0.60, abs(p.x)) * step(abs(p.x), 0.82) * (1.0 - smoothstep(0.024, 0.024 + aa, abs(p.y + 0.16)));
    col = lerp(col, float3(0.90, 0.89, 0.83), max(level_idx, rate_idx));

    float tilt = clamp(bank_rad * 0.85, -0.58, 0.58);
    float cs = cos(tilt);
    float sn = sin(tilt);
    float2 q = p - float2(0.0, 0.08);
    float2 rp = float2(cs * q.x - sn * q.y, sn * q.x + cs * q.y);
    float wing = step(abs(rp.x), 0.56) * (1.0 - smoothstep(0.026, 0.026 + aa, abs(rp.y)));
    float fuselage = 1.0 - smoothstep(0.078 - aa, 0.078 + aa, length(rp));
    float vtail = step(abs(rp.x), 0.024) * step(0.02, rp.y) * step(rp.y, 0.21);
    float htail = step(abs(rp.x), 0.16) * step(abs(rp.y - 0.12), 0.022);
    float plane = max(max(wing, fuselage), max(vtail, htail));
    col = lerp(col, float3(0.92, 0.91, 0.86), plane);

    float tube_y = -0.44 + 0.11 * p.x * p.x;
    float in_tube = step(abs(p.x), 0.44) * (1.0 - smoothstep(0.078 - aa, 0.078 + aa, abs(p.y - tube_y)));
    float tube_edge = step(abs(p.x), 0.455) * (1.0 - smoothstep(0.094 - aa, 0.094 + aa, abs(p.y - tube_y)));
    col = lerp(col, float3(0.18, 0.21, 0.24), tube_edge);
    col = lerp(col, float3(0.72, 0.76, 0.72), in_tube);

    float ball_x = clamp(slip * 0.28, -0.32, 0.32);
    float ball_y = -0.44 + 0.11 * ball_x * ball_x;
    float ball = 1.0 - smoothstep(0.068 - aa, 0.068 + aa, length(p - float2(ball_x, ball_y)));
    float ball_spec = 1.0 - smoothstep(0.024 - aa, 0.024 + aa, length(p - float2(ball_x - 0.02, ball_y + 0.02)));
    col = lerp(col, float3(0.06, 0.07, 0.08), ball * in_tube);
    col = lerp(col, float3(0.45, 0.48, 0.50), ball_spec * in_tube);

    float cage = step(abs(abs(p.x) - 0.082), 0.014) * tube_edge;
    col = lerp(col, float3(0.06, 0.07, 0.08), cage);
    return float4(col, mask);
}

OpaqueOut ps_opaque(VSOutput inp)
{
    OpaqueOut o;

    float nightFac    = saturate(sunColor.w);
    float modBoost    = saturate(paintMode.y); // 0 = vanilla, 0.72 = materials, 0.92..1.0 = heavy-shaders/visual-overhaul
    float avionicsPwr = saturate(paintMode.z); // 0 = cold & dark, 1 = avionics bus powered

    if (gaugeParam.w > 0.5)
    {
        float2 dashUp = float2(0.979995, -0.199018);
        float2 p = float2(inp.localPos.x, inp.localPos.y * dashUp.x + inp.localPos.z * dashUp.y) / 0.0408;
        float4 g = (gaugeParam.w < 1.5)
            ? attitudeFace(p, gaugeParam.x, gaugeParam.y)
            : turnCoordFace(p, gaugeParam.y, gaugeParam.z);
        if (g.a < 0.02) discard;
        // Route analytic cockpit instruments through nightDim & avionics power so cold/dark midnight stays dark,
        // while powered night flight renders crisp warm-white backlit dials below bloom threshold.
        float3 gLin = srgbToLinear(g.rgb);
        float dayScale = lerp(0.86, 1.02, saturate(airTint.w * 0.5));
        float3 toDomeG = domeLightPos.xyz - inp.relPos;
        float domeG = domeLightPos.w / (1.0 + dot(toDomeG, toDomeG) * 0.85);
        float nightDark = 0.075 + domeG * 0.22;
        float nightBacklit = lerp(nightDark, 0.54, avionicsPwr);
        float3 backlitTint = lerp(float3(1.0, 1.0, 1.0), float3(1.0, 0.94, 0.84), nightFac * avionicsPwr);
        float3 colLin = gLin * lerp(dayScale, nightBacklit, nightFac) * backlitTint;
        o.scene = float4(max(colLin, 0.0), 1.0);
        o.normalDepth = float4(normalize(inp.viewNrm), inp.linDepth);
        return o;
    }

    float3 N_geo = normalize(inp.worldNrm);
    float3 V = normalize(-inp.relPos);
    float3 L = normalize(sunDirInt.xyz);

    uint packedW = (uint)round(saturate(inp.pbr.w) * 255.0);
    float isCab = ((packedW & 1u) != 0u) ? 1.0 : 0.0;
    float emissiveRaw = float(packedW >> 1u) / 8.0;

    float rawAo = saturate(inp.pbr.x);
    float ao = lerp(0.66, 1.0, rawAo);
    float rough = clamp(inp.pbr.y, 0.08, 0.95);
    float metal = saturate(inp.pbr.z);

    float3 paintedSrgb = applyAirframePaint(inp.rgba.rgb, inp.localPos, rough, metal, isCab, emissiveRaw);
    float3 rawLin = srgbToLinear(paintedSrgb);

    // Optional visual-mod procedural surface micro-detail (strictly zero-cost in vanilla when modBoost == 0)
    float3 N = N_geo;
    float surfRough = rough;
    float surfMetal = metal;
    float3 baseModLin = rawLin;
    float isGlossEnamel = (1.0 - smoothstep(0.42, 0.54, rough)) * (1.0 - smoothstep(0.22, 0.36, metal)) * (1.0 - isCab);
    if (modBoost > 0.01)
    {
        float detailFade = 1.0 - smoothstep(6.0, 24.0, inp.linDepth);
        float3 ln = normalize(inp.localNrm);
        float3 triW = pow(abs(ln), 4.0);
        triW /= max(triW.x + triW.y + triW.z, 1e-4);

        float isBrushed = smoothstep(0.32, 0.62, metal) * (1.0 - isCab);
        float grainFreq = lerp(42.0, 46.0, isBrushed);
        float2 aniso = lerp(float2(1.0, 1.0), float2(0.38, 3.40), isBrushed);
        float fineGrain = qhTriplanarField(inp.localPos, triW, float2(grainFreq, grainFreq), aniso);
        float macroVar  = qhTriplanarField(inp.localPos, triW, float2(2.4, 2.4), float2(1.0, 1.0));

        // Scale-consistent cotangent-plane micro-normal perturbation: smooth aviation enamel stays sleek,
        // while bare brushed metal retains restrained directional grain without wavy ripple artifacts.
        float3 w_dpx = ddx_fine(inp.relPos);
        float3 w_dpy = ddy_fine(inp.relPos);
        float  h_dx  = ddx_fine(fineGrain);
        float  h_dy  = ddy_fine(fineGrain);
        float3 dp2p  = cross(w_dpy, N_geo);
        float3 dp1p  = cross(N_geo, w_dpx);
        float3 surfG = dp2p * h_dx + dp1p * h_dy;
        float  det   = dot(w_dpx, dp2p);
        float  absD  = abs(det);
        float3 gradW = (absD > 1e-8) ? (surfG * ((det >= 0.0 ? 1.0 : -1.0) / max(absD, 1e-6))) : float3(0.0, 0.0, 0.0);
        float3 normSlope = gradW * (0.28 / max(grainFreq, 1.0));
        float  slopeLen  = length(normSlope);
        float3 softSlope = (slopeLen > 1e-5) ? (normSlope / (1.0 + slopeLen)) : float3(0.0, 0.0, 0.0);
        float  bumpGain = lerp(0.007, 0.050, isBrushed) * modBoost * detailFade * lerp(1.0, 0.45, isCab);
        N = normalize(N_geo - softSlope * bumpGain);

        float grainC = (fineGrain - 0.5) * 2.0;
        float macroC = (macroVar  - 0.5) * 2.0;
        float albAmp = lerp(0.012, 0.042, isBrushed) * modBoost * detailFade * lerp(1.0, 0.40, isCab);
        float macAmp = lerp(0.012, 0.026, isBrushed) * modBoost * detailFade * (1.0 - isCab);
        baseModLin = rawLin * (1.0 + grainC * albAmp + macroC * macAmp);
        surfRough = clamp(rough + grainC * lerp(0.010, 0.028, isBrushed) * modBoost * detailFade, 0.08, 0.94);
    }

    // Keep dark matte enamel dial faces deep charcoal while outer metals stay slate
    float darkFloor = (isCab > 0.5) ? 0.011 : lerp(0.020, 0.036, surfMetal);
    float3 base = max(baseModLin, float3(darkFloor, darkFloor * 1.04, darkFloor * 1.12));

    float3 H = normalize(L + V);
    float3 R = reflect(-V, N);
    float ndotl = dot(N, L);
    float NoL = saturate(ndotl);
    float NoL_geo = saturate(dot(N_geo, L));
    float NoV = max(dot(N, V), 0.05);
    float NoH = saturate(dot(N, H));
    float VoH = saturate(dot(V, H));
    float hemi = saturate(N.y * 0.5 + 0.5);

    float shadowFactor = 1.0;
#ifdef QH400_ENABLE_CSM_SHADOW
    shadowFactor = qhEvalCsmShadow(inp.relPos, NoL_geo);
#else
    (void)NoL_geo;
#endif

    float3 ambSkyCol = max(ambSky.rgb, float3(0.55, 0.64, 0.78));
    float3 ambGndCol = max(ambGround.rgb, float3(0.42, 0.40, 0.36));
    float ambStr = (ambSky.w > 0.01) ? saturate(ambSky.w) : 0.65;
    float3 amb = lerp(float3(1.0, 1.0, 1.0), lerp(ambGndCol, ambSkyCol, hemi), ambStr);
    float3 warm = (warmTint.r + warmTint.g + warmTint.b > 0.2) ? warmTint.rgb : float3(1.02, 0.99, 0.94);
    float3 sLow = max(skyHorizon.rgb, float3(0.45, 0.56, 0.68));
    float3 sHigh = max(skyZenith.rgb, float3(0.24, 0.44, 0.72));
    float3 sunHdr = max(sunColor.rgb, float3(0.92, 0.88, 0.80));

    // 1) Path A: Dirt Town 3-band stylized vehicle ramp (calibrated to match vanilla machines next to the heli!)
    float3 cShade = base * lerp(float3(0.52, 0.56, 0.65), float3(0.76, 0.78, 0.84), surfMetal * 0.45);
    float3 cMid   = base * float3(0.94, 0.94, 0.92);
    float3 cLit   = base * float3(1.15, 1.12, 1.06);

    // Keep cockpit bezels, console, switches & dials crisp and legible without white blow-out
    cShade = lerp(cShade, base * float3(0.76, 0.78, 0.82), 0.78 * isCab);
    cMid   = lerp(cMid,   base * float3(0.92, 0.92, 0.90), 0.72 * isCab);
    cLit   = lerp(cLit,   base * float3(1.00, 0.99, 0.96), 0.65 * isCab);

    float halfL = 0.5 * ndotl + 0.5;
    float lit = halfL * shadowFactor * ao;

    float cut0 = (bandParam.x > 0.02 && bandParam.x < 0.85) ? bandParam.x : 0.36;
    float cut1 = (bandParam.y > cut0 + 0.02 && bandParam.y < 0.98) ? bandParam.y : 0.70;
    float rimAmt = (bandParam.z > 0.001) ? bandParam.z : 0.18;
    float rimWidth = (bandParam.w > 0.05) ? bandParam.w : 0.45;

    float3 colShade = cShade * amb;
    float3 colMid   = cMid * warm;
    float3 colLit   = cLit * warm;

    float tMid = smoothstep(cut0 - 0.030, cut0 + 0.030, lit);
    float tLit = smoothstep(cut1 - 0.030, cut1 + 0.030, lit);
    float3 colVanilla = lerp(colShade, lerp(colMid, colLit, tLit), tMid);

    // 2) Dirt Town sun-side rim + stepped Blinn-Phong specular modulated by baked ORM roughness/metallic
    float rimT = saturate((rimWidth - NoV) / max(rimWidth, 0.05));
    rimT = rimT * rimT * (3.0 - 2.0 * rimT);
    float rim = rimT * rimAmt * saturate(ndotl + 0.25) * (1.0 - 0.75 * isCab);

    float specPow = max(machParam.y, 18.0) * lerp(1.35, 0.55, surfRough);
    float specStr = ((machParam.x > 0.001) ? machParam.x : 0.34) * lerp(1.05, 0.18, surfRough * surfRough) * (1.0 + 0.55 * surfMetal);
    float sraw = pow(NoH, specPow);
    float sstep = smoothstep(0.35, 0.48, sraw);
    float spec = sstep * specStr * saturate(ndotl * 3.5);

    colVanilla += (rim + spec) * shadowFactor * colLit;

    // 3) Subtle sky-bounce specular on polished exterior metal
    float3 skyEnv = lerp(sLow, sHigh, saturate(R.y * 0.5 + 0.5));
    colVanilla += skyEnv * (surfMetal * 0.22 + (1.0 - surfRough) * 0.06) * lerp(1.0, 0.35, nightFac) * (1.0 - 0.5 * isCab);

    // 3b) Path B: Cook-Torrance GGX PBR + satin aviation clearcoat + sky-horizon IBL when visual mods are active
    float3 col = colVanilla;
    if (modBoost > 0.01)
    {
        float  cavAo     = clamp(pow(max(rawAo, 1e-4), 1.12), 0.46, 1.0);
        float  diffWrap  = saturate((ndotl + 0.26) / 1.26);
        float  keyTerm   = pow(max(diffWrap, 1e-5), 0.85);
        float3 keyCol    = max(warm, float3(0.78, 0.74, 0.66))
                         * lerp(float3(1.04, 1.00, 0.92), float3(1.14, 1.08, 0.96), NoL);

        float3 gndBounce = lerp(float3(0.45, 0.42, 0.34), ambGndCol * 0.95, 0.45);
        float3 skyFill   = lerp(gndBounce, float3(0.50, 0.54, 0.60), hemi) * amb;
        float3 aoMb      = qhAOMultiBounce(cavAo, base);
        float3 diffIrr   = skyFill * aoMb + keyCol * (0.94 * keyTerm * shadowFactor) * lerp(0.68, 1.0, cavAo);

        float3 F0        = lerp(float3(0.04, 0.04, 0.04), base, surfMetal);
        float3 F_dir     = qhF_Schlick(VoH, F0);
        float  D_base    = qhD_GGX(NoH, surfRough);
        float  V_base    = qhV_SmithGGX(NoV, max(NoL, 0.02), surfRough);
        float  dirCap    = lerp(0.52, 1.25, surfMetal);
        float3 specDir   = min(D_base * V_base * F_dir * NoL * keyCol * 1.08, float3(dirCap, dirCap, dirCap)) * shadowFactor;

        // Aviation satin polyurethane clearcoat on painted hull/doors/tail
        float  coatW     = isGlossEnamel * 0.40;
        float  D_coat    = qhD_GGX(NoH, 0.26);
        float  V_coat    = qhV_SmithGGX(NoV, max(NoL, 0.02), 0.26);
        float  F_coat    = qhF_Schlick(VoH, float3(0.04, 0.04, 0.04)).x;
        float3 specCoat  = min(D_coat * V_coat * F_coat * coatW * NoL * keyCol * 0.78, float3(0.20, 0.20, 0.20)) * shadowFactor;

        float3 envRaw    = qhEvalSkyEnv(R, surfRough, sHigh, sLow, ambGndCol, L, sunHdr);
        float  envLuma   = dot(envRaw, float3(0.2126, 0.7152, 0.0722));
        float3 envCol    = lerp(envRaw, float3(envLuma, envLuma, envLuma), 0.38 * (1.0 - surfMetal));
        float3 F_env     = qhF_SchlickRough(NoV, F0, surfRough);
        float  specAo    = saturate(pow(max(NoV + cavAo, 1e-5), exp2(-16.0 * surfRough - 1.0)) - 1.0 + cavAo);
        float  envScale  = lerp(0.32, 0.85, surfMetal) * lerp(1.0, 0.45, isCab);
        float3 specIbl   = envCol * F_env * specAo * envScale * lerp(1.0, 0.35, nightFac);
        float3 coatIbl   = min(lerp(envRaw, float3(envLuma, envLuma, envLuma), 0.36)
                         * qhF_SchlickRough(NoV, float3(0.04, 0.04, 0.04), 0.26) * coatW * specAo * 0.24 * lerp(1.0, 0.35, nightFac),
                         float3(0.16, 0.16, 0.16));

        float3 kD        = (1.0 - F_env) * (1.0 - surfMetal);
        float3 colPbr    = kD * base * diffIrr + specDir + specCoat + specIbl + coatIbl;
        col = lerp(colVanilla, colPbr, modBoost * lerp(1.0, 0.70, isCab));
    }

    // 4) Warm cabin dome + cockpit bounce (strictly attenuated when cold/dark at night!)
    float3 toDome = domeLightPos.xyz - inp.relPos;
    float domeAtten = domeLightPos.w / (1.0 + dot(toDome, toDome) * 0.85);
    col += float3(1.0, 0.94, 0.82) * domeAtten * base * (0.22 + 0.30 * isCab);
    col += base * isCab * airTint.w * 0.14;

    float cabNightFloor = lerp(0.14, 0.44, avionicsPwr);
    float nightDim = lerp(1.0, lerp(0.28, cabNightFloor, isCab), nightFac);
    col *= nightDim;

    // 5) Emissive exterior/dash lamps (machParam.z > 0) + avionics-gated backlit dial markings & 3D needles
    if (machParam.z > 0.001)
    {
        col += rawLin * emissiveRaw * machParam.z * 2.8;
    }
    else if (emissiveRaw > 0.01)
    {
        float backlight = lerp(0.14, 0.92, nightFac) * avionicsPwr;
        float3 blTint = lerp(float3(1.0, 1.0, 1.0), float3(1.0, 0.92, 0.78), nightFac);
        col += rawLin * emissiveRaw * backlight * blTint;
    }

    // 6) Dirt Town atmospheric sky-fog (matches mesh_fs ground_0.x)
    float dist = length(inp.relPos);
    float fogD = max(ambGround.w, 0.0);
    float fogT = saturate(1.0 - exp2(-dist * 1.442695 * fogD));
    float3 ray = inp.relPos / max(dist, 1e-4);
    float3 fogCol = lerp(sLow, sHigh, pow(saturate(ray.y), 0.75));
    float3 aTint = (airTint.r + airTint.g + airTint.b > 0.2) ? airTint.rgb : float3(1.0, 1.0, 1.0);
    col = lerp(col, fogCol * aTint, fogT * (1.0 - isCab));

    o.scene = float4(max(col, 0.0), 1.0);

    // 7) Native Dirt Town normal_depth MRT (signed [-1,1] view-space normal; 1.5 triggers white hover highlight)
    float nScale = (isCab > 0.5) ? 1.0 : max(warmTint.w, 1.0);
    o.normalDepth = float4(normalize(inp.viewNrm) * nScale, inp.linDepth);
    return o;
}

float4 ps_transparent(VSOutput inp) : SV_Target0
{
    float mode = skyHorizon.w;

    // Mode 3: Soft terrain-conforming ground contact shadow under skids
    if (mode > 2.5)
    {
        float2 p = inp.localPos.xz;
        float dBody = length(float2(p.x / 1.48, (p.y - 0.30) / 2.95));
        float dRotor = length(float2(p.x / 2.50, (p.y - 0.30) / 4.20));
        float core = (1.0 - smoothstep(0.32, 1.0, dBody)) * 0.56;
        float halo = (1.0 - smoothstep(0.25, 1.0, dRotor)) * 0.16;
        float alpha = saturate((core + halo) * machParam.w);
        return float4(0.025, 0.032, 0.042, alpha);
    }

    float3 N = normalize(inp.worldNrm);
    float3 V = normalize(-inp.relPos);
    float NdotV = abs(dot(N, V));
    float3 base = srgbToLinear(inp.rgba.rgb);

    // Mode 2: Feathered volumetric landing beams & beacon/strobe halos
    if (mode > 1.5)
    {
        float edgeFade = pow(saturate(NdotV), 1.35);
        float alpha = saturate(inp.rgba.a * machParam.w * edgeFade);
        float3 col = base * max(machParam.z, 1.0);
        return float4(col, alpha);
    }

    // Mode 1: Swept 4-blade motion-blur rotor disc
    if (mode > 0.5)
    {
        float3 discSrgb = inp.rgba.rgb;
        if (paintPrimary.w > 0.001)
        {
            // Outer colored tip ring has high R/G (>0.50); inner dark blade sweep stays dark slate
            float tipMask = smoothstep(0.30, 0.52, max(discSrgb.r, discSrgb.g));
            discSrgb = lerp(discSrgb, paintPrimary.rgb, tipMask * saturate(paintPrimary.w));
        }
        float3 discBase = srgbToLinear(discSrgb);
        float ang = atan2(inp.localPos.z, inp.localPos.x);
        if (abs(inp.worldNrm.x) > 0.7)
            ang = atan2(inp.localPos.z, inp.localPos.y);
        float streak = 0.65 + 0.35 * pow(0.5 + 0.5 * cos(ang * 4.0 + skyZenith.w), 2.2);
        float alpha = saturate(inp.rgba.a * machParam.w * streak);
        float3 col = discBase * lerp(0.45, 1.05, 1.0 - saturate(sunColor.w) * 0.65);
        return float4(col, alpha);
    }

    // Mode 0: Crisp aviation cab glass with Dirt Town sky Fresnel & subtle sun glint
    float3 L = normalize(sunDirInt.xyz);
    float3 H = normalize(L + V);
    float3 R = reflect(-V, N);
    float3 sLow = max(skyHorizon.rgb, float3(0.38, 0.48, 0.60));
    float3 sHigh = max(skyZenith.rgb, float3(0.22, 0.40, 0.66));
    float3 skyRefl = lerp(sLow, sHigh, saturate(R.y * 0.5 + 0.5));
    float fresnel = pow(1.0 - saturate(NdotV), 3.4);
    float sunGlint = smoothstep(0.92, 0.97, saturate(abs(dot(N, H)))) * 0.85;
    float3 col = base * 0.42 + skyRefl * (0.24 + 0.60 * fresnel) + max(sunColor.rgb, float3(0.8, 0.78, 0.72)) * sunGlint;
    float alpha = clamp(inp.rgba.a * machParam.w + fresnel * 0.28 * machParam.w, 0.04, 0.70);
    return float4(col, alpha);
}

// Depth-only shadow caster pixel shader (0 color outputs, 0 samplers, 0 fragment uniforms)
void ps_shadow(VSOutput inp)
{
}
