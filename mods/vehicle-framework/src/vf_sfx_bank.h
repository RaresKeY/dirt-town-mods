#pragma once
/* Dirt Town Vehicle Framework — Authored Audio Bank & Spatial SFX Descriptors (vf_sfx_bank.h)
 *
 * Freestanding Win64-safe descriptors (no STL headers) for:
 *   - S70 Compact Skid-Steer: custom 17-WAV `skidsteer_diesel_i4` engine bank + 15 spatial SFX
 *   - Class-1 Baja 1-Seater Buggy: built-in `utv_turbo_i3` engine bank + 12 spatial off-road SFX
 */

#include "../../../sdk/dt_engine_sounds_api.h"
#include <stdint.h>

namespace dt_vf {

inline constexpr DtEngineVoiceConfig kSkidSteerDieselI4Config = {
    950.0f,   /* idle_rpm */
    1750.0f,  /* mid_anchor_rpm */
    2550.0f,  /* high_anchor_rpm */
    2750.0f,  /* redline_rpm */
    230.0f,   /* crank_rpm */
    1250.0f,  /* engage_rpm */
    2500.0f,  /* shift_rpm */
    4.80f,    /* top_speed_mps */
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
    {0u, 0u},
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

inline constexpr uint32_t kSkidSteerSfxCount = 15u;
inline constexpr VfSfxCueDesc kSkidSteerSfxCues[kSkidSteerSfxCount] = {
    {"hyd_boom_raise",           "assets/audio/sfx/skidsteer/hyd_boom_raise_loop.wav",      "lift_arms",       { 0.00f, -0.30f,  0.35f}, 0.42f, 2.0f, 28.0f, 1u},
    {"hyd_boom_lower",           "assets/audio/sfx/skidsteer/hyd_boom_lower_loop.wav",      "lift_arms",       { 0.00f, -0.30f,  0.35f}, 0.36f, 2.0f, 24.0f, 1u},
    {"hyd_bucket_tilt",          "assets/audio/sfx/skidsteer/hyd_bucket_tilt_loop.wav",     "tilt_cyl_barrel", { 0.00f,  0.00f,  0.15f}, 0.40f, 2.0f, 24.0f, 1u},
    {"hyd_relief_stall",         "assets/audio/sfx/skidsteer/hyd_relief_stall_loop.wav",    "chassis",         { 0.00f,  0.85f, -0.60f}, 0.48f, 2.0f, 30.0f, 1u},
    {"bucket_scrape_dirt",       "assets/audio/sfx/skidsteer/bucket_scrape_dirt_loop.wav",  "bucket",          { 0.00f, -0.40f,  0.85f}, 0.56f, 2.5f, 36.0f, 1u},
    {"bucket_slam_ground",       "assets/audio/sfx/skidsteer/bucket_slam_ground.wav",       "bucket",          { 0.00f, -0.40f,  0.70f}, 0.88f, 3.0f, 55.0f, 0u},
    {"bucket_clonk_stop",        "assets/audio/sfx/skidsteer/bucket_clonk_stop.wav",        "quick_attach",    { 0.00f,  0.00f,  0.05f}, 0.78f, 2.5f, 42.0f, 0u},
    {"bucket_quick_attach_lock", "assets/audio/sfx/skidsteer/bucket_quick_attach_lock.wav", "quick_attach",    { 0.00f,  0.00f,  0.05f}, 0.74f, 2.0f, 32.0f, 0u},
    {"cab_door_open",            "assets/audio/sfx/skidsteer/cab_door_open.wav",            "cab_door",        {-0.50f,  0.00f,  0.00f}, 0.65f, 1.5f, 18.0f, 0u},
    {"cab_door_close",           "assets/audio/sfx/skidsteer/cab_door_close.wav",           "cab_door",        {-0.50f,  0.00f,  0.00f}, 0.72f, 1.5f, 20.0f, 0u},
    {"lap_bar_latch",            "assets/audio/sfx/skidsteer/lap_bar_latch.wav",            "lap_bar",         { 0.00f,  0.00f,  0.45f}, 0.58f, 1.0f, 12.0f, 0u},
    {"wiper_sweep",              "assets/audio/sfx/skidsteer/wiper_sweep.wav",              "wiper_arm",       { 0.00f, -0.25f,  0.00f}, 0.45f, 1.0f, 12.0f, 0u},
    {"backup_alarm_beep",        "assets/audio/sfx/skidsteer/backup_alarm_beep_loop.wav",   "chassis",         { 0.00f,  1.35f, -1.42f}, 0.52f, 3.0f, 52.0f, 1u},
    {"skidsteer_horn",           "assets/audio/sfx/skidsteer/skidsteer_horn.wav",           "chassis",         { 0.00f,  0.90f,  0.95f}, 0.82f, 3.5f, 65.0f, 0u},
    {"tyre_air_deflate",         "assets/audio/sfx/skidsteer/tyre_air_deflate.wav",         "wheel_fl",        { 0.00f,  0.00f,  0.00f}, 0.62f, 1.5f, 20.0f, 0u},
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

} // namespace dt_vf
