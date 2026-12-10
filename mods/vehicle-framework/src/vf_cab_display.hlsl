// Dirt Town Vehicle Framework — Live Cab Instrumentation Shader (vf_cab_display.hlsl)
//
// Pure analytical vector/SDF SM 6.2 pixel shader rendering BOTH:
//   - Panel 0 (Right A-Pillar Digital Operator Monitor):
//       Live 4-digit 7-segment RPM + 14-segment bar, 2-digit km/h + Range [1|2|3|R],
//       Hydraulic Pressure & Bucket Payload bars, live rotating Boom/Bucket Grade-Assist
//       Pitch Horizon scope, and 5 lit OEM status annunciators (BICS / FLT / LVL / BRK / LGT).
//   - Panel 1 (Left A-Pillar Illuminated Analog Gauge Pod):
//       Aspect-true circular Tachometer (0..redline RPM, 250-deg sweep, redline arc, sweeping needle),
//       Hydraulic Pressure dial (0..250 bar), and Coolant Temp / Fuel dual analog gauge.
//
// Shares vs_main vertex stream (rgba.rg = exact interpolated quad UV in [0..1]) and renders
// inside Dirt Town's dual-MRT opaque pass (SV_Target0 HDR scene + SV_Target1 normal_depth).

cbuffer CabDisplayPS : register(b0, space3)
{
    // x = rpm_norm [0..1], y = rpm_raw (0..redline), z = speed_kmh (0..99), w = panel_mode (0=digital, 1=analog)
    float4 disp0;
    // x = bucket_load_frac [0..1], y = hyd_pressure_norm [0..1], z = boom_norm [0..1], w = bucket_pitch_rad
    float4 disp1;
    // x = range_idx (0,1,2), y = flags_mask (bits 0..7) | (redline_rpm_u14 << 8), z = fuel_frac [0..1], w = coolant_norm [0..1]
    float4 disp2;
    // x = backlight_gain, y = time_s, z = engine_running [0..1], w = aspect_ratio (w / h)
    float4 disp3;
};

struct VSOutput
{
    float4 clipPos   : SV_Position;
    float3 relPos    : TEXCOORD0;
    float3 worldNrm  : TEXCOORD1;
    float3 viewNrm   : TEXCOORD2;
    float  linDepth  : TEXCOORD3;
    float4 rgba      : TEXCOORD4; // rg = UV [0..1], b = panel id
    float4 pbr       : TEXCOORD5;
    float3 localPos  : TEXCOORD6;
    float3 localNrm  : TEXCOORD7;
    float2 partMeta  : TEXCOORD8;
    float4 clipProj  : TEXCOORD9;
};

struct OpaqueOut
{
    float4 scene       : SV_Target0;
    float4 normalDepth : SV_Target1;
};

static const float kPi = 3.14159265;
static const float kDefaultRedlineRpm = 2600.0;

float sdRoundBox(float2 p, float2 b, float r)
{
    float2 q = abs(p) - b + float2(r, r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float sdSegment(float2 p, float2 a, float2 b)
{
    float2 pa = p - a;
    float2 ba = b - a;
    float h = saturate(dot(pa, ba) / max(dot(ba, ba), 1e-6));
    return length(pa - ba * h);
}

// Analytical 7-segment digit SDF in normalized cell p in [-0.5..+0.5]^2 (v+ up)
float sdDigit7(float2 p, int digit)
{
    static const uint kMasks[10] = {
        0x3Fu, 0x06u, 0x5Bu, 0x4Fu, 0x66u,
        0x6Du, 0x7Du, 0x07u, 0x7Fu, 0x6Fu
    };
    uint mask = kMasks[clamp(digit, 0, 9)];
    float d = 1e5;
    float hx = 0.30;
    float hy = 0.42;
    float pad = 0.055;
    if ((mask & 0x01u) != 0u) d = min(d, sdSegment(p, float2(-hx + pad,  hy), float2( hx - pad,  hy))); // a: top
    if ((mask & 0x02u) != 0u) d = min(d, sdSegment(p, float2( hx,  hy - pad), float2( hx,  pad)));      // b: upper-right
    if ((mask & 0x04u) != 0u) d = min(d, sdSegment(p, float2( hx, -pad),      float2( hx, -hy + pad))); // c: lower-right
    if ((mask & 0x08u) != 0u) d = min(d, sdSegment(p, float2(-hx + pad, -hy), float2( hx - pad, -hy))); // d: bottom
    if ((mask & 0x10u) != 0u) d = min(d, sdSegment(p, float2(-hx, -pad),      float2(-hx, -hy + pad))); // e: lower-left
    if ((mask & 0x20u) != 0u) d = min(d, sdSegment(p, float2(-hx,  hy - pad), float2(-hx,  pad)));      // f: upper-left
    if ((mask & 0x40u) != 0u) d = min(d, sdSegment(p, float2(-hx + pad, 0.0), float2( hx - pad, 0.0))); // g: middle
    return d - 0.072;
}

float evalDigits4(float2 uv, float2 origin, float2 cellSz, float gap, float val, float aa)
{
    int iv = clamp((int)round(val), 0, 9999);
    int digs[4];
    digs[0] = (iv / 1000) % 10;
    digs[1] = (iv / 100)  % 10;
    digs[2] = (iv / 10)   % 10;
    digs[3] = iv % 10;

    float cov = 0.0;
    float stepX = cellSz.x + gap;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        if (i == 0 && digs[0] == 0 && iv < 1000) continue;
        if (i == 1 && digs[0] == 0 && digs[1] == 0 && iv < 100) continue;
        float2 c = origin + float2((float)i * stepX, 0.0);
        float2 lp = (uv - c) / cellSz;
        if (abs(lp.x) < 0.65 && abs(lp.y) < 0.65)
        {
            float sd = sdDigit7(lp, digs[i]);
            cov = max(cov, 1.0 - smoothstep(-aa, aa, sd));
        }
    }
    return cov;
}

float evalDigits2(float2 uv, float2 origin, float2 cellSz, float gap, float val, float aa)
{
    int iv = clamp((int)round(val), 0, 99);
    int d0 = (iv / 10) % 10;
    int d1 = iv % 10;
    float cov = 0.0;
    float stepX = cellSz.x + gap;
    [unroll]
    for (int i = 0; i < 2; ++i)
    {
        int dig = (i == 0) ? d0 : d1;
        if (i == 0 && d0 == 0) continue;
        float2 c = origin + float2((float)i * stepX, 0.0);
        float2 lp = (uv - c) / cellSz;
        if (abs(lp.x) < 0.65 && abs(lp.y) < 0.65)
        {
            float sd = sdDigit7(lp, dig);
            cov = max(cov, 1.0 - smoothstep(-aa, aa, sd));
        }
    }
    return cov;
}

// Clockwise angle from 12 o'clock (+Y): 0 = top, +pi/2 = right, -pi/2 = left
float2 dialDir(float angRad)
{
    return float2(sin(angRad), cos(angRad));
}

// Render one circular analog gauge at center `ctr` with radius `rad` in aspect-true coords `p`
float3 renderAnalogDial(
    float3 bg, float2 p, float2 ctr, float rad,
    float normVal, float startDeg, float endDeg,
    int majorCount, float redStartNorm, float greenLo, float greenHi,
    float3 needleCol, float backlight, float aa,
    bool showBottomLed, float3 bottomLedCol
)
{
    float2 q = p - ctr;
    float r = length(q);
    float dOuter = r - rad;
    if (dOuter > 0.03) return bg;

    float3 col = bg;

    // 1. Machined satin metallic bezel ring
    float bezelMask = 1.0 - smoothstep(-aa, aa, dOuter);
    float bezelShade = 0.22 + 0.14 * saturate((q.y - q.x * 0.45) / max(rad, 1e-4) * 0.6 + 0.5);
    float3 bezelCol = float3(bezelShade, bezelShade * 1.02, bezelShade * 1.06);
    col = lerp(col, bezelCol, bezelMask);

    // 2. Recessed dark instrument dial face + subtle dome backlight gradient
    float innerR = rad * 0.89;
    float faceMask = 1.0 - smoothstep(-aa, aa, r - innerR);
    float radFrac = saturate(r / max(innerR, 1e-4));
    float3 faceCol = lerp(float3(0.022, 0.028, 0.036), float3(0.010, 0.013, 0.018), radFrac * radFrac);
    faceCol += float3(0.018, 0.024, 0.030) * backlight * (1.0 - radFrac * 0.55);
    col = lerp(col, faceCol, faceMask);

    // 3. Polar sweep coordinates (ang = 0 at 12 o'clock, + clockwise)
    float ang = atan2(q.x, q.y);
    float a0 = startDeg * (kPi / 180.0);
    float a1 = endDeg   * (kPi / 180.0);
    float span = max(a1 - a0, 0.1);
    float tArc = (ang - a0) / span;
    bool inSweep = (tArc >= -0.02 && tArc <= 1.02);

    // Colored scale band (green economy + redline/warning arc)
    if (inSweep && r > innerR * 0.72 && r < innerR * 0.86)
    {
        float bandM = (1.0 - smoothstep(-aa, aa, abs(r - innerR * 0.79) - innerR * 0.042));
        if (tArc >= redStartNorm && tArc <= 1.0)
        {
            col = lerp(col, float3(0.95, 0.16, 0.10) * backlight, bandM * 0.92);
        }
        else if (greenHi > greenLo && tArc >= greenLo && tArc <= greenHi)
        {
            col = lerp(col, float3(0.14, 0.68, 0.34) * backlight, bandM * 0.62);
        }
    }

    // 4. Crisp radial major & minor ticks
    if (inSweep && r > innerR * 0.58 && r < innerR * 0.90)
    {
        float fMajor = tArc * (float)(majorCount - 1);
        float nearMajor = abs(fMajor - round(fMajor));
        float fMinor = tArc * (float)((majorCount - 1) * 2);
        float nearMinor = abs(fMinor - round(fMinor));
        float angPx = aa / max(r, 0.02);
        float majorW = 0.055 * (float)(majorCount - 1) / span;
        float minorW = 0.032 * (float)((majorCount - 1) * 2) / span;

        bool isRed = (tArc >= redStartNorm - 0.01);
        float3 tickCol = isRed ? float3(1.0, 0.24, 0.14) : float3(0.86, 0.89, 0.92);
        tickCol *= backlight;

        if (r >= innerR * 0.67 && r <= innerR * 0.87)
        {
            float mCov = 1.0 - smoothstep(majorW, majorW + angPx * (float)(majorCount - 1), nearMajor);
            col = lerp(col, tickCol, mCov * 0.95);
        }
        if (r >= innerR * 0.74 && r <= innerR * 0.86)
        {
            float sCov = 1.0 - smoothstep(minorW, minorW + angPx * (float)((majorCount - 1) * 2), nearMinor);
            col = lerp(col, tickCol * 0.72, sCov * 0.70);
        }
    }

    // Optional bottom 6 o'clock indicator LED (e.g. BICS status inside main tachometer)
    if (showBottomLed)
    {
        float2 ledP = q - float2(0.0, -innerR * 0.52);
        float ledR = length(ledP);
        float ledM = 1.0 - smoothstep(innerR * 0.09 - aa, innerR * 0.09 + aa, ledR);
        float ledGlow = exp(-ledR * ledR / max(innerR * innerR * 0.05, 1e-5)) * 0.35;
        col += bottomLedCol * ledGlow * faceMask;
        col = lerp(col, bottomLedCol, ledM);
    }

    // 5. Physical sweeping needle with subtle tail counterweight + machined hub cap
    float needleAng = lerp(a0, a1, saturate(normVal));
    float2 nd = dialDir(needleAng);
    float dNeedle = sdSegment(q, -nd * (innerR * 0.18), nd * (innerR * 0.78));
    float nThick = innerR * 0.036;
    float nShadow = 1.0 - smoothstep(nThick * 0.6, nThick * 2.2, sdSegment(q - float2(0.005, -0.005), -nd * (innerR * 0.16), nd * (innerR * 0.76)));
    col *= (1.0 - nShadow * 0.45 * faceMask);
    float nCov = 1.0 - smoothstep(nThick - aa, nThick + aa, dNeedle);
    col = lerp(col, needleCol * (0.75 + 0.55 * backlight), nCov);

    // Center hub cap
    float hubM = 1.0 - smoothstep(innerR * 0.12 - aa, innerR * 0.12 + aa, r);
    float hubRim = 1.0 - smoothstep(innerR * 0.145 - aa, innerR * 0.145 + aa, r);
    col = lerp(col, float3(0.32, 0.35, 0.38), hubRim);
    col = lerp(col, float3(0.06, 0.07, 0.08), hubM);

    // Subtle glass reflection sweep across upper-left lens
    float glassSpec = smoothstep(0.10, 0.85, (-q.x * 0.6 + q.y * 0.8) / max(innerR, 1e-4)) * faceMask;
    col += float3(0.035, 0.042, 0.052) * glassSpec;
    return col;
}

OpaqueOut ps_cab_display(VSOutput inp)
{
    OpaqueOut o;
    float2 uv = saturate(inp.rgba.rg); // (0,0)=bottom-left, (1,1)=top-right
    float  panelMode = disp0.w;        // 0 = Right Digital Monitor, 1 = Left Analog Gauge Pod
    float  rpmNorm   = saturate(disp0.x);
    float  rpmRaw    = max(disp0.y, 0.0);
    float  speedKmh  = max(disp0.z, 0.0);
    float  bktLoad   = saturate(disp1.x);
    float  hydLoad   = saturate(disp1.y);
    float  boomNorm  = saturate(disp1.z);
    float  bktPitch  = disp1.w;
    int    rangeIdx  = clamp((int)round(disp2.x), 0, 2);
    uint   flags         = (uint)round(max(disp2.y, 0.0));
    uint   redlinePacked = (flags >> 8u) & 0x3FFFu; // Optional bits 8..21: vehicle redline RPM (0 => fallback 2600)
    float  redlineRpm    = (redlinePacked >= 500u)
        ? clamp((float)redlinePacked, 500.0, 15000.0)
        : ((rpmRaw > kDefaultRedlineRpm && rpmNorm > 0.05)
            ? clamp(rpmRaw / max(rpmNorm, 0.25), kDefaultRedlineRpm, 15000.0)
            : kDefaultRedlineRpm);
    float  rpmScaleFrac  = saturate(rpmRaw / redlineRpm);
    float  fuelFrac      = saturate(disp2.z);
    float  coolNorm  = saturate(disp2.w);
    float  backlight = max(disp3.x, 0.55);
    float  timeS     = disp3.y;
    float  running   = saturate(disp3.z);
    float  aspect    = max(disp3.w, 0.5);

    bool fBicsLock = (flags & 1u)   != 0u;
    bool fFloat    = (flags & 2u)   != 0u;
    bool fAutoLvl  = (flags & 4u)   != 0u;
    bool fBrake    = (flags & 8u)   != 0u;
    bool fLights   = (flags & 16u)  != 0u;
    bool fReverse  = (flags & 32u)  != 0u;
    bool fForks    = (flags & 64u)  != 0u;
    bool fBeacon   = (flags & 128u) != 0u;
    float blink = step(0.5, frac(timeS * 2.2));

    float aa = max(max(length(ddx_fine(uv)), length(ddy_fine(uv))) * 1.15, 0.003);
    float3 col = float3(0.015, 0.020, 0.026);

    if (panelMode < 0.5)
    {
        // =====================================================================
        // PANEL 0: RIGHT A-PILLAR LIVE DIGITAL OPERATOR MONITOR
        // =====================================================================
        float dFrame = sdRoundBox(uv - 0.5, float2(0.475, 0.468), 0.035);
        float inScreen = 1.0 - smoothstep(-aa, aa, dFrame);

        // Dark charcoal outer monitor frame
        float3 bezel = float3(0.042, 0.046, 0.052);
        // Deep industrial TFT navy-slate background
        float3 tftBg = lerp(float3(0.012, 0.024, 0.036), float3(0.020, 0.038, 0.056), uv.y) * backlight;
        // Subtle faint scanline texture
        tftBg *= (0.96 + 0.04 * sin(uv.y * 220.0));
        col = lerp(bezel, tftBg, inScreen);

        if (running < 0.05)
        {
            // Engine off/flooded standby indicator dot
            float sdDot = length(uv - float2(0.88, 0.12)) - 0.022;
            col = lerp(col, float3(0.85, 0.12, 0.08) * (0.4 + 0.6 * blink), 1.0 - smoothstep(-aa, aa, sdDot));
        }
        else if (inScreen > 0.01)
        {
            // 1. Top Header Bar (v in 0.80..0.95): Range [1|2|3|R] + Digital KM/H
            float dHdr = sdRoundBox(uv - float2(0.50, 0.875), float2(0.445, 0.068), 0.015);
            col = lerp(col, float3(0.032, 0.062, 0.095) * backlight, (1.0 - smoothstep(-aa, aa, dHdr)) * 0.92);

            // Range boxes [1] [2] [3]
            [unroll]
            for (int r = 0; r < 3; ++r)
            {
                float2 rc = float2(0.115 + (float)r * 0.105, 0.875);
                float dr = sdRoundBox(uv - rc, float2(0.044, 0.048), 0.012);
                bool activeR = (!fReverse && rangeIdx == r);
                float3 rBg = activeR ? float3(0.14, 0.72, 0.92) : float3(0.045, 0.075, 0.105);
                if (fReverse && r == 0) rBg = lerp(float3(0.65, 0.10, 0.08), float3(1.15, 0.22, 0.14), blink);
                col = lerp(col, rBg * backlight, 1.0 - smoothstep(-aa, aa, dr));
                // Crisp digit 1/2/3 inside range box
                float2 dp = (uv - rc) / float2(0.046, 0.064);
                if (abs(dp.x) < 0.65 && abs(dp.y) < 0.65)
                {
                    float d7 = sdDigit7(dp, r + 1);
                    float3 dCol = activeR ? float3(0.02, 0.04, 0.06) : float3(0.42, 0.56, 0.68);
                    col = lerp(col, dCol * backlight, 1.0 - smoothstep(-aa * 8.0, aa * 8.0, d7));
                }
            }

            // Digital 2-digit KM/H readout on top-right
            float kmhCov = evalDigits2(uv, float2(0.75, 0.875), float2(0.056, 0.088), 0.014, speedKmh, aa * 10.0);
            col = lerp(col, float3(0.32, 0.96, 1.05) * backlight, kmhCov);

            // 2. Left Telemetry Card (u 0.05..0.54, v 0.21..0.77)
            float dLeft = sdRoundBox(uv - float2(0.295, 0.49), float2(0.240, 0.275), 0.018);
            col = lerp(col, float3(0.020, 0.038, 0.058) * backlight, (1.0 - smoothstep(-aa, aa, dLeft)) * 0.85);
            col = lerp(col, float3(0.10, 0.22, 0.34) * backlight, 1.0 - smoothstep(0.0, aa * 1.5, abs(dLeft)));

            // 4-Digit Live RPM Readout (v 0.57..0.73)
            float rpmDigCov = evalDigits4(uv, float2(0.125, 0.650), float2(0.072, 0.128), 0.016, rpmRaw, aa * 9.0);
            float3 rpmCol = (rpmScaleFrac > 0.90) ? float3(1.15, 0.24, 0.16)
                          : ((rpmScaleFrac > 0.77) ? float3(1.08, 0.76, 0.20) : float3(0.92, 0.98, 1.04));
            col = lerp(col, rpmCol * backlight, rpmDigCov);

            // 14-Segment RPM Bar Graph (v 0.45..0.53)
            if (uv.x > 0.075 && uv.x < 0.515 && uv.y > 0.445 && uv.y < 0.535)
            {
                float uBar = saturate((uv.x - 0.080) / 0.430);
                float segF = uBar * 14.0;
                float segIdx = floor(segF);
                float segFrac = frac(segF);
                float segThr = (segIdx + 0.5) / 14.0;
                float segBox = step(0.14, segFrac) * step(segFrac, 0.86)
                             * step(0.458, uv.y) * step(uv.y, 0.522);
                // Unified 0..redlineRpm full scale matching the analog tachometer
                float rpmBarFrac = rpmScaleFrac;
                bool litSeg = (segThr <= rpmBarFrac + 0.015);
                float3 sCol = (segThr > 0.84) ? float3(1.10, 0.20, 0.14)
                            : ((segThr > 0.64) ? float3(1.05, 0.72, 0.14) : float3(0.18, 0.90, 0.48));
                col = lerp(col, (litSeg ? sCol : float3(0.06, 0.11, 0.16)) * backlight, segBox);
            }

            // Hydraulic Load Bar (v 0.34..0.40)
            {
                float dHydBg = sdRoundBox(uv - float2(0.295, 0.370), float2(0.215, 0.028), 0.008);
                float mHydBg = 1.0 - smoothstep(-aa, aa, dHydBg);
                col = lerp(col, float3(0.05, 0.09, 0.14) * backlight, mHydBg);
                float fillW = max(0.01, hydLoad * 0.422);
                float dHydFill = sdRoundBox(uv - float2(0.084 + fillW * 0.5, 0.370), float2(fillW * 0.5, 0.022), 0.006);
                float3 hydCol = (hydLoad > 0.85) ? float3(1.12, 0.26, 0.14)
                              : ((hydLoad > 0.55) ? float3(1.02, 0.68, 0.16) : float3(0.18, 0.78, 1.02));
                col = lerp(col, hydCol * backlight, (1.0 - smoothstep(-aa, aa, dHydFill)) * step(0.02, hydLoad));
            }

            // Bucket Payload / Forks Bar (v 0.25..0.31)
            {
                float dLdBg = sdRoundBox(uv - float2(0.295, 0.278), float2(0.215, 0.028), 0.008);
                col = lerp(col, float3(0.05, 0.09, 0.14) * backlight, 1.0 - smoothstep(-aa, aa, dLdBg));
                if (fForks)
                {
                    float dFk = sdRoundBox(uv - float2(0.295, 0.278), float2(0.190, 0.016), 0.006);
                    col = lerp(col, float3(0.30, 0.62, 0.92) * backlight, 1.0 - smoothstep(-aa, aa, dFk));
                }
                else if (bktLoad > 0.015)
                {
                    float fillW = max(0.01, bktLoad * 0.422);
                    float dLdFill = sdRoundBox(uv - float2(0.084 + fillW * 0.5, 0.278), float2(fillW * 0.5, 0.022), 0.006);
                    float3 ldCol = (bktLoad > 0.90) ? float3(1.12, 0.62, 0.14) : float3(0.95, 0.76, 0.24);
                    col = lerp(col, ldCol * backlight, 1.0 - smoothstep(-aa, aa, dLdFill));
                }
            }

            // 3. Right Grade-Assist Attitude Horizon & Boom Height Ladder (u 0.56..0.95, v 0.21..0.77)
            float dRight = sdRoundBox(uv - float2(0.755, 0.49), float2(0.190, 0.275), 0.018);
            col = lerp(col, float3(0.018, 0.034, 0.052) * backlight, (1.0 - smoothstep(-aa, aa, dRight)) * 0.85);
            col = lerp(col, float3(0.10, 0.22, 0.34) * backlight, 1.0 - smoothstep(0.0, aa * 1.5, abs(dRight)));

            // Aspect-corrected Grade-Assist Horizon Circle at (0.715, 0.49)
            {
                float2 gc = float2(0.715, 0.495);
                float2 gp = float2((uv.x - gc.x) * aspect, uv.y - gc.y);
                float gr = length(gp);
                float gRad = 0.170;
                float gMask = 1.0 - smoothstep(-aa, aa, gr - gRad);
                col = lerp(col, float3(0.010, 0.022, 0.034) * backlight, gMask);
                // Outer horizon ring
                col = lerp(col, float3(0.24, 0.44, 0.62) * backlight, 1.0 - smoothstep(0.004, 0.004 + aa, abs(gr - gRad)));
                // Fixed level 0-deg reference ticks on left & right
                float dTickL = sdSegment(gp, float2(-gRad * 0.96, 0.0), float2(-gRad * 0.72, 0.0));
                float dTickR = sdSegment(gp, float2( gRad * 0.72, 0.0), float2( gRad * 0.96, 0.0));
                col = lerp(col, float3(0.45, 0.72, 0.88) * backlight, 1.0 - smoothstep(0.006, 0.006 + aa, min(dTickL, dTickR)));

                // Live rotating Bucket Cutting-Edge Pitch Indicator!
                // bktPitch > 0 = nose tipped down (dumping/biting), 0 = dead level, < 0 = curled back
                float pClamped = clamp(bktPitch, -1.1, 1.1);
                float cp = cos(pClamped), sp = sin(pClamped);
                // Rotated bucket floor segment + upturned back wall silhouette!
                float2 bHeel = float2(-0.105 * cp,  0.105 * sp);
                float2 bTip  = float2( 0.115 * cp, -0.115 * sp);
                float2 bBack = bHeel + float2(0.068 * sp, 0.068 * cp);
                float dFloor = sdSegment(gp, bHeel, bTip);
                float dWall  = sdSegment(gp, bHeel, bBack);
                float dBkt   = min(dFloor, dWall);
                bool isLevel = (abs(bktPitch) < 0.095);
                bool isDump  = (bktPitch > 0.44);
                float3 bktCol = isLevel ? float3(0.20, 1.05, 0.52)
                              : (isDump ? float3(1.15, 0.34, 0.14) : float3(1.06, 0.78, 0.18));
                col = lerp(col, bktCol * backlight, (1.0 - smoothstep(0.011, 0.011 + aa, dBkt)) * gMask);
            }

            // Vertical Boom Elevation Ladder (u 0.88..0.925, v 0.25..0.73)
            if (uv.x > 0.875 && uv.x < 0.930 && uv.y > 0.250 && uv.y < 0.735)
            {
                float vBar = saturate((uv.y - 0.260) / 0.465);
                float stepF = vBar * 10.0;
                float sIdx = floor(stepF);
                float sFrac = frac(stepF);
                float sThr = (sIdx + 0.5) / 10.0;
                float sBox = step(0.16, sFrac) * step(sFrac, 0.84)
                           * step(0.884, uv.x) * step(uv.x, 0.922);
                bool sLit = (sThr <= boomNorm + 0.03);
                float3 bCol = sLit ? lerp(float3(0.18, 0.86, 0.62), float3(0.28, 0.88, 1.08), sThr)
                                   : float3(0.06, 0.11, 0.16);
                col = lerp(col, bCol * backlight, sBox);
            }

            // 4. Bottom Annunciator Strip (v 0.05..0.17): 5 OEM Status Tiles [BICS][FLT][LVL][BRK][LGT]
            bool annOn[5];
            annOn[0] = true; // BICS always lit (red warning if locked, green OK if latched!)
            annOn[1] = fFloat;
            annOn[2] = fAutoLvl;
            annOn[3] = fBrake;
            annOn[4] = fLights || fBeacon;

            float3 annCol[5];
            annCol[0] = fBicsLock ? lerp(float3(0.65, 0.08, 0.06), float3(1.25, 0.18, 0.12), blink)
                                  : float3(0.14, 0.72, 0.36);
            annCol[1] = float3(1.08, 0.68, 0.12); // FLT amber
            annCol[2] = float3(0.18, 0.88, 0.44); // LVL emerald
            annCol[3] = float3(1.12, 0.20, 0.14); // BRK red
            annCol[4] = fBeacon ? lerp(float3(0.95, 0.55, 0.08), float3(1.22, 0.82, 0.18), blink)
                                : float3(0.24, 0.88, 1.08); // LGT cyan / beacon amber

            [unroll]
            for (int a = 0; a < 5; ++a)
            {
                float2 ac = float2(0.142 + (float)a * 0.179, 0.112);
                float da = sdRoundBox(uv - ac, float2(0.076, 0.044), 0.012);
                float ma = 1.0 - smoothstep(-aa, aa, da);
                float3 tileC = annOn[a] ? annCol[a] : float3(0.05, 0.08, 0.11);
                col = lerp(col, tileC * backlight, ma);
                // Crisp center icon pip inside active tile
                float dPip = sdRoundBox(uv - ac, float2(0.042, 0.012), 0.005);
                float3 pipC = annOn[a] ? float3(0.02, 0.03, 0.04) : float3(0.16, 0.22, 0.28);
                col = lerp(col, pipC * backlight, (1.0 - smoothstep(-aa, aa, dPip)) * ma);
            }

            // Anti-glare diagonal glass reflection
            float sheen = smoothstep(0.15, 0.90, uv.y * 0.75 - uv.x * 0.45 + 0.35) * 0.055;
            col += float3(0.55, 0.72, 0.88) * sheen * inScreen;
        }
    }
    else
    {
        // =====================================================================
        // PANEL 1: LEFT A-PILLAR ILLUMINATED ANALOG GAUGE POD (3 REAL DIALS!)
        // =====================================================================
        float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.5);
        float  halfW = 0.5 * aspect;
        float  dPanel = sdRoundBox(p, float2(halfW - 0.02, 0.48), 0.055);
        float  inPanel = 1.0 - smoothstep(-aa, aa, dPanel);

        // Dark brushed-charcoal instrument face plate
        float brush = 0.92 + 0.08 * sin(p.y * 180.0);
        float3 plateCol = float3(0.048, 0.052, 0.058) * brush;
        float3 rimCol   = float3(0.025, 0.028, 0.032);
        col = lerp(rimCol, plateCol, inPanel);
        col = lerp(col, float3(0.12, 0.13, 0.15), 1.0 - smoothstep(0.0, aa * 1.8, abs(dPanel)));

        // 4 subtle recessed corner hex bolts
        float2 bOff = float2(halfW - 0.068, 0.432);
        float boltD = length(abs(p) - bOff) - 0.022;
        col = lerp(col, float3(0.18, 0.19, 0.21), 1.0 - smoothstep(-aa, aa, boltD));

        float gaugeGlow = backlight * (0.35 + 0.65 * running);
        float3 bicsLed = fBicsLock ? lerp(float3(0.55, 0.08, 0.06), float3(1.25, 0.16, 0.10), blink)
                                   : float3(0.16, 0.88, 0.42);

        // 1. Main Analog Tachometer (0..redlineRpm unified with digital 14-segment bar, left-center)
        float tachNorm   = rpmScaleFrac;
        int   tachMajors = (redlineRpm > 5000.0) ? 9 : ((redlineRpm < 2350.0) ? 6 : 7);
        float tachRedBeg = (redlineRpm > 5000.0) ? 0.86 : 0.84;
        col = renderAnalogDial(
            col, p, float2(-0.20, 0.00), 0.40,
            tachNorm, -125.0, 125.0,
            tachMajors, tachRedBeg, 0.35, 0.72,
            float3(1.15, 0.26, 0.10), gaugeGlow, aa * 1.1,
            true, bicsLed * gaugeGlow
        );

        // 2. Upper-Right Analog Hydraulic Pressure Gauge (0..250 bar)
        col = renderAnalogDial(
            col, p, float2(0.41, 0.225), 0.205,
            saturate(0.14 + hydLoad * 0.84) * running, -115.0, 115.0,
            6, 0.82, 0.15, 0.68,
            float3(0.98, 0.88, 0.42), gaugeGlow, aa * 1.1,
            false, float3(0.0, 0.0, 0.0)
        );

        // 3. Lower-Right Analog Coolant Temp + Fuel Gauge
        col = renderAnalogDial(
            col, p, float2(0.41, -0.225), 0.205,
            lerp(0.12, coolNorm, running), -115.0, 115.0,
            5, 0.82, 0.35, 0.72,
            float3(0.32, 0.88, 1.05), gaugeGlow, aa * 1.1,
            true, lerp(float3(1.05, 0.28, 0.10), float3(0.20, 0.86, 0.42), smoothstep(0.15, 0.45, fuelFrac)) * gaugeGlow
        );
    }

    o.scene = float4(max(col, 0.0), 1.0);
    o.normalDepth = float4(normalize(inp.viewNrm), inp.linDepth);
    return o;
}
