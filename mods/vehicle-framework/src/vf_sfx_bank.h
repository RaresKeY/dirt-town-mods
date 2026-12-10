#pragma once
/* Dirt Town Vehicle Framework — Authored Audio Bank & Spatial SFX Descriptors (vf_sfx_bank.h)
 *
 * Freestanding Win64-safe descriptors (no STL headers) for:
 *   - S70 Compact Skid-Steer: pack-owned 17-WAV `skidsteer_diesel_i4` engine bank + 15 spatial SFX
 *   - Class-1 Baja 1-Seater Buggy: pack-owned 17-WAV `utv_turbo_i3` engine bank + 12 spatial off-road SFX
 *   - STRATA TX240 Tracked Rock Trencher: pack-owned 17-WAV `tx240_diesel_i6` engine bank + 14 spatial SFX
 */

#include "dt_engine_sounds_api.h"
#include "vf_math.h"
#include <stddef.h>
#include <stdint.h>

namespace dt_vf {

inline constexpr DtEngineVoiceConfig kSkidSteerDieselI4Config = {
    950.0f,   /* idle_rpm */
    1750.0f,  /* mid_anchor_rpm */
    2550.0f,  /* high_anchor_rpm */
    2600.0f,  /* redline_rpm (unified with S70 blueprint & cab tachometer) */
    230.0f,   /* crank_rpm */
    1250.0f,  /* engage_rpm */
    2500.0f,  /* shift_rpm */
    3.60f,    /* top_speed_mps (matches scaled S70 realistic travel speed) */
    14.5f,    /* max_boost_psi */
    3.2f,     /* turbo_spool_rate */
    3.8f,     /* spool_up_rate */
    4.5f,     /* engine_brake_rate */
    DT_ENG_DT_HYDROSTATIC,
    3u,
    {2.85f, 1.47f, 1.00f, 0.0f, 0.0f, 0.0f},
    0.92f,    /* shift_up_frac */
    0.04f,    /* shift_cut_s */
    260.0f,   /* load_rpm_surge */
    1u,       /* has_cvt -> twin-pump hydrostatic whine layer (cvt_belt_ext/cab.wav) */
    1u,       /* has_turbo */
    DT_ENG_CONTACT_HEAVY_TIRES,
    0u,
};

inline constexpr DtEngineVoiceConfig kBajaUtvTurboI3Config = {
    1150.0f,  /* idle_rpm */
    3600.0f,  /* mid_anchor_rpm */
    7200.0f,  /* high_anchor_rpm */
    8100.0f,  /* redline_rpm (matches utv_turbo_i3 & Baja blueprint) */
    430.0f,   /* crank_rpm */
    2150.0f,  /* engage_rpm */
    6800.0f,  /* shift_rpm */
    35.0f,    /* top_speed_mps */
    15.5f,    /* max_boost_psi */
    6.2f,     /* turbo_spool_rate */
    10.5f,    /* spool_up_rate */
    3.4f,     /* engine_brake_rate */
    DT_ENG_DT_CVT,
    1u,
    {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f},
    0.92f,    /* shift_up_frac */
    0.18f,    /* shift_cut_s */
    0.0f,     /* load_rpm_surge */
    1u,       /* has_cvt */
    1u,       /* has_turbo */
    DT_ENG_CONTACT_OFFROAD_TIRES,
    0u,
};

inline constexpr DtEngineVoiceConfig kTx240DieselI6Config = {
    820.0f,   /* idle_rpm */
    1420.0f,  /* mid_anchor_rpm */
    2050.0f,  /* high_anchor_rpm */
    2200.0f,  /* redline_rpm (unified with TX240 blueprint & cab tachometer) */
    240.0f,   /* crank_rpm */
    1520.0f,  /* engage_rpm (muscular mid-range working diesel rumble leaving ~650 RPM load band) */
    2150.0f,  /* shift_rpm */
    2.85f,    /* top_speed_mps (TX240 v2 crawler Travel range max speed) */
    24.0f,    /* max_boost_psi */
    3.4f,     /* turbo_spool_rate */
    3.6f,     /* spool_up_rate */
    2.8f,     /* engine_brake_rate */
    DT_ENG_DT_HYDROSTATIC,
    2u,       /* num_gears = 2 so HydrostaticGovernor (gear 1/2) activates rev_limiter_pop governor bark */
    {2.85f, 1.47f, 1.00f, 0.0f, 0.0f, 0.0f},
    0.92f,    /* shift_up_frac */
    0.04f,    /* shift_cut_s */
    580.0f,   /* load_rpm_surge (unmistakable governor roar up to 2,200 RPM under clay/rock/tree cut load) */
    1u,       /* has_cvt -> twin-pump hydrostatic whine layer (cvt_belt_ext/cab.wav) */
    1u,       /* has_turbo */
    DT_ENG_CONTACT_STEEL_TRACKS,
    0u,
};

struct VfSfxCueDesc {
    const char* id;
    const char* rel_path;
    const char* emitter_part;
    float emitter_offset_m[3];
    float gain;
    float min_dist_m;
    float max_dist_m;
    uint8_t loop;
};

// Emitter offsets scaled by kS70Scale (0.86x) so every 3D SFX source sits inside the scaled S70 chassis.
inline constexpr uint32_t kSkidSteerSfxCount = 15u;
inline constexpr VfSfxCueDesc kSkidSteerSfxCues[kSkidSteerSfxCount] = {
    {"hyd_boom_raise",           "assets/audio/sfx/skidsteer/hyd_boom_raise_loop.wav",      "lift_arms",       { 0.000f, -0.258f,  0.301f}, 0.42f, 2.0f, 28.0f, 1u},
    {"hyd_boom_lower",           "assets/audio/sfx/skidsteer/hyd_boom_lower_loop.wav",      "lift_arms",       { 0.000f, -0.258f,  0.301f}, 0.36f, 2.0f, 24.0f, 1u},
    {"hyd_bucket_tilt",          "assets/audio/sfx/skidsteer/hyd_bucket_tilt_loop.wav",     "tilt_cyl_barrel", { 0.000f,  0.000f,  0.129f}, 0.40f, 2.0f, 24.0f, 1u},
    {"hyd_relief_stall",         "assets/audio/sfx/skidsteer/hyd_relief_stall_loop.wav",    "chassis",         { 0.000f,  0.731f, -0.516f}, 0.48f, 2.0f, 30.0f, 1u},
    {"bucket_scrape_dirt",       "assets/audio/sfx/skidsteer/bucket_scrape_dirt_loop.wav",  "bucket",          { 0.000f, -0.344f,  0.731f}, 0.56f, 2.5f, 36.0f, 1u},
    {"bucket_slam_ground",       "assets/audio/sfx/skidsteer/bucket_slam_ground.wav",       "bucket",          { 0.000f, -0.344f,  0.602f}, 0.88f, 3.0f, 55.0f, 0u},
    {"bucket_clonk_stop",        "assets/audio/sfx/skidsteer/bucket_clonk_stop.wav",        "quick_attach",    { 0.000f,  0.000f,  0.043f}, 0.78f, 2.5f, 42.0f, 0u},
    {"bucket_quick_attach_lock", "assets/audio/sfx/skidsteer/bucket_quick_attach_lock.wav", "quick_attach",    { 0.000f,  0.000f,  0.043f}, 0.74f, 2.0f, 32.0f, 0u},
    {"cab_door_open",            "assets/audio/sfx/skidsteer/cab_door_open.wav",            "cab_door",        {-0.430f,  0.000f,  0.000f}, 0.65f, 1.5f, 18.0f, 0u},
    {"cab_door_close",           "assets/audio/sfx/skidsteer/cab_door_close.wav",           "cab_door",        {-0.430f,  0.000f,  0.000f}, 0.72f, 1.5f, 20.0f, 0u},
    {"lap_bar_latch",            "assets/audio/sfx/skidsteer/lap_bar_latch.wav",            "lap_bar",         { 0.000f,  0.000f,  0.387f}, 0.58f, 1.0f, 12.0f, 0u},
    {"wiper_sweep",              "assets/audio/sfx/skidsteer/wiper_sweep.wav",              "wiper_arm",       { 0.000f, -0.215f,  0.000f}, 0.45f, 1.0f, 12.0f, 0u},
    {"backup_alarm_beep",        "assets/audio/sfx/skidsteer/backup_alarm_beep_loop.wav",   "chassis",         { 0.000f,  1.161f, -1.221f}, 0.52f, 3.0f, 52.0f, 1u},
    {"skidsteer_horn",           "assets/audio/sfx/skidsteer/skidsteer_horn.wav",           "chassis",         { 0.000f,  0.774f,  0.817f}, 0.82f, 3.5f, 65.0f, 0u},
    {"tyre_air_deflate",         "assets/audio/sfx/skidsteer/tyre_air_deflate.wav",         "wheel_fl",        { 0.000f,  0.000f,  0.000f}, 0.62f, 1.5f, 20.0f, 0u},
};

inline constexpr uint32_t kBuggySfxCount = 12u;
inline constexpr VfSfxCueDesc kBuggySfxCues[kBuggySfxCount] = {
    {"susp_compress_light", "assets/audio/sfx/buggy/buggy_susp_compress_light.wav", "tub_chassis", { 0.00f, 0.45f,  0.40f}, 0.58f, 2.0f, 28.0f, 0u},
    {"susp_bottom_out",     "assets/audio/sfx/buggy/buggy_susp_bottom_out.wav",     "tub_chassis", { 0.00f, 0.35f,  0.00f}, 0.92f, 3.0f, 55.0f, 0u},
    {"susp_rebound_clack",  "assets/audio/sfx/buggy/buggy_susp_rebound_clack.wav",  "tub_chassis", { 0.00f, 0.45f,  0.40f}, 0.62f, 2.0f, 26.0f, 0u},
    {"skid_gravel",         "assets/audio/sfx/buggy/buggy_skid_gravel_loop.wav",    "tub_chassis", { 0.00f, 0.25f, -0.60f}, 0.58f, 2.5f, 45.0f, 1u},
    {"skid_dirt",           "assets/audio/sfx/buggy/buggy_skid_dirt_loop.wav",      "tub_chassis", { 0.00f, 0.25f, -0.60f}, 0.54f, 2.5f, 40.0f, 1u},
    {"turbo_flutter_bov",   "assets/audio/sfx/buggy/buggy_turbo_flutter_bov.wav",   "tub_chassis", { 0.00f, 0.62f, -0.82f}, 0.78f, 2.5f, 48.0f, 0u},
    {"handbrake_click",     "assets/audio/sfx/buggy/buggy_handbrake_click.wav",     "tub_chassis", {-0.22f, 0.55f,  0.10f}, 0.62f, 1.0f, 14.0f, 0u},
    {"gear_shift_clunk",    "assets/audio/sfx/buggy/buggy_gear_shift_clunk.wav",    "tub_chassis", {-0.18f, 0.52f,  0.05f}, 0.68f, 1.5f, 18.0f, 0u},
    {"radiator_fan",        "assets/audio/sfx/buggy/buggy_radiator_fan_loop.wav",   "fan_left",    { 0.00f, 0.00f,  0.00f}, 0.34f, 1.5f, 22.0f, 1u},
    {"chassis_impact",      "assets/audio/sfx/buggy/buggy_chassis_impact.wav",      "tub_chassis", { 0.00f, 0.45f,  0.35f}, 0.88f, 3.0f, 52.0f, 0u},
    {"buggy_horn",          "assets/audio/sfx/buggy/buggy_horn.wav",                "tub_chassis", { 0.00f, 0.65f,  1.15f}, 0.82f, 3.5f, 65.0f, 0u},
    {"tyre_air_deflate",    "assets/audio/sfx/buggy/buggy_tyre_air_deflate.wav",    "wheel_fl",    { 0.00f, 0.00f,  0.00f}, 0.60f, 1.5f, 20.0f, 0u},
};

inline constexpr uint32_t kTx240SfxCount = 14u;
inline constexpr VfSfxCueDesc kTx240SfxCues[kTx240SfxCount] = {
    {"chain_spin_idle",     "assets/audio/sfx/tx240/chain_spin_idle_loop.wav",     "boom_assembly",      { 0.000f,  0.000f, -1.950f}, 0.44f, 2.5f, 42.0f, 1u},
    {"chain_dig_earth",     "assets/audio/sfx/tx240/chain_dig_earth_loop.wav",     "boom_assembly",      { 0.000f, -0.100f, -3.100f}, 0.58f, 3.0f, 56.0f, 1u},
    {"chain_clutch_engage", "assets/audio/sfx/tx240/chain_clutch_engage.wav",      "boom_head_sprocket", { 0.000f,  0.000f,  0.000f}, 0.80f, 2.5f, 42.0f, 0u},
    {"conveyor_belt",       "assets/audio/sfx/tx240/conveyor_belt_loop.wav",       "conveyor_frame",     { 0.000f,  0.340f,  0.000f}, 0.42f, 2.5f, 38.0f, 1u},
    {"hyd_boom_raise",      "assets/audio/sfx/tx240/hyd_boom_raise_loop.wav",      "lift_cyl_barrel_l",  { 0.000f, -0.150f, -0.550f}, 0.42f, 2.0f, 30.0f, 1u},
    {"hyd_boom_lower",      "assets/audio/sfx/tx240/hyd_boom_lower_loop.wav",      "lift_cyl_barrel_l",  { 0.000f, -0.150f, -0.550f}, 0.36f, 2.0f, 26.0f, 1u},
    {"hyd_relief_stall",    "assets/audio/sfx/tx240/hyd_relief_stall_loop.wav",    "chassis",            {-0.620f,  1.920f, -1.290f}, 0.48f, 2.5f, 34.0f, 1u},
    {"boom_ground_thud",    "assets/audio/sfx/tx240/boom_ground_thud.wav",         "boom_assembly",      { 0.000f, -0.150f, -3.650f}, 0.88f, 3.5f, 62.0f, 0u},
    {"cab_door_open",       "assets/audio/sfx/tx240/cab_door_open.wav",            "cab_door",           { 0.000f,  0.000f, -0.550f}, 0.65f, 1.5f, 18.0f, 0u},
    {"cab_door_close",      "assets/audio/sfx/tx240/cab_door_close.wav",           "cab_door",           { 0.000f,  0.000f, -0.550f}, 0.72f, 1.5f, 20.0f, 0u},
    {"safety_lock_latch",   "assets/audio/sfx/tx240/safety_lock_latch.wav",        "safety_lock_bar",    { 0.000f,  0.000f,  0.200f}, 0.58f, 1.0f, 12.0f, 0u},
    {"wiper_sweep",         "assets/audio/sfx/tx240/wiper_sweep.wav",              "wiper_front",        {-0.200f,  0.250f,  0.000f}, 0.45f, 1.0f, 12.0f, 0u},
    {"backup_alarm_beep",   "assets/audio/sfx/tx240/backup_alarm_beep_loop.wav",   "chassis",            { 0.000f,  1.750f, -2.050f}, 0.52f, 3.5f, 58.0f, 1u},
    {"tx240_horn",          "assets/audio/sfx/tx240/tx240_horn.wav",               "rops_cab",           { 0.000f,  1.550f,  0.650f}, 0.85f, 4.0f, 75.0f, 0u},
};

// Runtime TOML audio configuration parsed from pack assets/audio/<pack>_audio.toml (zero CRT/STL).
struct VfSfxCueOverride {
    char id[32];
    char emitter_part[32];
    float emitter_offset_m[3];
    float gain;
    float min_dist_m;
    float max_dist_m;
    uint8_t has_gain;
    uint8_t has_min_dist;
    uint8_t has_max_dist;
    uint8_t has_emitter_part;
    uint8_t has_emitter_offset;
};

struct VfPackAudioConfig {
    static constexpr uint32_t kMaxSfxOverrides = 24u;
    char vehicle_id[32];
    char engine_profile_id[32];
    char engine_bank_dir[128];
    char engine_emitter_part[32];
    float engine_emitter_offset_m[3];
    uint8_t has_engine_emitter_part;
    uint8_t has_engine_emitter_offset;
    DtEngineVoiceConfig engine_cfg;
    uint8_t has_engine_cfg;
    uint8_t contact_kind;
    uint32_t sfx_count;
    VfSfxCueOverride sfx[kMaxSfxOverrides];
};

namespace detail_toml {

inline bool is_ws(char c) { return c == ' ' || c == '\t' || c == '\r'; }

inline const char* skip_ws(const char* p, const char* end) {
    while (p < end && is_ws(*p)) ++p;
    return p;
}

inline bool parse_float_lit(const char* p, const char* end, float& out) {
    p = skip_ws(p, end);
    if (p >= end) return false;
    bool neg = false;
    if (*p == '-') { neg = true; ++p; }
    else if (*p == '+') { ++p; }
    if (p >= end || (*p < '0' || *p > '9')) return false;
    double val = 0.0;
    while (p < end && *p >= '0' && *p <= '9') {
        val = val * 10.0 + static_cast<double>(*p - '0');
        ++p;
    }
    if (p < end && *p == '.') {
        ++p;
        double frac = 0.1;
        while (p < end && *p >= '0' && *p <= '9') {
            val += static_cast<double>(*p - '0') * frac;
            frac *= 0.1;
            ++p;
        }
    }
    out = static_cast<float>(neg ? -val : val);
    return true;
}

inline bool parse_quoted_str(const char* p, const char* end, char* out, size_t cap) {
    p = skip_ws(p, end);
    if (p >= end || *p != '"' || !out || cap == 0u) return false;
    ++p;
    size_t n = 0u;
    while (p < end && *p != '"') {
        if (n + 1u < cap) out[n++] = *p;
        ++p;
    }
    out[n] = '\0';
    return (p < end && *p == '"');
}

inline bool parse_vec3_lit(const char* p, const char* end, float out[3]) {
    p = skip_ws(p, end);
    if (p >= end || *p != '[') return false;
    ++p;
    for (int i = 0; i < 3; ++i) {
        if (!parse_float_lit(p, end, out[i])) return false;
        while (p < end && *p != ',' && *p != ']') ++p;
        if (i < 2) {
            if (p >= end || *p != ',') return false;
            ++p;
        }
    }
    return true;
}

inline bool key_eq(const char* kb, const char* ke, const char* lit) {
    size_t i = 0u;
    while (kb + i < ke && lit[i] != '\0') {
        if (kb[i] != lit[i]) return false;
        ++i;
    }
    return (kb + i == ke) && (lit[i] == '\0');
}

} // namespace detail_toml

/* Parse a pack's *_audio.toml into VfPackAudioConfig (used at runtime for engine profile & SFX overrides). */
inline bool parse_pack_audio_toml(const char* text, size_t len, VfPackAudioConfig& out) {
    out = VfPackAudioConfig{};
    out.engine_cfg = kSkidSteerDieselI4Config;
    if (!text || len == 0u) return false;

    enum Section : uint8_t { SecRoot = 0u, SecEngine = 1u, SecSfx = 2u };
    Section sec = SecRoot;
    int32_t cur_sfx = -1;

    size_t pos = 0u;
    while (pos < len) {
        size_t line_end = pos;
        while (line_end < len && text[line_end] != '\n') ++line_end;
        const char* p = detail_toml::skip_ws(text + pos, text + line_end);
        const char* e = text + line_end;
        // Strip inline comments outside quotes
        bool in_q = false;
        for (const char* q = p; q < e; ++q) {
            if (*q == '"') in_q = !in_q;
            else if (*q == '#' && !in_q) { e = q; break; }
        }
        while (e > p && detail_toml::is_ws(*(e - 1))) --e;

        if (p < e) {
            if (*p == '[') {
                if (p + 1 < e && p[1] == '[') {
                    // [[sfx]]
                    if (e - p >= 7 && p[2] == 's' && p[3] == 'f' && p[4] == 'x') {
                        sec = SecSfx;
                        if (out.sfx_count < VfPackAudioConfig::kMaxSfxOverrides) {
                            cur_sfx = static_cast<int32_t>(out.sfx_count++);
                        } else {
                            cur_sfx = -1;
                        }
                    } else {
                        sec = SecRoot;
                        cur_sfx = -1;
                    }
                } else {
                    if (e - p >= 13 && p[1] == 'e' && p[2] == 'n' && p[3] == 'g' && p[4] == 'i'
                        && p[5] == 'n' && p[6] == 'e' && p[7] == '_') {
                        sec = SecEngine;
                    } else {
                        sec = SecRoot;
                    }
                    cur_sfx = -1;
                }
            } else {
                const char* eq = p;
                while (eq < e && *eq != '=') ++eq;
                if (eq < e) {
                    const char* ke = eq;
                    while (ke > p && detail_toml::is_ws(*(ke - 1))) --ke;
                    const char* vb = detail_toml::skip_ws(eq + 1, e);
                    if (sec == SecRoot) {
                        if (detail_toml::key_eq(p, ke, "vehicle_id")) {
                            detail_toml::parse_quoted_str(vb, e, out.vehicle_id, sizeof(out.vehicle_id));
                            if (cstr_eq(out.vehicle_id, "dt_trencher_tx240")) {
                                out.engine_cfg = kTx240DieselI6Config;
                            } else if (cstr_eq(out.vehicle_id, "dt_buggy_maverick")) {
                                out.engine_cfg = kBajaUtvTurboI3Config;
                            }
                        }
                    } else if (sec == SecEngine) {
                        float fv = 0.0f;
                        if (detail_toml::key_eq(p, ke, "profile_id")) {
                            detail_toml::parse_quoted_str(vb, e, out.engine_profile_id, sizeof(out.engine_profile_id));
                        } else if (detail_toml::key_eq(p, ke, "bank_dir")) {
                            detail_toml::parse_quoted_str(vb, e, out.engine_bank_dir, sizeof(out.engine_bank_dir));
                        } else if (detail_toml::key_eq(p, ke, "idle_rpm") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.idle_rpm = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "mid_anchor_rpm") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.mid_anchor_rpm = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "high_anchor_rpm") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.high_anchor_rpm = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "redline_rpm") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.redline_rpm = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "crank_rpm") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.crank_rpm = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "engage_rpm") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.engage_rpm = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "shift_rpm") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.shift_rpm = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "top_speed_mps") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.top_speed_mps = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "max_boost_psi") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.max_boost_psi = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "turbo_spool_rate") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.turbo_spool_rate = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "spool_up_rate") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.spool_up_rate = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "engine_brake_rate") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.engine_brake_rate = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "load_rpm_surge") && detail_toml::parse_float_lit(vb, e, fv)) {
                            out.engine_cfg.load_rpm_surge = fv; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "has_cvt")) {
                            out.engine_cfg.has_cvt = (vb < e && *vb == 't') ? 1u : 0u; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "has_turbo")) {
                            out.engine_cfg.has_turbo = (vb < e && *vb == 't') ? 1u : 0u; out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "drivetrain_kind")) {
                            char dt_buf[32]{};
                            if (detail_toml::parse_quoted_str(vb, e, dt_buf, sizeof(dt_buf))) {
                                if (cstr_eq(dt_buf, "DT_ENG_DT_HYDROSTATIC") || cstr_eq(dt_buf, "hydrostatic")) {
                                    out.engine_cfg.drivetrain_kind = DT_ENG_DT_HYDROSTATIC;
                                    out.has_engine_cfg = 1u;
                                } else if (cstr_eq(dt_buf, "DT_ENG_DT_CVT") || cstr_eq(dt_buf, "cvt")) {
                                    out.engine_cfg.drivetrain_kind = DT_ENG_DT_CVT;
                                    out.has_engine_cfg = 1u;
                                } else if (cstr_eq(dt_buf, "DT_ENG_DT_POWERSHIFT") || cstr_eq(dt_buf, "DT_ENG_DT_MANUAL")
                                           || cstr_eq(dt_buf, "DT_ENG_DT_AUTO") || cstr_eq(dt_buf, "powershift")
                                           || cstr_eq(dt_buf, "manual") || cstr_eq(dt_buf, "auto")) {
                                    out.engine_cfg.drivetrain_kind = DT_ENG_DT_POWERSHIFT;
                                    out.has_engine_cfg = 1u;
                                }
                            }
                        } else if (detail_toml::key_eq(p, ke, "num_gears") && detail_toml::parse_float_lit(vb, e, fv)) {
                            const uint32_t ng = static_cast<uint32_t>(clampf(fv, 1.0f, 6.0f) + 0.5f);
                            out.engine_cfg.num_gears = ng;
                            out.has_engine_cfg = 1u;
                        } else if (detail_toml::key_eq(p, ke, "emitter_part")) {
                            if (detail_toml::parse_quoted_str(vb, e, out.engine_emitter_part, sizeof(out.engine_emitter_part))) {
                                out.has_engine_emitter_part = 1u;
                            }
                        } else if (detail_toml::key_eq(p, ke, "emitter_offset_m")) {
                            if (detail_toml::parse_vec3_lit(vb, e, out.engine_emitter_offset_m)) {
                                out.has_engine_emitter_offset = 1u;
                            }
                        } else if (detail_toml::key_eq(p, ke, "contact_kind")) {
                            char ck_buf[24]{};
                            if (detail_toml::parse_quoted_str(vb, e, ck_buf, sizeof(ck_buf))) {
                                uint8_t ck = DT_ENG_CONTACT_AUTO;
                                if (cstr_eq(ck_buf, "moto_tires")) ck = DT_ENG_CONTACT_MOTO_TIRES;
                                else if (cstr_eq(ck_buf, "offroad_tires")) ck = DT_ENG_CONTACT_OFFROAD_TIRES;
                                else if (cstr_eq(ck_buf, "heavy_tires")) ck = DT_ENG_CONTACT_HEAVY_TIRES;
                                else if (cstr_eq(ck_buf, "rubber_tracks")) ck = DT_ENG_CONTACT_RUBBER_TRACKS;
                                else if (cstr_eq(ck_buf, "steel_tracks")) ck = DT_ENG_CONTACT_STEEL_TRACKS;
                                else if (cstr_eq(ck_buf, "none")) ck = DT_ENG_CONTACT_NONE;
                                out.contact_kind = ck;
                                out.engine_cfg.contact_kind = ck;
                            }
                        }
                    } else if (sec == SecSfx && cur_sfx >= 0) {
                        auto& ov = out.sfx[cur_sfx];
                        float fv = 0.0f;
                        if (detail_toml::key_eq(p, ke, "id")) {
                            detail_toml::parse_quoted_str(vb, e, ov.id, sizeof(ov.id));
                        } else if (detail_toml::key_eq(p, ke, "gain") && detail_toml::parse_float_lit(vb, e, fv)) {
                            ov.gain = clampf(fv, 0.0f, 2.0f); ov.has_gain = 1u;
                        } else if (detail_toml::key_eq(p, ke, "min_dist_m") && detail_toml::parse_float_lit(vb, e, fv)) {
                            ov.min_dist_m = clampf(fv, 0.25f, 100.0f); ov.has_min_dist = 1u;
                        } else if (detail_toml::key_eq(p, ke, "max_dist_m") && detail_toml::parse_float_lit(vb, e, fv)) {
                            ov.max_dist_m = clampf(fv, 1.0f, 250.0f); ov.has_max_dist = 1u;
                        } else if (detail_toml::key_eq(p, ke, "emitter_part")) {
                            if (detail_toml::parse_quoted_str(vb, e, ov.emitter_part, sizeof(ov.emitter_part))) {
                                ov.has_emitter_part = 1u;
                            }
                        } else if (detail_toml::key_eq(p, ke, "emitter_offset_m")) {
                            if (detail_toml::parse_vec3_lit(vb, e, ov.emitter_offset_m)) {
                                ov.has_emitter_offset = 1u;
                            }
                        }
                    }
                }
            }
        }
        pos = (line_end < len) ? (line_end + 1u) : len;
    }
    return out.vehicle_id[0] != '\0' || out.engine_profile_id[0] != '\0'
        || out.has_engine_cfg != 0u || out.sfx_count > 0u;
}

} // namespace dt_vf
