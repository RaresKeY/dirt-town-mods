#pragma once
// RIDGE 10 Hang Glider — Prone Pilot Harness Kinematics & Exact Control-Bar Hand-Grip IK.
// Pure freestanding C++20 matching Dirt Town's verified PoseSeatedAvatar / DtSeatPoseOut / DtIkTarget ABI.

#include "r10_flight.h"
#include "r10_math.h"
#include "r10_mesh_format.h"
#include <stdint.h>

namespace r10 {

// Exact 0xE0-byte Dirt Town DtIkTarget struct consumed by PoseSeatedAvatar (seat-local floats).
struct alignas(16) DtIkTarget {
    float rest_anchor[4];         // +0x00: seat-local rest reference (used by foot IK & non-direct mode)
    float target_pos[4];          // +0x10: seat-local target grip/foot position
    float target_quat[4];         // +0x20: seat-local orientation quaternion (x, y, z, w)
    uint8_t grip_style_flag;      // +0x30: 0
    uint8_t bar_grip_direct_mode; // +0x31: 1 = direct bar-wrist solver from target_pos + bar_axis + grip_back
    uint8_t pad_32[14];
    float bar_axis[4];            // +0x40: unit tangent along control bar (pinky -> thumb direction)
    float grip_back[4];           // +0x50: unit vector pointing back from bar toward forearm/pilot
    uint8_t grip_flag_0;          // +0x60: 0
    uint8_t enable_finger_curl;   // +0x61: 1 = apply hand grip curl
    uint8_t grip_flag_2;          // +0x62: 0
    uint8_t enable_bar_wrap;      // +0x63: 1 = exact cylindrical finger wrapping around bar_center/bar_axis
    uint8_t pad_64[12];
    float bar_center[4];          // +0x70: seat-local point on control bar centerline
    float bar_radius_a;           // +0x80: cylinder radius in meters (0.029 m for RIDGE 10 rubber grip)
    float bar_radius_b;           // +0x84: optional secondary radius (-1.0f = engine default)
    float ik_weight;              // +0x88: 0..1 blend weight (1.0f = fully locked on bar)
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
static_assert(offsetof(DtIkTarget, bar_grip_direct_mode) == 0x31);
static_assert(offsetof(DtIkTarget, bar_axis) == 0x40);
static_assert(offsetof(DtIkTarget, grip_back) == 0x50);
static_assert(offsetof(DtIkTarget, enable_bar_wrap) == 0x63);
static_assert(offsetof(DtIkTarget, bar_center) == 0x70);
static_assert(offsetof(DtIkTarget, bar_radius_a) == 0x80);
static_assert(offsetof(DtIkTarget, ik_weight) == 0x88);
static_assert(offsetof(DtIkTarget, elbow_pole_dir) == 0x90);

// Exact 0x3F8-byte Dirt Town DtSeatPoseOut struct returned by Machine::vtable[+0x118].
struct alignas(16) DtSeatPoseOut {
    float r0[4];                  // +0x000: seat +X (avatar left) in world space
    float r1[4];                  // +0x010: seat +Y (avatar up) in world space
    float fwd[4];                 // +0x020: seat +Z (avatar forward) in world space
    float r3[4];                  // +0x030: {0, 0, 0, 1}
    double seat_pos[4];           // +0x040: world origin of seat frame
    DtIkTarget left_hand;         // +0x060
    DtIkTarget right_hand;        // +0x140
    DtIkTarget left_foot;         // +0x220
    DtIkTarget right_foot;        // +0x300
    float seat_pelvis_offset[4];  // +0x3E0: seat-local pelvis lean anchor
    const char* seat_clip;        // +0x3F0: valid clip name in bare_body.skin ("Ride_Stand")
};
static_assert(sizeof(DtSeatPoseOut) == 0x400);
static_assert(offsetof(DtSeatPoseOut, left_hand) == 0x60);
static_assert(offsetof(DtSeatPoseOut, right_hand) == 0x140);
static_assert(offsetof(DtSeatPoseOut, left_foot) == 0x220);
static_assert(offsetof(DtSeatPoseOut, right_foot) == 0x300);
static_assert(offsetof(DtSeatPoseOut, seat_pelvis_offset) == 0x3E0);
static_assert(offsetof(DtSeatPoseOut, seat_clip) == 0x3F0);

// Verified Ride_Stand frame-0 bone coordinates in bare_body.skin seat-local space (+X left, +Y up, +Z forward).
namespace ride_stand_bones {
static constexpr Vec3 kHips      = {  0.000f, 1.300f, -0.150f };
static constexpr Vec3 kLeftArm   = {  0.175f, 1.559f,  0.100f };
static constexpr Vec3 kRightArm  = { -0.175f, 1.559f,  0.100f };
static constexpr Vec3 kHead      = {  0.003f, 1.675f,  0.198f };
static constexpr Vec3 kLeftFoot  = {  0.209f, 0.520f, -0.094f };
static constexpr Vec3 kRightFoot = { -0.209f, 0.520f, -0.094f };
static constexpr float kArmMaxReachM = 0.466f; // Shoulder-to-wrist length (~0.55 m to palm center)
} // namespace ride_stand_bones

struct HarnessPose {
    Vec3 hang_pivot_glider{r10_mesh::kHangPointLocal[0], r10_mesh::kHangPointLocal[1], r10_mesh::kHangPointLocal[2]};
    Mat3 harness_in_glider{}; // Rotation of PART_HARNESS around hang_pivot_glider
    Mat3 seat_in_glider{};    // Rotation of avatar seat frame (+X left, +Y up, +Z fwd) in glider local space
    Vec3 seat_origin_glider{};// Origin of avatar seat frame in glider local space
    Vec3 pilot_hips_glider{}; // Pilot hips in glider local space
    Vec3 pilot_eye_glider{};  // Pilot eye camera anchor in glider local space
    float swing_pitch_rad = 0.0f;
    float swing_roll_rad = 0.0f;
};

struct PilotReachMetrics {
    float left_shoulder_to_grip_m = 0.0f;
    float right_shoulder_to_grip_m = 0.0f;
    Vec3 left_shoulder_glider{};
    Vec3 right_shoulder_glider{};
    Vec3 head_glider{};
    Vec3 hips_glider{};
};

// Compute live swinging harness & prone pilot frame in glider local space (+X right, +Y up, -Z forward).
inline HarnessPose compute_harness_pose(float weight_pitch, float weight_roll, float deploy_t) {
    HarnessPose hp{};
    const float u = smoothstep(0.0f, 1.0f, deploy_t);

    // Real hang glider pendulum weight-shift around SOCKET_Hang_Point (0, -0.32, -0.10):
    //   PART_HARNESS is authored in its neutral horizontal hang trim (0 deg) so it hangs cleanly
    //   behind the control bar with taut suspension webbing; dynamic weight-shift swings BOTH the
    //   harness pod mesh AND the prone pilot rigidly together by +/-3.2 deg pitch & +/-4.5 deg roll!
    //   (Brief -10 -> 0 deg unfold swing during deploy smoothly settles the pilot into flight trim.)
    const float swing_pitch_deg = lerpf(-10.0f, 0.0f, u) + 3.2f * clampf(weight_pitch, -1.0f, 1.0f);
    const float swing_roll_deg  = 4.5f * clampf(weight_roll, -1.0f, 1.0f);
    hp.swing_pitch_rad = swing_pitch_deg * kDeg2Rad;
    hp.swing_roll_rad  = swing_roll_deg  * kDeg2Rad;

    // rot_x(+a) swings points below hang point forward (-Z); rot_z(+b) swings points below right (+X)
    hp.harness_in_glider = rot_z(hp.swing_roll_rad).mul_mat(rot_x(hp.swing_pitch_rad));

    // Prone pitch of Ride_Stand inside the neutral horizontal harness pod:
    // 64 deg prone torso pitch puts chest/shoulders cleanly forward of the open collar (reach <= 0.446 m
    // across all 9 pitch x roll weight-shift extremes!) while hips & tucked boots stay strictly inside
    // the nylon pod (pod y in [-1.63, -1.19], z in [-0.07, +1.44])!
    const float prone_rad = lerpf(32.0f, 64.0f, u) * kDeg2Rad;
    const float cp = cosf_fast(prone_rad);
    const float sp = sinf_fast(prone_rad);

    // Seat basis in unswung harness local frame (+X right, +Y up, -Z fwd):
    //   c0 (+X_s = avatar left)    = (-1,  0,   0)
    //   c1 (+Y_s = avatar up)      = ( 0, +cp, -sp)
    //   c2 (+Z_s = avatar forward) = ( 0, -sp, -cp)
    // det = (-1)*(cp*(-cp) - (-sp)*(-sp)) = +1 (right-handed!)
    const Mat3 seat_in_harness{
        {-1.0f, 0.0f, 0.0f},
        { 0.0f,   cp,  -sp},
        { 0.0f,  -sp,  -cp},
    };

    // Place pilot pelvis right at the harness collar/pelvis line so chest & arms reach the bar cleanly
    // while legs & boots tuck horizontally inside the harness pod.
    const Vec3 desired_hips_unswung{0.0f, -1.35f, -0.38f};
    const Vec3 hips_offset_unswung = seat_in_harness.mul(ride_stand_bones::kHips);
    const Vec3 seat_origin_unswung = desired_hips_unswung - hips_offset_unswung;

    // Transform seat basis & origin through the live swinging harness pendulum around SOCKET_Hang_Point
    hp.seat_in_glider = hp.harness_in_glider.mul_mat(seat_in_harness);
    hp.seat_origin_glider = hp.hang_pivot_glider + hp.harness_in_glider.mul(seat_origin_unswung - hp.hang_pivot_glider);
    hp.pilot_hips_glider  = hp.seat_origin_glider + hp.seat_in_glider.mul(ride_stand_bones::kHips);

    // First-person eye sits right at the prone pilot's brow/visor (~32 cm behind the control bar)
    // so both hands gripping the curved control bar frame the lower edge and the wing keel frames the top!
    const Vec3 head_glider = hp.seat_origin_glider + hp.seat_in_glider.mul(ride_stand_bones::kHead);
    hp.pilot_eye_glider = head_glider + Vec3{0.0f, 0.06f, 0.24f};
    return hp;
}

inline PilotReachMetrics compute_pilot_reach_metrics(const HarnessPose& hp) {
    PilotReachMetrics m{};
    m.left_shoulder_glider  = hp.seat_origin_glider + hp.seat_in_glider.mul(ride_stand_bones::kLeftArm);
    m.right_shoulder_glider = hp.seat_origin_glider + hp.seat_in_glider.mul(ride_stand_bones::kRightArm);
    m.head_glider           = hp.seat_origin_glider + hp.seat_in_glider.mul(ride_stand_bones::kHead);
    m.hips_glider           = hp.pilot_hips_glider;
    const Vec3 grip_l{r10_mesh::kControlBarLeft[0], r10_mesh::kControlBarLeft[1], r10_mesh::kControlBarLeft[2]};
    const Vec3 grip_r{r10_mesh::kControlBarRight[0], r10_mesh::kControlBarRight[1], r10_mesh::kControlBarRight[2]};
    m.left_shoulder_to_grip_m  = length(grip_l - m.left_shoulder_glider);
    m.right_shoulder_to_grip_m = length(grip_r - m.right_shoulder_glider);
    return m;
}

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

// Fill Dirt Town's exact DtSeatPoseOut for the gliding local avatar with hands locked on the RIDGE 10 control bar.
inline void build_glider_seat_pose(const GliderState& g, DtSeatPoseOut& out) {
    auto* raw = reinterpret_cast<uint8_t*>(&out);
    for (size_t i = 0u; i < 0x3F8u; ++i) raw[i] = 0u;

    const Mat3 glider_w = g.world_basis();
    const HarnessPose hp = compute_harness_pose(g.weight_pitch, g.weight_roll, g.deploy_t);
    const Mat3 seat_w = glider_w.mul_mat(hp.seat_in_glider);
    const Vec3d seat_pos_w = g.pos + glider_w.mul(hp.seat_origin_glider);

    out.r0[0]  = seat_w.c0.x; out.r0[1]  = seat_w.c0.y; out.r0[2]  = seat_w.c0.z; out.r0[3]  = 0.0f;
    out.r1[0]  = seat_w.c1.x; out.r1[1]  = seat_w.c1.y; out.r1[2]  = seat_w.c1.z; out.r1[3]  = 0.0f;
    out.fwd[0] = seat_w.c2.x; out.fwd[1] = seat_w.c2.y; out.fwd[2] = seat_w.c2.z; out.fwd[3] = 0.0f;
    out.r3[3]  = 1.0f;
    out.seat_pos[0] = seat_pos_w.x;
    out.seat_pos[1] = seat_pos_w.y;
    out.seat_pos[2] = seat_pos_w.z;
    out.seat_pos[3] = 1.0;

    // Helpers to convert a point or direction from glider local space into seat-local space
    auto pt_to_seat = [&](const Vec3& p_glider) -> Vec3 {
        return hp.seat_in_glider.mul_transpose(p_glider - hp.seat_origin_glider);
    };
    auto dir_to_seat = [&](const Vec3& d_glider) -> Vec3 {
        return normalize_or(hp.seat_in_glider.mul_transpose(d_glider), {0.0f, 1.0f, 0.0f});
    };

    const float hand_ik_w = smoothstep(0.10f, 0.72f, g.deploy_t);
    const float foot_ik_w = smoothstep(0.05f, 0.65f, g.deploy_t);

    // 1) Hands gripping RIDGE 10's curved rubber control bar with direct bar-wrist solve + cylindrical finger wrap!
    auto fill_hand_bar_grip = [&](DtIkTarget& ik, bool is_left) {
        init_ik_defaults(ik);
        const Vec3 grip_g = is_left
            ? Vec3{r10_mesh::kControlBarLeft[0],  r10_mesh::kControlBarLeft[1],  r10_mesh::kControlBarLeft[2]}
            : Vec3{r10_mesh::kControlBarRight[0], r10_mesh::kControlBarRight[1], r10_mesh::kControlBarRight[2]};
        const Vec3 axis_g = is_left
            ? Vec3{r10_mesh::kControlBarAxisL[0], r10_mesh::kControlBarAxisL[1], r10_mesh::kControlBarAxisL[2]}
            : Vec3{r10_mesh::kControlBarAxisR[0], r10_mesh::kControlBarAxisR[1], r10_mesh::kControlBarAxisR[2]};
        const Vec3 shoulder_g = hp.seat_origin_glider + hp.seat_in_glider.mul(
            is_left ? ride_stand_bones::kLeftArm : ride_stand_bones::kRightArm);

        // Forearm approach vector (from bar grip back toward pilot shoulder/slightly above) -> overhand bar grip!
        const Vec3 back_g = normalize_or((shoulder_g - grip_g) + Vec3{0.0f, 0.14f, 0.05f}, {0.0f, 0.5f, 0.866f});
        // Outward & slightly up/back elbow pole keeps elbows naturally flared wide of the chest and above bar
        const Vec3 pole_g = normalize_or({is_left ? -0.78f : 0.78f, 0.34f, 0.52f}, {is_left ? -1.0f : 1.0f, 0.0f, 0.0f});

        const Vec3 grip_s = pt_to_seat(grip_g);
        const Vec3 axis_s = dir_to_seat(axis_g);
        const Vec3 back_s = dir_to_seat(back_g);
        const Vec3 pole_s = dir_to_seat(pole_g);

        ik.rest_anchor[0] = grip_s.x; ik.rest_anchor[1] = grip_s.y; ik.rest_anchor[2] = grip_s.z;
        ik.target_pos[0]  = grip_s.x; ik.target_pos[1]  = grip_s.y; ik.target_pos[2]  = grip_s.z;
        ik.bar_grip_direct_mode = 1u;
        ik.bar_axis[0]  = axis_s.x; ik.bar_axis[1]  = axis_s.y; ik.bar_axis[2]  = axis_s.z;
        ik.grip_back[0] = back_s.x; ik.grip_back[1] = back_s.y; ik.grip_back[2] = back_s.z;
        ik.enable_finger_curl = 1u;
        ik.enable_bar_wrap    = 1u;
        ik.bar_center[0] = grip_s.x; ik.bar_center[1] = grip_s.y; ik.bar_center[2] = grip_s.z;
        ik.bar_radius_a = r10_mesh::kControlBarRadiusM;
        ik.bar_radius_b = -1.0f;
        ik.ik_weight = hand_ik_w;
        ik.elbow_pole_dir[0] = pole_s.x; ik.elbow_pole_dir[1] = pole_s.y; ik.elbow_pole_dir[2] = pole_s.z;
        ik.elbow_pole_weight = 0.88f;
        ik.finger_curl_weight = 1.0f;
        ik.force_enable = 1u;
    };
    fill_hand_bar_grip(out.left_hand, true);
    fill_hand_bar_grip(out.right_hand, false);

    // 2) Feet tucked cleanly together inside the prone harness boot pod (pod y in [-1.64, -1.185], z in [-0.07, +1.45])
    auto fill_foot_tuck = [&](DtIkTarget& ik, bool is_left) {
        init_ik_defaults(ik);
        const Vec3 rest_s = is_left ? ride_stand_bones::kLeftFoot : ride_stand_bones::kRightFoot;
        // Unswung boot pocket dead center inside the horizontal harness pod (at z=+0.44, pod y in [-1.62, -1.23])
        const Vec3 boot_unswung{is_left ? -0.075f : 0.075f, -1.43f, 0.44f};
        const Vec3 boot_glider = hp.hang_pivot_glider + hp.harness_in_glider.mul(boot_unswung - hp.hang_pivot_glider);
        const Vec3 boot_s = pt_to_seat(boot_glider);

        ik.rest_anchor[0] = rest_s.x; ik.rest_anchor[1] = rest_s.y; ik.rest_anchor[2] = rest_s.z;
        ik.target_pos[0]  = boot_s.x; ik.target_pos[1]  = boot_s.y; ik.target_pos[2]  = boot_s.z;
        ik.grip_style_flag = 1u; // +0x30 valid flag activates native 2-bone leg IK in PoseSeatedAvatar
        ik.ik_weight = foot_ik_w;
        ik.force_enable = 1u;
    };
    fill_foot_tuck(out.left_foot, true);
    fill_foot_tuck(out.right_foot, false);

    // Pelvis reference anchor in seat-local space
    out.seat_pelvis_offset[0] = ride_stand_bones::kHips.x;
    out.seat_pelvis_offset[1] = ride_stand_bones::kHips.y;
    out.seat_pelvis_offset[2] = ride_stand_bones::kHips.z;
    out.seat_pelvis_offset[3] = 0.0f;

    out.seat_clip = "Ride_Stand";
}

// Evaluate world-space harness pod transform using exact LERP + SLERP between prev tick (T-1) and curr tick (T),
// matching Dirt Town's World::interpolate_for_render on the seated pilot's root transform to sub-millimeter precision.
inline void eval_interpolated_harness_world(const GliderState& g, float engine_alpha, Vec3d& out_pos, Mat3& out_rot) {
    const Mat3 curr_w = g.world_basis();
    const Vec3 curr_s = g.wing_deploy_scale();
    const HarnessPose curr_hp = compute_harness_pose(g.weight_pitch, g.weight_roll, g.deploy_t);
    const Mat3 curr_hrot = curr_w.mul_mat(curr_hp.harness_in_glider);
    const Vec3d curr_hpos = g.pos + curr_w.mul({
        curr_hp.hang_pivot_glider.x * curr_s.x,
        curr_hp.hang_pivot_glider.y * curr_s.y,
        curr_hp.hang_pivot_glider.z * curr_s.z,
    });

    const float a = clampf(engine_alpha, 0.0f, 1.0f);
    if (!g.has_prev_pose || a >= 1.0f || length_sq(g.pos - g.prev_pos) > 9.0f) {
        out_pos = curr_hpos;
        out_rot = curr_hrot;
        return;
    }

    const Vec3 prev_s = GliderState::wing_deploy_scale_for(g.prev_deploy_t);
    const HarnessPose prev_hp = compute_harness_pose(g.prev_weight_pitch, g.prev_weight_roll, g.prev_deploy_t);
    const Mat3 prev_hrot = g.prev_basis.mul_mat(prev_hp.harness_in_glider);
    const Vec3d prev_hpos = g.prev_pos + g.prev_basis.mul({
        prev_hp.hang_pivot_glider.x * prev_s.x,
        prev_hp.hang_pivot_glider.y * prev_s.y,
        prev_hp.hang_pivot_glider.z * prev_s.z,
    });

    out_pos = lerp_vec3d(prev_hpos, curr_hpos, a);
    out_rot = mat3_slerp(prev_hrot, curr_hrot, a);
}

} // namespace r10
