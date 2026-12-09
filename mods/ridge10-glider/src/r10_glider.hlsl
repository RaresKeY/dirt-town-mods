// RIDGE 10 Hang Glider — Dirt Town-Calibrated Textured PBR HLSL SM 6.2 Shaders
// Renders into Dirt Town's HDR scene (R16G16B16A16_FLOAT) + normal_depth MRT + reversed-Z depth
// with RIDGE 10's authored PBR maps (Dacron sail color/normal/ORM + backlit sun translucency,
// woven nylon harness/grips, satin aluminum frame) and dynamic aero wingtip flex / sail billow.

cbuffer PartVS : register(b0, space1)
{
    float4 mvp[4];       // Column-major camera-relative MVP
    float4 model[4];     // Column-major camera-relative Model
    float4 viewRot[4];   // Dirt Town View::view rotation
    float4 aeroFlex;     // x = wingtip_bend_m, y = billow_amp_m, z = billow_phase, w = enable_flex (1 for wing, 0 else)
};

cbuffer LightPS : register(b0, space3)
{
    float4 sunDirInt;    // View::light_0     (xyz = sun dir, w = shadow weight)
    float4 bandParam;    // View::band_0      (x = shadeCut, y = litCut, z = rimAmt, w = rimWidth)
    float4 sunColor;     // View::sun_0       (rgb = sun HDR color, w = night factor)
    float4 ambSky;       // View::ambSky_0    (rgb = sky ambient, w = ambient strength)
    float4 ambGround;    // View::ambGround_0 (rgb = ground ambient, w = fog density)
    float4 skyHorizon;   // View::skyLow_0    (rgb = sky horizon, w = shadowAlpha)
    float4 skyZenith;    // View::skyHigh_0   (rgb = sky zenith, w = reserved)
    float4 machParam;    // View::mach_0      (x = specStrength, y = specPow, z = matSetId, w = outlineScale)
    float4 warmTint;     // View::warm_0      (rgb = warm sun-side tint, w = deployFade)
    float4 airTint;      // View::air_0       (rgb = atmosphere tint, w = reserved)
};

// SDL3 GPU D3D12 fragment sampler binding convention: t0..t2 / s0..s2 in space2
Texture2D<float4> texBase   : register(t0, space2);
SamplerState      smpBase   : register(s0, space2);
Texture2D<float4> texNormal : register(t1, space2);
SamplerState      smpNormal : register(s1, space2);
Texture2D<float4> texOrm    : register(t2, space2);
SamplerState      smpOrm    : register(s2, space2);

struct VSInput
{
    float3 pos     : TEXCOORD0;
    float3 normal  : TEXCOORD1;
    float4 tangent : TEXCOORD2;
    float2 uv      : TEXCOORD3;
    float4 rgba    : TEXCOORD4;
    float4 pbr     : TEXCOORD5; // x=ao, y=roughness, z=metallic, w=matSet/255
};

struct VSOutput
{
    float4 clipPos   : SV_Position;
    float3 relPos    : TEXCOORD0;
    float3 worldNrm  : TEXCOORD1;
    float3 worldTan  : TEXCOORD2;
    float  tanSign   : TEXCOORD3;
    float3 viewNrm   : TEXCOORD4;
    float  linDepth  : TEXCOORD5;
    float2 uv        : TEXCOORD6;
    float4 rgba      : TEXCOORD7;
    float4 pbr       : TEXCOORD8;
    float3 localPos  : TEXCOORD9;
};

float3 srgbToLinear(float3 c)
{
    return pow(max(c, 0.0), 2.2);
}

VSOutput vs_main(VSInput inp)
{
    VSOutput o;
    float3 lp = inp.pos;

    // Subtle aeroelastic wingtip flex & trailing-edge sail billow/luff on PART_WING_FRAME
    if (aeroFlex.w > 0.5 && lp.y > -0.15)
    {
        float spanNorm = saturate(abs(lp.x) / 5.05);
        // Parabolic dihedral wingtip flex under G-load
        lp.y += aeroFlex.x * spanNorm * spanNorm;
        // High-frequency trailing-edge Dacron sail flutter when approaching stall
        float aftMask = smoothstep(-0.3, 1.35, lp.z) * smoothstep(0.15, 0.85, spanNorm);
        lp.y += sin(aeroFlex.z + abs(lp.x) * 4.2 + lp.z * 6.5) * aeroFlex.y * aftMask;
    }

    float4 clip = mvp[0] * lp.x;
    clip = mad(mvp[1], lp.y, clip);
    clip = mad(mvp[2], lp.z, clip);
    o.clipPos = clip + mvp[3];

    float3 rel = model[0].xyz * lp.x + model[1].xyz * lp.y + model[2].xyz * lp.z + model[3].xyz;
    float3 wn = normalize(model[0].xyz * inp.normal.x + model[1].xyz * inp.normal.y + model[2].xyz * inp.normal.z);
    float3 wt = normalize(model[0].xyz * inp.tangent.x + model[1].xyz * inp.tangent.y + model[2].xyz * inp.tangent.z);
    float3 vn = normalize(viewRot[0].xyz * wn.x + viewRot[1].xyz * wn.y + viewRot[2].xyz * wn.z);
    float vz = viewRot[0].z * rel.x + viewRot[1].z * rel.y + viewRot[2].z * rel.z;

    o.relPos   = rel;
    o.worldNrm = wn;
    o.worldTan = wt;
    o.tanSign  = inp.tangent.w;
    o.viewNrm  = vn;
    o.linDepth = max(-vz, 0.05);
    o.uv       = inp.uv;
    o.rgba     = inp.rgba;
    o.pbr      = inp.pbr;
    o.localPos = lp;
    return o;
}

struct OpaqueOut
{
    float4 scene       : SV_Target0;
    float4 normalDepth : SV_Target1;
};

OpaqueOut ps_opaque(VSOutput inp, bool isFrontFace : SV_IsFrontFace)
{
    OpaqueOut o;
    float matId = machParam.z; // 0=constPBR, 1=wingSail, 2=nylon, 3=aluminum

    float3 N = normalize(inp.worldNrm);
    if (!isFrontFace) N = -N;
    float3 T = normalize(inp.worldTan - N * dot(inp.worldTan, N));
    float3 B = cross(N, T) * (isFrontFace ? inp.tanSign : -inp.tanSign);

    float3 albedo = srgbToLinear(inp.rgba.rgb);
    float ao = inp.pbr.x;
    float rough = clamp(inp.pbr.y, 0.06, 0.98);
    float metal = saturate(inp.pbr.z);
    bool isSail = false;

    if (matId > 0.5 && matId < 1.5)
    {
        // MAT_WING_SAIL: full 1024^2 basecolor + tangent normal + ORM
        isSail = true;
        float3 bc = srgbToLinear(texBase.Sample(smpBase, inp.uv).rgb);
        float3 tn = texNormal.Sample(smpNormal, inp.uv).xyz * 2.0 - 1.0;
        float3 orm = texOrm.Sample(smpOrm, inp.uv).rgb;
        albedo = bc;
        ao = lerp(0.55, 1.0, orm.r);
        rough = clamp(orm.g, 0.22, 0.92);
        metal = orm.b * 0.15;
        // OpenGL +Y tangent normal
        N = normalize(T * (tn.x * 0.85) + B * (tn.y * 0.85) + N * max(tn.z, 0.25));
    }
    else if (matId > 1.5 && matId < 2.5)
    {
        // MAT_NYLON: flat linear albedo + tiling nylon weave normal & ORM
        float2 tuv = inp.uv * 4.0;
        float3 tn = texNormal.Sample(smpNormal, tuv).xyz * 2.0 - 1.0;
        float3 orm = texOrm.Sample(smpOrm, tuv).rgb;
        ao = lerp(0.65, 1.0, orm.r);
        rough = clamp(lerp(rough, orm.g, 0.65), 0.35, 0.96);
        metal = 0.0;
        N = normalize(T * (tn.x * 0.70) + B * (tn.y * 0.70) + N * max(tn.z, 0.35));
    }
    else if (matId > 2.5 && matId < 3.5)
    {
        // MAT_ALUMINUM: brushed satin aluminum frame tubes
        float2 tuv = inp.uv * 3.0;
        float3 tn = texNormal.Sample(smpNormal, tuv).xyz * 2.0 - 1.0;
        float3 orm = texOrm.Sample(smpOrm, tuv).rgb;
        ao = lerp(0.75, 1.0, orm.r);
        rough = clamp(orm.g * 0.85, 0.16, 0.45);
        metal = clamp(max(orm.b, 0.86), 0.78, 0.96);
        N = normalize(T * (tn.x * 0.45) + B * (tn.y * 0.45) + N * max(tn.z, 0.55));
    }

    float3 V = normalize(-inp.relPos);
    float3 L = normalize(sunDirInt.xyz);
    float3 H = normalize(L + V);

    float ndl = dot(N, L);
    float ndv = max(dot(N, V), 0.001);
    float ndh = max(dot(N, H), 0.0);
    float vdh = max(dot(V, H), 0.0);

    // Dirt Town calibrated lighting (matches stock vehicle 3-band warmth + clean PBR specular)
    float lit = saturate(ndl);
    float shadeBand = smoothstep(bandParam.x, bandParam.y, ndl * 0.5 + 0.5);
    float3 diffuseLight = lerp(0.28, 1.0, shadeBand) * lit * sunColor.rgb * lerp(float3(1.0, 1.0, 1.0), warmTint.rgb, 0.35);

    // Hemisphere ambient (sky + ground bounce)
    float upMix = N.y * 0.5 + 0.5;
    float3 hemi = lerp(ambGround.rgb, ambSky.rgb, upMix) * max(ambSky.w, 0.35);

    // GGX-like specular lobe calibrated to Dirt Town's HDR range
    float a = rough * rough;
    float a2 = max(a * a, 0.002);
    float denom = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (3.14159265 * denom * denom + 1e-5);
    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metal);
    float3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
    float3 spec = (D * 0.22) * F * sunColor.rgb * lit * max(machParam.x, 0.55);

    // Sky/ground reflection bounce on satin aluminum & steel cables
    float3 R = reflect(-V, N);
    float refUp = saturate(R.y * 0.5 + 0.5);
    float3 envRefl = lerp(ambGround.rgb * 0.85, lerp(skyHorizon.rgb, skyZenith.rgb, refUp), refUp);
    float3 envSpec = envRefl * F * lerp(0.95, 0.14, rough) * (0.25 + 0.75 * metal);

    // Subtle Dirt Town sun rim
    float rim = pow(1.0 - ndv, max(bandParam.w, 2.2)) * saturate(ndl * 0.5 + 0.5) * bandParam.z * 0.35;

    // Backlit Dacron sail sun translucency (glowing warm light when viewing underside against sun!)
    float3 sss = float3(0.0, 0.0, 0.0);
    if (isSail)
    {
        float backLit = saturate(-ndl * 0.7 + 0.35) * saturate(dot(-L, V) * 0.55 + 0.55);
        // Stronger glow through ivory/orange panels, darker across batten seams via AO
        float panelTrans = lerp(0.18, 0.52, ao);
        sss = albedo * sunColor.rgb * backLit * panelTrans * (1.0 - sunColor.w * 0.8);
    }

    float3 col = (albedo * (1.0 - metal * 0.85) * (diffuseLight + hemi) + spec + envSpec + sss + rim * sunColor.rgb) * ao;

    // Atmospheric distance aerial perspective matching Dirt Town View::ground_0.x
    float dist = length(inp.relPos);
    float fogFactor = 1.0 - exp(-dist * max(ambGround.w, 0.00015));
    float3 fogCol = lerp(skyHorizon.rgb, skyZenith.rgb, saturate(V.y * -0.5 + 0.35)) * lerp(float3(1.0, 1.0, 1.0), airTint.rgb, 0.35);
    col = lerp(col, fogCol, saturate(fogFactor * 0.85));

    o.scene = float4(max(col, 0.0), 1.0);

    // View-space normal & linear depth for Dirt Town Sobel outline / SSAO / DLSS pass
    float3 vn = normalize(inp.viewNrm);
    o.normalDepth = float4(vn * 0.5 + 0.5, inp.linDepth);
    return o;
}

float4 ps_shadow(VSOutput inp) : SV_Target0
{
    // Delta-wing soft contact shadow in quad UV [0..1]^2 (v=0 is nose, v=1 is trailing edge)
    float u = (inp.uv.x - 0.5) * 2.0; // -1..+1 span
    float v = inp.uv.y;               //  0..1 chord (nose to tail)
    // Swept delta wing silhouette mask
    float halfSpan = lerp(0.08, 0.96, saturate(v / 0.72));
    float sweepBack = smoothstep(0.0, 0.14, v) * (1.0 - smoothstep(0.68, 0.98, v - abs(u) * 0.22));
    float spanMask = 1.0 - smoothstep(halfSpan * 0.65, halfSpan, abs(u));
    float bodyBlob = exp(-((u * 4.0) * (u * 4.0) + ((v - 0.52) * 3.0) * ((v - 0.52) * 3.0)));
    float mask = saturate(max(spanMask * sweepBack * 0.85, bodyBlob * 0.55));
    float alpha = mask * skyHorizon.w;
    return float4(0.02, 0.025, 0.035, alpha);
}
