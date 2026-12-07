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
};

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
};

float3 srgbToLinear(float3 c)
{
    return pow(max(c, 0.0), 2.2);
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
    return o;
}

struct OpaqueOut
{
    float4 scene       : SV_Target0;
    float4 normalDepth : SV_Target1;
};

OpaqueOut ps_opaque(VSOutput inp)
{
    OpaqueOut o;
    float3 N = normalize(inp.worldNrm);
    float3 V = normalize(-inp.relPos);
    float3 L = normalize(sunDirInt.xyz);
    float3 H = normalize(L + V);

    uint packedW = (uint)round(saturate(inp.pbr.w) * 255.0);
    float isCab = ((packedW & 1u) != 0u) ? 1.0 : 0.0;
    float emissiveRaw = float(packedW >> 1u) / 8.0;

    float3 rawLin = srgbToLinear(inp.rgba.rgb);
    // Lift crushed dark metals/charcoal slightly so cowling, exhausts, and bezels match Dirt Town slate instead of pure black
    float darkFloor = (isCab > 0.5) ? 0.052 : lerp(0.020, 0.036, saturate(inp.pbr.z));
    float3 base = max(rawLin, float3(darkFloor, darkFloor * 1.04, darkFloor * 1.12));

    float ao = lerp(0.66, 1.0, saturate(inp.pbr.x));
    float rough = clamp(inp.pbr.y, 0.08, 0.95);
    float metal = saturate(inp.pbr.z);

    // 1) Dirt Town 3-band stylized vehicle ramp (calibrated to match vanilla machines next to the heli!)
    float3 cShade = base * lerp(float3(0.52, 0.56, 0.65), float3(0.76, 0.78, 0.84), metal * 0.45);
    float3 cMid   = base * float3(0.94, 0.94, 0.92);
    float3 cLit   = base * float3(1.15, 1.12, 1.06);

    // Keep cockpit bezels, console, switches & dials crisp and well-lit regardless of heading
    cShade = lerp(cShade, base * float3(0.84, 0.85, 0.88), 0.82 * isCab);
    cMid   = lerp(cMid,   base * float3(1.02, 1.01, 0.98), 0.70 * isCab);

    float ndotl = dot(N, L);
    float halfL = 0.5 * ndotl + 0.5;
    float lit = halfL * ao;

    float cut0 = (bandParam.x > 0.02 && bandParam.x < 0.85) ? bandParam.x : 0.36;
    float cut1 = (bandParam.y > cut0 + 0.02 && bandParam.y < 0.98) ? bandParam.y : 0.70;
    float rimAmt = (bandParam.z > 0.001) ? bandParam.z : 0.18;
    float rimWidth = (bandParam.w > 0.05) ? bandParam.w : 0.45;

    float hemi = saturate(N.y * 0.5 + 0.5);
    float3 ambSkyCol = max(ambSky.rgb, float3(0.55, 0.64, 0.78));
    float3 ambGndCol = max(ambGround.rgb, float3(0.42, 0.40, 0.36));
    float ambStr = (ambSky.w > 0.01) ? saturate(ambSky.w) : 0.65;
    float3 amb = lerp(float3(1.0, 1.0, 1.0), lerp(ambGndCol, ambSkyCol, hemi), ambStr);
    float3 warm = (warmTint.r + warmTint.g + warmTint.b > 0.2) ? warmTint.rgb : float3(1.02, 0.99, 0.94);

    float3 colShade = cShade * amb;
    float3 colMid   = cMid * warm;
    float3 colLit   = cLit * warm;

    float tMid = smoothstep(cut0 - 0.030, cut0 + 0.030, lit);
    float tLit = smoothstep(cut1 - 0.030, cut1 + 0.030, lit);
    float3 col = lerp(colShade, lerp(colMid, colLit, tLit), tMid);

    // 2) Dirt Town sun-side rim + stepped Blinn-Phong specular modulated by baked ORM roughness/metallic!
    float NdotV = saturate(dot(N, V));
    float rimT = saturate((rimWidth - NdotV) / max(rimWidth, 0.05));
    rimT = rimT * rimT * (3.0 - 2.0 * rimT);
    float rim = rimT * rimAmt * saturate(ndotl + 0.25) * (1.0 - 0.75 * isCab);

    float specPow = max(machParam.y, 18.0) * lerp(1.35, 0.55, rough);
    float specStr = ((machParam.x > 0.001) ? machParam.x : 0.34) * lerp(1.05, 0.18, rough * rough) * (1.0 + 0.55 * metal);
    float sraw = pow(saturate(dot(N, H)), specPow);
    float sstep = smoothstep(0.35, 0.48, sraw);
    float spec = sstep * specStr * saturate(ndotl * 3.5);

    col += (rim + spec) * colLit;

    // 3) Subtle sky-bounce specular on polished exterior metal (cowling louvers, rotor mast, chrome handles)
    float3 R = reflect(-V, N);
    float3 sLow = max(skyHorizon.rgb, float3(0.45, 0.56, 0.68));
    float3 sHigh = max(skyZenith.rgb, float3(0.24, 0.44, 0.72));
    float3 skyEnv = lerp(sLow, sHigh, saturate(R.y * 0.5 + 0.5));
    col += skyEnv * (metal * 0.22 + (1.0 - rough) * 0.06) * lerp(1.0, 0.35, saturate(sunColor.w)) * (1.0 - 0.5 * isCab);

    // 4) Warm cabin dome + cockpit bounce so seats, silver bezels & 3D dials read cleanly in 1st-person!
    float3 toDome = domeLightPos.xyz - inp.relPos;
    float domeAtten = domeLightPos.w / (1.0 + dot(toDome, toDome) * 0.85);
    col += float3(1.0, 0.94, 0.82) * domeAtten * base * (0.28 + 0.60 * isCab);
    col += base * isCab * airTint.w * 0.28;

    float nightDim = lerp(1.0, 0.28, saturate(sunColor.w) * (1.0 - 0.68 * isCab));
    col *= nightDim;

    // 5) Emissive exterior/dash lamps (machParam.z > 0) + subtle backlit dial faces & needles
    if (machParam.z > 0.001)
    {
        col += rawLin * emissiveRaw * machParam.z * 3.8;
    }
    else if (emissiveRaw > 0.01)
    {
        col += rawLin * emissiveRaw * lerp(0.90, 2.2, saturate(sunColor.w));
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

    // 7) Native Dirt Town normal_depth MRT: 1.0 = crisp ink outlines, 1.5 = white vehicle hover highlight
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
        float ang = atan2(inp.localPos.z, inp.localPos.x);
        if (abs(inp.worldNrm.x) > 0.7)
            ang = atan2(inp.localPos.z, inp.localPos.y);
        float streak = 0.65 + 0.35 * pow(0.5 + 0.5 * cos(ang * 4.0 + skyZenith.w), 2.2);
        float alpha = saturate(inp.rgba.a * machParam.w * streak);
        float3 col = base * lerp(0.45, 1.05, 1.0 - saturate(sunColor.w) * 0.65);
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
