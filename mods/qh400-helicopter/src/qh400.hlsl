// Quartz QH-400 Utility Helicopter — D3D12 HLSL SM 6.2 Shaders for Dirt Town SDL3 GPU
// Matches Dirt Town's camera-relative reversed-Z viewProj and dual-MRT (HDR scene + normal_depth).

cbuffer PartVS : register(b0, space1)
{
    float4 mvp[4];      // Column-major camera-relative MVP
    float4 model[4];    // Column-major camera-relative Model (col 3 = part origin - camWorld)
    float4 viewRot[4];  // Dirt Town View::view (camera-relative view rotation + translation)
};

cbuffer LightPS : register(b0, space3)
{
    float4 sunDirInt;    // xyz = sun dir, w = sun intensity
    float4 sunColor;     // rgb = sun HDR color, w = night factor
    float4 ambSky;       // rgb = sky ambient, w = emissiveScale
    float4 ambGround;    // rgb = ground ambient, w = alphaScale
    float4 skyHorizon;   // rgb = sky low/horizon, w = fxMode (0=glass, 1=rotorBlur, 2=lightFx)
    float4 skyZenith;    // rgb = sky high/zenith, w = rotorPhase
    float4 domeLightPos; // xyz = cabin dome light pos (camera-relative), w = domeEnergy
};

struct VSInput
{
    float3 pos    : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 rgba   : TEXCOORD2;
    float4 pbr    : TEXCOORD3;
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
    // rel is already camera-relative (worldPos - camWorld), so omit viewRot[3].z translation!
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

float distributionGGX(float NdotH, float rough)
{
    float a = max(rough * rough, 0.02);
    float a2 = a * a;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / max(3.14159265 * d * d, 1e-5);
}

OpaqueOut ps_opaque(VSOutput inp)
{
    OpaqueOut o;
    float3 N = normalize(inp.worldNrm);
    float3 V = normalize(-inp.relPos);
    float3 L = normalize(sunDirInt.xyz);
    float3 H = normalize(L + V);

    float3 albedo = srgbToLinear(inp.rgba.rgb);
    float ao = lerp(0.32, 1.0, inp.pbr.x);
    float rough = clamp(inp.pbr.y, 0.06, 0.96);
    float metal = inp.pbr.z;
    float emissiveRaw = inp.pbr.w * 16.0;

    float NdotL = saturate(dot(N, L));
    float NdotV = max(dot(N, V), 0.001);
    float NdotH = saturate(dot(N, H));
    float VdotH = saturate(dot(V, H));

    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metal);
    float3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);
    float D = distributionGGX(NdotH, rough);
    float G = 1.0 / max(4.0 * NdotV * max(NdotL, 0.05), 0.12);
    float3 spec = D * F * min(G, 1.8) * 0.35;
    float3 kd = (1.0 - F) * (1.0 - metal);

    float3 sunRad = max(sunColor.rgb, float3(0.15, 0.15, 0.18)) * max(sunDirInt.w, 0.25) * 1.45;
    float3 direct = (kd * albedo / 3.14159265 + spec) * sunRad * NdotL;

    // Hemisphere ambient + crisp sky/horizon environment reflection matching Dirt Town atmosphere
    float hemi = 0.5 + 0.5 * N.y;
    float3 skyAmb = max(ambSky.rgb, float3(0.18, 0.22, 0.28));
    float3 gndAmb = max(ambGround.rgb, float3(0.10, 0.09, 0.08));
    float3 ambient = lerp(gndAmb, skyAmb, hemi) * albedo * (1.0 - 0.65 * metal) * ao * 0.95;

    float3 R = reflect(-V, N);
    float envUp = saturate(R.y * 0.5 + 0.5);
    float3 envCol = lerp(max(skyHorizon.rgb, float3(0.22, 0.24, 0.26)),
                         max(skyZenith.rgb, float3(0.16, 0.26, 0.42)), envUp);
    float3 Fenv = F0 + (max(1.0 - rough, F0) - F0) * pow(1.0 - NdotV, 4.0);
    float3 envSpec = envCol * Fenv * lerp(0.85, 0.14, rough) * ao;

    // Warm overhead cabin dome + soft instrument deck bounce so cockpit gauges stay legible
    float3 toDome = domeLightPos.xyz - inp.relPos;
    float domeDist2 = dot(toDome, toDome);
    float domeAtten = domeLightPos.w / (1.0 + domeDist2 * 1.15);
    float3 domeLight = float3(1.0, 0.88, 0.68) * domeAtten * (0.45 + 0.55 * saturate(dot(N, normalize(toDome)))) * max(albedo, float3(0.06, 0.065, 0.075));

    // Emissive aviation lamps (Lamp_* meshes trigger Dirt Town's native bloom!)
    float3 emissive = albedo * emissiveRaw * ambSky.w;

    float3 color = direct + ambient + envSpec + domeLight + emissive;
    o.scene = float4(max(color, 0.0), 1.0);
    o.normalDepth = float4(normalize(inp.viewNrm), inp.linDepth);
    return o;
}

float4 ps_transparent(VSOutput inp) : SV_Target0
{
    float3 N = normalize(inp.worldNrm);
    float3 V = normalize(-inp.relPos);
    float NdotV = abs(dot(N, V));
    float3 base = srgbToLinear(inp.rgba.rgb);
    float mode = skyHorizon.w;

    if (mode > 1.5)
    {
        // Volumetric landing beam cones & beacon/strobe flash halos: soft edge feathering!
        float edgeFade = pow(saturate(NdotV), 1.35);
        float alpha = saturate(inp.rgba.a * ambGround.w * edgeFade);
        float3 col = base * max(ambSky.w, 1.0);
        return float4(col, alpha);
    }

    if (mode > 0.5)
    {
        // Swept 4-blade motion-blur rotor disc with rotating blade-streak modulation!
        float ang = atan2(inp.localPos.z, inp.localPos.x);
        if (abs(inp.worldNrm.x) > 0.7)
            ang = atan2(inp.localPos.z, inp.localPos.y);
        float streak = 0.62 + 0.38 * pow(0.5 + 0.5 * cos(ang * 4.0 + skyZenith.w), 2.5);
        float alpha = saturate(inp.rgba.a * ambGround.w * streak);
        float3 col = base * lerp(0.55, 1.15, saturate(sunDirInt.w));
        return float4(col, alpha);
    }

    // Tinted panoramic aviation glass with crisp sky Fresnel specular!
    float fresnel = pow(1.0 - saturate(NdotV), 3.6);
    float3 R = reflect(-V, N);
    float3 skyRefl = lerp(max(skyHorizon.rgb, float3(0.28, 0.34, 0.40)),
                          max(skyZenith.rgb, float3(0.22, 0.38, 0.62)),
                          saturate(R.y * 0.5 + 0.5));
    float3 L = normalize(sunDirInt.xyz);
    float3 H = normalize(L + V);
    float sunSpec = pow(saturate(abs(dot(N, H))), 96.0) * 1.4;
    float3 col = base * 0.25 + skyRefl * (0.30 + 0.75 * fresnel) + sunColor.rgb * sunSpec;
    float alpha = clamp(inp.rgba.a * ambGround.w + fresnel * 0.38, 0.08, 0.72);
    return float4(col, alpha);
}
