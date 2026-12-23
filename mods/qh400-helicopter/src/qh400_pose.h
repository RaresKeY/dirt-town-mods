#pragma once
/* Quartz QH-400 Utility Helicopter — Verified Seated Avatar Pose & Flight-Control IK (qh400_pose.h)
 *
 * Pure freestanding C++20 matching Dirt Town's verified PoseSeatedAvatar / DtSeatPoseOut (0x3F8)
 * and DtIkTarget (0xE0 seat-local float) ABI.
 *
 * Coordinate conversion:
 *   QH-400 local frame : +X right, +Y up, -Z forward (right-handed).
 *   Avatar seat frame  : +X left,  +Y up, +Z forward (right-handed).
 *   seat_in_heli = diag(-1, +1, -1) => det = (-1)*(+1)*(-1) = +1 (exact 180-deg yaw, right-handed!).
 */

#include "qh400_math.h"
#include "qh400_sim.h"
#include <stddef.h>
#include <stdint.h>

namespace qh_pose {

// The fixed step has already built the local hand coil by the time poses are
// drawn. Its two point lists per loop are separate from the physical chains.
struct HandCoilLoops {
    uintptr_t begin;
    uintptr_t end;
    uintptr_t capacity;

    bool drawable(bool vec_size_abi = false) const {
        if (vec_size_abi) return begin != 0u && end > 0u && end <= capacity;
        return begin && end > begin && end <= capacity && (end - begin) % 0x30u == 0;
    }
};

template <typename Prepare>
inline void prepare_crew_pose(HandCoilLoops* cab_loops, bool vec_size_abi, Prepare prepare) {
    if (!cab_loops || !cab_loops->drawable(vec_size_abi)) {
        prepare();
        return;
    }
    const uintptr_t saved_end = cab_loops->end;
    cab_loops->end = vec_size_abi ? 0u : cab_loops->begin;
    prepare();
    cab_loops->end = saved_end;
}

template <typename Prepare>
inline void prepare_crew_pose(HandCoilLoops* cab_loops, Prepare prepare) {
    prepare_crew_pose(cab_loops, false, prepare);
}

// Exact 0xE0-byte Dirt Town DtIkTarget struct consumed by PoseSeatedAvatar (seat-local floats).
struct alignas(16) DtIkTarget {
    float rest_anchor[4];         // +0x00: seat-local rest reference (used by foot IK & non-direct mode)
    float target_pos[4];          // +0x10: seat-local target grip/foot position
    float target_quat[4];         // +0x20: seat-local orientation quaternion (x, y, z, w)
    uint8_t grip_style_flag;      // +0x30: 1 activates native 2-bone foot IK when not in direct bar mode
    uint8_t bar_grip_direct_mode; // +0x31: 1 = direct bar-wrist solver from target_pos + bar_axis + grip_back
    uint8_t pad_32[14];
    float bar_axis[4];            // +0x40: unit tangent along control grip (pinky -> thumb direction)
    float grip_back[4];           // +0x50: unit vector pointing back from control grip toward forearm/pilot
    uint8_t grip_flag_0;          // +0x60: 0
    uint8_t enable_finger_curl;   // +0x61: 1 = apply hand grip curl
    uint8_t grip_flag_2;          // +0x62: 0
    uint8_t enable_bar_wrap;      // +0x63: 1 = cylindrical finger wrap around bar_center/bar_axis
    uint8_t pad_64[12];
    float bar_center[4];          // +0x70: seat-local point on grip centerline
    float bar_radius_a;           // +0x80: grip cylinder radius in meters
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

// The pose payload occupies 0x3F8 bytes. The build profile selects the machine slot.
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
    float seat_pelvis_offset[4];  // +0x3E0: seat-local pelvis anchor (Drive_Truck Hips)
    const char* seat_clip;        // +0x3F0: valid clip name in bare_body.skin ("Drive_Truck")
};
static_assert(sizeof(DtSeatPoseOut) == 0x400);
static_assert(offsetof(DtSeatPoseOut, seat_pos) == 0x40);
static_assert(offsetof(DtSeatPoseOut, left_hand) == 0x60);
static_assert(offsetof(DtSeatPoseOut, right_hand) == 0x140);
static_assert(offsetof(DtSeatPoseOut, left_foot) == 0x220);
static_assert(offsetof(DtSeatPoseOut, right_foot) == 0x300);
static_assert(offsetof(DtSeatPoseOut, seat_pelvis_offset) == 0x3E0);
static_assert(offsetof(DtSeatPoseOut, seat_clip) == 0x3F0);

// Verified Drive_Truck frame-0 bone anchors in bare_body.skin seat-local space (+X left, +Y up, +Z forward).
namespace drive_truck_bones {
static constexpr qh::Vec3 kHips          = { 0.0000f, 0.3853f, -0.1132f };
static constexpr qh::Vec3 kLeftShoulder  = { 0.1745f, 0.7541f, -0.1391f };
static constexpr qh::Vec3 kRightShoulder = {-0.1746f, 0.7541f, -0.1391f };
static constexpr qh::Vec3 kLeftFoot      = { 0.2636f, 0.1053f,  0.4843f };
static constexpr qh::Vec3 kRightFoot     = {-0.1036f, 0.1770f,  0.5672f };
} // namespace drive_truck_bones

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
    const qh::Vec3& grip_s,
    const qh::Vec3& bar_axis_s,
    const qh::Vec3& grip_back_s,
    const qh::Vec3& pole_s,
    float bar_radius_m) {
    init_ik_defaults(ik);
    const qh::Vec3 ax = qh::normalize(bar_axis_s);
    const qh::Vec3 bk = qh::normalize(grip_back_s);
    const qh::Vec3 pl = qh::normalize(pole_s);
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
    ik.ik_weight = 1.0f;
    ik.elbow_pole_dir[0] = pl.x; ik.elbow_pole_dir[1] = pl.y; ik.elbow_pole_dir[2] = pl.z;
    ik.elbow_pole_weight = 0.85f;
    ik.finger_curl_weight = 1.0f;
    ik.force_enable = 1u;
}

inline void fill_foot_pedal_ik(
    DtIkTarget& ik,
    const qh::Vec3& rest_foot_s,
    const qh::Vec3& pedal_s) {
    init_ik_defaults(ik);
    ik.rest_anchor[0] = rest_foot_s.x; ik.rest_anchor[1] = rest_foot_s.y; ik.rest_anchor[2] = rest_foot_s.z;
    ik.target_pos[0]  = pedal_s.x;     ik.target_pos[1]  = pedal_s.y;     ik.target_pos[2]  = pedal_s.z;
    ik.grip_style_flag = 1u;
    ik.ik_weight = 1.0f;
    ik.force_enable = 1u;
}

/* Populate Dirt Town's exact DtSeatPoseOut for pilot (seat=0) or co-pilot (seat=1).
 * Uses right-handed seat basis (r0 = -c0, r1 = +c1, fwd = -c2 -> det == +1), Drive_Truck clip,
 * Hips-compensated seat origin on the physical QH-400 seat pan, and seat-local float IK targets. */
inline void build_heli_seat_pose(const qh::HeliState& h, int32_t seat, DtSeatPoseOut& out) {
    auto* raw = reinterpret_cast<uint8_t*>(&out);
    for (size_t i = 0u; i < 0x3F8u; ++i) raw[i] = 0u;

    // Right-handed conversion from heli (+X right, +Y up, -Z fwd) to avatar seat (+X left, +Y up, +Z fwd):
    //   r0  = -h.basis.c0 (avatar left)
    //   r1  = +h.basis.c1 (avatar up)
    //   fwd = -h.basis.c2 (avatar forward)
    // det([r0, r1, fwd]) = (-1)*(+1)*(-1)*det(h.basis) = +1.
    out.r0[0]  = -h.basis.c0.x; out.r0[1]  = -h.basis.c0.y; out.r0[2]  = -h.basis.c0.z; out.r0[3]  = 0.0f;
    out.r1[0]  =  h.basis.c1.x; out.r1[1]  =  h.basis.c1.y; out.r1[2]  =  h.basis.c1.z; out.r1[3]  = 0.0f;
    out.fwd[0] = -h.basis.c2.x; out.fwd[1] = -h.basis.c2.y; out.fwd[2] = -h.basis.c2.z; out.fwd[3] = 0.0f;
    out.r3[3]  = 1.0f;

    // Convert seat-local vector to heli-local vector: s2h(x, y, z) = (-x, y, -z) (self-inverse).
    auto s2h = [](const qh::Vec3& s) -> qh::Vec3 { return {-s.x, s.y, -s.z}; };

    const qh::Vec3 desired_hips_h = qh::HeliState::seat_local_pos(seat);
    const qh::Vec3 seat_origin_h  = desired_hips_h - s2h(drive_truck_bones::kHips);
    const qh::Vec3d seat_origin_w = h.local_to_world(seat_origin_h);
    out.seat_pos[0] = seat_origin_w.x;
    out.seat_pos[1] = seat_origin_w.y;
    out.seat_pos[2] = seat_origin_w.z;
    out.seat_pos[3] = 1.0;

    auto pt_h_to_seat = [&](const qh::Vec3& p_h) -> qh::Vec3 {
        const qh::Vec3 d = p_h - seat_origin_h;
        return {-d.x, d.y, -d.z};
    };

    qh::Vec3 lh_h{}, rh_h{}, lf_h{}, rf_h{};
    h.compute_control_grips(lh_h, rh_h, lf_h, rf_h, seat);

    const qh::Vec3 lh_s = pt_h_to_seat(lh_h);
    const qh::Vec3 rh_s = pt_h_to_seat(rh_h);
    const qh::Vec3 lf_s = pt_h_to_seat(lf_h);
    const qh::Vec3 rf_s = pt_h_to_seat(rf_h);

    // Pilot (seat=0) left hand tracks articulated collective lever; co-pilot (seat=1) left hand
    // rests naturally on the static center-console upper grab edge (no PART_COPILOT_COLLECTIVE mesh).
    const qh::Mat3 col_r = qh::Mat3::rot_x(qh::clampf(h.collective, 0.0f, 1.0f) * 0.50f);
    const qh::Mat3 cyc_r = qh::Mat3::rot_x(h.cyclic_pitch * 0.24f).mul(qh::Mat3::rot_z(-h.cyclic_roll * 0.24f));
    const qh::Vec3 col_axis_s = (seat == 1)
        ? s2h(qh::Vec3{0.0f, 0.10f, -0.995f})
        : s2h(col_r.mul(qh::Vec3{0.0f, 0.35f, -0.94f}));
    const qh::Vec3 cyc_axis_s = s2h(cyc_r.mul(qh::Vec3{0.0f, 1.0f, 0.0f}));
    const qh::Vec3 col_back_s = drive_truck_bones::kLeftShoulder - lh_s;
    const qh::Vec3 cyc_back_s = drive_truck_bones::kRightShoulder - rh_s;

    fill_hand_grip_ik(out.left_hand,  lh_s, col_axis_s, col_back_s, { 0.72f, -0.45f, -0.52f}, 0.022f);
    if (seat == 1) {
        out.left_hand.finger_curl_weight = 0.55f;
    }
    fill_hand_grip_ik(out.right_hand, rh_s, cyc_axis_s, cyc_back_s, {-0.65f, -0.50f, -0.56f}, 0.020f);
    fill_foot_pedal_ik(out.left_foot,  drive_truck_bones::kLeftFoot,  lf_s);
    fill_foot_pedal_ik(out.right_foot, drive_truck_bones::kRightFoot, rf_s);

    out.seat_pelvis_offset[0] = drive_truck_bones::kHips.x;
    out.seat_pelvis_offset[1] = drive_truck_bones::kHips.y;
    out.seat_pelvis_offset[2] = drive_truck_bones::kHips.z;
    out.seat_pelvis_offset[3] = 0.0f;
    out.seat_clip = "Drive_Truck";
}

} // namespace qh_pose
