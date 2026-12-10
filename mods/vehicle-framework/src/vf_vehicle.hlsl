// Dirt Town Vehicle Framework — D3D12 HLSL SM 6.2 Shaders (vf_vehicle.hlsl)
//
// Renders custom QH4M v2 framework vehicles (S70 Compact Skid-Steer, Class-1 Baja
// 1-Seater Buggy, and future mod vehicles) directly into Dirt Town's HDR scene
// (R16G16B16A16_FLOAT) + SV_Target1 normal_depth MRT + reversed-Z D32_FLOAT depth:
//   - Works out-of-the-box in vanilla Dirt Town (3-band stylized vehicle ramp +
//     seamless object-local procedural surface micro-texturing + crisp ink outlines)
//   - Automatically adapts when materials / heavy-shaders visual mods are active
//     (skyZenith.w = modBoost in [0..1] blends smoothly into Cook-Torrance GGX PBR,
//     satin clearcoat, multi-bounce AO, sky-horizon IBL & stronger tactile relief)
//   - Exact Dirt Town mesh_vs / TyreU_0 pneumatic tyre contact-patch flattening & lateral
//     sidewall bulge with strict rigid-rim lock (0.000 mm displacement for r <= rim_radius_m)
//   - Live Vehicle Framework 8-zone PaintState remapping (preserving unpainted rubber & chrome)

cbuffer PartVS : register(b0, space1)
{
    float4 mvp[4];      // Column-major camera-relative MVP
    float4 model[4];    // Column-major camera-relative Model (col 3 = part origin - camWorld)
    float4 viewRot[4];  // Dirt Town View::view (camera-relative view rotation + translation)
    float4 vehParams;   // x = veh_origin_y - camWorld.y, y = wheel_rim_radius_m (0 for non-wheels)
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
    float4 skyHorizon;   // View::skyLow_0    (rgb = sky horizon, w = fxMode: 0=glass, 2=beamCone, 3=shadow, 4=lensGlow)
    float4 skyZenith;    // View::skyHigh_0   (rgb = sky zenith, w = modVisualBoost [0=vanilla, 0.75=materials, 1.0=heavy-shaders])
    float4 machParam;    // View::mach_0      (x = specStrength, y = specPow, z = emissiveScale, w = alphaScale)
    float4 warmTint;     // View::warm_0      (rgb = warm sun-side tint, w = outlineNormalScale)
    float4 airTint;      // View::air_0       (rgb = atmosphere tint, w = cabFillBoost)
    float4 domeLightPos; // xyz = cab dome pos (cam-relative), w = domeEnergy
    float4 paintTarget;  // rgb = active zone sRGB override (or linear FX tint in ps_transparent modes 2/4), w = active weight [0..1]
    float4 paintDefault; // rgb = stock blueprint zone sRGB, w = mode (0=general, 1=wheelRimOnly)
};

// Exact Dirt Town clustered Forward+ Lights_0 cbuffer (0x5C10 = 23568 B; bound at PS slot 1 for ps_opaque)
cbuffer Lights0 : register(b1, space3)
{
    float4 lampN;           // +0x0000: x=count (0..128), y=0, z=2.805156 (16/ln(300)), w=1.0 (nearZ)
    float4 lampPos[128];    // +0x0010: xyz=cam-relative pos, w=range_m
    float4 lampDir[128];    // +0x0810: xyz=unit aim dir (light-to-target), w=cos_outer
    float4 lampCol[128];    // +0x1010: rgb=linear HDR color*intensity, w=cos_inner
    uint4  lightCells[576]; // +0x1810: 16x9x16 packed (count_u8 << 16) | (offset_u16 & 0xFFFF)
    uint4  lightIdx[512];   // +0x3C10: 8192 packed uint8 lamp indices (0..127)
};

#ifdef VF_ENABLE_CSM_SHADOW
// Dirt Town 3-cascade CSM depth atlas (standard non-reversed Z [0, 1]; lit when sampled_depth > ndc.z - bias)
Texture2D<float> g_shadowAtlas : register(t0, space2);
SamplerState     g_shadowSamp  : register(s0, space2);

cbuffer ShadowPS : register(b2, space3)
{
    float4 lightViewProj[4];    // 64 B: View_0 +0x080 col-major camera-relative Main cascade VP
    float4 cabLightViewProj[4]; // 64 B: View_0 +0x5F0 col-major camera-relative Cab cascade VP
    float4 farLightViewProj[4]; // 64 B: View_0 +0x650 col-major camera-relative Far cascade VP
    float4 shadow0;             // 16 B: x=main const bias, y=main slope bias, z=texel_step, w=shadow_strength
    float4 cabShadow0;          // 16 B: x=main_u_scale, y=cab_enabled, z=cab_const_bias, w=cab_slope_bias
    float4 cabShadowB0;         // 16 B: x=cab_z_center, y=cab_z_half_range, z=cab_main_extra_bias, w=shadow_enabled
    float4 farShadow0;          // 16 B: x=far_enabled, y=far_const_bias, z=far_slope_bias, w=far_u_scale
};
#endif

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
    float3 localNrm  : TEXCOORD7;
    float2 partMeta  : TEXCOORD8; // x = world_y - veh_origin_y, y = wheel_rim_radius_m (0 if non-wheel)
    float4 clipProj  : TEXCOORD9; // Pre-perspective-divide clip (x, y, z, w) for exact Lights_0 cluster lookup
};

static const float kPi = 3.14159265;

float3 srgbToLinear(float3 c)
{
    return pow(max(c, 0.0), 2.2);
}

// Fast smooth 2D hash & value noise (pure ALU, zero texture slots, zero seams)
float vfHash2(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float vfNoise2(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = vfHash2(i + float2(0.0, 0.0));
    float b = vfHash2(i + float2(1.0, 0.0));
    float c = vfHash2(i + float2(0.0, 1.0));
    float d = vfHash2(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float vfFbm2(float2 p)
{
    float v = vfNoise2(p) * 0.62;
    v += vfNoise2(p * 2.13 + float2(17.3, 9.1)) * 0.26;
    v += vfNoise2(p * 4.41 + float2(5.7, 23.4)) * 0.12;
    return v;
}

// Seamless 3-axis local-normal triplanar procedural scalar field (locks to part local coords, zero swim!)
float vfTriplanarField(float3 lp, float3 triW, float2 scale, float2 aniso)
{
    float nx = vfFbm2(float2(lp.z * aniso.x, lp.y * aniso.y) * scale + float2(0.43, 0.19));
    float ny = vfFbm2(float2(lp.x * aniso.x, lp.z * aniso.y) * scale + float2(1.13, 0.67));
    float nz = vfFbm2(float2(lp.x * aniso.x, lp.y * aniso.y) * scale + float2(0.17, 0.31));
    return nx * triW.x + ny * triW.y + nz * triW.z;
}

float vfD_GGX(float NoH, float rough)
{
    float a  = max(rough * rough, 0.008);
    float a2 = a * a;
    float d  = (NoH * a2 - NoH) * NoH + 1.0;
    return a2 / (kPi * d * d + 1e-6);
}

float vfV_SmithGGX(float NoV, float NoL, float rough)
{
    float a  = max(rough * rough, 0.008);
    float a2 = a * a;
    float gv = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);
    float gl = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-5);
}

float3 vfF_Schlick(float VoH, float3 F0)
{
    float f = pow(saturate(1.0 - VoH), 5.0);
    return F0 + (1.0 - F0) * f;
}

float3 vfF_SchlickRough(float NoV, float3 F0, float rough)
{
    float f = pow(saturate(1.0 - NoV), 5.0);
    float3 maxF = max(float3(1.0 - rough, 1.0 - rough, 1.0 - rough), F0);
    return F0 + (maxF - F0) * f;
}

float3 vfAOMultiBounce(float ao, float3 albedo)
{
    float3 a =  2.0404 * albedo - 0.3324;
    float3 b = -4.7951 * albedo + 0.6417;
    float3 c =  2.7552 * albedo + 0.6903;
    return max(float3(ao, ao, ao), ((ao * a + b) * ao + c) * ao);
}

float3 vfEvalSkyEnv(float3 R, float rough, float3 sHigh, float3 sLow, float3 ambGnd, float3 L, float3 sunCol)
{
    float upT   = saturate(R.y * 0.5 + 0.5);
    float blur  = saturate(rough * 1.15);
    float3 sky  = lerp(sLow, sHigh, pow(saturate(R.y), lerp(0.55, 1.10, blur)));
    float3 gnd  = lerp(ambGnd * 0.72, sLow * 0.55, 0.32);
    float  horz = exp(-abs(R.y) * lerp(9.0, 2.5, blur));
    float3 env  = lerp(gnd, sky, smoothstep(-0.18 - blur * 0.25, 0.20 + blur * 0.30, R.y));
    env += sLow * (horz * 0.22 * (1.0 - blur * 0.55));
    float sunSpot = pow(saturate(dot(R, L)), lerp(64.0, 6.0, blur)) * lerp(0.55, 0.08, blur);
    env += sunCol * sunSpot;
    return max(env, 0.0);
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
float3 applyVehiclePaint(float3 srgbCol, float rough, float metal, float isCab, float emissiveRaw, float wheelRadFrac)
{
    if (paintTarget.w <= 0.001) return srgbCol;
    if (isCab > 0.5 || emissiveRaw > 0.01) return srgbCol;

    float luma = dot(srgbCol, float3(0.299, 0.587, 0.114));
    float maxC = max(srgbCol.r, max(srgbCol.g, srgbCol.b));
    float minC = min(srgbCol.r, min(srgbCol.g, srgbCol.b));
    float sat  = (maxC > 1e-4) ? ((maxC - minC) / maxC) : 0.0;

    // Preserve dark matte rubber tyres, hoses, seals & unpainted charcoal hardware
    float isRubber = smoothstep(0.62, 0.78, rough) * (1.0 - smoothstep(0.16, 0.28, luma)) * (1.0 - smoothstep(0.14, 0.28, metal));
    float mask = 1.0 - isRubber;

    // Mode 1 (Wheel parts): paint only the metallic/coloured rim & beadlock ring, never the rubber tyre!
    if (paintDefault.w > 0.5)
    {
        float nonMatte = 1.0 - smoothstep(0.58, 0.72, rough);
        float isRim = saturate(smoothstep(0.22, 0.45, metal) + smoothstep(0.18, 0.34, sat) * nonMatte + (1.0 - smoothstep(0.38, 0.56, rough))) * nonMatte;
        // Strict radial guard: everything beyond rim_radius_m is rubber sidewall/tread and is never repainted.
        if (wheelRadFrac > 0.01)
        {
            isRim *= (1.0 - smoothstep(0.98, 1.06, wheelRadFrac));
        }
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
    float4 clipOut = clip + mvp[3];
    o.clipPos = clipOut;
    o.clipProj = clipOut;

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
    o.localNrm = n_def;
    o.partMeta = float2(rel.y - vehParams.x, vehParams.y);
    return o;
}

struct OpaqueOut
{
    float4 scene       : SV_Target0;
    float4 normalDepth : SV_Target1;
};

// Dirt Town clustered Forward+ dynamic light evaluation (16x9x16 log-Z grid, exact mesh_fs formula)
float3 vfEvalClusteredLights(float3 relPos, float3 N, float4 clipProj)
{
    float3 lampAccum = float3(0.0, 0.0, 0.0);
    float  nearZ     = max(lampN.w, 1e-3);
    if (lampN.x <= 0.5 || clipProj.w < nearZ || lampN.z <= 0.01)
    {
        return lampAccum;
    }

    float2 ndc  = clipProj.xy / clipProj.w;
    uint   cx   = (uint)clamp((ndc.x * 0.5 + 0.5) * 16.0, 0.0, 15.0);
    uint   cy   = (uint)clamp((0.5 - ndc.y * 0.5) * 9.0, 0.0, 8.0);
    uint   cz   = min(15u, (uint)(log2(max(clipProj.w / nearZ, 1.0)) * 0.69314718 * lampN.z));
    uint   cell = ((cz * 9u + cy) << 4u) + cx;
    uint   cVal = lightCells[cell >> 2u][cell & 3u];
    uint   cOff = cVal & 0xFFFFu;
    uint   cCnt = min(cVal >> 16u, 64u);

    [loop]
    for (uint li = 0u; li < cCnt; ++li)
    {
        uint slot = cOff + li;
        if (slot >= 8192u) break;
        uint word = lightIdx[slot >> 4u][(slot >> 2u) & 3u];
        uint idx  = (word >> ((slot & 3u) * 8u)) & 0xFFu;
        if (idx >= 128u) continue;

        float4 lp = lampPos[idx];
        float4 ld = lampDir[idx];
        float4 lc = lampCol[idx];
        float3 toL = lp.xyz - relPos;
        float  d   = length(toL);
        float3 lDir = toL / max(d, 1e-3);
        float  atten = saturate(1.0 - d / max(lp.w, 1e-3));
        float  spotDot = dot(-lDir, ld.xyz);
        float  cone = (ld.w <= -0.99)
            ? 1.0
            : saturate((spotDot - ld.w) / max(lc.w - ld.w, 1e-4));
        float  smoothCone = cone * cone * (3.0 - 2.0 * cone);
        float  lNdotL = saturate(dot(N, lDir) * 0.7 + 0.3);
        lampAccum += lc.rgb * (atten * atten * smoothCone * lNdotL);
    }
    return lampAccum;
}

#ifdef VF_ENABLE_CSM_SHADOW
float4 vfMulColMat4(float4 m[4], float3 p)
{
    float4 r = m[0] * p.x;
    r = mad(m[1], p.y, r);
    r = mad(m[2], p.z, r);
    return r + m[3];
}

float vfSamplePcf2x2(float2 atlasUv, float2 stepUv, float2 uvMin, float2 uvMax, float cmpZ)
{
    float2 h = stepUv * 0.5;
    float d00 = g_shadowAtlas.SampleLevel(g_shadowSamp, clamp(atlasUv + float2(-h.x, -h.y), uvMin, uvMax), 0.0);
    float d10 = g_shadowAtlas.SampleLevel(g_shadowSamp, clamp(atlasUv + float2( h.x, -h.y), uvMin, uvMax), 0.0);
    float d01 = g_shadowAtlas.SampleLevel(g_shadowSamp, clamp(atlasUv + float2(-h.x,  h.y), uvMin, uvMax), 0.0);
    float d11 = g_shadowAtlas.SampleLevel(g_shadowSamp, clamp(atlasUv + float2( h.x,  h.y), uvMin, uvMax), 0.0);
    float lit = 0.0;
    lit += (d00 > cmpZ) ? 0.25 : 0.0;
    lit += (d10 > cmpZ) ? 0.25 : 0.0;
    lit += (d01 > cmpZ) ? 0.25 : 0.0;
    lit += (d11 > cmpZ) ? 0.25 : 0.0;
    return lit;
}

// Dirt Town 3-cascade CSM 2x2 PCF shadow evaluation (Cab -> Main -> Far blend, standard non-reversed Z [0, 1])
float eval_csm_shadow(float3 camRelPos, float3 worldNrm, float3 sunDir)
{
    if (cabShadowB0.w < 0.5 || shadow0.w <= 0.001)
    {
        return 1.0;
    }

    float NdotL   = saturate(dot(worldNrm, sunDir));
    float slope   = clamp(sqrt(max(1.0 - NdotL * NdotL, 0.0)) / max(NdotL, 1e-4), 0.0, 8.0);
    float mainU   = cabShadow0.x;
    float texStep = shadow0.z;

    // 1) Cab cascade: highest-resolution shadow tile near cockpit / operator view
    if (cabShadow0.y > 0.5 && mainU > 1e-4 && cabShadowB0.y > 1e-6)
    {
        float4 cabClip = vfMulColMat4(cabLightViewProj, camRelPos);
        if (abs(cabClip.w) > 1e-6)
        {
            float3 cabNdc = cabClip.xyz / cabClip.w;
            if (max(abs(cabNdc.x), abs(cabNdc.y)) < 1.0
                && abs(cabNdc.z - cabShadowB0.x) < cabShadowB0.y
                && cabNdc.z > 0.0 && cabNdc.z < 1.0)
            {
                float2 cabUv   = float2(cabNdc.x * 0.5 + 0.5, 0.5 - cabNdc.y * 0.5);
                float2 stepUv  = float2(texStep * mainU, texStep);
                float2 atlasUv = float2(mainU + cabUv.x * mainU, cabUv.y);
                float2 uvMin   = float2(mainU + stepUv.x * 0.5, stepUv.y * 0.5);
                float2 uvMax   = float2(2.0 * mainU - stepUv.x * 0.5, 1.0 - stepUv.y * 0.5);
                float  bias    = cabShadow0.z + cabShadow0.w * slope;
                float  cabLit  = vfSamplePcf2x2(atlasUv, stepUv, uvMin, uvMax, cabNdc.z - bias);
                return lerp(1.0, cabLit, saturate(shadow0.w));
            }
        }
    }

    // 2) Main cascade: primary mid-range shadow map around camera
    float mainLit  = 1.0;
    float mainEdge = 2.0;
    bool  inMain   = false;
    if (mainU > 1e-4)
    {
        float4 mainClip = vfMulColMat4(lightViewProj, camRelPos);
        if (abs(mainClip.w) > 1e-6)
        {
            float3 mainNdc = mainClip.xyz / mainClip.w;
            mainEdge = max(abs(mainNdc.x), abs(mainNdc.y));
            if (mainEdge < 1.0 && mainNdc.z > 0.0 && mainNdc.z < 1.0)
            {
                inMain = true;
                float2 mainUv  = float2(mainNdc.x * 0.5 + 0.5, 0.5 - mainNdc.y * 0.5);
                float2 stepUv  = float2(texStep * mainU, texStep);
                float2 atlasUv = float2(mainUv.x * mainU, mainUv.y);
                float2 uvMin   = float2(stepUv.x * 0.5, stepUv.y * 0.5);
                float2 uvMax   = float2(mainU - stepUv.x * 0.5, 1.0 - stepUv.y * 0.5);
                float  bias    = shadow0.x + shadow0.y * slope + ((cabShadow0.y > 0.5) ? cabShadowB0.z : 0.0);
                mainLit = vfSamplePcf2x2(atlasUv, stepUv, uvMin, uvMax, mainNdc.z - bias);
            }
        }
    }

    // 3) Far cascade: blends smoothly over Main border [0.90, 1.0] or outside Main frustum
    float shadowLit = mainLit;
    float farU = farShadow0.w;
    if (farShadow0.x > 0.5 && farU > 1e-4 && (!inMain || mainEdge > 0.90))
    {
        float  farLit  = 1.0;
        float4 farClip = vfMulColMat4(farLightViewProj, camRelPos);
        if (abs(farClip.w) > 1e-6)
        {
            float3 farNdc  = farClip.xyz / farClip.w;
            float  farEdge = max(abs(farNdc.x), abs(farNdc.y));
            if (farEdge < 1.0 && farNdc.z > 0.0 && farNdc.z < 1.0)
            {
                float2 farUv   = float2(farNdc.x * 0.5 + 0.5, 0.5 - farNdc.y * 0.5);
                float2 stepUv  = float2(farU / 1024.0, 1.0 / 2048.0);
                float2 atlasUv = float2((1.0 - farU) + farUv.x * farU, farUv.y * 0.5 + 0.5);
                float2 uvMin   = float2((1.0 - farU) + stepUv.x * 0.5, 0.5 + stepUv.y * 0.5);
                float2 uvMax   = float2(1.0 - stepUv.x * 0.5, 1.0 - stepUv.y * 0.5);
                float  bias    = farShadow0.y + farShadow0.z * slope;
                farLit = vfSamplePcf2x2(atlasUv, stepUv, uvMin, uvMax, farNdc.z - bias);
                farLit = lerp(farLit, 1.0, smoothstep(0.92, 1.0, farEdge));
            }
        }
        if (inMain)
        {
            shadowLit = lerp(mainLit, farLit, smoothstep(0.90, 1.0, mainEdge));
        }
        else
        {
            shadowLit = farLit;
        }
    }
    else if (inMain)
    {
        shadowLit = lerp(mainLit, 1.0, smoothstep(0.92, 1.0, mainEdge));
    }

    return lerp(1.0, shadowLit, saturate(shadow0.w));
}
#endif

OpaqueOut ps_opaque(VSOutput inp)
{
    OpaqueOut o;

    float3 N_geo = normalize(inp.worldNrm);
    float3 V = normalize(-inp.relPos);
    float3 L = normalize(sunDirInt.xyz);
    float  modBoost = saturate(skyZenith.w); // 0 = vanilla Dirt Town, 0.75 = materials, 1.0 = heavy-shaders

    uint packedW = (uint)round(saturate(inp.pbr.w) * 255.0);
    float isCab = ((packedW & 1u) != 0u) ? 1.0 : 0.0;
    float emissiveRaw = float(packedW >> 1u) / 16.0;

    float rawAo = saturate(inp.pbr.x);
    float ao = lerp(0.64, 1.0, rawAo);
    float rough = clamp(inp.pbr.y, 0.08, 0.95);
    float metal = saturate(inp.pbr.z);

    float wheelRadFrac = (inp.partMeta.y > 0.01) ? (length(inp.localPos.yz) / inp.partMeta.y) : 0.0;
    float3 paintedSrgb = applyVehiclePaint(inp.rgba.rgb, rough, metal, isCab, emissiveRaw, wheelRadFrac);
    float maxC0 = max(paintedSrgb.r, max(paintedSrgb.g, paintedSrgb.b));
    float minC0 = min(paintedSrgb.r, min(paintedSrgb.g, paintedSrgb.b));
    float sat0  = (maxC0 > 1e-4) ? ((maxC0 - minC0) / maxC0) : 0.0;

    // Subtle warm amber-yellow nudge on unpainted stock industrial orange (TX240 & S70) so it
    // sits naturally beside Dirt Town's vanilla construction yellow/orange fleet while keeping
    // user-selected custom paint swatches (paintTarget.w > 0) and Baja crimson panels exact.
    if (paintTarget.w <= 0.001 && isCab < 0.5 && emissiveRaw <= 0.01)
    {
        float gr = paintedSrgb.g / max(paintedSrgb.r, 1e-4);
        float isStockOrange = smoothstep(0.58, 0.74, paintedSrgb.r)
                            * smoothstep(0.46, 0.58, gr)
                            * (1.0 - smoothstep(0.75, 0.84, gr))
                            * (1.0 - smoothstep(0.18, 0.30, paintedSrgb.b))
                            * smoothstep(0.45, 0.65, sat0);
        float targetR = min(paintedSrgb.r * 1.05, 0.96);
        float targetG = max(paintedSrgb.g, min(paintedSrgb.g + paintedSrgb.r * 0.095, targetR * 0.80));
        float targetB = min(paintedSrgb.b + 0.016, 0.22);
        paintedSrgb = lerp(paintedSrgb, float3(targetR, targetG, targetB), isStockOrange);
    }

    float lumaS = dot(paintedSrgb, float3(0.299, 0.587, 0.114));
    float maxC  = max(paintedSrgb.r, max(paintedSrgb.g, paintedSrgb.b));
    float minC  = min(paintedSrgb.r, min(paintedSrgb.g, paintedSrgb.b));
    float satS  = (maxC > 1e-4) ? ((maxC - minC) / maxC) : 0.0;

    // -------------------------------------------------------------------------
    // 1) Material Role Classification + Seamless Object-Local Procedural Texturing
    // -------------------------------------------------------------------------
    float isRubber = smoothstep(0.66, 0.80, rough) * (1.0 - smoothstep(0.15, 0.28, lumaS))
                   * (1.0 - smoothstep(0.12, 0.25, metal)) * (1.0 - isCab);
    float isChrome = smoothstep(0.76, 0.90, metal) * (1.0 - smoothstep(0.08, 0.18, satS))
                   * smoothstep(0.48, 0.68, lumaS) * (1.0 - isRubber);
    float isSteel  = smoothstep(0.36, 0.62, metal) * (1.0 - smoothstep(0.12, 0.22, satS))
                   * (1.0 - isChrome) * (1.0 - isRubber);
    float isPowder = (1.0 - smoothstep(0.12, 0.24, satS)) * (1.0 - smoothstep(0.26, 0.38, lumaS))
                   * (1.0 - isRubber) * (1.0 - isChrome) * (1.0 - isSteel);
    float isEnamel = saturate(1.0 - isRubber - isChrome - isSteel - isPowder);

    float3 lp = inp.localPos;
    float3 ln = normalize(inp.localNrm);
    float3 triW = pow(abs(ln), 4.0);
    triW /= max(triW.x + triW.y + triW.z, 1e-4);

    // Fade procedural micro-detail cleanly at medium range so flat painted roofs & decks stay silky smooth
    float detailFade = 1.0 - smoothstep(6.0, 22.0, inp.linDepth);

    // Dual-scale seamless procedural micro-fields:
    //   - fineGrain: fine satin paint sheen, tight powder-coat stipple, vulcanized rubber micro-grain
    //   - brushed:   anisotropic directional brushed grain for bare steel cutting edges/linkages/pins
    //   - macroVar:  subtle panel variation & realistic lower-body work dust
    float  grainFreq  = lerp(lerp(42.0, 46.0, isPowder), 44.0, isRubber);
    float2 anisoScale = lerp(float2(1.0, 1.0), float2(0.35, 3.60), isSteel + isChrome * 0.45);
    float  fineGrain  = vfTriplanarField(lp, triW, float2(grainFreq, grainFreq), anisoScale);
    float  macroVar   = vfTriplanarField(lp, triW, float2(2.4, 2.4), float2(1.0, 1.0));

    // Scale-consistent cotangent-plane micro-normal perturbation (zero crinkled-foil saturation!):
    // Enamel & chrome stay virtually flat like factory sheet steel; powder-coat stays calm satin;
    // bare brushed steel and vulcanized rubber retain subtle tactile surface grain.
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
    float  bumpGain = (0.008 * isEnamel + 0.026 * isPowder + 0.095 * isRubber + 0.052 * isSteel + 0.004 * isChrome)
                    * lerp(0.75, 1.15, modBoost) * detailFade * lerp(1.0, 0.60, isCab);
    float3 N = normalize(N_geo - softSlope * bumpGain);

    // Surface albedo enrichment (silky clean factory paint & powder-coat, tactile steel & rubber)
    float3 rawLin = srgbToLinear(paintedSrgb);
    float  grainCentered = (fineGrain - 0.5) * 2.0; // [-1..+1]
    float  macroCentered = (macroVar  - 0.5) * 2.0;
    float  albedoAmp = (0.012 * isEnamel + 0.026 * isPowder + 0.052 * isRubber + 0.044 * isSteel + 0.008 * isChrome)
                     * lerp(0.85, 1.15, modBoost) * detailFade;
    float  macroAmp  = (0.014 * isEnamel + 0.022 * isPowder + 0.036 * isRubber + 0.028 * isSteel + 0.008 * isChrome)
                     * detailFade;
    float  albedoMod = 1.0 + grainCentered * albedoAmp + macroCentered * macroAmp;

    // Tasteful light work-site dust along lower chassis/tyre height (vehicle vertical space, never part-local lp.y!)
    float vehHeight = inp.partMeta.x;
    float lowerBand = (1.0 - smoothstep(0.05, 0.44, vehHeight)) * smoothstep(-0.35, 0.75, N.y) * (1.0 - isCab) * (1.0 - isChrome);
    float dustMask  = lowerBand * smoothstep(0.36, 0.74, macroVar) * (0.10 * isEnamel + 0.14 * isPowder + 0.18 * isRubber + 0.08 * isSteel);

    // Rich calibrated shadow floors (prevents ROPS cab roofs, buckets, booms & tyres from crushing to flat black!)
    float3 base = rawLin * albedoMod;
    base = lerp(base, max(base, float3(0.056, 0.060, 0.066) * albedoMod), isPowder * 0.86);
    base = lerp(base, max(base, float3(0.030, 0.028, 0.025) * albedoMod), isRubber * 0.88);
    float darkFloor = lerp(0.032, 0.046, metal);
    base = max(base, float3(darkFloor, darkFloor * 1.04, darkFloor * 1.10));
    base = lerp(base, float3(0.24, 0.20, 0.14) * (0.85 + 0.30 * fineGrain), dustMask);

    // Screen-space subtle convex edge wear (dark-steel wear on powder-coat avoids bright seam flashing on buckets)
    float3 dN_x = ddx_fine(N_geo);
    float3 dN_y = ddy_fine(N_geo);
    float  dP_l = sqrt(max(dot(w_dpx, w_dpx) + dot(w_dpy, w_dpy), 1e-8));
    float  curv = (dot(dN_x, w_dpx) + dot(dN_y, w_dpy)) / max(dP_l, 1e-4);
    float  convexEdge = smoothstep(0.05, 0.28, curv) * (1.0 - isRubber) * detailFade;
    float  edgeBurnish = convexEdge * (0.09 * isPowder + 0.18 * isSteel + 0.05 * isEnamel) * smoothstep(0.25, 0.72, fineGrain);
    base = lerp(base, lerp(float3(0.11, 0.12, 0.14), float3(0.42, 0.44, 0.46), isSteel), edgeBurnish * lerp(0.55, 0.90, modBoost));

    // Per-role calibrated effective roughness & metalness
    float surfRough = clamp(
        rough + grainCentered * (0.010 * isEnamel + 0.022 * isPowder + 0.030 * isRubber + 0.032 * isSteel) * detailFade
        + dustMask * 0.25 - edgeBurnish * 0.12,
        0.09, 0.94);
    float surfMetal = clamp(
        metal + edgeBurnish * 0.22 - dustMask * 0.35,
        0.0, 0.96);

    float3 H = normalize(L + V);
    float3 R = reflect(-V, N);
    float  ndotl = dot(N, L);
    float  NoL   = saturate(ndotl);
    float  NoV   = max(dot(N, V), 0.05); // Firefly clamp at grazing edges
    float  NoH   = saturate(dot(N, H));
    float  VoH   = saturate(dot(V, H));
    float  hemi  = saturate(N.y * 0.5 + 0.5);

    float3 ambSkyCol = max(ambSky.rgb, float3(0.55, 0.64, 0.78));
    float3 ambGndCol = max(ambGround.rgb, float3(0.42, 0.40, 0.36));
    float  ambStr    = (ambSky.w > 0.01) ? saturate(ambSky.w) : 0.65;
    float3 amb       = lerp(float3(1.0, 1.0, 1.0), lerp(ambGndCol, ambSkyCol, hemi), ambStr);
    float3 warm      = (warmTint.r + warmTint.g + warmTint.b > 0.2) ? warmTint.rgb : float3(1.02, 0.99, 0.94);
    float3 sLow      = max(skyHorizon.rgb, float3(0.45, 0.56, 0.68));
    float3 sHigh     = max(skyZenith.rgb, float3(0.24, 0.44, 0.72));
    float3 sunHdr    = max(sunColor.rgb, float3(0.92, 0.88, 0.80));

#ifdef VF_ENABLE_CSM_SHADOW
    float  sunVis    = eval_csm_shadow(inp.relPos, N_geo, L);
#else
    float  sunVis    = 1.0;
#endif

    // -------------------------------------------------------------------------
    // 2) Path A — Vanilla Dirt Town 3-Band Stylized Vehicle Lighting
    // -------------------------------------------------------------------------
    float3 cShade = base * lerp(float3(0.54, 0.58, 0.66), float3(0.76, 0.78, 0.84), surfMetal * 0.45);
    float3 cMid   = base * float3(0.95, 0.95, 0.93);
    float3 cLit   = base * float3(1.15, 1.12, 1.06);

    cShade = lerp(cShade, base * float3(0.76, 0.78, 0.82), 0.78 * isCab);
    cMid   = lerp(cMid,   base * float3(0.92, 0.92, 0.90), 0.72 * isCab);
    cLit   = lerp(cLit,   base * float3(1.00, 0.99, 0.96), 0.65 * isCab);

    float halfL = 0.5 * ndotl + 0.5;
    float lit   = halfL * ao;

    float cut0 = (bandParam.x > 0.02 && bandParam.x < 0.85) ? bandParam.x : 0.36;
    float cut1 = (bandParam.y > cut0 + 0.02 && bandParam.y < 0.98) ? bandParam.y : 0.70;
    float rimAmt = (bandParam.z > 0.001) ? bandParam.z : 0.18;
    float rimWidth = (bandParam.w > 0.05) ? bandParam.w : 0.45;

    float3 colShade = cShade * amb;
    float3 colMid   = cMid * warm;
    float3 colLit   = cLit * warm;

    float tMid    = smoothstep(cut0 - 0.032, cut0 + 0.032, lit);
    float tLit    = smoothstep(cut1 - 0.032, cut1 + 0.032, lit);
    float tMidVis = tMid * sunVis;
    float3 colVanilla = lerp(colShade, lerp(colMid, colLit, tLit), tMidVis);

    float rimT = saturate((rimWidth - NoV) / max(rimWidth, 0.05));
    rimT = rimT * rimT * (3.0 - 2.0 * rimT);
    float rim = rimT * rimAmt * saturate(ndotl + 0.25) * (1.0 - 0.75 * isCab);

    float specPow = max(machParam.y, 18.0) * lerp(1.45, 0.50, surfRough);
    float specStr = ((machParam.x > 0.001) ? machParam.x : 0.34)
                  * lerp(1.08, 0.16, surfRough * surfRough) * (1.0 + 0.60 * surfMetal);
    float sraw = pow(NoH, specPow);
    float sstep = smoothstep(0.32, 0.48, sraw);
    float specV = sstep * specStr * saturate(ndotl * 3.5);
    colVanilla += (rim + specV) * colLit * sunVis;

    // Sky-bounce sheen on chrome, enamel & powder-coat + warm-charcoal shadow lift on tyres
    float3 skyEnvV = lerp(sLow, sHigh, saturate(R.y * 0.5 + 0.5));
    colVanilla += skyEnvV * (surfMetal * 0.24 + (1.0 - surfRough) * 0.08 + isPowder * 0.045) * lerp(1.0, 0.35, saturate(sunColor.w)) * lerp(1.0, 0.72, isCab);
    colVanilla += float3(0.026, 0.024, 0.021) * (1.0 - tMidVis * 0.70) * ao * isRubber;

    // -------------------------------------------------------------------------
    // 3) Path B — Physically-Grounded Stylized PBR (matches materials / heavy-shaders!)
    // -------------------------------------------------------------------------
    float3 col = colVanilla;
    if (modBoost > 0.01)
    {
        float  cavAo    = clamp(pow(max(rawAo, 1e-4), 1.15), 0.44, 1.0);
        float  diffWrap = saturate((ndotl + 0.28) / 1.28);
        float  keyTerm  = pow(max(diffWrap, 1e-5), 0.84) * sunVis;
        float3 keyCol   = max(warm, float3(0.78, 0.74, 0.66))
                        * lerp(float3(1.04, 1.00, 0.92), float3(1.14, 1.08, 0.96), NoL);

        float3 gndBounce = lerp(float3(0.45, 0.42, 0.34), ambGndCol * 0.95, 0.45);
        float3 skyFill   = lerp(gndBounce, float3(0.50, 0.54, 0.60), hemi) * amb;
        float3 aoMb      = vfAOMultiBounce(cavAo, base);
        float3 diffIrr   = skyFill * aoMb + keyCol * (0.94 * keyTerm) * lerp(0.68, 1.0, cavAo);

        float3 F0        = lerp(float3(0.04, 0.04, 0.04), base, surfMetal);
        float3 F_dir     = vfF_Schlick(VoH, F0);
        float  D_base    = vfD_GGX(NoH, surfRough);
        float  V_base    = vfV_SmithGGX(NoV, max(NoL, 0.02), surfRough);
        float  dirCap    = isRubber * 0.020 + isPowder * 0.11 + isEnamel * 0.24 + isSteel * 0.34 + isChrome * 1.25;
        float3 specDir   = min(D_base * V_base * F_dir * NoL * keyCol * 1.05, float3(dirCap, dirCap, dirCap)) * sunVis;

        float  coatW     = (isEnamel * 0.30 + isPowder * 0.10) * (1.0 - dustMask * 0.80) * lerp(1.0, 0.65, isCab);
        float  D_coat    = vfD_GGX(NoH, 0.30);
        float  V_coat    = vfV_SmithGGX(NoV, max(NoL, 0.02), 0.30);
        float  F_coat    = vfF_Schlick(VoH, float3(0.04, 0.04, 0.04)).x;
        float3 specCoat  = min(D_coat * V_coat * F_coat * coatW * NoL * keyCol * 0.72, float3(0.15, 0.15, 0.15)) * sunVis;

        float3 envRaw    = vfEvalSkyEnv(R, surfRough, sHigh, sLow, ambGndCol, L, sunHdr * sunVis);
        float  envLuma   = dot(envRaw, float3(0.2126, 0.7152, 0.0722));
        float3 envCol    = lerp(envRaw, float3(envLuma, envLuma, envLuma), 0.44 * (1.0 - isChrome));
        float3 F_env     = vfF_SchlickRough(NoV, F0, surfRough);
        float  specAo    = saturate(pow(max(NoV + cavAo, 1e-5), exp2(-16.0 * surfRough - 1.0)) - 1.0 + cavAo);
        float  envScale  = (isRubber * 0.08 + isPowder * 0.16 + isEnamel * 0.28 + isSteel * 0.36 + isChrome * 0.90)
                         * lerp(1.0, 0.72, isCab);
        float  iblCap    = isRubber * 0.025 + isPowder * 0.09 + isEnamel * 0.20 + isSteel * 0.24 + isChrome * 1.35;
        float3 specIbl   = min(envCol * F_env * specAo * envScale, float3(iblCap, iblCap, iblCap));
        float3 coatIbl   = min(lerp(envRaw, float3(envLuma, envLuma, envLuma), 0.40)
                         * vfF_SchlickRough(NoV, float3(0.04, 0.04, 0.04), 0.30) * coatW * specAo * 0.22,
                         float3(0.12, 0.12, 0.12));

        float3 tyreLift  = float3(0.032, 0.029, 0.025) * (1.0 - keyTerm * 0.72) * cavAo * isRubber;
        float  tyreSheen = pow(max(1.0 - NoV, 1e-5), 3.6) * (0.35 + 0.65 * hemi) * 0.030 * isRubber;
        float3 kD        = (1.0 - F_env) * (1.0 - surfMetal);
        float3 colPbr    = kD * base * diffIrr + tyreLift + float3(tyreSheen, tyreSheen, tyreSheen) * float3(0.58, 0.56, 0.52)
                         + specDir + specCoat + specIbl + coatIbl;

        col = lerp(colVanilla, colPbr, modBoost * lerp(1.0, 0.75, isCab));
    }

    // -------------------------------------------------------------------------
    // 4) Interior dome bounce, night dimming, dynamic Lights_0, emissive lamps & sky fog
    // -------------------------------------------------------------------------
    float3 toDome = domeLightPos.xyz - inp.relPos;
    float domeAtten = domeLightPos.w / (1.0 + dot(toDome, toDome) * 0.70);
    col += float3(1.0, 0.95, 0.85) * domeAtten * base * (0.24 + 0.46 * isCab);
    col += base * isCab * airTint.w * 0.22;

    float nightDim = lerp(1.0, 0.28, saturate(sunColor.w) * (1.0 - 0.68 * isCab));
    float3 lampAccum = vfEvalClusteredLights(inp.relPos, N, inp.clipProj);
    float3 dynSurf = lerp(base, max(base, float3(0.14, 0.15, 0.16)), surfMetal * 0.45);
    float  dynVis  = lerp(0.35, 1.05, saturate(sunColor.w)) * lerp(1.0, 0.45, isCab);
    col = col * nightDim + dynSurf * lampAccum * dynVis;

    // Strictly gate lamp emissive on machParam.z so unpowered lenses stay genuinely dark/glassy at night.
    // Suppress raw HDR white glare on Baja's blank interior dash screen backing (isCab=1, high white em)
    // without touching exterior headlights/taillights/lightbars (isCab=0).
    bool isBlankWhiteDashBacking = (isCab > 0.5 && emissiveRaw > 0.50 && satS < 0.12 && lumaS > 0.75);
    if (isBlankWhiteDashBacking)
    {
        col *= 0.14;
    }
    else if (machParam.z > 0.001)
    {
        float emBoost = max(emissiveRaw, 0.65);
        // Keep backlit metallic gauge hub caps subtle while letting coloured gauge needles read crisply at night
        float cabChromeDamp = (isCab > 0.5 && emissiveRaw < 0.01) ? lerp(1.0, 0.35, isChrome) : 1.0;
        col += rawLin * emBoost * machParam.z * 2.4 * cabChromeDamp;
    }

    float dist = length(inp.relPos);
    float fogD = max(ambGround.w, 0.0);
    float fogT = saturate(1.0 - exp2(-dist * 1.442695 * fogD));
    float3 ray = inp.relPos / max(dist, 1e-4);
    float3 fogCol = lerp(sLow, sHigh, pow(saturate(ray.y), 0.75));
    float3 aTint = (airTint.r + airTint.g + airTint.b > 0.2) ? airTint.rgb : float3(1.0, 1.0, 1.0);
    col = lerp(col, fogCol * aTint, fogT * (1.0 - isCab));

    o.scene = float4(max(col, 0.0), 1.0);

    // Native Dirt Town normal_depth MRT (1.0 = ink outline, 1.5 = hover highlight)
    float nScale = (isCab > 0.5) ? 1.0 : max(warmTint.w, 1.0);
    o.normalDepth = float4(normalize(inp.viewNrm) * nScale, inp.linDepth);
    return o;
}

float4 ps_transparent(VSOutput inp) : SV_Target0
{
    float mode = skyHorizon.w;

    // Mode 4: Soft radial lens glow / rotating beacon flash billboard sprite (unit quad localPos.xy in [-1..+1])
    if (mode > 3.5)
    {
        float  r        = length(inp.localPos.xy);
        float  radFade  = 1.0 - smoothstep(0.25, 1.0, r);
        float  coreHot  = exp(-r * r * 6.5) * (1.0 - smoothstep(0.80, 1.0, r));
        float  alpha    = saturate(inp.rgba.a * machParam.w * (radFade * 0.78 + coreHot * 0.35));
        float3 baseLin  = srgbToLinear(inp.rgba.rgb);
        float3 fxCol    = (paintTarget.w > 0.001)
            ? lerp(baseLin, max(paintTarget.rgb, 0.0), saturate(paintTarget.w))
            : baseLin;
        float3 coreTint = lerp(fxCol, max(fxCol, float3(1.0, 0.96, 0.88)), coreHot * 0.45);
        float3 col      = coreTint * max(machParam.z, 1.0);
        return float4(max(col, 0.0), alpha);
    }

    // Mode 3: Vertex-alpha elliptical ground contact shadow (authored per vehicle footprint in QH4M)
    if (mode > 2.5)
    {
        float alpha = saturate(inp.rgba.a * machParam.w);
        return float4(0.025, 0.032, 0.042, alpha);
    }

    float3 N = normalize(inp.worldNrm);
    float3 V = normalize(-inp.relPos);
    float  NdotVRaw = abs(dot(N, V));
    float3 base = srgbToLinear(inp.rgba.rgb);

    // Mode 2: Fresnel-feathered volumetric headlight / worklight / beacon beam cone (matching qh400.hlsl)
    if (mode > 1.5)
    {
        float  edgeFade = pow(saturate(NdotVRaw), 1.35);
        float  alpha    = saturate(inp.rgba.a * machParam.w * edgeFade);
        float3 fxCol    = (paintTarget.w > 0.001)
            ? lerp(base, max(paintTarget.rgb, 0.0), saturate(paintTarget.w))
            : base;
        float3 col      = fxCol * max(machParam.z, 1.0);
        return float4(max(col, 0.0), alpha);
    }

    // Mode 0: Optical cab glass & windscreens with sky gradient, diagonal sweep & crisp Fresnel
    float  modBoost = saturate(skyZenith.w);
    float  NdotV = max(NdotVRaw, 0.04);

    float3 L = normalize(sunDirInt.xyz);
    float3 H = normalize(L + V);
    float3 R = reflect(-V, N);
    float3 R_glass = normalize(R + float3(0.0, 0.24, 0.0));
    float3 sLow  = max(skyHorizon.rgb, float3(0.42, 0.52, 0.64));
    float3 sHigh = max(skyZenith.rgb, float3(0.22, 0.40, 0.66));
    float3 sunHdr = max(sunColor.rgb, float3(0.85, 0.82, 0.76));

    float3 skyRefl = lerp(sLow, sHigh, saturate(R_glass.y * 0.5 + 0.5));
    float  diagCoord = dot(inp.localPos, float3(0.72, 0.54, 0.46)) + R_glass.x * 0.50 + R_glass.y * 0.56;
    float  diagSweep = smoothstep(0.30, 0.78, sin(diagCoord * 2.10) * 0.5 + 0.5) * smoothstep(-0.18, 0.50, R_glass.y);
    skyRefl = lerp(skyRefl * 0.86, skyRefl * 0.94 + sLow * 0.34, diagSweep * lerp(0.38, 0.72, modBoost));

    float  fresnel = pow(saturate(1.0 - NdotV), lerp(3.2, 2.8, modBoost));
    float  sunGlintV = smoothstep(0.92, 0.97, saturate(abs(dot(N, H)))) * 0.82;
    float  sunGlintP = min(vfD_GGX(saturate(abs(dot(N, H))), 0.065) * 0.035, 0.75);
    float  sunGlint  = lerp(sunGlintV, sunGlintP, modBoost);

    float3 tint = lerp(base * 0.44, float3(0.055, 0.088, 0.135), 0.38 + 0.24 * modBoost);
    float3 col  = lerp(tint, skyRefl * 0.88, saturate(0.22 + 0.62 * fresnel)) + sunHdr * sunGlint;
    float  alpha = clamp(inp.rgba.a * machParam.w + fresnel * lerp(0.28, 0.36, modBoost) * machParam.w, 0.08, 0.74);
    return float4(max(col, 0.0), alpha);
}

// Minimal depth-only pixel shader for Main & Cab CSM shadow casting (0 color targets, 0 samplers, 0 PS uniforms)
void ps_shadow(VSOutput inp)
{
}
