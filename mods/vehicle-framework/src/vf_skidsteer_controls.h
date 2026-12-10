#pragma once
/* Dirt Town Vehicle Framework — S70 Skid-Steer Operator Controls & Articulation (vf_skidsteer_controls.h)
 *
 * Freestanding Win64-safe port of dirt-town-vehicles/include/skidsteer_controls.h (zero STL):
 *   - 5 Dirt Town-inspired control layouts (ClassicKb, FarmSimMouse, TrackLevers, PadHoldLb, DualStickIso)
 *   - 3 hydrostatic speed ranges (Creep 35% / Work 68% / Travel 100%)
 *   - 3 live tyre-pressure presets (310 / 220 / 140 kPa on S70; 115 / 85 / 160 kPa on Baja Buggy)
 *   - Boom float (N), Auto-level (J), Grade follow (Y), Grade nudge (,/.), BICS lap-bar safety interlock (K),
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

inline const char* skid_layout_name(SkidControlLayout l) {
    static constexpr const char* kNames[5] = {
        "Layout: DirtTown Dozer",
        "Layout: FarmSim Mouse",
        "Layout: Track Levers",
        "Layout: Pad Hold LB",
        "Layout: Dual-Stick ISO",
    };
    const uint8_t idx = static_cast<uint8_t>(l);
    return kNames[idx < 5u ? idx : 0u];
}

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
    uint8_t grade_follow = 0u;
    uint8_t door_open_target = 0u;
    uint8_t lap_bar_up_target = 0u;
    uint8_t hydraulics_interlocked = 0u;
    uint8_t horn_active = 0u;
    uint8_t roof_lightbar_on = 1u;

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
    // Time-based warning beacon clock & rotor phase (decoupled from render-FPS sim_tick, gated on light_mode >= 2)
    float beacon_clock_s = 0.0f;
    float beacon_phase_rad = 0.0f;
    // Air-ride operator seat suspension (stepped at fixed 120 Hz and interpolated for display)
    float seat_heave_m = 0.0f;
    float prev_seat_heave_m = 0.0f;
    float seat_heave_vel = 0.0f;
    float filtered_chassis_accel_y = 0.0f;

    void reset_defaults() {
        layout = SkidControlLayout::ClassicKb;
        speed_range_idx = 1u;
        tyre_pressure_idx = 0u;
        light_mode = 1u;
        wiper_mode = 0u;
        boom_float = 0u;
        auto_level = 1u;
        grade_follow = 0u;
        door_open_target = 0u;
        lap_bar_up_target = 0u;
        hydraulics_interlocked = 0u;
        horn_active = 0u;
        roof_lightbar_on = 1u;
        lap_bar_rad = 0.0f;
        wiper_angle_rad = 0.0f;
        wiper_clock_s = 0.0f;
        wiper_dir_prev = 0;
        joy_l_pitch = joy_l_roll = joy_r_pitch = joy_r_roll = 0.0f;
        pedal_l_rad = pedal_r_rad = 0.0f;
        prev_lift_rad = 0.0f;
        beacon_clock_s = 0.0f;
        beacon_phase_rad = 0.0f;
        seat_heave_m = 0.0f;
        prev_seat_heave_m = 0.0f;
        seat_heave_vel = 0.0f;
        filtered_chassis_accel_y = 0.0f;
    }

    /* Step air-ride seat suspension spring-damper at fixed substep dt from low-pass filtered vertical accel. */
    void step_seat_suspension(float chassis_accel_y, float dt) {
        if (!isfinite_f(dt) || dt <= 0.0f) return;
        const float sdt = clampf(dt, 1e-5f, 0.05f);
        prev_seat_heave_m = seat_heave_m;
        constexpr float kOmega = kTwoPi * 1.6f; // 1.6 Hz natural seat frequency
        constexpr float kZeta  = 0.42f;         // Cushioned industrial air-ride damping
        constexpr float kMaxTravel = 0.025f;    // +/- 2.5 cm vertical travel
        const float raw_ay = isfinite_f(chassis_accel_y) ? clampf(chassis_accel_y, -25.0f, 25.0f) : 0.0f;
        filtered_chassis_accel_y = exp_smooth(filtered_chassis_accel_y, raw_ay, 18.0f, sdt);
        const float drive_a = clampf(-filtered_chassis_accel_y * 0.45f, -6.0f, 6.0f);
        const float a = drive_a - (kOmega * kOmega) * seat_heave_m - (2.0f * kZeta * kOmega) * seat_heave_vel;
        seat_heave_vel += a * sdt;
        seat_heave_m += seat_heave_vel * sdt;
        if (seat_heave_m > kMaxTravel) { seat_heave_m = kMaxTravel; if (seat_heave_vel > 0.0f) seat_heave_vel = 0.0f; }
        if (seat_heave_m < -kMaxTravel) { seat_heave_m = -kMaxTravel; if (seat_heave_vel < 0.0f) seat_heave_vel = 0.0f; }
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
        if (!isfinite_f(dt) || dt <= 0.0f) return false;
        dt = clampf(dt, 1e-5f, 0.05f);

        const float lap_goal = (lap_bar_up_target != 0u) ? (66.0f * kDegToRad) : 0.0f;
        lap_bar_rad = ramp_towards(lap_bar_rad, lap_goal, dt, 0.40f, 0.35f);
        hydraulics_interlocked = (lap_bar_rad > 0.18f) ? 1u : 0u;

        // Time-based beacon clock & rotor spin (strictly gated on light_mode >= 2)
        beacon_clock_s = wrap_mod(beacon_clock_s + dt, 3600.0f);
        if (light_mode >= 2u) {
            beacon_phase_rad = wrap_pi(beacon_phase_rad + 7.5f * dt);
        }

        // Smooth joystick & pedal visualization in cab (+X left, +Y up, +Z forward):
        //   steer > 0 (left) -> Rz(-roll) tilts top toward +X left
        //   boom  > 0 (raise)-> Rx(-pitch) tilts top back toward -Z operator
        const float eff_drive  = hydraulics_interlocked ? 0.0f : drive_cmd;
        const float eff_steer  = hydraulics_interlocked ? 0.0f : steer_cmd;
        const float eff_boom   = hydraulics_interlocked ? 0.0f : boom_cmd;
        const float eff_bucket = hydraulics_interlocked ? 0.0f : bucket_cmd;
        joy_l_pitch = exp_smooth(joy_l_pitch,  clampf(eff_drive,  -1.0f, 1.0f) * 0.28f, 14.0f, dt);
        joy_l_roll  = exp_smooth(joy_l_roll,  -clampf(eff_steer,  -1.0f, 1.0f) * 0.24f, 14.0f, dt);
        joy_r_pitch = exp_smooth(joy_r_pitch, -clampf(eff_boom,   -1.0f, 1.0f) * 0.28f, 14.0f, dt);
        joy_r_roll  = exp_smooth(joy_r_roll,   clampf(eff_bucket, -1.0f, 1.0f) * 0.24f, 14.0f, dt);
        pedal_l_rad = exp_smooth(pedal_l_rad,  clampf(brake_cmd,   0.0f, 1.0f) * 0.32f, 16.0f, dt);
        pedal_r_rad = exp_smooth(pedal_r_rad,  absf(eff_drive) * 0.30f, 16.0f, dt);

        // Windshield wiper sweep bounded to [0.0 .. 0.66] rad so blade stays strictly inside front glass
        bool wiper_stroke_event = false;
        if (wiper_mode == static_cast<uint8_t>(WiperMode::Off)) {
            wiper_angle_rad = clampf(ramp_towards(wiper_angle_rad, 0.0f, dt, 0.45f, 0.45f), 0.0f, 0.66f);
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
                goal_w = (0.5f - 0.5f * cosf_fast(u * kTwoPi)) * 0.66f;
                cur_dir = (u < 0.5f) ? 1 : -1;
            }
            if (cur_dir != 0 && cur_dir != wiper_dir_prev) {
                wiper_stroke_event = true;
            }
            wiper_dir_prev = cur_dir;
            wiper_angle_rad = clampf(exp_smooth(wiper_angle_rad, goal_w, 22.0f, dt), 0.0f, 0.66f);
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
    ArrangementPose& pose,
    const float* seat_heave_override_m = nullptr) {
    // Part indices from init_skidsteer_blueprint() (verified 1:1 with skidsteer_compact.qh4m):
    //   4=lift_cyl_rod_l, 5=lift_cyl_rod_r, 8=tilt_cyl_rod, 9=tilt_cyl_barrel,
    //   10=lift_cyl_barrel_l, 11=lift_cyl_barrel_r, 14=wiper_arm, 15=cab_seat,
    //   16=joystick_l, 17=joystick_r, 18=lap_bar, 19=pedal_l, 20=pedal_r, 21=warning_beacon
    if (def.part_count < 26u) return;

    const SkidsteerHydraulicPose hyd = solve_skidsteer_hydraulics(lift_up_rad, bucket_dump_rad);
    const Vec3 ax_x{1.0f, 0.0f, 0.0f};
    const Vec3 ax_y{0.0f, 1.0f, 0.0f};
    const Vec3 ax_z{0.0f, 0.0f, 1.0f};

    pose.local_delta[10].rot = quat_from_axis_angle(ax_x, hyd.lift_barrel_rx_rad);
    pose.local_delta[11].rot = quat_from_axis_angle(ax_x, hyd.lift_barrel_rx_rad);
    pose.local_delta[4].rot  = quat_from_axis_angle(ax_x, hyd.lift_rod_local_rx_rad);
    pose.local_delta[5].rot  = quat_from_axis_angle(ax_x, hyd.lift_rod_local_rx_rad);
    pose.local_delta[9].rot  = quat_from_axis_angle(ax_x, hyd.tilt_barrel_local_rx_rad);
    pose.local_delta[8].rot  = quat_from_axis_angle(ax_x, hyd.tilt_rod_local_rx_rad);

    // Cab controls, interpolated air-ride seat heave (part 15), wiper (part 14, parked flush along left A-pillar at +0.74 rad), & gated beacon (part 21)
    const float heave_y = seat_heave_override_m ? *seat_heave_override_m : op.seat_heave_m;
    pose.local_delta[14].rot = quat_from_axis_angle({0.0f, 0.26312f, 0.96476f}, 0.74f - op.wiper_angle_rad);
    pose.local_delta[15].pos = {0.0f, heave_y, 0.0f};
    pose.local_delta[16].rot = quat_mul(quat_from_axis_angle(ax_x, op.joy_l_pitch), quat_from_axis_angle(ax_z, op.joy_l_roll));
    pose.local_delta[17].rot = quat_mul(quat_from_axis_angle(ax_x, op.joy_r_pitch), quat_from_axis_angle(ax_z, op.joy_r_roll));
    pose.local_delta[18].rot = quat_from_axis_angle(ax_x, -op.lap_bar_rad);
    pose.local_delta[19].rot = quat_from_axis_angle(ax_x, op.pedal_l_rad);
    pose.local_delta[20].rot = quat_from_axis_angle(ax_x, op.pedal_r_rad);
    pose.local_delta[21].rot = quat_from_axis_angle(ax_y, op.beacon_phase_rad);

    pose.evaluate(def);
}

/* Shortest-arc rotation aligning non-zero vector `from_v` onto `to_v`. */
inline Quat quat_from_two_vecs(Vec3 from_v, Vec3 to_v) {
    const Vec3 u = normalize_or(from_v, {0.0f, 1.0f, 0.0f});
    const Vec3 v = normalize_or(to_v, {0.0f, 1.0f, 0.0f});
    const float d = clampf(dot(u, v), -1.0f, 1.0f);
    if (d > 0.9999999f) return quat_identity();
    if (d < -0.999999f) {
        Vec3 ortho = cross(u, {0.0f, 0.0f, 1.0f});
        if (length_sq(ortho) < 1e-4f) ortho = cross(u, {1.0f, 0.0f, 0.0f});
        return quat_from_axis_angle(normalize_or(ortho, {1.0f, 0.0f, 0.0f}), kPi);
    }
    const Vec3 c = cross(u, v);
    return quat_normalize({c.x, c.y, c.z, 1.0f + d});
}

/* Apply Baja Buggy full 4-corner kinematics (all 13 moving suspension/steering/drivetrain/cab parts):
 *   - part 4: shifter_lever (pitch/gate from gear/reverse/throttle)
 *   - parts 12/20/28/36: shock_upper_* aimed from tower mount toward live lower A-arm shock mount
 *   - parts 13/21/29/37: shock_spring_* compressed to exact live length / rest length
 *   - parts 14/22/30/38: shock_lower_* seated on live lower A-arm mount and aimed back into upper shock
 *   - parts 15/23: tie_rod_fl / tie_rod_fr locked between steering rack and live steered front knuckles
 *   - parts 31/39: cv_shaft_rl / cv_shaft_rr locked between rear differential and live rear uprights
 *   - parts 17/25/33/41: wheel visual radius scale when StockReuse truck tyres are mounted */
inline void apply_buggy_suspension_pose(
    const ArrangementDef& def,
    const float wheel_comp[4],
    ArrangementPose& pose,
    float steer_rad = 0.0f,
    float speed_norm = 0.0f,
    float throttle = 0.0f,
    uint8_t reverse_gear = 0u,
    uint8_t low_range = 0u,
    float wheel_visual_scale = 1.0f,
    float cv_spin_l_rad = 0.0f,
    float cv_spin_r_rad = 0.0f) {
    // Part indices from init_buggy_blueprint() (verified 1:1 with buggy_1seater.qh4m):
    //   shifter=4
    //   FL: arm_lower=10, shock_upper=12, shock_spring=13, shock_lower=14, tie_rod=15, knuckle=16, wheel=17
    //   FR: arm_lower=18, shock_upper=20, shock_spring=21, shock_lower=22, tie_rod=23, knuckle=24, wheel=25
    //   RL: arm_lower=26, shock_upper=28, shock_spring=29, shock_lower=30, cv_shaft=31, upright=32, wheel=33
    //   RR: arm_lower=34, shock_upper=36, shock_spring=37, shock_lower=38, cv_shaft=39, upright=40, wheel=41
    if (def.part_count < 43u) return;

    // Evaluate A-arms, knuckles, and uprights first so model_space holds live wheel-end coordinates.
    pose.evaluate(def);

    // 1. Cockpit shifter lever (part 4)
    {
        const float sn = clampf(speed_norm, 0.0f, 1.0f);
        const float thr = clampf(throttle, 0.0f, 1.0f);
        float sh_pitch = 0.0f;
        float sh_roll = 0.0f;
        if (reverse_gear != 0u || throttle < -0.05f) {
            sh_pitch = -0.24f;
            sh_roll = -0.10f;
        } else if (sn > 0.02f || thr > 0.05f) {
            const float gear_step = (sn < 0.25f) ? 0.08f : ((sn < 0.55f) ? 0.16f : 0.24f);
            sh_pitch = gear_step + thr * 0.04f;
            sh_roll = (low_range != 0u) ? -0.05f : 0.07f;
        }
        pose.local_delta[4].rot = quat_normalize(quat_mul(
            quat_from_axis_angle({1.0f, 0.0f, 0.0f}, sh_pitch),
            quat_from_axis_angle({0.0f, 0.0f, 1.0f}, sh_roll)));
    }

    // 2. 4-corner coilover shocks (shock_upper + telescoping shock_lower + compressed shock_spring)
    static constexpr uint32_t kArmLowerIdx[4]  = {10u, 18u, 26u, 34u};
    static constexpr uint32_t kShockUpperIdx[4]= {12u, 20u, 28u, 36u};
    static constexpr uint32_t kSpringIdx[4]    = {13u, 21u, 29u, 37u};
    static constexpr uint32_t kShockLowerIdx[4]= {14u, 22u, 30u, 38u};
    for (int w = 0; w < 4; ++w) {
        const uint32_t arm_l = kArmLowerIdx[w];
        const uint32_t shk_u = kShockUpperIdx[w];
        const uint32_t spr   = kSpringIdx[w];
        const uint32_t shk_l = kShockLowerIdx[w];

        const Vec3 u_pos = def.parts[shk_u].rest_pos;
        const Vec3 l0_pos = def.parts[shk_l].rest_pos;
        const Vec3 arm_mount_local = l0_pos - def.parts[arm_l].rest_pos;
        const Vec3 l_live = pose.point_in_vehicle_space(arm_l, arm_mount_local);

        const Vec3 v0 = l0_pos - u_pos;
        const Vec3 v_live = l_live - u_pos;
        const float len0 = maxf(0.05f, length(v0));
        const float len_live = maxf(0.05f, length(v_live));
        const Quat q_aim = quat_from_two_vecs(v0, v_live);

        pose.local_delta[shk_u].rot = q_aim;
        pose.local_delta[shk_l].pos = l_live - l0_pos;
        pose.local_delta[shk_l].rot = q_aim;

        const float sy_geom = clampf(len_live / len0, 0.58f, 1.32f);
        const float c = clampf(wheel_comp[w], 0.0f, 1.0f);
        const float sy_blend = lerpf(sy_geom, clampf(1.0f - (c - 0.41f) * 0.46f, 0.62f, 1.28f), 0.25f);
        pose.local_delta[spr].scale = {1.0f, sy_blend, 1.0f};
    }

    // 3. Front steering tie rods (parts 15 = FL, 23 = FR): locked from sliding rack to moving knuckle arm
    static constexpr uint32_t kTieRodIdx[2] = {15u, 23u};
    static constexpr uint32_t kKnuckleIdx[2] = {16u, 24u};
    // Exact outer tie-rod ball-joint offsets verified from buggy_1seater.qh4m part 15/23 vertex bounds
    static constexpr float kTieTipSign[2] = {+1.0f, -1.0f};
    const float rack_dx = clampf(-0.053f * sinf_fast(steer_rad), -0.045f, 0.045f);
    for (int f = 0; f < 2; ++f) {
        const uint32_t tr = kTieRodIdx[f];
        const uint32_t kn = kKnuckleIdx[f];
        const Vec3 r0 = def.parts[tr].rest_pos;
        const Vec3 r_live{r0.x + rack_dx, r0.y, r0.z};
        const Vec3 k0{kTieTipSign[f] * 0.6272f, 0.3650f, 1.0874f};
        const Vec3 kn_local = k0 - def.parts[kn].rest_pos;
        const Vec3 k_live = pose.point_in_vehicle_space(kn, kn_local);

        const Vec3 v0 = k0 - r0;
        const Vec3 v_live = k_live - r_live;
        const float sx = clampf(length(v_live) / maxf(0.05f, length(v0)), 0.80f, 1.22f);
        pose.local_delta[tr].pos = r_live - r0;
        pose.local_delta[tr].rot = quat_from_two_vecs(v0, v_live);
        pose.local_delta[tr].scale = {sx, 1.0f, 1.0f};
    }

    // 4. Rear CV half-shafts (parts 31 = RL, 39 = RR): locked between rear diff and moving uprights,
    //    spinning around their longitudinal shaft axis in lockstep with rear wheel hubs (parts 33 / 41).
    static constexpr uint32_t kCvShaftIdx[2] = {31u, 39u};
    static constexpr uint32_t kUprightIdx[2] = {32u, 40u};
    static constexpr uint32_t kRearWheelIdx[2] = {33u, 41u};
    const float cv_spin_override[2] = {cv_spin_l_rad, cv_spin_r_rad};
    for (int r = 0; r < 2; ++r) {
        const uint32_t cv = kCvShaftIdx[r];
        const uint32_t up = kUprightIdx[r];
        const uint32_t wh = kRearWheelIdx[r];
        const Vec3 d0 = def.parts[cv].rest_pos;
        const Vec3 u0 = def.parts[up].rest_pos;
        const Vec3 u_live = pose.point_in_vehicle_space(up, {0.0f, 0.0f, 0.0f});

        const Vec3 v0 = u0 - d0;
        const Vec3 v_live = u_live - d0;
        const float sx = clampf(length(v_live) / maxf(0.05f, length(v0)), 0.82f, 1.24f);
        const Quat q_aim = quat_from_two_vecs(v0, v_live);

        // Extract live rear axle spin phase from the already-animated rear wheel (or explicit override).
        float spin_rad = cv_spin_override[r];
        if (!isfinite_f(spin_rad) || absf(spin_rad) <= 1e-6f) {
            const Quat& qw = pose.local_delta[wh].rot;
            spin_rad = wrap_pi(2.0f * atan2f_fast(qw.x, qw.w));
        }
        Vec3 spin_axis0 = normalize_or(v0, {1.0f, 0.0f, 0.0f});
        if (spin_axis0.x < 0.0f) spin_axis0 = spin_axis0 * -1.0f; // Match canonical +X wheel forward-roll sign
        const Quat q_spin = (absf(spin_rad) > 1e-5f) ? quat_from_axis_angle(spin_axis0, spin_rad) : quat_identity();
        pose.local_delta[cv].rot = quat_normalize(quat_mul(q_aim, q_spin));
        pose.local_delta[cv].scale = {sx, 1.0f, 1.0f};
    }

    // 5. Stock undercarriage wheel visual scale (e.g. 0.44 / 0.365 so stock truck tyres sit flush on ground)
    const float ws = clampf(wheel_visual_scale, 0.60f, 1.80f);
    static constexpr uint32_t kWheelIdx[4] = {17u, 25u, 33u, 41u};
    for (int w = 0; w < 4; ++w) {
        pose.local_delta[kWheelIdx[w]].scale = {ws, ws, ws};
    }

    pose.evaluate(def);
}

} // namespace dt_vf
