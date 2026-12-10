// Dirt Town Vehicle Framework — Live Cab Instrumentation Shader (vf_cab_display.hlsl)
//
// Pure analytical vector/SDF SM 6.2 pixel shader supporting multi-vehicle cab profiles
// via disp0.w (panel_mode = profile * 2 + subpanel):
//   - Panel 0 (S70 Digital Monitor):
//       Live 4-digit 7-segment RPM + 14-segment bar (dynamic redlineRpm * 0.85/0.92),
//       2-digit km/h + Range [1|2|3|R], Hydraulic & Bucket/Forks bars, Grade-Assist
//       Pitch Horizon scope, Boom ladder, and 5 OEM annunciators (BICS/FLT/LVL/BRK/LGT).
//   - Panel 1 (S70 Analog Gauge Pod):
//       Aspect-true circular Tachometer (0..redlineRpm), Hydraulic Pressure dial,
//       and Coolant Temp / Fuel dual analog gauge.
//   - Panel 2 (STRATA TX240 Digital Monitor):
//       True 2200 RPM dynamic scale (amber/red at 0.86/0.94), Speed km/h + Range [1|2|3|R]
//       + Numeric Trench Depth (X.X m), Cut Load / Rock-Saw pulse bar, Hydraulic bar,
//       Conveyor Direction & Lateral Shift bar (+/-0.55 m), Side-Profile Trench & Boom
//       Schematic (ground, recessed trench depth, live boom pitch, crumber shoe, elevating cab),
//       Cab Elevation vertical gauge (+0.72 m), and 5 tiles (LOCK/DEPTH/CHAIN/CONV/LGT-BCN).
//   - Panel 3 (STRATA TX240 Analog Gauge Pod):
//       Aspect-true 0..2200 RPM Tachometer, Hydraulic/Cut-Load Pressure dial + Rock-Saw LED,
//       and Coolant Temp / Fuel dial.
//   - Panel 4 (Class-1 Baja Buggy Motorsport Digital Dash):
//       16-LED progressive F1/Baja Shift-Light RPM strip (0..8100 RPM + shift flash),
//       large 3-digit 0..199 km/h Speedometer, prominent Gear / LO / R indicator,
//       Turbo Boost bar + numeric psi (0..15.5 psi), live 4-digit RPM, Tyre Pressure (kPa),
//       Winch Status & Cable Length bar, and 5 motorsport annunciators (BRK/LGT/BAR/WNC/LO).
//
// Shares vs_main vertex stream (rgba.rg = exact interpolated quad UV in [0..1]) and renders
// inside Dirt Town's dual-MRT opaque pass (SV_Target0 HDR scene + SV_Target1 normal_depth).

cbuffer CabDisplayPS : register(b0, space3)
{
    // x = rpm_norm [0..1], y = rpm_raw (0..redline), z = speed_kmh (0..199),
    // w = panel_mode (0=S70 dig, 1=S70 ana, 2=TX240 dig, 3=TX240 ana, 4=Baja dig)
    float4 disp0;
    // S70:   x = bucket_load, y = hyd_load, z = boom_norm, w = bucket_pitch_rad
    // TX240: x = cut_load,    y = hyd_load, z = boom_norm, w = depth_norm (depth_m / 2.20)
    // Baja:  x = boost_norm,  y = tyre_kpa, z = winch_len_frac, w = winch_tension_norm
    float4 disp1;
    // x = range_idx (S70/TX240: 0..2) or gear_code (Baja: 0=N, 1..4=G1..4, 5=LO, 6=R)
    // y = flags_mask (bits 0..7) | (redline_rpm_u14 << 8)  [exact 22-bit integer in float32]
    // z = fuel_frac (S70/TX240 ana/Baja) or packed TX240 conveyor dir/run/shift (TX240 dig)
    // w = coolant_norm (S70/TX240 ana), packed TX240 cab_elev/crumber/rev/refuse (TX240 dig), or winch_len_m (Baja)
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

// Analytical crisp vector glyph SDF in normalized cell p in [-0.5..+0.5]^2 (v+ up):
//   0='R', 1='N', 2='L', 3='O', 4='<', 5='>'
float sdLetterGlyph(float2 p, int glyphId)
{
    float d = 1e5;
    float hx = 0.30;
    float hy = 0.42;
    if (glyphId == 0) // 'R'
    {
        d = min(d, sdSegment(p, float2(-hx, -hy), float2(-hx,  hy)));
        d = min(d, sdSegment(p, float2(-hx,  hy), float2( hx * 0.72,  hy)));
        d = min(d, sdSegment(p, float2( hx * 0.72,  hy), float2( hx,  hy * 0.56)));
        d = min(d, sdSegment(p, float2( hx,  hy * 0.56), float2( hx * 0.72,  0.04)));
        d = min(d, sdSegment(p, float2(-hx,  0.04), float2( hx * 0.72,  0.04)));
        d = min(d, sdSegment(p, float2( 0.02, 0.04), float2( hx, -hy)));
    }
    else if (glyphId == 1) // 'N'
    {
        d = min(d, sdSegment(p, float2(-hx, -hy), float2(-hx,  hy)));
        d = min(d, sdSegment(p, float2(-hx,  hy), float2( hx, -hy)));
        d = min(d, sdSegment(p, float2( hx, -hy), float2( hx,  hy)));
    }
    else if (glyphId == 2) // 'L'
    {
        d = min(d, sdSegment(p, float2(-hx, -hy), float2(-hx,  hy)));
        d = min(d, sdSegment(p, float2(-hx, -hy), float2( hx, -hy)));
    }
    else if (glyphId == 3) // 'O'
    {
        return sdDigit7(p, 0);
    }
    else if (glyphId == 4) // '<'
    {
        d = min(d, sdSegment(p, float2( hx * 0.78,  hy * 0.78), float2(-hx * 0.78,  0.0)));
        d = min(d, sdSegment(p, float2(-hx * 0.78,  0.0),       float2( hx * 0.78, -hy * 0.78)));
    }
    else if (glyphId == 5) // '>'
    {
        d = min(d, sdSegment(p, float2(-hx * 0.78,  hy * 0.78), float2( hx * 0.78,  0.0)));
        d = min(d, sdSegment(p, float2( hx * 0.78,  0.0),       float2(-hx * 0.78, -hy * 0.78)));
    }
    return d - 0.075;
}

// Compact annunciator tile icon SDF in p in [-0.5..+0.5]^2 (v+ up):
//   0=LOCK, 1=DEPTH, 2=CHAIN, 3=CONV, 4=LGT/BCN, 5=BRK, 6=BAR, 7=WNC, 8=LO
float sdTileIcon(float2 p, int iconId)
{
    float d = 1e5;
    if (iconId == 0) // Padlock body + shackle
    {
        d = min(d, sdRoundBox(p - float2(0.0, -0.10), float2(0.22, 0.16), 0.04));
        d = min(d, max(abs(length(p - float2(0.0, 0.12)) - 0.13) - 0.045, -p.y + 0.06));
        return d;
    }
    else if (iconId == 1) // Downward depth arrow onto horizontal trench floor
    {
        d = min(d, sdSegment(p, float2(0.0,  0.34), float2(0.0, -0.12)));
        d = min(d, sdSegment(p, float2(-0.18, 0.04), float2(0.0, -0.14)));
        d = min(d, sdSegment(p, float2( 0.18, 0.04), float2(0.0, -0.14)));
        d = min(d, sdSegment(p, float2(-0.30, -0.28), float2(0.30, -0.28)));
        return d - 0.055;
    }
    else if (iconId == 2) // Toothed trencher cutter chain bar
    {
        d = min(d, sdSegment(p, float2(-0.30, -0.22), float2(0.30, 0.22)));
        d = min(d, sdSegment(p, float2(-0.14,  0.06), float2(-0.24, 0.20)));
        d = min(d, sdSegment(p, float2( 0.06, -0.06), float2( 0.18, -0.22)));
        return d - 0.065;
    }
    else if (iconId == 3) // Double-chevron conveyor belt
    {
        d = min(d, sdSegment(p, float2(-0.28, 0.0), float2(0.28, 0.0)));
        d = min(d, sdSegment(p, float2( 0.10, 0.20), float2(0.30, 0.0)));
        d = min(d, sdSegment(p, float2( 0.10,-0.20), float2(0.30, 0.0)));
        return d - 0.055;
    }
    else if (iconId == 4) // Headlight / worklight rays
    {
        d = min(d, sdRoundBox(p - float2(-0.14, 0.0), float2(0.11, 0.18), 0.06));
        d = min(d, sdSegment(p, float2(0.06,  0.16), float2(0.30,  0.22)));
        d = min(d, sdSegment(p, float2(0.06,  0.00), float2(0.32,  0.00)));
        d = min(d, sdSegment(p, float2(0.06, -0.16), float2(0.30, -0.22)));
        return d - 0.045;
    }
    else if (iconId == 5) // Brake (!) ring
    {
        d = min(d, abs(length(p) - 0.28) - 0.05);
        d = min(d, sdSegment(p, float2(0.0, 0.16), float2(0.0, -0.03)) - 0.05);
        d = min(d, length(p - float2(0.0, -0.15)) - 0.055);
        return d;
    }
    else if (iconId == 6) // Roof LED lightbar (housing + 3 forward rays)
    {
        d = min(d, sdRoundBox(p - float2(0.0, -0.08), float2(0.36, 0.09), 0.04));
        d = min(d, sdSegment(p, float2(-0.22, 0.10), float2(-0.26, 0.28)) - 0.042);
        d = min(d, sdSegment(p, float2( 0.00, 0.10), float2( 0.00, 0.30)) - 0.042);
        d = min(d, sdSegment(p, float2( 0.22, 0.10), float2( 0.26, 0.28)) - 0.042);
        return d;
    }
    else if (iconId == 7) // Winch spool + cable line
    {
        d = min(d, abs(length(p - float2(-0.16, 0.0)) - 0.16) - 0.05);
        d = min(d, sdSegment(p, float2(0.0, 0.0), float2(0.30, 0.0)) - 0.05);
        d = min(d, sdSegment(p, float2(0.24, 0.12), float2(0.32, 0.0)) - 0.045);
        d = min(d, sdSegment(p, float2(0.24,-0.12), float2(0.32, 0.0)) - 0.045);
        return d;
    }
    else // 8 = LO
    {
        return sdLetterGlyph(p * 1.15, 2);
    }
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

float evalDigits3(float2 uv, float2 origin, float2 cellSz, float gap, float val, float aa)
{
    int iv = clamp((int)round(val), 0, 999);
    int digs[3];
    digs[0] = (iv / 100) % 10;
    digs[1] = (iv / 10)  % 10;
    digs[2] = iv % 10;

    float cov = 0.0;
    float stepX = cellSz.x + gap;
    [unroll]
    for (int i = 0; i < 3; ++i)
    {
        if (i == 0 && iv < 100) continue;
        if (i == 1 && iv < 10) continue;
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

// Render fixed-point "X.X" (0.0 .. 9.9, e.g. TX240 live trench depth in meters)
float evalFixed1(float2 uv, float2 origin, float2 cellSz, float gap, float val, float aa)
{
    int tenths = clamp((int)round(val * 10.0), 0, 99);
    int dInt = tenths / 10;
    int dDec = tenths % 10;
    float cov = 0.0;
    float dotStep = cellSz.x * 0.42 + gap;

    // Integer digit
    float2 lp0 = (uv - origin) / cellSz;
    if (abs(lp0.x) < 0.65 && abs(lp0.y) < 0.65)
    {
        cov = max(cov, 1.0 - smoothstep(-aa, aa, sdDigit7(lp0, dInt)));
    }
    // Decimal dot
    float2 dotC = origin + float2(cellSz.x * 0.50 + dotStep * 0.50, -cellSz.y * 0.36);
    float2 dp = (uv - dotC) / cellSz;
    float dDot = length(dp) - 0.095;
    cov = max(cov, 1.0 - smoothstep(-aa, aa, dDot));
    // Tenths digit
    float2 c1 = origin + float2(cellSz.x + dotStep, 0.0);
    float2 lp1 = (uv - c1) / cellSz;
    if (abs(lp1.x) < 0.65 && abs(lp1.y) < 0.65)
    {
        cov = max(cov, 1.0 - smoothstep(-aa, aa, sdDigit7(lp1, dDec)));
    }
    return cov;
}

// Render fixed-point "[X]X.X" (0.0 .. 99.9, e.g. Baja turbo boost 0.0..15.5 psi)
float evalFixed2_1(float2 uv, float2 origin, float2 cellSz, float gap, float val, float aa)
{
    int tenths = clamp((int)round(val * 10.0), 0, 999);
    int dTens = (tenths / 100) % 10;
    int dOnes = (tenths / 10)  % 10;
    int dDec  = tenths % 10;
    float cov = 0.0;
    float stepX = cellSz.x + gap;
    float dotStep = cellSz.x * 0.40 + gap;

    if (tenths >= 100)
    {
        float2 lp0 = (uv - origin) / cellSz;
        if (abs(lp0.x) < 0.65 && abs(lp0.y) < 0.65)
        {
            cov = max(cov, 1.0 - smoothstep(-aa, aa, sdDigit7(lp0, dTens)));
        }
    }
    float2 c1 = origin + float2(stepX, 0.0);
    float2 lp1 = (uv - c1) / cellSz;
    if (abs(lp1.x) < 0.65 && abs(lp1.y) < 0.65)
    {
        cov = max(cov, 1.0 - smoothstep(-aa, aa, sdDigit7(lp1, dOnes)));
    }
    float2 dotC = c1 + float2(cellSz.x * 0.50 + dotStep * 0.50, -cellSz.y * 0.36);
    float2 dp = (uv - dotC) / cellSz;
    cov = max(cov, 1.0 - smoothstep(-aa, aa, length(dp) - 0.095));

    float2 c2 = c1 + float2(cellSz.x + dotStep, 0.0);
    float2 lp2 = (uv - c2) / cellSz;
    if (abs(lp2.x) < 0.65 && abs(lp2.y) < 0.65)
    {
        cov = max(cov, 1.0 - smoothstep(-aa, aa, sdDigit7(lp2, dDec)));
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

    // Optional bottom 6 o'clock indicator LED (e.g. BICS/LOCK/ROCK status inside dial)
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
    float2 uv        = saturate(inp.rgba.rg); // (0,0)=bottom-left, (1,1)=top-right
    int    panelMode = (int)round(disp0.w);   // 0/1=S70, 2/3=TX240, 4=Baja
    float  rpmNorm   = saturate(disp0.x);
    float  rpmRaw    = max(disp0.y, 0.0);
    float  speedKmh  = max(disp0.z, 0.0);
    uint   flagsPacked   = (uint)round(max(disp2.y, 0.0));
    uint   flags         = flagsPacked & 0xFFu;
    uint   redlinePacked = (flagsPacked >> 8u) & 0x3FFFu; // Bits 8..21: vehicle redline RPM (0 => fallback 2600)
    float  redlineRpm    = (redlinePacked >= 500u)
        ? clamp((float)redlinePacked, 500.0, 15000.0)
        : ((rpmRaw > kDefaultRedlineRpm && rpmNorm > 0.05)
            ? clamp(rpmRaw / max(rpmNorm, 0.25), kDefaultRedlineRpm, 15000.0)
            : kDefaultRedlineRpm);
    float  rpmScaleFrac  = saturate(rpmRaw / redlineRpm);
    float  backlight     = max(disp3.x, 0.55);
    float  timeS         = disp3.y;
    float  running       = saturate(disp3.z);
    float  aspect        = max(disp3.w, 0.5);

    float blink     = step(0.5, frac(timeS * 2.2));
    float blinkFast = step(0.5, frac(timeS * 7.5));
    float aa        = max(max(length(ddx_fine(uv)), length(ddy_fine(uv))) * 1.15, 0.003);
    float3 col      = float3(0.015, 0.020, 0.026);

    if (panelMode == 0)
    {
        // =====================================================================
        // PANEL 0: S70 RIGHT A-PILLAR LIVE DIGITAL OPERATOR MONITOR
        // =====================================================================
        float bktLoad   = saturate(disp1.x);
        float hydLoad   = saturate(disp1.y);
        float boomNorm  = saturate(disp1.z);
        float bktPitch  = disp1.w;
        int   rangeIdx  = clamp((int)round(disp2.x), 0, 2);

        bool fBicsLock = (flags & 1u)   != 0u;
        bool fFloat    = (flags & 2u)   != 0u;
        bool fAutoLvl  = (flags & 4u)   != 0u;
        bool fBrake    = (flags & 8u)   != 0u;
        bool fLights   = (flags & 16u)  != 0u;
        bool fReverse  = (flags & 32u)  != 0u;
        bool fForks    = (flags & 64u)  != 0u;
        bool fBeacon   = (flags & 128u) != 0u;

        float dFrame = sdRoundBox(uv - 0.5, float2(0.475, 0.468), 0.035);
        float inScreen = 1.0 - smoothstep(-aa, aa, dFrame);

        float3 bezel = float3(0.042, 0.046, 0.052);
        float3 tftBg = lerp(float3(0.012, 0.024, 0.036), float3(0.020, 0.038, 0.056), uv.y) * backlight;
        tftBg *= (0.96 + 0.04 * sin(uv.y * 220.0));
        col = lerp(bezel, tftBg, inScreen);

        if (running < 0.05)
        {
            float sdDot = length(uv - float2(0.88, 0.12)) - 0.022;
            col = lerp(col, float3(0.85, 0.12, 0.08) * (0.4 + 0.6 * blink), 1.0 - smoothstep(-aa, aa, sdDot));
        }
        else if (inScreen > 0.01)
        {
            // 1. Top Header Bar (v in 0.80..0.95): Range [1|2|3|R] + Digital KM/H
            float dHdr = sdRoundBox(uv - float2(0.50, 0.875), float2(0.445, 0.068), 0.015);
            col = lerp(col, float3(0.032, 0.062, 0.095) * backlight, (1.0 - smoothstep(-aa, aa, dHdr)) * 0.92);

            [unroll]
            for (int r = 0; r < 3; ++r)
            {
                float2 rc = float2(0.115 + (float)r * 0.105, 0.875);
                float dr = sdRoundBox(uv - rc, float2(0.044, 0.048), 0.012);
                bool activeR = (!fReverse && rangeIdx == r);
                float3 rBg = activeR ? float3(0.14, 0.72, 0.92) : float3(0.045, 0.075, 0.105);
                if (fReverse && r == 0) rBg = lerp(float3(0.65, 0.10, 0.08), float3(1.15, 0.22, 0.14), blink);
                col = lerp(col, rBg * backlight, 1.0 - smoothstep(-aa, aa, dr));
                float2 dp = (uv - rc) / float2(0.046, 0.064);
                if (abs(dp.x) < 0.65 && abs(dp.y) < 0.65)
                {
                    float d7 = (fReverse && r == 0) ? sdLetterGlyph(dp, 0) : sdDigit7(dp, r + 1);
                    float3 dCol = (activeR || (fReverse && r == 0)) ? float3(0.02, 0.04, 0.06) : float3(0.42, 0.56, 0.68);
                    col = lerp(col, dCol * backlight, 1.0 - smoothstep(-aa * 8.0, aa * 8.0, d7));
                }
            }

            float kmhCov = evalDigits2(uv, float2(0.75, 0.875), float2(0.056, 0.088), 0.014, speedKmh, aa * 10.0);
            col = lerp(col, float3(0.32, 0.96, 1.05) * backlight, kmhCov);

            // 2. Left Telemetry Card (u 0.05..0.54, v 0.21..0.77)
            float dLeft = sdRoundBox(uv - float2(0.295, 0.49), float2(0.240, 0.275), 0.018);
            col = lerp(col, float3(0.020, 0.038, 0.058) * backlight, (1.0 - smoothstep(-aa, aa, dLeft)) * 0.85);
            col = lerp(col, float3(0.10, 0.22, 0.34) * backlight, 1.0 - smoothstep(0.0, aa * 1.5, abs(dLeft)));

            // 4-Digit Live RPM Readout (dynamic redlineRpm * 0.85 / 0.92 thresholds)
            float rpmDigCov = evalDigits4(uv, float2(0.125, 0.650), float2(0.072, 0.128), 0.016, rpmRaw, aa * 9.0);
            float3 rpmCol = (rpmScaleFrac > 0.92) ? float3(1.15, 0.24, 0.16)
                          : ((rpmScaleFrac > 0.85) ? float3(1.08, 0.76, 0.20) : float3(0.92, 0.98, 1.04));
            col = lerp(col, rpmCol * backlight, rpmDigCov);

            // 14-Segment RPM Bar Graph (unified 0..redlineRpm with 0.85 / 0.92 warning zones)
            if (uv.x > 0.075 && uv.x < 0.515 && uv.y > 0.445 && uv.y < 0.535)
            {
                float uBar = saturate((uv.x - 0.080) / 0.430);
                float segF = uBar * 14.0;
                float segIdx = floor(segF);
                float segFrac = frac(segF);
                float segThr = (segIdx + 0.5) / 14.0;
                float segBox = step(0.14, segFrac) * step(segFrac, 0.86)
                             * step(0.458, uv.y) * step(uv.y, 0.522);
                bool litSeg = (segThr <= rpmScaleFrac + 0.015);
                float3 sCol = (segThr > 0.92) ? float3(1.10, 0.20, 0.14)
                            : ((segThr > 0.85) ? float3(1.05, 0.72, 0.14) : float3(0.18, 0.90, 0.48));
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

            {
                float2 gc = float2(0.715, 0.495);
                float2 gp = float2((uv.x - gc.x) * aspect, uv.y - gc.y);
                float gr = length(gp);
                float gRad = 0.170;
                float gMask = 1.0 - smoothstep(-aa, aa, gr - gRad);
                col = lerp(col, float3(0.010, 0.022, 0.034) * backlight, gMask);
                col = lerp(col, float3(0.24, 0.44, 0.62) * backlight, 1.0 - smoothstep(0.004, 0.004 + aa, abs(gr - gRad)));
                float dTickL = sdSegment(gp, float2(-gRad * 0.96, 0.0), float2(-gRad * 0.72, 0.0));
                float dTickR = sdSegment(gp, float2( gRad * 0.72, 0.0), float2( gRad * 0.96, 0.0));
                col = lerp(col, float3(0.45, 0.72, 0.88) * backlight, 1.0 - smoothstep(0.006, 0.006 + aa, min(dTickL, dTickR)));

                float pClamped = clamp(bktPitch, -1.1, 1.1);
                float cp = cos(pClamped), sp = sin(pClamped);
                float2 bHeel = float2(-0.105 * cp,  0.105 * sp);
                float2 bTip  = float2( 0.115 * cp, -0.115 * sp);
                float2 bBack = bHeel + float2(0.068 * sp, 0.068 * cp);
                float dBkt   = min(sdSegment(gp, bHeel, bTip), sdSegment(gp, bHeel, bBack));
                bool isLevel = (abs(bktPitch) < 0.095);
                bool isDump  = (bktPitch > 0.44);
                float3 bktCol = isLevel ? float3(0.20, 1.05, 0.52)
                              : (isDump ? float3(1.15, 0.34, 0.14) : float3(1.06, 0.78, 0.18));
                col = lerp(col, bktCol * backlight, (1.0 - smoothstep(0.011, 0.011 + aa, dBkt)) * gMask);
            }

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
            annOn[0] = true;
            annOn[1] = fFloat;
            annOn[2] = fAutoLvl;
            annOn[3] = fBrake;
            annOn[4] = fLights || fBeacon;

            float3 annCol[5];
            annCol[0] = fBicsLock ? lerp(float3(0.65, 0.08, 0.06), float3(1.25, 0.18, 0.12), blink)
                                  : float3(0.14, 0.72, 0.36);
            annCol[1] = float3(1.08, 0.68, 0.12);
            annCol[2] = float3(0.18, 0.88, 0.44);
            annCol[3] = float3(1.12, 0.20, 0.14);
            annCol[4] = fBeacon ? lerp(float3(0.95, 0.55, 0.08), float3(1.22, 0.82, 0.18), blink)
                                : float3(0.24, 0.88, 1.08);

            [unroll]
            for (int a = 0; a < 5; ++a)
            {
                float2 ac = float2(0.142 + (float)a * 0.179, 0.112);
                float da = sdRoundBox(uv - ac, float2(0.076, 0.044), 0.012);
                float ma = 1.0 - smoothstep(-aa, aa, da);
                float3 tileC = annOn[a] ? annCol[a] : float3(0.05, 0.08, 0.11);
                col = lerp(col, tileC * backlight, ma);
                float dPip = sdRoundBox(uv - ac, float2(0.042, 0.012), 0.005);
                float3 pipC = annOn[a] ? float3(0.02, 0.03, 0.04) : float3(0.16, 0.22, 0.28);
                col = lerp(col, pipC * backlight, (1.0 - smoothstep(-aa, aa, dPip)) * ma);
            }

            float sheen = smoothstep(0.15, 0.90, uv.y * 0.75 - uv.x * 0.45 + 0.35) * 0.055;
            col += float3(0.55, 0.72, 0.88) * sheen * inScreen;
        }
    }
    else if (panelMode == 1)
    {
        // =====================================================================
        // PANEL 1: S70 LEFT A-PILLAR ILLUMINATED ANALOG GAUGE POD (3 DIALS)
        // =====================================================================
        float hydLoad   = saturate(disp1.y);
        float fuelFrac  = saturate(disp2.z);
        float coolNorm  = saturate(disp2.w);
        bool  fBicsLock = (flags & 1u) != 0u;

        float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.5);
        float  halfW = 0.5 * aspect;
        float  dPanel = sdRoundBox(p, float2(halfW - 0.02, 0.48), 0.055);
        float  inPanel = 1.0 - smoothstep(-aa, aa, dPanel);

        float brush = 0.92 + 0.08 * sin(p.y * 180.0);
        float3 plateCol = float3(0.048, 0.052, 0.058) * brush;
        float3 rimCol   = float3(0.025, 0.028, 0.032);
        col = lerp(rimCol, plateCol, inPanel);
        col = lerp(col, float3(0.12, 0.13, 0.15), 1.0 - smoothstep(0.0, aa * 1.8, abs(dPanel)));

        float2 bOff = float2(halfW - 0.068, 0.432);
        float boltD = length(abs(p) - bOff) - 0.022;
        col = lerp(col, float3(0.18, 0.19, 0.21), 1.0 - smoothstep(-aa, aa, boltD));

        float gaugeGlow = backlight * (0.35 + 0.65 * running);
        float3 bicsLed = fBicsLock ? lerp(float3(0.55, 0.08, 0.06), float3(1.25, 0.16, 0.10), blink)
                                   : float3(0.16, 0.88, 0.42);

        int tachMajors = (redlineRpm > 5000.0) ? 9 : ((redlineRpm < 2350.0) ? 6 : 7);
        col = renderAnalogDial(
            col, p, float2(-0.20, 0.00), 0.40,
            rpmScaleFrac, -125.0, 125.0,
            tachMajors, 0.85, 0.35, 0.72,
            float3(1.15, 0.26, 0.10), gaugeGlow, aa * 1.1,
            true, bicsLed * gaugeGlow
        );

        col = renderAnalogDial(
            col, p, float2(0.41, 0.225), 0.205,
            saturate(0.14 + hydLoad * 0.84) * running, -115.0, 115.0,
            6, 0.82, 0.15, 0.68,
            float3(0.98, 0.88, 0.42), gaugeGlow, aa * 1.1,
            false, float3(0.0, 0.0, 0.0)
        );

        col = renderAnalogDial(
            col, p, float2(0.41, -0.225), 0.205,
            lerp(0.12, coolNorm, running), -115.0, 115.0,
            5, 0.82, 0.35, 0.72,
            float3(0.32, 0.88, 1.05), gaugeGlow, aa * 1.1,
            true, lerp(float3(1.05, 0.28, 0.10), float3(0.20, 0.86, 0.42), smoothstep(0.15, 0.45, fuelFrac)) * gaugeGlow
        );
    }
    else if (panelMode == 2)
    {
        // =====================================================================
        // PANEL 2: STRATA TX240 DEDICATED LIVE DIGITAL TRENCHER MONITOR (1.5:1)
        // =====================================================================
        float cutLoad   = saturate(disp1.x);
        float hydLoad   = saturate(disp1.y);
        float boomNorm  = saturate(disp1.z);
        float depthNorm = saturate(disp1.w);
        float depthM    = depthNorm * 2.20;
        int   rangeIdx  = clamp((int)round(disp2.x), 0, 2);

        bool fLock      = (flags & 1u)   != 0u;
        bool fDepthHold = (flags & 2u)   != 0u;
        bool fChainOn   = (flags & 4u)   != 0u;
        bool fLights    = (flags & 16u)  != 0u;
        bool fReverse   = (flags & 32u)  != 0u;
        bool fSawRock   = (flags & 64u)  != 0u;
        bool fBeacon    = (flags & 128u) != 0u;

        // Unpack conveyor dir/running/shift from disp2.z: (running*16) + (dirCode*4) + shift01
        float convRaw   = max(disp2.z, 0.0);
        bool  fConvRun  = (convRaw >= 16.0);
        float convRem   = fConvRun ? (convRaw - 16.0) : convRaw;
        int   convCode  = clamp((int)floor(convRem * 0.25), 0, 2); // 0=OFF, 1=LEFT (+X), 2=RIGHT (-X)
        float convShift = saturate(convRem - (float)convCode * 4.0); // 0=full left (+0.55m), 0.5=center, 1=full right (-0.55m)

        // Unpack cab elevation + trencher sub-flags from disp2.w: (refused*8) + (chainRev*4) + (crumberStow*2) + cabElev01
        float wRem = max(disp2.w, 0.0);
        bool  fBoomRefused = (wRem >= 8.0); if (fBoomRefused) wRem -= 8.0;
        bool  fChainRev    = (wRem >= 4.0); if (fChainRev)    wRem -= 4.0;
        bool  fCrumberStow = (wRem >= 2.0); if (fCrumberStow) wRem -= 2.0;
        float cabElevNorm  = saturate(wRem);

        float dFrame = sdRoundBox(uv - 0.5, float2(0.478, 0.468), 0.032);
        float inScreen = 1.0 - smoothstep(-aa, aa, dFrame);

        float3 bezel = float3(0.044, 0.047, 0.052);
        float3 tftBg = lerp(float3(0.012, 0.020, 0.028), float3(0.020, 0.033, 0.046), uv.y) * backlight;
        tftBg *= (0.96 + 0.04 * sin(uv.y * 230.0));
        col = lerp(bezel, tftBg, inScreen);

        if (running < 0.05)
        {
            float sdDot = length(uv - float2(0.88, 0.12)) - 0.022;
            col = lerp(col, float3(0.88, 0.14, 0.08) * (0.4 + 0.6 * blink), 1.0 - smoothstep(-aa, aa, sdDot));
        }
        else if (inScreen > 0.01)
        {
            // 1. Top Header Bar (v in 0.81..0.945): Range [1|2|3|R] + Trench Depth [X.X m] + Speed [km/h]
            float dHdr = sdRoundBox(uv - float2(0.50, 0.878), float2(0.455, 0.066), 0.014);
            col = lerp(col, float3(0.028, 0.050, 0.074) * backlight, (1.0 - smoothstep(-aa, aa, dHdr)) * 0.94);

            // Range boxes [1] [2] [3] (or flashing [R] when reversing)
            [unroll]
            for (int r = 0; r < 3; ++r)
            {
                float2 rc = float2(0.095 + (float)r * 0.095, 0.878);
                float dr = sdRoundBox(uv - rc, float2(0.040, 0.046), 0.011);
                bool activeR = (!fReverse && rangeIdx == r);
                float3 rBg = activeR ? float3(0.95, 0.68, 0.14) : float3(0.045, 0.072, 0.098);
                if (fReverse && r == 0) rBg = lerp(float3(0.65, 0.10, 0.08), float3(1.18, 0.22, 0.14), blink);
                col = lerp(col, rBg * backlight, 1.0 - smoothstep(-aa, aa, dr));
                float2 dp = (uv - rc) / float2(0.042, 0.062);
                if (abs(dp.x) < 0.65 && abs(dp.y) < 0.65)
                {
                    float d7 = (fReverse && r == 0) ? sdLetterGlyph(dp, 0) : sdDigit7(dp, r + 1);
                    float3 dCol = (activeR || (fReverse && r == 0)) ? float3(0.02, 0.03, 0.04) : float3(0.46, 0.58, 0.68);
                    col = lerp(col, dCol * backlight, 1.0 - smoothstep(-aa * 8.0, aa * 8.0, d7));
                }
            }

            // Center Numeric Trench Depth Pill: X.X m (0.0 .. 2.2 m)
            {
                float dDepBox = sdRoundBox(uv - float2(0.515, 0.878), float2(0.142, 0.050), 0.012);
                float mDepBox = 1.0 - smoothstep(-aa, aa, dDepBox);
                col = lerp(col, float3(0.016, 0.032, 0.046) * backlight, mDepBox);
                float3 depBorder = fDepthHold ? float3(0.20, 0.92, 0.48)
                                 : ((depthM > 0.05) ? float3(0.96, 0.66, 0.16) : float3(0.16, 0.34, 0.48));
                col = lerp(col, depBorder * backlight, 1.0 - smoothstep(0.0, aa * 1.6, abs(dDepBox)));

                float depCov = evalFixed1(uv, float2(0.440, 0.878), float2(0.044, 0.078), 0.012, depthM, aa * 10.0);
                float3 depCol = fDepthHold ? float3(0.26, 1.06, 0.56)
                              : ((depthM > 0.05) ? float3(1.08, 0.80, 0.22) : float3(0.72, 0.88, 0.96));
                col = lerp(col, depCol * backlight, depCov);

                // Crisp depth-arrow marker right of X.X digits (meters indicator)
                float2 ip = (uv - float2(0.610, 0.878)) / float2(0.042, 0.064);
                if (abs(ip.x) < 0.55 && abs(ip.y) < 0.55)
                {
                    float dI = sdTileIcon(ip, 1);
                    col = lerp(col, depCol * 0.88 * backlight, 1.0 - smoothstep(-aa * 9.0, aa * 9.0, dI));
                }
            }

            // Right Digital 2-digit KM/H readout
            float kmhCov = evalDigits2(uv, float2(0.790, 0.878), float2(0.050, 0.084), 0.014, speedKmh, aa * 10.0);
            col = lerp(col, float3(0.32, 0.96, 1.06) * backlight, kmhCov);

            // 2. Left Telemetry Card (u 0.045..0.535, v 0.195..0.785)
            float dLeft = sdRoundBox(uv - float2(0.290, 0.490), float2(0.245, 0.295), 0.016);
            col = lerp(col, float3(0.018, 0.032, 0.046) * backlight, (1.0 - smoothstep(-aa, aa, dLeft)) * 0.88);
            col = lerp(col, float3(0.12, 0.24, 0.34) * backlight, 1.0 - smoothstep(0.0, aa * 1.5, abs(dLeft)));

            // 4-Digit Live RPM (calibrated strictly to dynamic redlineRpm * 0.86 / 0.94!)
            float rpmDigCov = evalDigits4(uv, float2(0.118, 0.696), float2(0.066, 0.116), 0.015, rpmRaw, aa * 9.0);
            float3 rpmCol = (rpmScaleFrac > 0.94) ? float3(1.18, 0.22, 0.14)
                          : ((rpmScaleFrac > 0.86) ? float3(1.10, 0.76, 0.16) : float3(0.94, 0.98, 1.02));
            col = lerp(col, rpmCol * backlight, rpmDigCov);

            // 14-Segment RPM Bar (0..2200 RPM dynamic scale, amber >= 0.86, red >= 0.94)
            if (uv.x > 0.068 && uv.x < 0.512 && uv.y > 0.555 && uv.y < 0.630)
            {
                float uBar = saturate((uv.x - 0.072) / 0.436);
                float segF = uBar * 14.0;
                float segIdx = floor(segF);
                float segFrac = frac(segF);
                float segThr = (segIdx + 0.5) / 14.0;
                float segBox = step(0.14, segFrac) * step(segFrac, 0.86)
                             * step(0.562, uv.y) * step(uv.y, 0.622);
                bool litSeg = (segThr <= rpmScaleFrac + 0.015);
                float3 sCol = (segThr > 0.94) ? float3(1.15, 0.18, 0.12)
                            : ((segThr > 0.86) ? float3(1.08, 0.72, 0.14) : float3(0.18, 0.90, 0.46));
                col = lerp(col, (litSeg ? sCol : float3(0.06, 0.10, 0.14)) * backlight, segBox);
            }

            // Cut Load / Rock-Saw Bar (v 0.455..0.520) — green -> amber -> vivid orange/red rock-saw pulse!
            {
                float dCutBg = sdRoundBox(uv - float2(0.290, 0.488), float2(0.218, 0.030), 0.008);
                col = lerp(col, float3(0.05, 0.08, 0.12) * backlight, 1.0 - smoothstep(-aa, aa, dCutBg));
                float effCut = fBoomRefused ? 1.0 : (fSawRock ? max(cutLoad, 0.42) : cutLoad);
                if (effCut > 0.015)
                {
                    float fillW = max(0.012, effCut * 0.428);
                    float dCutFill = sdRoundBox(uv - float2(0.076 + fillW * 0.5, 0.488), float2(fillW * 0.5, 0.023), 0.006);
                    float3 cutCol;
                    if (fBoomRefused)
                    {
                        cutCol = lerp(float3(0.75, 0.10, 0.08), float3(1.32, 0.22, 0.10), blinkFast);
                    }
                    else if (fSawRock)
                    {
                        float sawPulse = 0.5 + 0.5 * sin(timeS * 12.0 - uv.x * 28.0);
                        cutCol = lerp(float3(1.12, 0.36, 0.08), float3(1.30, 0.18, 0.08), saturate(0.45 * blink + 0.55 * sawPulse));
                    }
                    else
                    {
                        cutCol = (cutLoad > 0.80) ? float3(1.16, 0.32, 0.10)
                               : ((cutLoad > 0.50) ? float3(1.06, 0.72, 0.14) : float3(0.20, 0.92, 0.46));
                    }
                    col = lerp(col, cutCol * backlight, 1.0 - smoothstep(-aa, aa, dCutFill));
                }
            }

            // Hydraulic System Load Bar (v 0.355..0.415)
            {
                float dHydBg = sdRoundBox(uv - float2(0.290, 0.385), float2(0.218, 0.026), 0.007);
                col = lerp(col, float3(0.05, 0.08, 0.12) * backlight, 1.0 - smoothstep(-aa, aa, dHydBg));
                if (hydLoad > 0.015)
                {
                    float fillW = max(0.010, hydLoad * 0.428);
                    float dHydFill = sdRoundBox(uv - float2(0.076 + fillW * 0.5, 0.385), float2(fillW * 0.5, 0.020), 0.005);
                    float3 hydCol = (hydLoad > 0.85) ? float3(1.12, 0.24, 0.14)
                                  : ((hydLoad > 0.55) ? float3(1.04, 0.68, 0.16) : float3(0.20, 0.80, 1.04));
                    col = lerp(col, hydCol * backlight, 1.0 - smoothstep(-aa, aa, dHydFill));
                }
            }

            // Conveyor Direction [L / OFF / R] + Lateral Shift Carriage Rail (+/- 0.55 m) (v 0.225..0.320)
            {
                // Direction arrow pill (left)
                float2 dc = float2(0.118, 0.272);
                float dDirBox = sdRoundBox(uv - dc, float2(0.046, 0.042), 0.010);
                float mDirBox = 1.0 - smoothstep(-aa, aa, dDirBox);
                float3 dirBg = (convCode == 0) ? float3(0.045, 0.070, 0.095)
                             : (fConvRun ? float3(0.14, 0.76, 0.42) : float3(0.10, 0.34, 0.48));
                col = lerp(col, dirBg * backlight, mDirBox);
                float2 lp = (uv - dc) / float2(0.048, 0.056);
                if (abs(lp.x) < 0.65 && abs(lp.y) < 0.65)
                {
                    float dSym = (convCode == 1) ? sdLetterGlyph(lp, 4)
                               : ((convCode == 2) ? sdLetterGlyph(lp, 5)
                                                  : (sdSegment(lp, float2(-0.26, 0.0), float2(0.26, 0.0)) - 0.07));
                    float3 symCol = (convCode == 0) ? float3(0.32, 0.42, 0.50)
                                  : (fConvRun ? float3(0.02, 0.04, 0.03) : float3(0.75, 0.94, 1.04));
                    col = lerp(col, symCol * backlight, (1.0 - smoothstep(-aa * 8.0, aa * 8.0, dSym)) * mDirBox);
                }

                // Lateral shift carriage rail (right, -0.55..+0.55 m)
                float dRail = sdRoundBox(uv - float2(0.344, 0.272), float2(0.164, 0.020), 0.007);
                col = lerp(col, float3(0.045, 0.075, 0.110) * backlight, 1.0 - smoothstep(-aa, aa, dRail));
                // Center 0.0m reference tick
                float dMidT = sdSegment(uv, float2(0.344, 0.242), float2(0.344, 0.302));
                col = lerp(col, float3(0.30, 0.46, 0.60) * backlight, 1.0 - smoothstep(0.003, 0.003 + aa, dMidT));
                // Live sliding carriage marker
                float uCar = lerp(0.206, 0.482, convShift);
                float dCar = sdRoundBox(uv - float2(uCar, 0.272), float2(0.024, 0.032), 0.007);
                float3 carCol = fConvRun ? float3(0.24, 1.02, 0.56)
                              : ((abs(convShift - 0.5) > 0.06) ? float3(1.04, 0.74, 0.18) : float3(0.34, 0.78, 0.96));
                col = lerp(col, carCol * backlight, 1.0 - smoothstep(-aa, aa, dCar));
            }

            // 3. Right Side-Profile Trench & Boom Schematic + Cab Elevation Bar (u 0.555..0.955, v 0.195..0.785)
            float dRight = sdRoundBox(uv - float2(0.755, 0.490), float2(0.200, 0.295), 0.016);
            col = lerp(col, float3(0.016, 0.028, 0.042) * backlight, (1.0 - smoothstep(-aa, aa, dRight)) * 0.88);
            col = lerp(col, float3(0.12, 0.24, 0.34) * backlight, 1.0 - smoothstep(0.0, aa * 1.5, abs(dRight)));

            // Side-Profile Trench & Boom Schematic (u 0.568..0.870, v 0.215..0.765)
            if (uv.x > 0.564 && uv.x < 0.874 && uv.y > 0.212 && uv.y < 0.768)
            {
                float dSchBox = sdRoundBox(uv - float2(0.719, 0.490), float2(0.151, 0.274), 0.012);
                float inSch = 1.0 - smoothstep(-aa, aa, dSchBox);
                float2 sp = float2((uv.x - 0.719) * aspect, uv.y - 0.490);
                float gy = 0.055;

                // Sky & layered soil backdrop inside schematic viewport
                float3 soilCol = float3(0.082, 0.058, 0.038) * (0.90 + 0.10 * sin(sp.y * 85.0));
                float3 skyCol  = float3(0.012, 0.024, 0.038);
                float  gMask   = 1.0 - smoothstep(-aa, aa, sp.y - gy);
                float3 schCol  = lerp(skyCol, soilCol, gMask) * backlight;

                // Recessed excavated trench cut cavity below ground line
                float trDepth = depthNorm * 0.195;
                if (trDepth > 0.005)
                {
                    float2 trC = float2(-0.100, gy - trDepth * 0.5);
                    float2 trH = float2(0.112, trDepth * 0.5);
                    float dTr = sdRoundBox(sp - trC, trH, 0.008);
                    float mTr = (1.0 - smoothstep(-aa, aa, dTr)) * gMask;
                    schCol = lerp(schCol, float3(0.014, 0.018, 0.026) * backlight, mTr);
                    // Highlight trench floor line
                    float dFloor = sdSegment(sp, float2(-0.205, gy - trDepth), float2(0.008, gy - trDepth));
                    float3 flCol = fDepthHold ? float3(0.24, 1.02, 0.52) : float3(0.95, 0.68, 0.20);
                    schCol = lerp(schCol, flCol * backlight, 1.0 - smoothstep(0.005, 0.005 + aa, dFloor));
                }

                // Ground surface line
                float dGndLine = sdSegment(sp, float2(-0.215, gy), float2(0.215, gy));
                schCol = lerp(schCol, float3(0.55, 0.70, 0.44) * backlight, 1.0 - smoothstep(0.005, 0.005 + aa, dGndLine));

                // Crawler tractor side silhouette on right (+sp.x = forward nose)
                float dTrk = sdRoundBox(sp - float2(0.105, gy + 0.024), float2(0.082, 0.022), 0.018);
                schCol = lerp(schCol, float3(0.26, 0.30, 0.34) * backlight, 1.0 - smoothstep(-aa, aa, dTrk));
                float dBody = sdRoundBox(sp - float2(0.112, gy + 0.072), float2(0.072, 0.030), 0.008);
                schCol = lerp(schCol, float3(0.86, 0.64, 0.14) * backlight, 1.0 - smoothstep(-aa, aa, dBody));
                // Elevating ROPS cab box (rises live with cabElevNorm!)
                float cabY = gy + 0.124 + cabElevNorm * 0.044;
                if (cabElevNorm > 0.04)
                {
                    float dMast = sdSegment(sp, float2(0.078, gy + 0.098), float2(0.078, cabY - 0.022));
                    schCol = lerp(schCol, float3(0.32, 0.88, 1.02) * backlight, 1.0 - smoothstep(0.007, 0.007 + aa, dMast));
                }
                float dCab = sdRoundBox(sp - float2(0.078, cabY), float2(0.032, 0.024), 0.006);
                float3 cabCol = (cabElevNorm > 0.04) ? float3(0.28, 0.90, 1.04) : float3(0.54, 0.62, 0.68);
                schCol = lerp(schCol, cabCol * backlight, 1.0 - smoothstep(-aa, aa, dCab));

                // Live angled trailing trencher boom matching exact boom_pitch [-62..+16 deg]
                float boomPitch = lerp(-1.0821, 0.2793, boomNorm);
                float2 bPiv = float2(0.028, gy + 0.072);
                float2 bDir = float2(-cos(boomPitch), sin(boomPitch));
                float2 bUp  = float2(bDir.y, -bDir.x); // Upward normal perpendicular to trailing boom
                float2 bTip = bPiv + bDir * 0.215;
                float dBoom = sdSegment(sp, bPiv, bTip);
                float3 boomCol = fBoomRefused ? lerp(float3(0.75, 0.12, 0.08), float3(1.30, 0.22, 0.12), blinkFast)
                               : (fSawRock ? lerp(float3(1.12, 0.42, 0.08), float3(1.30, 0.18, 0.08), blink)
                               : (fChainRev ? float3(0.28, 0.88, 1.12)
                               : (fChainOn ? float3(1.08, 0.78, 0.16) : float3(0.56, 0.62, 0.68))));
                schCol = lerp(schCol, boomCol * backlight, 1.0 - smoothstep(0.013, 0.013 + aa, dBoom));
                // Boom tip idler nose circle
                float dNose = length(sp - bTip) - 0.018;
                schCol = lerp(schCol, boomCol * 1.10 * backlight, 1.0 - smoothstep(-aa, aa, dNose));

                // Articulated crumber shoe tick (auto-deploys below -18 deg unless stowed with B)
                float crumT = fCrumberStow ? 0.0 : smoothstep(-0.314, -0.803, boomPitch);
                float crumAng = -crumT * 0.733; // 0 deg stowed -> -42 deg deployed downward
                float cc = cos(crumAng), sc = sin(crumAng);
                float2 cDir = float2(bDir.x * cc - bDir.y * sc, bDir.x * sc + bDir.y * cc);
                float2 cPiv = lerp(bPiv, bTip, 0.52) + bUp * 0.016;
                float2 cEnd = cPiv + cDir * 0.088;
                float2 cShoe = cEnd + float2(cDir.y, -cDir.x) * (-0.022);
                float dCrum = min(sdSegment(sp, cPiv, cEnd), sdSegment(sp, cEnd, cShoe));
                float3 crumCol = fCrumberStow ? float3(0.38, 0.44, 0.50)
                               : ((crumT > 0.05) ? float3(0.24, 0.98, 0.56) : float3(0.76, 0.82, 0.88));
                schCol = lerp(schCol, crumCol * backlight, 1.0 - smoothstep(0.006, 0.006 + aa, dCrum));

                col = lerp(col, schCol, inSch);
                col = lerp(col, float3(0.18, 0.34, 0.46) * backlight, 1.0 - smoothstep(0.0, aa * 1.4, abs(dSchBox)));
            }

            // Cab Elevation Vertical Lift Indicator (+0.72 m) (u 0.886..0.942, v 0.225..0.755)
            if (uv.x > 0.880 && uv.x < 0.948 && uv.y > 0.218 && uv.y < 0.762)
            {
                float dElBg = sdRoundBox(uv - float2(0.914, 0.490), float2(0.026, 0.265), 0.008);
                col = lerp(col, float3(0.035, 0.062, 0.088) * backlight, 1.0 - smoothstep(-aa, aa, dElBg));

                float vBar = saturate((uv.y - 0.245) / 0.490);
                float stepF = vBar * 8.0;
                float sIdx = floor(stepF);
                float sFrac = frac(stepF);
                float sThr = (sIdx + 0.5) / 8.0;
                float sBox = step(0.18, sFrac) * step(sFrac, 0.82)
                           * step(0.896, uv.x) * step(uv.x, 0.932);
                bool sLit = (sThr <= cabElevNorm + 0.04) && (cabElevNorm > 0.02);
                float3 eCol = sLit ? lerp(float3(0.20, 0.84, 0.96), float3(0.28, 1.08, 0.62), sThr)
                                   : float3(0.07, 0.12, 0.17);
                col = lerp(col, eCol * backlight, sBox);

                // Sliding cab-roof marker icon on lift track
                float yMark = lerp(0.258, 0.722, cabElevNorm);
                float dMark = sdRoundBox(uv - float2(0.914, yMark), float2(0.024, 0.018), 0.005);
                float3 mCol = (cabElevNorm > 0.04) ? float3(0.32, 1.08, 0.74) : float3(0.45, 0.56, 0.64);
                col = lerp(col, mCol * backlight, 1.0 - smoothstep(-aa, aa, dMark));
            }

            // 4. Bottom Annunciator Strip (v 0.045..0.165): 5 OEM Tiles [LOCK][DEPTH][CHAIN][CONV][LGT/BCN]
            bool annOn[5];
            annOn[0] = true; // LOCK always lit (flashing red if locked, green OK if clear)
            annOn[1] = fDepthHold;
            annOn[2] = fChainOn;
            annOn[3] = (convCode != 0);
            annOn[4] = fLights || fBeacon;

            float3 annCol[5];
            annCol[0] = fLock ? lerp(float3(0.65, 0.08, 0.06), float3(1.28, 0.18, 0.12), blink)
                              : float3(0.14, 0.74, 0.36);
            annCol[1] = float3(0.18, 0.92, 0.48); // DEPTH emerald
            annCol[2] = fSawRock ? lerp(float3(1.08, 0.34, 0.08), float3(1.30, 0.18, 0.08), blink)
                      : (fChainRev ? float3(0.24, 0.88, 1.12) : float3(1.08, 0.74, 0.14)); // CHAIN amber/rock/rev
            annCol[3] = fConvRun ? float3(0.20, 0.94, 0.52) : float3(0.22, 0.64, 0.84); // CONV active/armed
            annCol[4] = fBeacon ? lerp(float3(0.96, 0.56, 0.08), float3(1.24, 0.84, 0.18), blink)
                                : float3(0.24, 0.90, 1.10); // LGT cyan / BCN amber

            int annIcons[5] = { 0, 1, 2, 3, 4 };
            [unroll]
            for (int a = 0; a < 5; ++a)
            {
                float2 ac = float2(0.136 + (float)a * 0.182, 0.105);
                float da = sdRoundBox(uv - ac, float2(0.078, 0.046), 0.012);
                float ma = 1.0 - smoothstep(-aa, aa, da);
                float3 tileC = annOn[a] ? annCol[a] : float3(0.05, 0.08, 0.11);
                col = lerp(col, tileC * backlight, ma);

                float2 ip = (uv - ac) / float2(0.068, 0.068);
                if (abs(ip.x) < 0.65 && abs(ip.y) < 0.65)
                {
                    float dIc = sdTileIcon(ip, annIcons[a]);
                    float3 icC = annOn[a] ? float3(0.02, 0.03, 0.04) : float3(0.20, 0.28, 0.34);
                    col = lerp(col, icC * backlight, (1.0 - smoothstep(-aa * 8.0, aa * 8.0, dIc)) * ma);
                }
            }

            float sheen = smoothstep(0.15, 0.90, uv.y * 0.75 - uv.x * 0.45 + 0.35) * 0.050;
            col += float3(0.55, 0.72, 0.88) * sheen * inScreen;
        }
    }
    else if (panelMode == 3)
    {
        // =====================================================================
        // PANEL 3: STRATA TX240 LEFT ANALOG GAUGE POD (0..2200 RPM, CUT/HYD, COOL/FUEL)
        // =====================================================================
        float cutLoad   = saturate(disp1.x);
        float hydLoad   = saturate(disp1.y);
        float fuelFrac  = saturate(disp2.z);
        float coolNorm  = saturate(disp2.w);
        bool  fLock     = (flags & 1u)  != 0u;
        bool  fSawRock  = (flags & 64u) != 0u;

        float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.5);
        float  halfW = 0.5 * aspect;
        float  dPanel = sdRoundBox(p, float2(halfW - 0.02, 0.48), 0.055);
        float  inPanel = 1.0 - smoothstep(-aa, aa, dPanel);

        float brush = 0.92 + 0.08 * sin(p.y * 180.0);
        float3 plateCol = float3(0.044, 0.048, 0.054) * brush;
        float3 rimCol   = float3(0.022, 0.025, 0.030);
        col = lerp(rimCol, plateCol, inPanel);
        col = lerp(col, float3(0.13, 0.14, 0.16), 1.0 - smoothstep(0.0, aa * 1.8, abs(dPanel)));

        float2 bOff = float2(halfW - 0.068, 0.432);
        float boltD = length(abs(p) - bOff) - 0.022;
        col = lerp(col, float3(0.19, 0.20, 0.22), 1.0 - smoothstep(-aa, aa, boltD));

        float gaugeGlow = backlight * (0.35 + 0.65 * running);
        float3 lockLed = fLock ? lerp(float3(0.55, 0.08, 0.06), float3(1.25, 0.16, 0.10), blink)
                               : float3(0.16, 0.88, 0.42);

        // 1. Main Analog Tachometer (0..2200 RPM via dynamic redlineRpm, redline arc at 0.86)
        col = renderAnalogDial(
            col, p, float2(-0.20, 0.00), 0.40,
            rpmScaleFrac, -125.0, 125.0,
            6, 0.86, 0.44, 0.82,
            float3(1.15, 0.30, 0.10), gaugeGlow, aa * 1.1,
            true, lockLed * gaugeGlow
        );

        // 2. Upper-Right Hydraulic / Cut-Load Pressure Dial + Rock-Saw warning LED
        float loadDial = saturate(0.12 + max(hydLoad, cutLoad) * 0.86) * running;
        float3 loadNeedle = fSawRock ? float3(1.25, 0.28, 0.08) : float3(1.02, 0.84, 0.32);
        float3 rockLed = fSawRock ? lerp(float3(0.95, 0.32, 0.06), float3(1.30, 0.18, 0.08), blink)
                                  : float3(0.12, 0.24, 0.18);
        col = renderAnalogDial(
            col, p, float2(0.41, 0.225), 0.205,
            loadDial, -115.0, 115.0,
            6, 0.82, 0.15, 0.68,
            loadNeedle, gaugeGlow, aa * 1.1,
            true, rockLed * gaugeGlow
        );

        // 3. Lower-Right Coolant Temp + Fuel LED Dial
        col = renderAnalogDial(
            col, p, float2(0.41, -0.225), 0.205,
            lerp(0.12, coolNorm, running), -115.0, 115.0,
            5, 0.82, 0.35, 0.72,
            float3(0.32, 0.88, 1.05), gaugeGlow, aa * 1.1,
            true, lerp(float3(1.05, 0.28, 0.10), float3(0.20, 0.86, 0.42), smoothstep(0.15, 0.45, fuelFrac)) * gaugeGlow
        );
    }
    else
    {
        // =====================================================================
        // PANEL 4: CLASS-1 BAJA BUGGY MOTORSPORT DIGITAL CENTER DASH (2.37:1)
        // =====================================================================
        float boostNorm   = saturate(disp1.x);
        float boostPsi    = boostNorm * 15.5;
        float tyreKpa     = clamp(disp1.y, 0.0, 350.0);
        float winchFrac   = saturate(disp1.z);
        float winchTens   = saturate(disp1.w);
        int   gearCode    = clamp((int)round(disp2.x), 0, 6); // 0=N, 1..4=Gears, 5=LO, 6=R
        float winchLenM   = max(disp2.w, 0.0);

        bool fBrake      = (flags & 1u)  != 0u;
        bool fLights     = (flags & 2u)  != 0u;
        bool fLightbar   = (flags & 4u)  != 0u;
        bool fWinch      = (flags & 8u)  != 0u;
        bool fLowRange   = (flags & 16u) != 0u;
        bool fReverse    = (flags & 32u) != 0u;
        bool fShiftAlert = ((flags & 64u) != 0u) || (rpmScaleFrac >= 0.91);

        // Dark anodized motorsport carbon frame + pure OLED obsidian display
        float dFrame = sdRoundBox(uv - 0.5, float2(0.486, 0.468), 0.026);
        float inScreen = 1.0 - smoothstep(-aa, aa, dFrame);
        float3 bezel = float3(0.032, 0.035, 0.040);
        float3 oledBg = lerp(float3(0.008, 0.011, 0.016), float3(0.014, 0.020, 0.028), uv.y) * backlight;
        col = lerp(bezel, oledBg, inScreen);
        col = lerp(col, float3(0.11, 0.14, 0.18), 1.0 - smoothstep(0.0, aa * 1.6, abs(dFrame)));

        if (running < 0.05)
        {
            float sdDot = length(float2((uv.x - 0.92) * aspect, uv.y - 0.12)) - 0.028;
            col = lerp(col, float3(0.95, 0.14, 0.08) * (0.4 + 0.6 * blink), 1.0 - smoothstep(-aa, aa, sdDot));
        }
        else if (inScreen > 0.01)
        {
            // 1. Top F1/Baja 16-LED Progressive Shift-Light RPM Strip (0..8100 RPM, v in 0.815..0.935)
            float dRpmHdr = sdRoundBox(uv - float2(0.50, 0.875), float2(0.466, 0.060), 0.014);
            col = lerp(col, float3(0.016, 0.022, 0.032) * backlight, 1.0 - smoothstep(-aa, aa, dRpmHdr));

            if (uv.x > 0.038 && uv.x < 0.962 && uv.y > 0.820 && uv.y < 0.930)
            {
                float uStrip = saturate((uv.x - 0.042) / 0.916);
                float segF   = uStrip * 16.0;
                float segIdx = floor(segF);
                float segFr  = frac(segF);
                float segThr = (segIdx + 0.5) / 16.0;
                float ledM   = step(0.14, segFr) * step(segFr, 0.86)
                             * step(0.834, uv.y) * step(uv.y, 0.916);
                bool lit = fShiftAlert ? (blinkFast > 0.5) : (segThr <= rpmScaleFrac + 0.012);
                float3 ledCol;
                if (fShiftAlert)
                {
                    ledCol = lerp(float3(1.35, 0.16, 0.10), float3(0.30, 0.92, 1.35), step(0.5, frac(timeS * 3.75)));
                }
                else
                {
                    ledCol = (segThr > 0.78) ? float3(1.28, 0.18, 0.12)
                           : ((segThr > 0.52) ? float3(1.16, 0.76, 0.12) : float3(0.16, 1.02, 0.44));
                }
                col = lerp(col, (lit ? ledCol : float3(0.045, 0.062, 0.082)) * backlight, ledM);
            }

            // 2a. Left Telemetry Column (u 0.036..0.325, v 0.220..0.785): Turbo Boost (0..15.5 psi) + Numeric RPM
            float dLeftC = sdRoundBox(uv - float2(0.180, 0.502), float2(0.144, 0.282), 0.014);
            col = lerp(col, float3(0.014, 0.022, 0.032) * backlight, (1.0 - smoothstep(-aa, aa, dLeftC)) * 0.90);
            col = lerp(col, float3(0.10, 0.18, 0.26) * backlight, 1.0 - smoothstep(0.0, aa * 1.4, abs(dLeftC)));

            // Boost numeric XX.X psi (top-left, centered in left card)
            float bstCov = evalFixed2_1(uv, float2(0.116, 0.676), float2(0.038, 0.112), 0.009, boostPsi, aa * 9.5);
            float3 bstTxtCol = (boostNorm > 0.80) ? float3(1.22, 0.36, 0.12)
                             : ((boostNorm > 0.45) ? float3(1.10, 0.80, 0.18) : float3(0.32, 0.94, 1.12));
            col = lerp(col, bstTxtCol * backlight, bstCov);

            // 10-Segment Turbo Boost Bar (0..15.5 psi)
            if (uv.x > 0.052 && uv.x < 0.308 && uv.y > 0.515 && uv.y < 0.598)
            {
                float uB = saturate((uv.x - 0.056) / 0.248);
                float bf = uB * 10.0;
                float bi = floor(bf);
                float bfr = frac(bf);
                float bThr = (bi + 0.5) / 10.0;
                float bBox = step(0.14, bfr) * step(bfr, 0.86)
                           * step(0.525, uv.y) * step(uv.y, 0.590);
                bool bLit = (bThr <= boostNorm + 0.02) && (boostNorm > 0.02);
                float3 bCol = (bThr > 0.80) ? float3(1.24, 0.26, 0.10)
                            : ((bThr > 0.52) ? float3(1.10, 0.74, 0.14) : float3(0.20, 0.88, 1.10));
                col = lerp(col, (bLit ? bCol : float3(0.048, 0.072, 0.098)) * backlight, bBox);
            }

            // Divider line inside left card
            float dDivL = sdSegment(uv, float2(0.056, 0.482), float2(0.304, 0.482));
            col = lerp(col, float3(0.10, 0.18, 0.26) * backlight, 1.0 - smoothstep(0.002, 0.002 + aa, dDivL));

            // 4-Digit Numeric RPM (bottom-left, dead-centered in left card)
            float rpmCov = evalDigits4(uv, float2(0.098, 0.352), float2(0.044, 0.136), 0.011, rpmRaw, aa * 9.0);
            float3 rpmTxtCol = fShiftAlert ? lerp(float3(1.24, 0.22, 0.14), float3(1.20, 0.90, 0.30), blinkFast)
                             : ((rpmScaleFrac > 0.78) ? float3(1.10, 0.78, 0.18) : float3(0.92, 0.96, 1.00));
            col = lerp(col, rpmTxtCol * backlight, rpmCov);

            // 2b. Center Hero Card (u 0.340..0.660, v 0.220..0.785): 3-Digit Speedometer (0..199 km/h) + Gear/LO/R Box
            float dMidC = sdRoundBox(uv - float2(0.500, 0.502), float2(0.160, 0.282), 0.014);
            col = lerp(col, float3(0.012, 0.020, 0.030) * backlight, (1.0 - smoothstep(-aa, aa, dMidC)) * 0.92);
            col = lerp(col, float3(0.14, 0.26, 0.38) * backlight, 1.0 - smoothstep(0.0, aa * 1.5, abs(dMidC)));

            // Huge 3-Digit 7-Segment Speedometer (0..199 km/h)
            float spdCov = evalDigits3(uv, float2(0.388, 0.525), float2(0.052, 0.275), 0.011, speedKmh, aa * 8.0);
            col = lerp(col, float3(0.94, 0.99, 1.06) * backlight, spdCov);
            // Crisp cyan speed progress underline (0..130 km/h)
            float dSpdTr = sdRoundBox(uv - float2(0.452, 0.292), float2(0.094, 0.018), 0.006);
            col = lerp(col, float3(0.045, 0.075, 0.105) * backlight, 1.0 - smoothstep(-aa, aa, dSpdTr));
            float spdFrac = saturate(speedKmh / 130.0);
            if (spdFrac > 0.01)
            {
                float sw = max(0.008, spdFrac * 0.184);
                float dSpdF = sdRoundBox(uv - float2(0.360 + sw * 0.5, 0.292), float2(sw * 0.5, 0.014), 0.005);
                col = lerp(col, float3(0.24, 0.94, 1.12) * backlight, 1.0 - smoothstep(-aa, aa, dSpdF));
            }

            // Prominent Gear / LO / R Indicator Box (u 0.562..0.648, v 0.268..0.736)
            {
                float2 gc = float2(0.605, 0.502);
                float dGBox = sdRoundBox(uv - gc, float2(0.042, 0.232), 0.012);
                float mGBox = 1.0 - smoothstep(-aa, aa, dGBox);
                float3 gBg;
                float3 gFg;
                if (fReverse || gearCode == 6)
                {
                    gBg = lerp(float3(0.68, 0.10, 0.08), float3(1.22, 0.22, 0.14), blink);
                    gFg = float3(0.02, 0.03, 0.04);
                }
                else if (fLowRange || gearCode == 5)
                {
                    gBg = float3(1.06, 0.62, 0.10);
                    gFg = float3(0.02, 0.03, 0.04);
                }
                else if (gearCode == 0)
                {
                    gBg = float3(0.05, 0.12, 0.10);
                    gFg = float3(0.24, 1.02, 0.54);
                }
                else
                {
                    gBg = float3(0.04, 0.07, 0.10);
                    gFg = fShiftAlert ? float3(1.28, 0.24, 0.14) : float3(1.10, 0.86, 0.22);
                }
                col = lerp(col, gBg * backlight, mGBox);
                col = lerp(col, float3(0.28, 0.42, 0.54) * backlight, 1.0 - smoothstep(0.0, aa * 1.5, abs(dGBox)));

                if (fLowRange || gearCode == 5)
                {
                    // Crisp "LO" two-letter indicator inside tall gear box
                    float2 lpL = (uv - (gc + float2(-0.016, 0.0))) / float2(0.028, 0.160);
                    float2 lpO = (uv - (gc + float2( 0.016, 0.0))) / float2(0.028, 0.160);
                    float covLO = 0.0;
                    if (abs(lpL.x) < 0.65 && abs(lpL.y) < 0.65) covLO = max(covLO, 1.0 - smoothstep(-aa * 10.0, aa * 10.0, sdLetterGlyph(lpL, 2)));
                    if (abs(lpO.x) < 0.65 && abs(lpO.y) < 0.65) covLO = max(covLO, 1.0 - smoothstep(-aa * 10.0, aa * 10.0, sdLetterGlyph(lpO, 3)));
                    col = lerp(col, gFg * backlight, covLO * mGBox);
                }
                else
                {
                    float2 gp = (uv - gc) / float2(0.056, 0.230);
                    if (abs(gp.x) < 0.65 && abs(gp.y) < 0.65)
                    {
                        float dG = (fReverse || gearCode == 6) ? sdLetterGlyph(gp, 0)
                                 : ((gearCode == 0) ? sdLetterGlyph(gp, 1)
                                                    : sdDigit7(gp, clamp(gearCode, 1, 4)));
                        col = lerp(col, gFg * backlight, (1.0 - smoothstep(-aa * 8.0, aa * 8.0, dG)) * mGBox);
                    }
                }
            }

            // 2c. Right Telemetry Column (u 0.675..0.964, v 0.220..0.785): Tyre Pressure (kPa) + Winch Status & Cable Bar
            float dRightC = sdRoundBox(uv - float2(0.820, 0.502), float2(0.144, 0.282), 0.014);
            col = lerp(col, float3(0.014, 0.022, 0.032) * backlight, (1.0 - smoothstep(-aa, aa, dRightC)) * 0.90);
            col = lerp(col, float3(0.10, 0.18, 0.26) * backlight, 1.0 - smoothstep(0.0, aa * 1.4, abs(dRightC)));

            // Tyre Pressure 3-digit kPa (85 Dune / 115 Baja / 160 Road) + pressure bar
            float3 tyreCol = (tyreKpa < 95.0) ? float3(1.10, 0.72, 0.16)
                           : ((tyreKpa > 135.0) ? float3(0.30, 0.92, 1.12) : float3(0.22, 0.96, 0.52));
            float kpaCov = evalDigits3(uv, float2(0.773, 0.676), float2(0.038, 0.112), 0.009, tyreKpa, aa * 9.5);
            col = lerp(col, tyreCol * backlight, kpaCov);
            {
                float dTpBg = sdRoundBox(uv - float2(0.820, 0.556), float2(0.124, 0.028), 0.007);
                col = lerp(col, float3(0.048, 0.072, 0.098) * backlight, 1.0 - smoothstep(-aa, aa, dTpBg));
                float tpFrac = saturate((tyreKpa - 50.0) / 140.0);
                float fillW = max(0.012, tpFrac * 0.242);
                float dTpF = sdRoundBox(uv - float2(0.699 + fillW * 0.5, 0.556), float2(fillW * 0.5, 0.021), 0.005);
                col = lerp(col, tyreCol * backlight, 1.0 - smoothstep(-aa, aa, dTpF));
            }

            float dDivR = sdSegment(uv, float2(0.696, 0.482), float2(0.944, 0.482));
            col = lerp(col, float3(0.10, 0.18, 0.26) * backlight, 1.0 - smoothstep(0.002, 0.002 + aa, dDivR));

            // Winch Status & Cable Length Bar (0..20 m)
            {
                // Status indicator icon (left) + cable meters readout (right)
                float2 wp = (uv - float2(0.742, 0.398)) / float2(0.056, 0.096);
                if (abs(wp.x) < 0.65 && abs(wp.y) < 0.65)
                {
                    float dWi = sdTileIcon(wp, 7);
                    float3 wiCol = fWinch
                        ? ((winchTens > 0.72) ? lerp(float3(1.10, 0.62, 0.12), float3(1.28, 0.22, 0.12), blink)
                                              : float3(0.22, 1.02, 0.52))
                        : float3(0.20, 0.28, 0.36);
                    col = lerp(col, wiCol * backlight, 1.0 - smoothstep(-aa * 8.0, aa * 8.0, dWi));
                }
                if (fWinch)
                {
                    float wCov = evalDigits2(uv, float2(0.840, 0.398), float2(0.036, 0.104), 0.009, winchLenM, aa * 9.5);
                    float3 wTxtC = (winchTens > 0.72) ? float3(1.16, 0.46, 0.14) : float3(0.28, 1.04, 0.58);
                    col = lerp(col, wTxtC * backlight, wCov);
                }

                float dWnBg = sdRoundBox(uv - float2(0.820, 0.282), float2(0.124, 0.028), 0.007);
                col = lerp(col, float3(0.048, 0.072, 0.098) * backlight, 1.0 - smoothstep(-aa, aa, dWnBg));
                if (fWinch && winchFrac > 0.01)
                {
                    float fillW = max(0.012, winchFrac * 0.242);
                    float dWnF = sdRoundBox(uv - float2(0.699 + fillW * 0.5, 0.282), float2(fillW * 0.5, 0.021), 0.005);
                    float3 wnCol = (winchTens > 0.75) ? float3(1.24, 0.24, 0.12)
                                 : ((winchTens > 0.40) ? float3(1.10, 0.72, 0.14) : float3(0.22, 0.98, 0.52));
                    col = lerp(col, wnCol * backlight, 1.0 - smoothstep(-aa, aa, dWnF));
                }
            }

            // 3. Bottom Motorsport Annunciator Strip (v 0.048..0.188): [BRK][LGT][BAR][WNC][LO]
            bool annOn[5];
            annOn[0] = fBrake;
            annOn[1] = fLights;
            annOn[2] = fLightbar;
            annOn[3] = fWinch;
            annOn[4] = fLowRange;

            float3 annCol[5];
            annCol[0] = float3(1.22, 0.18, 0.12); // BRK crimson
            annCol[1] = float3(0.24, 0.92, 1.12); // LGT cyan
            annCol[2] = float3(1.24, 1.04, 0.46); // BAR warm-white LED
            annCol[3] = (winchTens > 0.75) ? lerp(float3(1.12, 0.64, 0.12), float3(1.28, 0.22, 0.12), blink)
                                           : float3(0.20, 0.98, 0.50); // WNC emerald/load
            annCol[4] = float3(1.12, 0.64, 0.12); // LO rally amber

            int annIcons[5] = { 5, 4, 6, 7, 8 };
            [unroll]
            for (int a = 0; a < 5; ++a)
            {
                float2 ac = float2(0.130 + (float)a * 0.185, 0.118);
                float da = sdRoundBox(uv - ac, float2(0.082, 0.056), 0.014);
                float ma = 1.0 - smoothstep(-aa, aa, da);
                float3 tileC = annOn[a] ? annCol[a] : float3(0.036, 0.050, 0.068);
                col = lerp(col, tileC * backlight, ma);

                float2 ip = (uv - ac) / float2(0.056, 0.088);
                if (abs(ip.x) < 0.65 && abs(ip.y) < 0.65)
                {
                    float dIc = sdTileIcon(ip, annIcons[a]);
                    float3 icC = annOn[a] ? float3(0.02, 0.03, 0.04) : float3(0.18, 0.24, 0.30);
                    col = lerp(col, icC * backlight, (1.0 - smoothstep(-aa * 8.0, aa * 8.0, dIc)) * ma);
                }
            }

            float sheen = smoothstep(0.18, 0.92, uv.y * 0.78 - uv.x * 0.38 + 0.32) * 0.042;
            col += float3(0.55, 0.72, 0.88) * sheen * inScreen;
        }
    }

    o.scene = float4(max(col, 0.0), 1.0);
    o.normalDepth = float4(normalize(inp.viewNrm), inp.linDepth);
    return o;
}
