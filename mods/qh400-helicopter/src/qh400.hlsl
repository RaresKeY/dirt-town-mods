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
    float4 paintMode;    // x = mode (0=body, 1=door, 2=mainRotor, 3=tailRotor/disc, 4=solidPart), yzw = reserved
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

    if (gaugeParam.w > 0.5)
    {
        float2 dashUp = float2(0.979995, -0.199018);
        float2 p = float2(inp.localPos.x, inp.localPos.y * dashUp.x + inp.localPos.z * dashUp.y) / 0.0408;
        float4 g = (gaugeParam.w < 1.5)
            ? attitudeFace(p, gaugeParam.x, gaugeParam.y)
            : turnCoordFace(p, gaugeParam.y, gaugeParam.z);
        if (g.a < 0.02) discard;
        // Convert CRS sRGB face into calibrated linear HDR below bloom threshold so whites stay crisp
        float3 colLin = srgbToLinear(g.rgb) * lerp(0.88, 1.05, saturate(airTint.w * 0.5));
        o.scene = float4(colLin, 1.0);
        o.normalDepth = float4(normalize(inp.viewNrm), inp.linDepth);
        return o;
    }

    float3 N = normalize(inp.worldNrm);
    float3 V = normalize(-inp.relPos);
    float3 L = normalize(sunDirInt.xyz);
    float3 H = normalize(L + V);

    uint packedW = (uint)round(saturate(inp.pbr.w) * 255.0);
    float isCab = ((packedW & 1u) != 0u) ? 1.0 : 0.0;
    float emissiveRaw = float(packedW >> 1u) / 8.0;

    float ao = lerp(0.66, 1.0, saturate(inp.pbr.x));
    float rough = clamp(inp.pbr.y, 0.08, 0.95);
    float metal = saturate(inp.pbr.z);

    float3 paintedSrgb = applyAirframePaint(inp.rgba.rgb, inp.localPos, rough, metal, isCab, emissiveRaw);
    float3 rawLin = srgbToLinear(paintedSrgb);
    // Keep CRS dark matte enamel dial faces (16,19,23) deep charcoal while outer metals stay slate
    float darkFloor = (isCab > 0.5) ? 0.011 : lerp(0.020, 0.036, metal);
    float3 base = max(rawLin, float3(darkFloor, darkFloor * 1.04, darkFloor * 1.12));

    // 1) Dirt Town 3-band stylized vehicle ramp (calibrated to match vanilla machines next to the heli!)
    float3 cShade = base * lerp(float3(0.52, 0.56, 0.65), float3(0.76, 0.78, 0.84), metal * 0.45);
    float3 cMid   = base * float3(0.94, 0.94, 0.92);
    float3 cLit   = base * float3(1.15, 1.12, 1.06);

    // Keep cockpit bezels, console, switches & dials crisp and legible without white blow-out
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
    col += float3(1.0, 0.94, 0.82) * domeAtten * base * (0.22 + 0.30 * isCab);
    col += base * isCab * airTint.w * 0.14;

    float nightDim = lerp(1.0, 0.28, saturate(sunColor.w) * (1.0 - 0.68 * isCab));
    col *= nightDim;

    // 5) Emissive exterior/dash lamps (machParam.z > 0) + crisp backlit dial markings & needles (never bloom-clipped)
    if (machParam.z > 0.001)
    {
        col += rawLin * emissiveRaw * machParam.z * 2.8;
    }
    else if (emissiveRaw > 0.01)
    {
        col += rawLin * emissiveRaw * lerp(0.18, 0.95, saturate(sunColor.w));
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
