// Dirt Town Vehicle Framework — D3D12 HLSL SM 6.2 Shaders (vf_vehicle.hlsl)
//
// Renders custom QH4M v2 framework vehicles (S70 Compact Skid-Steer, Class-1 Baja
// 1-Seater Buggy, and future mod vehicles) directly into Dirt Town's HDR scene
// (R16G16B16A16_FLOAT) + SV_Target1 normal_depth MRT + reversed-Z D32_FLOAT depth:
//   - Exact Dirt Town 3-band stylized vehicle lighting (View::band_0, warm_0, mach_0,
//     ambSky_0, ambGround_0, sky-bounce specular, atmospheric sky-fog, Sobel outline scale)
//   - Exact Dirt Town mesh_vs / TyreU_0 pneumatic tyre contact-patch flattening & lateral
//     sidewall bulge with strict rigid-rim lock (0.000 mm displacement for r <= rim_radius_m)
//   - Live Vehicle Framework 8-zone PaintState remapping (preserving unpainted rubber & interior)

cbuffer PartVS : register(b0, space1)
{
    float4 mvp[4];      // Column-major camera-relative MVP
    float4 model[4];    // Column-major camera-relative Model (col 3 = part origin - camWorld)
    float4 viewRot[4];  // Dirt Town View::view (camera-relative view rotation + translation)
};

cbuffer TyreDefVS : register(b1, space1)
{
    // Wheel-local ground plane: xyz = R_wheel^T * up_world, w = R_tyre - squash_m
    float4 flatPlane;
    // xyz = local axle / half_width_m, w = outer tyre radius R_tyre
    float4 sideAxis;
    // xyz = unit wheel axle axis in local space (1,0,0), w = max_squash_m (0 disables deformation)
    float4 bulgeAxis;
    // x = rim_radius_m, y = 1.0 / (R_tyre - rim_radius_m), z = bulge_k (0.60), w = live_squash_m
    float4 rimParams;
};

cbuffer LightPS : register(b0, space3)
{
    float4 sunDirInt;    // View::light_0     (xyz = sun dir, w = shadow weight)
    float4 bandParam;    // View::band_0      (x = shadeCut, y = litCut, z = rimAmt, w = rimWidth)
    float4 sunColor;     // View::sun_0       (rgb = sun HDR color, w = night factor)
    float4 ambSky;       // View::ambSky_0    (rgb = sky ambient, w = ambient strength)
    float4 ambGround;    // View::ambGround_0 (rgb = ground ambient, w = ground_0.x fog density)
    float4 skyHorizon;   // View::skyLow_0    (rgb = sky horizon, w = fxMode: 0=glass, 3=shadow)
    float4 skyZenith;    // View::skyHigh_0   (rgb = sky zenith, w = unused)
    float4 machParam;    // View::mach_0      (x = specStrength, y = specPow, z = emissiveScale, w = alphaScale)
    float4 warmTint;     // View::warm_0      (rgb = warm sun-side tint, w = outlineNormalScale)
    float4 airTint;      // View::air_0       (rgb = atmosphere tint, w = cabFillBoost)
    float4 domeLightPos; // xyz = cab dome pos (cam-relative), w = domeEnergy
    float4 paintTarget;  // rgb = active zone sRGB override, w = active weight [0..1]
    float4 paintDefault; // rgb = stock blueprint zone sRGB, w = mode (0=general, 1=wheelRimOnly)
};

struct VSInput
{
    float3 pos    : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 rgba   : TEXCOORD2;
    float4 pbr    : TEXCOORD3; // x=ao, y=roughness, z=metallic, w=((em_7b << 1) | isCabBit)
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

// Exact Dirt Town mesh_vs / skidsteer_tyre_deflation.hlsl contact-patch flattening + sidewall bulge.
// Strict rigid-rim lock: every vertex with r <= rimParams.x receives EXACTLY 0.000 mm displacement.
float3 applyTyreDeformation(float3 p_local)
{
    float max_squash = bulgeAxis.w;
    float R_tyre     = sideAxis.w;
    if (max_squash <= 1e-6 || R_tyre <= 1e-4)
    {
        return p_local;
    }

    float3 axle_loc  = bulgeAxis.xyz;
    float  axial     = dot(p_local, axle_loc);
    float3 rad_local = p_local - axial * axle_loc;
    float  r         = length(rad_local);

    if (r <= rimParams.x || r > 1.05 * R_tyre)
    {
        return p_local;
    }

    float t = saturate((r - rimParams.x) * rimParams.y);

    // 1. Vertical contact-patch flattening (exact mesh_vs smoothstep 0.30..0.75)
    float  outer_scale = max(R_tyre / max(r, 1e-5), 1.0);
    float3 p_outer     = p_local + (outer_scale - 1.0) * rad_local;
    float  plane_dist  = dot(flatPlane.xyz, p_outer) + flatPlane.w;
    float  pen         = clamp(-plane_dist, 0.0, max_squash);

    float s        = saturate((t - 0.30) * 2.2222223);
    float smooth_r = s * s * (3.0 - 2.0 * s);

    // Lower-hemisphere weighting so upper tyre crown NEVER lifts into fender
    float flat_len2 = max(dot(flatPlane.xyz, flatPlane.xyz), 1e-6);
    float down_w    = saturate((-dot(flatPlane.xyz, rad_local) / max(r, 1e-5)) * 3.0);

    float3 p_def = p_local + flatPlane.xyz * (pen * smooth_r * down_w / flat_len2);

    // 2. Lateral sidewall bulge (exact mesh_vs 0.60 factor + bead-lock ramp)
    float h_above     = max(0.0, dot(flatPlane.xyz, p_def) + flatPlane.w);
    float bottom_lin  = saturate(1.0 - h_above / (2.0 * R_tyre));
    float bottom_w    = pow(bottom_lin, 1.65);
    float side_sign   = clamp(dot(sideAxis.xyz, p_def) * 2.0, -1.0, 1.0);
    float b_s         = saturate(t / 0.42);
    float bead_w      = b_s * b_s * (3.0 - 2.0 * b_s);
    float tread_taper = 1.0 - 0.35 * saturate((t - 0.78) / 0.22);
    float bulge_k     = (rimParams.z > 0.0) ? rimParams.z : 0.60;
    float live_sq     = min(max(rimParams.w, 0.0), max_squash);

    p_def += axle_loc * ((live_sq * bulge_k) * bottom_w * side_sign * bead_w * tread_taper);
    return p_def;
}

float3 deformTyreNormal(float3 p_local, float3 n_local)
{
    if (bulgeAxis.w <= 1e-6 || sideAxis.w <= 1e-4)
    {
        return n_local;
    }
    float3 ref_v = (abs(n_local.x) < 0.9) ? float3(1.0, 0.0, 0.0) : float3(0.0, 1.0, 0.0);
    float3 t1    = normalize(cross(n_local, ref_v));
    float3 t2    = normalize(cross(n_local, t1));
    const float eps = 0.004;
    float3 p0 = applyTyreDeformation(p_local);
    float3 p1 = applyTyreDeformation(p_local + t1 * eps);
    float3 p2 = applyTyreDeformation(p_local + t2 * eps);
    float3 n_def = cross(p1 - p0, p2 - p0);
    float  len2  = dot(n_def, n_def);
    return (len2 > 1e-10) ? (n_def * rsqrt(len2)) : n_local;
}

// Live Vehicle Framework zone paint remapping (zero-op when paintTarget.w == 0).
float3 applyVehiclePaint(float3 srgbCol, float rough, float metal, float isCab, float emissiveRaw)
{
    if (paintTarget.w <= 0.001) return srgbCol;
    if (isCab > 0.5 || emissiveRaw > 0.01) return srgbCol;

    float luma = dot(srgbCol, float3(0.299, 0.587, 0.114));
    float maxC = max(srgbCol.r, max(srgbCol.g, srgbCol.b));
    float minC = min(srgbCol.r, min(srgbCol.g, srgbCol.b));
    float sat  = (maxC > 1e-4) ? ((maxC - minC) / maxC) : 0.0;

    // Preserve dark matte rubber tyres, hoses, seals & unpainted charcoal hardware
    float isRubber = smoothstep(0.68, 0.80, rough) * (1.0 - smoothstep(0.14, 0.24, luma)) * (1.0 - smoothstep(0.12, 0.25, metal));
    float mask = 1.0 - isRubber;

    // Mode 1 (Wheel parts): paint only the metallic/coloured rim & beadlock ring, never the rubber tyre!
    if (paintDefault.w > 0.5)
    {
        float isRim = saturate(smoothstep(0.20, 0.45, metal) + smoothstep(0.18, 0.34, sat) + (1.0 - smoothstep(0.42, 0.62, rough)));
        mask *= isRim;
    }
    else
    {
        // Preserve bright bare chrome hydraulic rods & pins (very metallic + low saturation + high luma)
        float isChrome = smoothstep(0.78, 0.92, metal) * (1.0 - smoothstep(0.08, 0.18, sat)) * smoothstep(0.55, 0.72, luma);
        mask *= (1.0 - isChrome);
    }

    float defLuma = max(dot(paintDefault.rgb, float3(0.299, 0.587, 0.114)), 0.14);
    float shadeScale = clamp(luma / defLuma, 0.58, 1.28);
    float3 repainted = saturate(paintTarget.rgb * shadeScale);
    return lerp(srgbCol, repainted, saturate(paintTarget.w * mask));
}

VSOutput vs_main(VSInput inp)
{
    VSOutput o;
    float3 p_def = applyTyreDeformation(inp.pos);
    float3 n_def = deformTyreNormal(inp.pos, normalize(inp.normal));

    float4 clip = mvp[0] * p_def.x;
    clip = mad(mvp[1], p_def.y, clip);
    clip = mad(mvp[2], p_def.z, clip);
    o.clipPos = clip + mvp[3];

    float3 rel = model[0].xyz * p_def.x + model[1].xyz * p_def.y + model[2].xyz * p_def.z + model[3].xyz;
    float3 wn = normalize(model[0].xyz * n_def.x + model[1].xyz * n_def.y + model[2].xyz * n_def.z);
    float3 vn = normalize(viewRot[0].xyz * wn.x + viewRot[1].xyz * wn.y + viewRot[2].xyz * wn.z);
    float vz = viewRot[0].z * rel.x + viewRot[1].z * rel.y + viewRot[2].z * rel.z;

    o.relPos = rel;
    o.worldNrm = wn;
    o.viewNrm = vn;
    o.linDepth = max(-vz, 0.05);
    o.rgba = inp.rgba;
    o.pbr = inp.pbr;
    o.localPos = p_def;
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
    float emissiveRaw = float(packedW >> 1u) / 16.0;

    float ao = lerp(0.66, 1.0, saturate(inp.pbr.x));
    float rough = clamp(inp.pbr.y, 0.08, 0.95);
    float metal = saturate(inp.pbr.z);

    float3 paintedSrgb = applyVehiclePaint(inp.rgba.rgb, rough, metal, isCab, emissiveRaw);
    float3 rawLin = srgbToLinear(paintedSrgb);
    float darkFloor = (isCab > 0.5) ? 0.014 : lerp(0.020, 0.036, metal);
    float3 base = max(rawLin, float3(darkFloor, darkFloor * 1.04, darkFloor * 1.12));

    // 1) Dirt Town 3-band stylized vehicle ramp
    float3 cShade = base * lerp(float3(0.52, 0.56, 0.65), float3(0.76, 0.78, 0.84), metal * 0.45);
    float3 cMid   = base * float3(0.94, 0.94, 0.92);
    float3 cLit   = base * float3(1.15, 1.12, 1.06);

    cShade = lerp(cShade, base * float3(0.76, 0.78, 0.82), 0.78 * isCab);
    cMid   = lerp(cMid,   base * float3(0.92, 0.92, 0.90), 0.72 * isCab);
    cLit   = lerp(cLit,   base * float3(1.00, 0.99, 0.96), 0.65 * isCab);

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

    // 2) Dirt Town sun-side rim + stepped Blinn-Phong specular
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

    // 3) Sky-bounce specular on polished metal & painted bodywork
    float3 R = reflect(-V, N);
    float3 sLow = max(skyHorizon.rgb, float3(0.45, 0.56, 0.68));
    float3 sHigh = max(skyZenith.rgb, float3(0.24, 0.44, 0.72));
    float3 skyEnv = lerp(sLow, sHigh, saturate(R.y * 0.5 + 0.5));
    col += skyEnv * (metal * 0.22 + (1.0 - rough) * 0.06) * lerp(1.0, 0.35, saturate(sunColor.w)) * (1.0 - 0.5 * isCab);

    // 4) Interior bounce light
    float3 toDome = domeLightPos.xyz - inp.relPos;
    float domeAtten = domeLightPos.w / (1.0 + dot(toDome, toDome) * 0.85);
    col += float3(1.0, 0.94, 0.82) * domeAtten * base * (0.22 + 0.30 * isCab);
    col += base * isCab * airTint.w * 0.14;

    float nightDim = lerp(1.0, 0.28, saturate(sunColor.w) * (1.0 - 0.68 * isCab));
    col *= nightDim;

    // 5) Emissive exterior work lights, beacons, lightbars, & gauges
    if (machParam.z > 0.001)
    {
        float emBoost = max(emissiveRaw, 0.65);
        col += rawLin * emBoost * machParam.z * 2.4;
    }
    else if (emissiveRaw > 0.01)
    {
        col += rawLin * emissiveRaw * lerp(0.14, 0.75, saturate(sunColor.w));
    }

    // 6) Dirt Town atmospheric sky-fog
    float dist = length(inp.relPos);
    float fogD = max(ambGround.w, 0.0);
    float fogT = saturate(1.0 - exp2(-dist * 1.442695 * fogD));
    float3 ray = inp.relPos / max(dist, 1e-4);
    float3 fogCol = lerp(sLow, sHigh, pow(saturate(ray.y), 0.75));
    float3 aTint = (airTint.r + airTint.g + airTint.b > 0.2) ? airTint.rgb : float3(1.0, 1.0, 1.0);
    col = lerp(col, fogCol * aTint, fogT * (1.0 - isCab));

    o.scene = float4(max(col, 0.0), 1.0);

    // 7) Native Dirt Town normal_depth MRT (1.0 = ink outline, 1.5 = hover highlight)
    float nScale = (isCab > 0.5) ? 1.0 : max(warmTint.w, 1.0);
    o.normalDepth = float4(normalize(inp.viewNrm) * nScale, inp.linDepth);
    return o;
}

float4 ps_transparent(VSOutput inp) : SV_Target0
{
    float mode = skyHorizon.w;

    // Mode 3: Vertex-alpha elliptical ground contact shadow (authored per vehicle footprint in QH4M)
    if (mode > 2.5)
    {
        float alpha = saturate(inp.rgba.a * machParam.w);
        return float4(0.025, 0.032, 0.042, alpha);
    }

    // Mode 0: Cab glass & windscreens with Dirt Town sky Fresnel & sun glint
    float3 N = normalize(inp.worldNrm);
    float3 V = normalize(-inp.relPos);
    float NdotV = abs(dot(N, V));
    float3 base = srgbToLinear(inp.rgba.rgb);

    float3 L = normalize(sunDirInt.xyz);
    float3 H = normalize(L + V);
    float3 R = reflect(-V, N);
    float3 sLow = max(skyHorizon.rgb, float3(0.38, 0.48, 0.60));
    float3 sHigh = max(skyZenith.rgb, float3(0.22, 0.40, 0.66));
    float3 skyRefl = lerp(sLow, sHigh, saturate(R.y * 0.5 + 0.5));
    float fresnel = pow(1.0 - saturate(NdotV), 3.4);
    float sunGlint = smoothstep(0.92, 0.97, saturate(abs(dot(N, H)))) * 0.85;
    float3 col = base * 0.42 + skyRefl * (0.24 + 0.60 * fresnel) + max(sunColor.rgb, float3(0.8, 0.78, 0.72)) * sunGlint;
    float alpha = clamp(inp.rgba.a * machParam.w + fresnel * 0.28 * machParam.w, 0.04, 0.72);
    return float4(col, alpha);
}
