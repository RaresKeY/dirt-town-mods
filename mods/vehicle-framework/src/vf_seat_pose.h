#pragma once
/* Dirt Town Vehicle Framework — Verified Seated Avatar Pose & Control-Grip IK (vf_seat_pose.h)
 *
 * Pure freestanding C++20 matching Dirt Town's verified PoseSeatedAvatar / DtSeatPoseOut (0x3F8)
 * and DtIkTarget (0xE0 seat-local float) ABI.
 *
 * Canonical Dirt Town Vehicle Framework frame matches avatar seat frame directly:
 *   +X = left, +Y = up, +Z = forward (right-handed, det([r0, r1, fwd]) == +1).
 *
 * Seat origin is compensated by the active bare_body.skin clip's frame-0 Hips offset:
 *   seat_origin_local = desired_hips_local - clip_hips
 * so the seated avatar's pelvis lands on the physical seat cushion and head clears the cab roof.
 */

#include "vf_blueprints.h"
#include "vf_math.h"
#include "vf_world.h"
#include <stddef.h>
#include <stdint.h>

namespace dt_vf {

// Exact 0xE0-byte Dirt Town DtIkTarget struct consumed by PoseSeatedAvatar (seat-local floats).
struct alignas(16) DtIkTarget {
    float rest_anchor[4];         // +0x00: seat-local rest reference (used by foot IK & non-direct mode)
    float target_pos[4];          // +0x10: seat-local target grip/foot position
    float target_quat[4];         // +0x20: seat-local orientation quaternion (x, y, z, w)
    uint8_t grip_style_flag;      // +0x30: 1 activates native 2-bone foot IK when not using bar direct mode
    uint8_t bar_grip_direct_mode; // +0x31: 1 = direct bar-wrist solver from target_pos + bar_axis + grip_back
    uint8_t pad_32[14];
    float bar_axis[4];            // +0x40: unit tangent along handle/rim (pinky -> thumb direction)
    float grip_back[4];           // +0x50: unit vector pointing back from handle toward forearm/operator
    uint8_t grip_flag_0;          // +0x60: 0
    uint8_t enable_finger_curl;   // +0x61: 1 = apply hand grip curl
    uint8_t grip_flag_2;          // +0x62: 0
    uint8_t enable_bar_wrap;      // +0x63: 1 = cylindrical finger wrapping around bar_center/bar_axis
    uint8_t pad_64[12];
    float bar_center[4];          // +0x70: seat-local point on handle/rim centerline
    float bar_radius_a;           // +0x80: handle cylinder radius in meters
    float bar_radius_b;           // +0x84: optional secondary radius (-1.0f = engine default)
    float ik_weight;              // +0x88: 0..1 blend weight
    float pad_8c;
    float elbow_pole_dir[4];      // +0x90: seat-local preferred elbow bend hint direction
    float elbow_pole_weight;      // +0xA0: 0..1 elbow pole strength
    float finger_curl_weight;     // +0xA4: 0..1 finger curl strength
    uint8_t force_enable;         // +0xA8: 1 = force grip active
    uint8_t pad_a9[7];
    float extra_b0[4];            // +0xB0
    float extra_c0[4];            // +0xC0
    float extra_d0[4];            // +0xD0 (w = 1.0f)
};
static_assert(sizeof(DtIkTarget) == 0xE0);
static_assert(offsetof(DtIkTarget, target_pos) == 0x10);
static_assert(offsetof(DtIkTarget, target_quat) == 0x20);
static_assert(offsetof(DtIkTarget, grip_style_flag) == 0x30);
static_assert(offsetof(DtIkTarget, bar_grip_direct_mode) == 0x31);
static_assert(offsetof(DtIkTarget, bar_axis) == 0x40);
static_assert(offsetof(DtIkTarget, grip_back) == 0x50);
static_assert(offsetof(DtIkTarget, enable_finger_curl) == 0x61);
static_assert(offsetof(DtIkTarget, enable_bar_wrap) == 0x63);
static_assert(offsetof(DtIkTarget, bar_center) == 0x70);
static_assert(offsetof(DtIkTarget, bar_radius_a) == 0x80);
static_assert(offsetof(DtIkTarget, ik_weight) == 0x88);
static_assert(offsetof(DtIkTarget, elbow_pole_dir) == 0x90);
static_assert(offsetof(DtIkTarget, force_enable) == 0xA8);
static_assert(offsetof(DtIkTarget, extra_d0) == 0xD0);

// Exact 0x3F8-byte Dirt Town DtSeatPoseOut struct returned by Machine::vtable[+0x118].
struct alignas(16) DtSeatPoseOut {
    float r0[4];                  // +0x000: seat +X (avatar left) in world space
    float r1[4];                  // +0x010: seat +Y (avatar up) in world space
    float fwd[4];                 // +0x020: seat +Z (avatar forward) in world space
    float r3[4];                  // +0x030: {0, 0, 0, 1}
    double seat_pos[4];           // +0x040: world origin of seat frame (Hips-compensated!)
    DtIkTarget left_hand;         // +0x060..+0x13F
    DtIkTarget right_hand;        // +0x140..+0x21F
    DtIkTarget left_foot;         // +0x220..+0x2FF
    DtIkTarget right_foot;        // +0x300..+0x3DF
    float seat_pelvis_offset[4];  // +0x3E0: seat-local pelvis anchor (clip frame-0 Hips)
    const char* seat_clip;        // +0x3F0: valid clip name in bare_body.skin
};
static_assert(sizeof(DtSeatPoseOut) == 0x400);
static_assert(offsetof(DtSeatPoseOut, seat_pos) == 0x40);
static_assert(offsetof(DtSeatPoseOut, left_hand) == 0x60);
static_assert(offsetof(DtSeatPoseOut, right_hand) == 0x140);
static_assert(offsetof(DtSeatPoseOut, left_foot) == 0x220);
static_assert(offsetof(DtSeatPoseOut, right_foot) == 0x300);
static_assert(offsetof(DtSeatPoseOut, seat_pelvis_offset) == 0x3E0);
static_assert(offsetof(DtSeatPoseOut, seat_clip) == 0x3F0);

// Measured bare_body.skin frame-0 seat-local anchors (+X left, +Y up, +Z forward).
struct ClipSeatAnchors {
    const char* clip_name;
    Vec3 hips;
    Vec3 left_shoulder;
    Vec3 right_shoulder;
    Vec3 left_foot;
    Vec3 right_foot;
};

static constexpr ClipSeatAnchors kClipDriveTruck = {
    "Drive_Truck",
    { 0.0000f, 0.3853f, -0.1132f },
    { 0.1745f, 0.7541f, -0.1391f },
    {-0.1746f, 0.7541f, -0.1391f },
    { 0.2636f, 0.1053f,  0.4843f },
    {-0.1036f, 0.1770f,  0.5672f },
};

static constexpr ClipSeatAnchors kClipDriveExcavator = {
    "Drive_Excavator",
    { 0.0000f, 0.3417f, -0.1135f },
    { 0.1745f, 0.7026f, -0.1741f },
    {-0.1746f, 0.7026f, -0.1741f },
    { 0.0416f,-0.0477f,  0.5224f },
    {-0.0416f,-0.0477f,  0.5224f },
};

static constexpr ClipSeatAnchors kClipDriveDozer = {
    "Drive_Dozer",
    { 0.0000f, 0.3437f, -0.1135f },
    { 0.1745f, 0.7045f, -0.1741f },
    {-0.1746f, 0.7045f, -0.1741f },
    { 0.0136f,-0.0691f,  0.5286f },
    {-0.1736f,-0.0832f,  0.5580f },
};

static constexpr ClipSeatAnchors kClipDriveDefault = {
    "Drive",
    { 0.0000f, 0.5473f, -0.0823f },
    { 0.1745f, 0.9081f, -0.1429f },
    {-0.1746f, 0.9081f, -0.1429f },
    { 0.1636f, 0.0892f,  0.3043f },
    {-0.1836f, 0.1881f,  0.4730f },
};

inline void init_ik_defaults(DtIkTarget& ik) {
    auto* raw = reinterpret_cast<uint8_t*>(&ik);
    for (size_t i = 0u; i < sizeof(DtIkTarget); ++i) raw[i] = 0u;
    ik.target_quat[3] = 1.0f;
    ik.bar_axis[1] = 1.0f;
    ik.grip_back[2] = -1.0f;
    ik.grip_back[3] = -1.0f;
    ik.bar_radius_a = -1.0f;
    ik.bar_radius_b = -1.0f;
    ik.ik_weight = 0.0f;
    ik.elbow_pole_dir[2] = -1.0f;
    ik.elbow_pole_dir[3] = -1.0f;
    ik.elbow_pole_weight = 0.0f;
    ik.finger_curl_weight = -1.0f;
    ik.extra_d0[3] = 1.0f;
}

inline void fill_hand_grip_ik(
    DtIkTarget& ik,
    const Vec3& grip_s,
    const Vec3& bar_axis_s,
    const Vec3& grip_back_s,
    const Vec3& pole_s,
    float bar_radius_m,
    float ik_weight = 1.0f,
    float finger_curl_weight = 1.0f) {
    init_ik_defaults(ik);
    const Vec3 ax = normalize_or(bar_axis_s, {0.0f, 1.0f, 0.0f});
    const Vec3 bk = normalize_or(grip_back_s, {0.0f, 0.0f, -1.0f});
    const Vec3 pl = normalize_or(pole_s, {0.0f, -0.5f, -0.866f});
    ik.rest_anchor[0] = grip_s.x; ik.rest_anchor[1] = grip_s.y; ik.rest_anchor[2] = grip_s.z;
    ik.target_pos[0]  = grip_s.x; ik.target_pos[1]  = grip_s.y; ik.target_pos[2]  = grip_s.z;
    ik.bar_grip_direct_mode = 1u;
    ik.bar_axis[0]  = ax.x; ik.bar_axis[1]  = ax.y; ik.bar_axis[2]  = ax.z;
    ik.grip_back[0] = bk.x; ik.grip_back[1] = bk.y; ik.grip_back[2] = bk.z;
    ik.enable_finger_curl = 1u;
    ik.enable_bar_wrap    = 1u;
    ik.bar_center[0] = grip_s.x; ik.bar_center[1] = grip_s.y; ik.bar_center[2] = grip_s.z;
    ik.bar_radius_a = bar_radius_m;
    ik.bar_radius_b = -1.0f;
    ik.ik_weight = clampf(ik_weight, 0.0f, 1.0f);
    ik.elbow_pole_dir[0] = pl.x; ik.elbow_pole_dir[1] = pl.y; ik.elbow_pole_dir[2] = pl.z;
    ik.elbow_pole_weight = 0.85f;
    ik.finger_curl_weight = clampf(finger_curl_weight, 0.0f, 1.0f);
    ik.force_enable = 1u;
}

/* Extract signed rotation angle (rad in [-pi, +pi]) of unit quaternion `q` around `unit_axis`. */
inline float extract_quat_axis_angle(const Quat& q, const Vec3& unit_axis) {
    const float sin_half = q.x * unit_axis.x + q.y * unit_axis.y + q.z * unit_axis.z;
    return wrap_pi(2.0f * atan2f_fast(sin_half, q.w));
}

/* Resolve live smoothed steering wheel angle (rad) matching the animated steering wheel part. */
inline float resolve_live_steering_wheel_angle(
    const VehicleInstance& v,
    const VehicleBlueprint& bp,
    uint32_t sw_part,
    const Vec3& wheel_axis) {
    float ch_scale = -2.8f;
    float ch_offset = 0.0f;
    float ch_min = -2.5f;
    float ch_max = 2.5f;
    for (uint32_t ci = 0u; ci < bp.anim_rig.channel_count && ci < kMaxAnimChannels; ++ci) {
        const auto& ch = bp.anim_rig.channels[ci];
        if (ch.part_idx == sw_part && ch.kind == AnimKind::Steer) {
            ch_scale = ch.scale;
            ch_offset = ch.offset;
            ch_min = ch.min_clamp;
            ch_max = ch.max_clamp;
            break;
        }
    }
    if (sw_part < kMaxPartsPerVehicle) {
        const float pose_ang = extract_quat_axis_angle(v.pose.local_delta[sw_part].rot, wheel_axis);
        if (absf(pose_ang) > 1e-4f) {
            return clampf(pose_ang, ch_min, ch_max);
        }
    }
    if (absf(v.last_loco.steer_rad) > 1e-4f || absf(v.net_steer_rad) > 1e-4f) {
        const float eff_sr = (absf(v.last_loco.steer_rad) > 1e-4f) ? v.last_loco.steer_rad : v.net_steer_rad;
        return clampf(ch_offset + eff_sr * ch_scale, ch_min, ch_max);
    }
    // Unstepped static test fallback (osc_clock == 0) so static full-lock checks still drive the wheel.
    if (v.anim.osc_clock <= 0.0f && absf(v.controls.steer) > 1e-4f) {
        const float max_sr = (bp.undercarriage.max_steer_rad > 0.05f) ? bp.undercarriage.max_steer_rad : 0.5585f;
        return clampf(ch_offset + clampf(v.controls.steer, -1.0f, 1.0f) * max_sr * ch_scale, ch_min, ch_max);
    }
    return clampf(ch_offset, ch_min, ch_max);
}

/* Vanilla truck.toml-inspired hand-over-hand steering grip solver (hand_over_deg = 120, hand_down_deg = 105).
 * `signed_over_rad > 0` moves this hand OVER the top of the rim; `< 0` moves it DOWN the side.
 * Staggered down-side (52..84 deg, finishing cleanly before Baja's 89.6 deg full lock) and over-top
 * (105..135 deg, centered on 120 deg) lift-and-regrip windows ensure at least one hand grips the rim
 * 1:1 at every angle while both hands stay comfortably within ergonomic shoulder reach across +/-2.5 rad. */
inline void solve_steering_hand_over_hand(
    float signed_over_rad,
    float& out_eff_over_rad,
    float& out_lift_m,
    float& out_curl_weight) {
    constexpr float kOverStart = 105.0f * kDegToRad; // Over-top crossover window centered on truck.toml hand_over_deg=120
    constexpr float kOverEnd   = 135.0f * kDegToRad;
    constexpr float kOverStep  = 150.0f * kDegToRad; // Steps +105 deg -> -15 deg smoothly across 105..135 deg
    constexpr float kDownStart =  52.0f * kDegToRad; // Down-side release well inside truck.toml hand_down_deg=105
    constexpr float kDownEnd   =  84.0f * kDegToRad; // Re-seats cleanly on rim before Baja +/-1.564 rad (89.6 deg) lock
    constexpr float kDownStep  = 122.0f * kDegToRad; // Steps -52 deg -> +38 deg smoothly across 52..84 deg

    out_lift_m = 0.0f;
    out_curl_weight = 1.0f;
    const float u = clampf(isfinite_f(signed_over_rad) ? signed_over_rad : 0.0f, -174.0f * kDegToRad, 225.0f * kDegToRad);
    if (u >= -kDownStart && u <= kOverStart) {
        out_eff_over_rad = u;
        return;
    }
    if (u < -kDownStart) {
        const float d = -u;
        if (d < kDownEnd) {
            const float t = clampf((d - kDownStart) / (kDownEnd - kDownStart), 0.0f, 1.0f);
            const float s = t * t * (3.0f - 2.0f * t);
            const float bell = sinf_fast(kPi * s);
            out_eff_over_rad = lerpf(-kDownStart, kDownStep - kDownEnd, s);
            out_lift_m = 0.030f * bell;
            out_curl_weight = 1.0f - 0.55f * bell;
        } else {
            out_eff_over_rad = u + kDownStep;
        }
        return;
    }
    if (u < kOverEnd) {
        const float t = clampf((u - kOverStart) / (kOverEnd - kOverStart), 0.0f, 1.0f);
        const float s = t * t * (3.0f - 2.0f * t);
        const float bell = sinf_fast(kPi * s);
        out_eff_over_rad = lerpf(kOverStart, kOverEnd - kOverStep, s);
        out_lift_m = 0.036f * bell;
        out_curl_weight = 1.0f - 0.55f * bell;
    } else {
        out_eff_over_rad = u - kOverStep;
    }
}

/* Compute smooth right-hand reach blend weight [0..1] toward Baja's p4 shifter_lever during shifts. */
inline float compute_shifter_reach_weight(const VehicleInstance& v, const VehicleBlueprint& bp) {
    if (bp.arrangement.part_count <= 4u || !cstr_eq(bp.arrangement.parts[4u].name, "shifter_lever")) return 0.0f;
    if (!isfinite_f(v.gear_shift_sfx_cooldown_s) || v.gear_shift_sfx_cooldown_s <= 0.001f) return 0.0f;
    const float t = clampf(v.gear_shift_sfx_cooldown_s / 0.22f, 0.0f, 1.0f);
    if (t <= 0.001f || t >= 0.999f) return 0.0f;
    return clampf(sinf_fast(kPi * t), 0.0f, 1.0f);
}

inline const ClipSeatAnchors& resolve_seat_clip_anchors(const char* clip_name) {
    if (clip_name && clip_name[0] != '\0') {
        if (cstr_eq(clip_name, "Drive_Truck")) return kClipDriveTruck;
        if (cstr_eq(clip_name, "Drive_Excavator")) return kClipDriveExcavator;
        if (cstr_eq(clip_name, "Drive_Dozer")) return kClipDriveDozer;
        if (cstr_eq(clip_name, "Drive")) return kClipDriveDefault;
    }
    return kClipDriveDefault;
}

inline void fill_foot_pedal_ik(
    DtIkTarget& ik,
    const Vec3& rest_foot_s,
    const Vec3& pedal_s,
    float ik_weight = 1.0f,
    const Vec3* knee_pole_s = nullptr) {
    init_ik_defaults(ik);
    ik.rest_anchor[0] = rest_foot_s.x; ik.rest_anchor[1] = rest_foot_s.y; ik.rest_anchor[2] = rest_foot_s.z;
    ik.target_pos[0]  = pedal_s.x;     ik.target_pos[1]  = pedal_s.y;     ik.target_pos[2]  = pedal_s.z;
    ik.grip_style_flag = 1u;
    ik.ik_weight = clampf(ik_weight, 0.0f, 1.0f);
    if (knee_pole_s && length_sq(*knee_pole_s) > 1e-6f) {
        const Vec3 kp = normalize_or(*knee_pole_s, {0.0f, 0.0f, 1.0f});
        ik.elbow_pole_dir[0] = kp.x;
        ik.elbow_pole_dir[1] = kp.y;
        ik.elbow_pole_dir[2] = kp.z;
        ik.elbow_pole_weight = 0.65f;
    }
    ik.force_enable = 1u;
}

/* Populate Dirt Town's exact DtSeatPoseOut for any Vehicle Framework vehicle.
 * Drives IK directly from SeatDef::ik when configured; falls back to legacy S70/Buggy/TX240
 * lookup when !seat.ik.configured for backwards compatibility. */
inline void build_vehicle_seat_pose(
    const VehicleInstance& v,
    const VehicleBlueprint& bp,
    int32_t seat_idx,
    DtSeatPoseOut& out) {
    auto* raw = reinterpret_cast<uint8_t*>(&out);
    for (size_t k = 0u; k < 0x3F8u; ++k) raw[k] = 0u;

    // Canonical vehicle frame is already right-handed (+X left, +Y up, +Z forward) == avatar seat frame!
    // avatar_pose_prep executes inside World::step at fixed tick T; Dirt Town's World::interpolate_for_render
    // SLERP/LERPs the resulting seat pose from T-1 to T via *g_render_interp_alpha, matching display_pos()/rot() 1:1.
    const Mat3 basis = quat_to_mat3(v.rot);
    const Vec3 vl = basis.right();   // +X = avatar left
    const Vec3 vu = basis.up();      // +Y = avatar up
    const Vec3 vf = basis.forward(); // +Z = avatar forward
    out.r0[0]  = vl.x; out.r0[1]  = vl.y; out.r0[2]  = vl.z; out.r0[3]  = 0.0f;
    out.r1[0]  = vu.x; out.r1[1]  = vu.y; out.r1[2]  = vu.z; out.r1[3]  = 0.0f;
    out.fwd[0] = vf.x; out.fwd[1] = vf.y; out.fwd[2] = vf.z; out.fwd[3] = 0.0f;
    out.r3[3]  = 1.0f;

    const SeatDef* seat_def = (seat_idx >= 0 && static_cast<uint32_t>(seat_idx) < bp.arrangement.seat_count)
        ? &bp.arrangement.seats[seat_idx] : nullptr;
    const bool use_declarative_ik = (seat_def != nullptr && seat_def->ik.configured);

    const bool is_buggy    = cstr_eq(bp.id, "dt_buggy_maverick");
    const bool is_skid     = cstr_eq(bp.id, "dt_skidsteer_compact");
    const bool is_trencher = cstr_eq(bp.id, "dt_trencher_tx240");
    const ClipSeatAnchors& clip = use_declarative_ik
        ? resolve_seat_clip_anchors(seat_def->ik.anim_clip)
        : (is_buggy ? kClipDriveTruck
          : (is_skid ? kClipDriveExcavator
          : (is_trencher ? kClipDriveDozer : kClipDriveDefault)));

    // Desired Hips position in vehicle space (tracks air-ride cab_seat heave & elevating cab automatically).
    Vec3 desired_hips_v{0.0f, 0.70f, 0.0f};
    if (seat_def != nullptr) {
        desired_hips_v = (seat_def->parent_part_idx >= 0)
            ? v.pose.point_in_vehicle_space(static_cast<uint32_t>(seat_def->parent_part_idx), seat_def->local_pos)
            : seat_def->local_pos;
    }

    // Compensate for clip frame-0 Hips offset so pelvis sits flush on the cushion and crown clears the roof.
    const Vec3 seat_origin_v = desired_hips_v - clip.hips;
    const Vec3d seat_origin_w = v.pos + basis.mul(seat_origin_v);
    out.seat_pos[0] = seat_origin_w.x;
    out.seat_pos[1] = seat_origin_w.y;
    out.seat_pos[2] = seat_origin_w.z;
    out.seat_pos[3] = 1.0;

    // Seat-local coordinates are simply (p_vehicle - seat_origin_v) since seat_in_vehicle == Identity.
    Vec3 lh_v{ 0.25f, desired_hips_v.y + 0.30f, desired_hips_v.z + 0.34f};
    Vec3 rh_v{-0.25f, desired_hips_v.y + 0.30f, desired_hips_v.z + 0.34f};
    Vec3 lf_v{ 0.16f, desired_hips_v.y - 0.22f, desired_hips_v.z + 0.48f};
    Vec3 rf_v{-0.16f, desired_hips_v.y - 0.22f, desired_hips_v.z + 0.48f};
    Vec3 bar_ax_l{0.0f, 1.0f, 0.0f}, bar_ax_r{0.0f, 1.0f, 0.0f};
    Vec3 back_l{0.0f, 0.0f, -1.0f},  back_r{0.0f, 0.0f, -1.0f};
    Vec3 pole_l{ 0.65f, -0.50f, -0.56f}, pole_r{-0.65f, -0.50f, -0.56f};
    const Vec3* knee_pole_l_ptr = nullptr;
    const Vec3* knee_pole_r_ptr = nullptr;
    float grip_rad = 0.020f;
    float curl_l = 1.0f;
    float curl_r = 1.0f;

    auto solve_steering_wheel_hands = [&](uint32_t sw_part, const Vec3& raw_axis, const Vec3& l_off, const Vec3& r_off) {
        const Vec3 wheel_axis = normalize_or(raw_axis, {0.0f, 0.0f, -1.0f});
        const float wheel_angle = resolve_live_steering_wheel_angle(v, bp, sw_part, wheel_axis);
        const Vec3 pivot_w = v.pose.model_space[sw_part].pos;

        // Left hand rides OVER top when wheel_angle < 0 (u_L = -wheel_angle); Right hand is mirror-symmetric (u_R = +wheel_angle).
        float eff_over_l = 0.0f, lift_l = 0.0f;
        float eff_over_r = 0.0f, lift_r = 0.0f;
        solve_steering_hand_over_hand(-wheel_angle, eff_over_l, lift_l, curl_l);
        solve_steering_hand_over_hand( wheel_angle, eff_over_r, lift_r, curl_r);
        const Quat q_l = quat_from_axis_angle(wheel_axis, -eff_over_l);
        const Quat q_r = quat_from_axis_angle(wheel_axis,  eff_over_r);

        lh_v = pivot_w + quat_rotate(q_l, l_off) + wheel_axis * lift_l;
        rh_v = pivot_w + quat_rotate(q_r, r_off) + wheel_axis * lift_r;
        Vec3 tang0 = normalize_or(cross(Vec3{1.0f, 0.0f, 0.0f}, wheel_axis), Vec3{0.0f, 1.0f, 0.0f});
        if (tang0.y < 0.0f) tang0 = tang0 * -1.0f;
        bar_ax_l = normalize_or(quat_rotate(q_l, tang0), {0.0f, 1.0f, 0.0f});
        bar_ax_r = normalize_or(quat_rotate(q_r, tang0), {0.0f, 1.0f, 0.0f});

        // Subtle right-hand reach toward p4 shifter_lever during gear / reverse / low-range shifts
        const float shift_w = compute_shifter_reach_weight(v, bp);
        if (shift_w > 0.01f) {
            const Vec3 sh_knob_v = v.pose.point_in_vehicle_space(4u, {0.0f, 0.155f, -0.025f});
            const Vec3 sh_ax_v   = normalize_or(v.pose.dir_in_vehicle_space(4u, {0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
            rh_v = {
                lerpf(rh_v.x, sh_knob_v.x, shift_w),
                lerpf(rh_v.y, sh_knob_v.y, shift_w),
                lerpf(rh_v.z, sh_knob_v.z, shift_w),
            };
            bar_ax_r = normalize_or({
                lerpf(bar_ax_r.x, sh_ax_v.x, shift_w),
                lerpf(bar_ax_r.y, sh_ax_v.y, shift_w),
                lerpf(bar_ax_r.z, sh_ax_v.z, shift_w),
            }, sh_ax_v);
            curl_r = maxf(curl_r, shift_w);
        }
    };

    if (use_declarative_ik) {
        const auto& ik = seat_def->ik;
        const uint32_t pcount = bp.arrangement.part_count;
        if (ik.steering_wheel_part != 0xFFu && ik.steering_wheel_part < pcount) {
            const float sw_r = (isfinite_f(ik.steering_wheel_radius) && ik.steering_wheel_radius > 0.02f)
                ? ik.steering_wheel_radius : 0.18f;
            const Vec3 l_off = (length_sq(ik.left_hand_offset) > 1e-6f)
                ? ik.left_hand_offset : Vec3{ sw_r, 0.0f, 0.0f};
            const Vec3 r_off = (length_sq(ik.right_hand_offset) > 1e-6f)
                ? ik.right_hand_offset : Vec3{-sw_r, 0.0f, 0.0f};
            solve_steering_wheel_hands(ik.steering_wheel_part, ik.steering_wheel_axis, l_off, r_off);
            grip_rad = (isfinite_f(ik.grip_radius_m) && ik.grip_radius_m > 0.004f) ? ik.grip_radius_m : 0.018f;
        } else {
            if (ik.left_hand_part != 0xFFu && ik.left_hand_part < pcount) {
                lh_v = v.pose.point_in_vehicle_space(ik.left_hand_part, ik.left_hand_offset);
                bar_ax_l = normalize_or(v.pose.dir_in_vehicle_space(ik.left_hand_part, {0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
            } else if (length_sq(ik.left_hand_offset) > 1e-6f) {
                lh_v = ik.left_hand_offset;
            }
            if (ik.right_hand_part != 0xFFu && ik.right_hand_part < pcount) {
                rh_v = v.pose.point_in_vehicle_space(ik.right_hand_part, ik.right_hand_offset);
                bar_ax_r = normalize_or(v.pose.dir_in_vehicle_space(ik.right_hand_part, {0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
            } else if (length_sq(ik.right_hand_offset) > 1e-6f) {
                rh_v = ik.right_hand_offset;
            }
            grip_rad = (isfinite_f(ik.grip_radius_m) && ik.grip_radius_m > 0.004f) ? ik.grip_radius_m : 0.020f;
        }

        back_l = (length_sq(ik.grip_back_l) > 1e-6f)
            ? normalize_or(ik.grip_back_l, back_l)
            : normalize_or((seat_origin_v + clip.left_shoulder) - lh_v, {0.25f, 0.0f, -0.96f});
        back_r = (length_sq(ik.grip_back_r) > 1e-6f)
            ? normalize_or(ik.grip_back_r, back_r)
            : normalize_or((seat_origin_v + clip.right_shoulder) - rh_v, {-0.25f, 0.0f, -0.96f});
        if (length_sq(ik.elbow_pole_l) > 1e-6f) pole_l = normalize_or(ik.elbow_pole_l, pole_l);
        if (length_sq(ik.elbow_pole_r) > 1e-6f) pole_r = normalize_or(ik.elbow_pole_r, pole_r);

        if (ik.left_foot_part != 0xFFu && ik.left_foot_part < pcount) {
            lf_v = v.pose.point_in_vehicle_space(ik.left_foot_part, ik.left_foot_offset);
        } else if (length_sq(ik.left_foot_offset) > 1e-6f) {
            lf_v = ik.left_foot_offset;
            lf_v.z += clampf(v.controls.brake, 0.0f, 1.0f) * 0.04f;
        }
        if (ik.right_foot_part != 0xFFu && ik.right_foot_part < pcount) {
            rf_v = v.pose.point_in_vehicle_space(ik.right_foot_part, ik.right_foot_offset);
        } else if (length_sq(ik.right_foot_offset) > 1e-6f) {
            rf_v = ik.right_foot_offset;
            rf_v.z += clampf(v.controls.throttle, 0.0f, 1.0f) * 0.05f;
        }
        if (length_sq(ik.knee_pole_l) > 1e-6f) knee_pole_l_ptr = &ik.knee_pole_l;
        if (length_sq(ik.knee_pole_r) > 1e-6f) knee_pole_r_ptr = &ik.knee_pole_r;
    } else if (is_buggy && bp.arrangement.part_count > 3u) {
        // Baja Buggy steering wheel (part 3, pivot {0, 0.775, 0.320}, axis {0, -0.379, -0.925}).
        solve_steering_wheel_hands(3u, {0.0f, -0.379f, -0.925f},
                                   { 0.148f, 0.012f, -0.030f},
                                   {-0.148f, 0.012f, -0.030f});
        back_l = normalize_or((seat_origin_v + clip.left_shoulder) - lh_v, {0.25f, 0.0f, -0.96f});
        back_r = normalize_or((seat_origin_v + clip.right_shoulder) - rh_v, {-0.25f, 0.0f, -0.96f});
        grip_rad = 0.018f;
        // Ergonomically verified pedal pads (0.64..0.69 m forward, pressing FORWARD on brake & throttle).
        lf_v = { 0.16f, 0.34f, 0.64f + clampf(v.controls.brake, 0.0f, 1.0f) * 0.04f};
        rf_v = {-0.16f, 0.34f, 0.64f + clampf(v.controls.throttle, 0.0f, 1.0f) * 0.05f};
    } else if (is_skid && bp.arrangement.part_count > 20u) {
        // S70 Compact Skid-Steer: measured physical joystick handles (parts 16, 17, Y=[0..0.152m])
        // and treaded floor pedal pads (parts 19, 20, Y=[0..0.104m], Z=[0..0.201m]).
        lh_v = v.pose.point_in_vehicle_space(16u, {-0.008f, 0.115f, 0.025f});
        rh_v = v.pose.point_in_vehicle_space(17u, { 0.008f, 0.115f, 0.025f});
        bar_ax_l = normalize_or(v.pose.dir_in_vehicle_space(16u, {0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
        bar_ax_r = normalize_or(v.pose.dir_in_vehicle_space(17u, {0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
        back_l = normalize_or((seat_origin_v + clip.left_shoulder) - lh_v, {0.0f, 0.25f, -0.96f});
        back_r = normalize_or((seat_origin_v + clip.right_shoulder) - rh_v, {0.0f, 0.25f, -0.96f});
        pole_l = { 0.72f, -0.52f, -0.46f};
        pole_r = {-0.72f, -0.52f, -0.46f};
        grip_rad = 0.019f;
        lf_v = v.pose.point_in_vehicle_space(19u, {0.0f, 0.055f, 0.105f});
        rf_v = v.pose.point_in_vehicle_space(20u, {0.0f, 0.055f, 0.105f});
    } else if (is_trencher && bp.arrangement.part_count >= tx240_cfg::kPartCount) {
        // STRATA TX240 Tracked Rock Trencher: solved ergonomic ISO joysticks (parts 37, 38)
        // and floor pedals (parts 40, 41) verified by dt-mod-tools solve-ergonomics (Drive_Dozer).
        lh_v = v.pose.point_in_vehicle_space(tx240_cfg::kPartJoystickL, tx240_cfg::kJoystickLGripLocal);
        rh_v = v.pose.point_in_vehicle_space(tx240_cfg::kPartJoystickR, tx240_cfg::kJoystickRGripLocal);
        bar_ax_l = normalize_or(v.pose.dir_in_vehicle_space(tx240_cfg::kPartJoystickL, {0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
        bar_ax_r = normalize_or(v.pose.dir_in_vehicle_space(tx240_cfg::kPartJoystickR, {0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
        back_l = normalize_or((seat_origin_v + clip.left_shoulder) - lh_v, {0.0f, 0.25f, -0.96f});
        back_r = normalize_or((seat_origin_v + clip.right_shoulder) - rh_v, {0.0f, 0.25f, -0.96f});
        pole_l = { 0.6515f, -0.5513f, -0.5212f};
        pole_r = {-0.6515f, -0.5513f, -0.5212f};
        grip_rad = 0.020f;
        lf_v = v.pose.point_in_vehicle_space(tx240_cfg::kPartPedalL, tx240_cfg::kPedalPadLocal);
        rf_v = v.pose.point_in_vehicle_space(tx240_cfg::kPartPedalR, tx240_cfg::kPedalPadLocal);
    }

    fill_hand_grip_ik(out.left_hand,  lh_v - seat_origin_v, bar_ax_l, back_l, pole_l, grip_rad, 1.0f, curl_l);
    fill_hand_grip_ik(out.right_hand, rh_v - seat_origin_v, bar_ax_r, back_r, pole_r, grip_rad, 1.0f, curl_r);
    fill_foot_pedal_ik(out.left_foot,  clip.left_foot,  lf_v - seat_origin_v, 1.0f, knee_pole_l_ptr);
    fill_foot_pedal_ik(out.right_foot, clip.right_foot, rf_v - seat_origin_v, 1.0f, knee_pole_r_ptr);

    out.seat_pelvis_offset[0] = clip.hips.x;
    out.seat_pelvis_offset[1] = clip.hips.y;
    out.seat_pelvis_offset[2] = clip.hips.z;
    out.seat_pelvis_offset[3] = 0.0f;
    out.seat_clip = clip.clip_name;
}

} // namespace dt_vf
