#pragma once
/* Dirt Town Vehicle Framework — S70 Skid-Steer Operator Controls & Articulation (vf_skidsteer_controls.h)
 *
 * Freestanding Win64-safe port of dirt-town-vehicles/include/skidsteer_controls.h (zero STL):
 *   - 5 Dirt Town-inspired control layouts (ClassicKb, FarmSimMouse, TrackLevers, PadHoldLb, DualStickIso)
 *   - 3 hydrostatic speed ranges (Creep 35% / Work 68% / Travel 100%)
 *   - 3 live tyre-pressure presets (310 / 220 / 140 kPa on S70; 115 / 85 / 160 kPa on Baja Buggy)
 *   - Boom float (N), Auto-level (J), Grade nudge (,/.), BICS lap-bar safety interlock (K),
 *     Cab door (O), Wiper (I), Work lights & amber beacon (L), Quick-Attach (Q), Horn (M)
 *   - Coaxial hydraulic cylinder & cab linkage posing applied cleanly on top of ArrangementPose
 */

#include "vf_arrangement.h"
#include "vf_blueprints.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

enum class SkidControlLayout : uint8_t {
    ClassicKb = 0u,
    FarmSimMouse = 1u,
    TrackLevers = 2u,
    PadHoldLb = 3u,
    DualStickIso = 4u,
};

enum class WiperMode : uint8_t {
    Off = 0u,
    Intermittent = 1u,
    Continuous = 2u,
};

enum class LightMode : uint8_t {
    Off = 0u,
    WorkLights = 1u,
    WorkLightsAndBeacon = 2u,
};

struct TyrePressurePreset {
    const char* label;
    float bar;
    float spring_scale; // Relative pneumatic sidewall stiffness multiplier
};

inline constexpr TyrePressurePreset kSkidSteerTyrePresets[3] = {
    {"310 kPa Haul", 3.10f, 1.00f},
    {"220 kPa Dig",  2.20f, 0.78f},
    {"140 kPa Mud",  1.40f, 0.54f},
};

inline constexpr TyrePressurePreset kBuggyTyrePresets[3] = {
    {"115 kPa Baja", 1.15f, 1.00f},
    {"85 kPa Dune",  0.85f, 0.76f},
    {"160 kPa Road", 1.60f, 1.24f},
};

inline constexpr const char* kSpeedRangeLabels[3] = {
    "1: Creep (35%)",
    "2: Work (68%)",
    "3: Travel (100%)",
};

inline constexpr float kSpeedRangeScale[3] = {0.35f, 0.68f, 1.00f};

/* Per-vehicle operator & cab state (lives inside VehicleInstance; zero-defaulted for .bss, initialized via reset_defaults()). */
struct VehicleOperatorState {
    SkidControlLayout layout = SkidControlLayout::ClassicKb;
    uint8_t speed_range_idx = 0u;
    uint8_t tyre_pressure_idx = 0u;
    uint8_t light_mode = 0u;
    uint8_t wiper_mode = 0u;
    uint8_t boom_float = 0u;
    uint8_t auto_level = 0u;
    uint8_t door_open_target = 0u;
    uint8_t lap_bar_up_target = 0u;
    uint8_t hydraulics_interlocked = 0u;
    uint8_t horn_active = 0u;
    uint8_t pad_work_latched = 0u;

    float lap_bar_rad = 0.0f;          // 0 = down (unlocked), +1.15 rad = raised (BICS locked!)
    float wiper_angle_rad = 0.0f;
    float wiper_clock_s = 0.0f;
    int8_t wiper_dir_prev = 0;
    float joy_l_pitch = 0.0f;
    float joy_l_roll = 0.0f;
    float joy_r_pitch = 0.0f;
    float joy_r_roll = 0.0f;
    float pedal_l_rad = 0.0f;
    float pedal_r_rad = 0.0f;
    float prev_lift_rad = 0.0f;

    void reset_defaults() {
        layout = SkidControlLayout::ClassicKb;
        speed_range_idx = 1u;
        tyre_pressure_idx = 0u;
        light_mode = 1u;
        wiper_mode = 0u;
        boom_float = 0u;
        auto_level = 1u;
        door_open_target = 0u;
        lap_bar_up_target = 0u;
        hydraulics_interlocked = 0u;
        horn_active = 0u;
        pad_work_latched = 0u;
        lap_bar_rad = 0.0f;
        wiper_angle_rad = 0.0f;
        wiper_clock_s = 0.0f;
        wiper_dir_prev = 0;
        joy_l_pitch = joy_l_roll = joy_r_pitch = joy_r_roll = 0.0f;
        pedal_l_rad = pedal_r_rad = 0.0f;
        prev_lift_rad = 0.0f;
    }

    static float ramp_towards(float cur, float target, float dt, float rise_s, float fall_s) {
        const bool rising = absf(target) > absf(cur);
        const float tau = maxf(0.01f, rising ? rise_s : fall_s);
        const float step = dt / tau;
        if (target > cur) return minf(target, cur + step);
        return maxf(target, cur - step);
    }

    /* Update S70 lap-bar BICS interlock, wiper sweep, and joystick/pedal visuals.
     * Returns true on wiper stroke reversal (triggers wiper_sweep SFX). */
    bool step_cab_mechanisms(float drive_cmd, float steer_cmd,
                             float boom_cmd, float bucket_cmd, float brake_cmd, float dt) {
        const float lap_goal = (lap_bar_up_target != 0u) ? (66.0f * kDegToRad) : 0.0f;
        lap_bar_rad = ramp_towards(lap_bar_rad, lap_goal, dt, 0.40f, 0.35f);
        hydraulics_interlocked = (lap_bar_rad > 0.18f) ? 1u : 0u;

        // Smooth joystick & pedal visualization in cab
        const float eff_drive  = hydraulics_interlocked ? 0.0f : drive_cmd;
        const float eff_steer  = hydraulics_interlocked ? 0.0f : steer_cmd;
        const float eff_boom   = hydraulics_interlocked ? 0.0f : boom_cmd;
        const float eff_bucket = hydraulics_interlocked ? 0.0f : bucket_cmd;
        joy_l_pitch = exp_smooth(joy_l_pitch, clampf(eff_drive, -1.0f, 1.0f) * 0.28f, 14.0f, dt);
        joy_l_roll  = exp_smooth(joy_l_roll,  clampf(eff_steer, -1.0f, 1.0f) * 0.24f, 14.0f, dt);
        joy_r_pitch = exp_smooth(joy_r_pitch, clampf(eff_boom, -1.0f, 1.0f) * 0.28f, 14.0f, dt);
        joy_r_roll  = exp_smooth(joy_r_roll,  clampf(eff_bucket, -1.0f, 1.0f) * 0.24f, 14.0f, dt);
        pedal_l_rad = exp_smooth(pedal_l_rad, clampf(brake_cmd, 0.0f, 1.0f) * 0.32f, 16.0f, dt);
        pedal_r_rad = exp_smooth(pedal_r_rad, absf(eff_drive) * 0.30f, 16.0f, dt);

        // Windshield wiper sweep (Off / Intermittent 3.5s / Continuous 1.15s)
        bool wiper_stroke_event = false;
        if (wiper_mode == static_cast<uint8_t>(WiperMode::Off)) {
            wiper_angle_rad = ramp_towards(wiper_angle_rad, 0.0f, dt, 0.45f, 0.45f);
            wiper_dir_prev = 0;
        } else {
            wiper_clock_s += dt;
            const float period = (wiper_mode == static_cast<uint8_t>(WiperMode::Continuous)) ? 1.15f : 3.50f;
            const float phase = wrap_mod(wiper_clock_s, period);
            const float sweep_dur = 0.95f;
            float goal_w = 0.0f;
            int8_t cur_dir = 0;
            if (phase < sweep_dur) {
                const float u = phase / sweep_dur; // 0..1 out and back
                goal_w = (0.5f - 0.5f * cosf_fast(u * kTwoPi)) * (72.0f * kDegToRad);
                cur_dir = (u < 0.5f) ? 1 : -1;
            }
            if (cur_dir != 0 && cur_dir != wiper_dir_prev) {
                wiper_stroke_event = true;
            }
            wiper_dir_prev = cur_dir;
            wiper_angle_rad = exp_smooth(wiper_angle_rad, goal_w, 22.0f, dt);
        }
        return wiper_stroke_event;
    }
};

/* Apply coaxial S70 hydraulic cylinders (lift & tilt barrels + rods) and cab controls
 * onto ArrangementPose after standard AnimationState::step_and_apply().
 * Runs identically for both local and remote MP skid-steers so coaxial rods NEVER pull out! */
inline void apply_skidsteer_articulation_pose(
    const ArrangementDef& def,
    float lift_up_rad,
    float bucket_dump_rad,
    const VehicleOperatorState& op,
    ArrangementPose& pose) {
    // Part indices from init_skidsteer_blueprint() (verified 1:1 with skidsteer_compact.qh4m):
    //   4=lift_cyl_rod_l, 5=lift_cyl_rod_r, 8=tilt_cyl_rod, 9=tilt_cyl_barrel,
    //   10=lift_cyl_barrel_l, 11=lift_cyl_barrel_r, 14=wiper_arm,
    //   16=joystick_l, 17=joystick_r, 18=lap_bar, 19=pedal_l, 20=pedal_r
    if (def.part_count < 26u) return;

    const SkidsteerHydraulicPose hyd = solve_skidsteer_hydraulics(lift_up_rad, bucket_dump_rad);
    const Vec3 ax_x{1.0f, 0.0f, 0.0f};
    const Vec3 ax_z{0.0f, 0.0f, 1.0f};

    pose.local_delta[10].rot = quat_from_axis_angle(ax_x, hyd.lift_barrel_rx_rad);
    pose.local_delta[11].rot = quat_from_axis_angle(ax_x, hyd.lift_barrel_rx_rad);
    pose.local_delta[4].rot  = quat_from_axis_angle(ax_x, hyd.lift_rod_local_rx_rad);
    pose.local_delta[5].rot  = quat_from_axis_angle(ax_x, hyd.lift_rod_local_rx_rad);
    pose.local_delta[9].rot  = quat_from_axis_angle(ax_x, hyd.tilt_barrel_local_rx_rad);
    pose.local_delta[8].rot  = quat_from_axis_angle(ax_x, hyd.tilt_rod_local_rx_rad);

    // Cab controls & wiper (coaxial windshield normal from skidsteer_compact.qh4m)
    pose.local_delta[14].rot = quat_from_axis_angle({0.0f, 0.26312f, 0.96476f}, op.wiper_angle_rad);
    pose.local_delta[16].rot = quat_mul(quat_from_axis_angle(ax_x, op.joy_l_pitch), quat_from_axis_angle(ax_z, op.joy_l_roll));
    pose.local_delta[17].rot = quat_mul(quat_from_axis_angle(ax_x, op.joy_r_pitch), quat_from_axis_angle(ax_z, op.joy_r_roll));
    pose.local_delta[18].rot = quat_from_axis_angle(ax_x, -op.lap_bar_rad);
    pose.local_delta[19].rot = quat_from_axis_angle(ax_x, op.pedal_l_rad);
    pose.local_delta[20].rot = quat_from_axis_angle(ax_x, op.pedal_r_rad);

    pose.evaluate(def);
}

/* Apply Baja Buggy coilover spring compression & shock articulation on top of AnimationState. */
inline void apply_buggy_suspension_pose(
    const ArrangementDef& def,
    const float wheel_comp[4],
    ArrangementPose& pose) {
    // Part indices from init_buggy_blueprint() (verified 1:1 with buggy_1seater.qh4m):
    //   FL: shock_upper=12, shock_spring=13
    //   FR: shock_upper=20, shock_spring=21
    //   RL: shock_upper=28, shock_spring=29
    //   RR: shock_upper=36, shock_spring=37
    if (def.part_count < 43u) return;
    static constexpr uint32_t kSpringIdx[4] = {13u, 21u, 29u, 37u};
    for (int w = 0; w < 4; ++w) {
        const float c = clampf(wheel_comp[w], 0.0f, 1.0f);
        // Compress coilover spring visually along Y around static 1g sag (0.41 -> 1.0x)
        const float sy = clampf(1.0f - (c - 0.41f) * 0.46f, 0.66f, 1.24f);
        pose.local_delta[kSpringIdx[w]].scale = {1.0f, sy, 1.0f};
    }
    pose.evaluate(def);
}

} // namespace dt_vf
