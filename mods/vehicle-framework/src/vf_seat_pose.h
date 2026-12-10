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
    float ik_weight = 1.0f) {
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
    ik.finger_curl_weight = 1.0f;
    ik.force_enable = 1u;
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

    if (use_declarative_ik) {
        const auto& ik = seat_def->ik;
        const uint32_t pcount = bp.arrangement.part_count;
        if (ik.steering_wheel_part != 0xFFu && ik.steering_wheel_part < pcount) {
            const Vec3 wheel_axis = normalize_or(ik.steering_wheel_axis, {0.0f, 0.0f, -1.0f});
            const float hand_turn = clampf(v.controls.steer * -1.45f, -0.85f, 0.85f);
            const Quat q_hand = quat_from_axis_angle(wheel_axis, hand_turn);
            const Vec3 pivot_w = v.pose.model_space[ik.steering_wheel_part].pos;
            const float sw_r = (isfinite_f(ik.steering_wheel_radius) && ik.steering_wheel_radius > 0.02f)
                ? ik.steering_wheel_radius : 0.18f;
            const Vec3 l_off = (length_sq(ik.left_hand_offset) > 1e-6f)
                ? ik.left_hand_offset : Vec3{ sw_r, 0.0f, 0.0f};
            const Vec3 r_off = (length_sq(ik.right_hand_offset) > 1e-6f)
                ? ik.right_hand_offset : Vec3{-sw_r, 0.0f, 0.0f};
            lh_v = pivot_w + quat_rotate(q_hand, l_off);
            rh_v = pivot_w + quat_rotate(q_hand, r_off);
            Vec3 tang0 = normalize_or(cross(Vec3{1.0f, 0.0f, 0.0f}, wheel_axis), Vec3{0.0f, 1.0f, 0.0f});
            if (tang0.y < 0.0f) tang0 = tang0 * -1.0f;
            bar_ax_l = normalize_or(quat_rotate(q_hand, tang0), {0.0f, 1.0f, 0.0f});
            bar_ax_r = bar_ax_l;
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
            lf_v.z -= clampf(v.controls.brake, 0.0f, 1.0f) * 0.04f;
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
        // Clamp hand follow angle to +/-0.85 rad (~49 deg) so 9-and-3 hands track turns naturally
        // without overstretching shoulders at full +/-2.5 rad wheel lock.
        const Vec3 wheel_axis = normalize_or({0.0f, -0.379f, -0.925f}, {0.0f, 0.0f, -1.0f});
        const float hand_turn = clampf(v.controls.steer * -1.45f, -0.85f, 0.85f);
        const Quat q_hand = quat_from_axis_angle(wheel_axis, hand_turn);
        const Vec3 pivot_w = v.pose.model_space[3u].pos;
        lh_v = pivot_w + quat_rotate(q_hand, { 0.148f, 0.012f, -0.030f});
        rh_v = pivot_w + quat_rotate(q_hand, {-0.148f, 0.012f, -0.030f});
        // Rim tangents at 9-and-3 rotated with q_hand (pinky -> thumb points upward along the rim).
        bar_ax_l = normalize_or(quat_rotate(q_hand, {0.0f, 0.925f, -0.379f}), {0.0f, 1.0f, 0.0f});
        bar_ax_r = bar_ax_l;
        back_l = normalize_or((seat_origin_v + clip.left_shoulder) - lh_v, {0.25f, 0.0f, -0.96f});
        back_r = normalize_or((seat_origin_v + clip.right_shoulder) - rh_v, {-0.25f, 0.0f, -0.96f});
        grip_rad = 0.018f;
        // Ergonomically verified pedal pads (0.60..0.69 m forward, 100% within base leg reach).
        lf_v = { 0.16f, 0.34f, 0.64f - clampf(v.controls.brake, 0.0f, 1.0f) * 0.04f};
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
        back_l = { 0.8500f, 0.0000f, -0.5268f};
        back_r = {-0.8500f, 0.0000f, -0.5268f};
        pole_l = { 0.6515f, -0.5513f, -0.5212f};
        pole_r = {-0.6515f, -0.5513f, -0.5212f};
        grip_rad = 0.020f;
        lf_v = v.pose.point_in_vehicle_space(tx240_cfg::kPartPedalL, tx240_cfg::kPedalPadLocal);
        rf_v = v.pose.point_in_vehicle_space(tx240_cfg::kPartPedalR, tx240_cfg::kPedalPadLocal);
    }

    fill_hand_grip_ik(out.left_hand,  lh_v - seat_origin_v, bar_ax_l, back_l, pole_l, grip_rad, 1.0f);
    fill_hand_grip_ik(out.right_hand, rh_v - seat_origin_v, bar_ax_r, back_r, pole_r, grip_rad, 1.0f);
    fill_foot_pedal_ik(out.left_foot,  clip.left_foot,  lf_v - seat_origin_v, 1.0f, knee_pole_l_ptr);
    fill_foot_pedal_ik(out.right_foot, clip.right_foot, rf_v - seat_origin_v, 1.0f, knee_pole_r_ptr);

    out.seat_pelvis_offset[0] = clip.hips.x;
    out.seat_pelvis_offset[1] = clip.hips.y;
    out.seat_pelvis_offset[2] = clip.hips.z;
    out.seat_pelvis_offset[3] = 0.0f;
    out.seat_clip = clip.clip_name;
}

} // namespace dt_vf
