#pragma once
/* Dirt Town Vehicle Framework — Native GPU Grain Tools & Soil-Cutting Engine (vf_grain_tools.h)
 *
 * Clean-room reusable interface bridging ALL Vehicle Framework machines (skid-steer buckets,
 * dozer blades, forks, dump beds, solid chassis & tyres) to Dirt Town's GPU grain solver:
 *   1. Exact POD layouts for DtGrainTool (0x70 B, 16-byte aligned) & DtGrainToolForce (0x24 B)
 *   2. Watertight grain tool emission with exact rigid-body + articulated boom/bucket/wheel
 *      part-level linear & angular velocities, minimum wall thickness (>= 0.042 m), and seam overlap
 *   3. Real GPU grain-force readback -> smoothed bucket payload weight (kg / m^3) & bounded dig drag
 *   4. Fixed 60 Hz 7-point cutting-edge terrain excavation -> 3D physical grain spawning inside
 *      the hollow bucket cavity (with swell, material cut resistance, and full-bucket windrow overflow)
 *
 * Pure freestanding C++20 (zero CRT/STL; stack frames well below 3584 B).
 */

#include "vf_animation.h"
#include "vf_arrangement.h"
#include "vf_blueprints.h"
#include "vf_collision.h"
#include "vf_math.h"
#include <stddef.h>
#include <stdint.h>

namespace dt_vf {

constexpr float kGrainRadiusM = 0.05f;
constexpr float kGrainVolumeM3 = 0.00125f;         /* 800 grains / m^3 */
constexpr uint32_t kGroundMaterialSlots = 32u;     /* Five-bit terrain cell material ID */
constexpr uint32_t kMaxGrainTools = 1024u;
constexpr float kMinGrainWallHalfM = 0.042f;       /* Prevents r=0.05 m grains tunneling thin steel panels */
constexpr float kGrainBucketSeamPadM = 0.015f;     /* +0.030 m total span overlap across meeting bucket seams */
constexpr float kSoilSwellFactor = 1.20f;          /* Bank-to-loose excavated soil expansion factor */
constexpr float kMaxCutDepthPerTickM = 0.08f;      /* Max terrain carve depth per 60 Hz cutting tick */
constexpr float kMaxDiggableSoilCutPa = 1000000.0f; /* Materials >= 1.0 MPa (hard=true: ice 2M, asphalt 3M, rock/concrete/quartz 5M) refused */
constexpr uint32_t kGrainCutSampleCount = 7u;      /* 7 cutting-edge samples (spacing <= 0.25 m on 1.62 m lip) */

struct alignas(16) DtGrainTool {
    float pos[3];             /* +0x00: World center (m) */
    float flag_0c;            /* +0x0C: 0.0f for OBB/cyl */
    float axis_x[3];          /* +0x10: World orthonormal local-X */
    float hull_plane_count;   /* +0x1C: 0.0f */
    float axis_y[3];          /* +0x20: World orthonormal local-Y */
    float pad_2c;             /* +0x2C: 0.0f */
    float axis_z[3];          /* +0x30: World orthonormal local-Z */
    float pad_3c;             /* +0x3C: 0.0f */
    float half_extents[3];    /* +0x40: Half-size (m); cyl: half_len=hx, radius=hy */
    float shape_type;         /* +0x4C: 0.0f=OBB, 1.0f=Cylinder (along axis_x) */
    float lin_vel[3];         /* +0x50: World linear velocity AT pos: v_part + cross(omega_part, pos - pivot) */
    float hull_mesh_idx;      /* +0x5C: 0.0f */
    float ang_vel[3];         /* +0x60: World angular velocity (rad/s) */
    float container_id_p1;    /* +0x6C: 0.0f */
};
static_assert(sizeof(DtGrainTool) == 0x70);
static_assert(offsetof(DtGrainTool, axis_x) == 0x10);
static_assert(offsetof(DtGrainTool, axis_y) == 0x20);
static_assert(offsetof(DtGrainTool, axis_z) == 0x30);
static_assert(offsetof(DtGrainTool, half_extents) == 0x40);
static_assert(offsetof(DtGrainTool, shape_type) == 0x4C);
static_assert(offsetof(DtGrainTool, lin_vel) == 0x50);
static_assert(offsetof(DtGrainTool, ang_vel) == 0x60);
static_assert(offsetof(DtGrainTool, container_id_p1) == 0x6C);

struct DtGrainToolForce {
    float fx, fy, fz;
    float tx, ty, tz;
    float extra[3];
};
static_assert(sizeof(DtGrainToolForce) == 0x24);

/* Callbacks supplied by runtime host (plugin_main.cpp) or host unit tests. */
using GrainSpawnFn = bool (*)(void* ctx, const float pos[3], const float vel[3], uint32_t mat_id);
using GrainTerrainDigFn = float (*)(double x, double z, float target_y, float radius_m,
                                    uint32_t* out_mat_id, void* user_ctx);
using GrainMatQueryFn = bool (*)(double x, double z, uint32_t* out_mat_id, float* out_cut_pa, void* user_ctx);

/* Per-vehicle GPU grain tool tracking & soil-cutting remainder state (lives inside VehicleInstance). */
struct VehicleGrainState {
    uint32_t grain_tool_start;
    uint32_t grain_tool_end;
    uint32_t bucket_grain_start;
    uint32_t bucket_grain_end;
    float bucket_load_kg;
    Vec3 grain_drag_force_world;
    float cut_rem_m3[kGroundMaterialSlots];
    uint32_t spawn_rng;

    void reset() {
        grain_tool_start = 0u;
        grain_tool_end = 0u;
        bucket_grain_start = 0u;
        bucket_grain_end = 0u;
        bucket_load_kg = 0.0f;
        grain_drag_force_world = {};
        for (float& remainder : cut_rem_m3) remainder = 0.0f;
        spawn_rng = 0x9E3779B9u;
    }

    void clear_bucket_payload() {
        bucket_load_kg = 0.0f;
        grain_drag_force_world = {};
        for (float& remainder : cut_rem_m3) remainder = 0.0f;
    }
};

/* Stock Dirt Town materials.toml shear cutting resistance (Pa) indexed by 5-bit GroundCell mat_id (0..17).
 * Diggable soils/gravels/ores are <= 396 kPa; hard rock/pavement surfaces (hard=true) are 2.0..5.0 MPa. */
inline float default_soil_cut_pa(uint32_t mat_id) {
    static constexpr float kDefaultSoilCutPa[18] = {
          50000.0f, /*  0: sand */
         270000.0f, /*  1: gravel */
         100000.0f, /*  2: clay */
        3000000.0f, /*  3: asphalt (hard=true, refused) */
        2000000.0f, /*  4: ice (hard=true, refused) */
          37500.0f, /*  5: snow */
        5000000.0f, /*  6: rock (hard=true, refused) */
         396000.0f, /*  7: roadmix */
        5000000.0f, /*  8: concrete (hard=true, refused) */
          60000.0f, /*  9: duff (grass/forest topsoil) */
          60000.0f, /* 10: topsoil */
         270000.0f, /* 11: moraine */
         100000.0f, /* 12: dirt */
        5000000.0f, /* 13: quartz (hard=true, refused) */
         270000.0f, /* 14: quartz_gravel */
         300000.0f, /* 15: rusty_ore */
         300000.0f, /* 16: blue_ore_2 */
         300000.0f, /* 17: rusty_ore_2 */
    };
    if (mat_id >= 18u) return 5000000.0f;
    return kDefaultSoilCutPa[mat_id];
}

/* Convert material cut resistance (Pa) into a dimensionless excavation rate multiplier.
 * Returns 0.0f when the material is hard rock/concrete/asphalt/ice/quartz (>= 1.0 MPa). */
inline float soil_cut_rate_scale(
    uint32_t mat_id,
    const float* mat_cut_pa_override = nullptr,
    uint32_t override_count = 0u,
    float explicit_cut_pa = -1.0f
) {
    float cut_pa = explicit_cut_pa;
    if (cut_pa < 0.0f) {
        if (mat_cut_pa_override && mat_id < override_count) {
            cut_pa = mat_cut_pa_override[mat_id];
        } else {
            cut_pa = default_soil_cut_pa(mat_id);
        }
    }
    if (!isfinite_f(cut_pa) || cut_pa <= 0.0f || cut_pa >= kMaxDiggableSoilCutPa) {
        return 0.0f;
    }
    return clampf(75000.0f / maxf(cut_pa, 35000.0f), 0.35f, 1.35f);
}

/* Check whether a collider shape's parent part is currently visible & enabled in `pose.module_mask`. */
inline bool grain_shape_is_active(const ArrangementDef& arr, const ArrangementPose& pose, const ColliderShapeDef& s) {
    if (s.grain_tool_mode == kGrainToolNone) return false;
    if (s.kind == DT_VF_COL_TRIGGER_ZONE || s.kind == DT_VF_COL_WALKABLE_DECK) return false;
    if (s.parent_part_idx < 0) return true;
    const uint32_t pid = static_cast<uint32_t>(s.parent_part_idx);
    if (pid >= arr.part_count || pid >= kMaxPartsPerVehicle) return false;
    if (pose.visible[pid] == 0u) return false;
    const uint8_t grp = arr.parts[pid].modular_group;
    if (grp >= 1u && grp <= 7u) {
        if ((pose.module_mask & static_cast<uint8_t>(1u << grp)) == 0u) return false;
    }
    return true;
}

/* Compute exact vehicle-space point position, relative linear velocity, and relative angular
 * velocity for `pt_local` on articulated `part_idx` by walking the ancestor chain (max depth 8,
 * zero large stack buffers). Accurately propagates HingeActuator (boom, bucket, door, blade)
 * and Spin/TrackRoller (wheel) velocities through the parent DAG. */
inline void compute_part_kinematics_in_vehicle(
    const ArrangementDef& arr,
    const AnimationRigDef& rig,
    const ArrangementPose& pose,
    const float actuator_vel[kMaxActuators],
    float wheel_speed_l,
    float wheel_speed_r,
    float live_wheel_radius_m,
    int32_t part_idx,
    const Vec3& pt_local,
    Vec3& out_vp,
    Vec3& out_vel_rel_v,
    Vec3& out_omega_rel_v
) {
    out_vp = pt_local;
    out_vel_rel_v = {};
    out_omega_rel_v = {};
    if (part_idx < 0 || static_cast<uint32_t>(part_idx) >= arr.part_count
        || static_cast<uint32_t>(part_idx) >= kMaxPartsPerVehicle) {
        return;
    }

    int32_t chain[8]{};
    uint32_t depth = 0u;
    int32_t cur = part_idx;
    while (cur >= 0 && static_cast<uint32_t>(cur) < arr.part_count && depth < 8u) {
        chain[depth++] = cur;
        const int32_t par = arr.parts[cur].parent_idx;
        if (par >= cur) break; // Safety guard against malformed DAG
        cur = par;
    }

    Vec3 cur_vel_v{};
    Vec3 cur_omega_v{};
    for (uint32_t step = depth; step > 0u; --step) {
        const uint32_t k = step - 1u;
        const uint32_t p = static_cast<uint32_t>(chain[k]);
        if (k + 1u < depth) {
            const uint32_t par = static_cast<uint32_t>(chain[k + 1u]);
            const Vec3 r_parent = pose.model_space[p].pos - pose.model_space[par].pos;
            cur_vel_v += cross(cur_omega_v, r_parent);
        }
        for (uint32_t ci = 0u; ci < rig.channel_count && ci < kMaxAnimChannels; ++ci) {
            const auto& ch = rig.channels[ci];
            if (ch.part_idx != p) continue;
            if (ch.kind == AnimKind::HingeActuator) {
                uint32_t act_idx = kMaxActuators;
                if (ch.signal == AnimSignal::Actuator0) act_idx = 0u;
                else if (ch.signal == AnimSignal::Actuator1) act_idx = 1u;
                else if (ch.signal == AnimSignal::Actuator2) act_idx = 2u;
                else if (ch.signal == AnimSignal::Actuator3) act_idx = 3u;
                else if (ch.signal == AnimSignal::Actuator4) act_idx = 4u;
                else if (ch.signal == AnimSignal::Actuator5) act_idx = 5u;
                if (act_idx < kMaxActuators) {
                    const float rate = actuator_vel[act_idx] * ch.scale;
                    if (absf(rate) > 1e-6f) {
                        const Vec3 axis_v = pose.dir_in_vehicle_space(p, ch.axis);
                        cur_omega_v += axis_v * rate;
                    }
                }
            } else if (ch.kind == AnimKind::Spin || ch.kind == AnimKind::TrackRoller) {
                if (ch.signal == AnimSignal::WheelSpeedL || ch.signal == AnimSignal::WheelSpeedR) {
                    float eff_scale = ch.scale;
                    if (live_wheel_radius_m > 0.05f) {
                        const float sign = (ch.scale < 0.0f) ? -1.0f : 1.0f;
                        eff_scale = sign / live_wheel_radius_m;
                    }
                    const float spd = (ch.signal == AnimSignal::WheelSpeedL) ? wheel_speed_l : wheel_speed_r;
                    const float omega = spd * eff_scale;
                    if (absf(omega) > 1e-5f) {
                        const Vec3 axis_v = pose.dir_in_vehicle_space(p, ch.axis);
                        cur_omega_v += axis_v * omega;
                    }
                }
            }
        }
    }

    const uint32_t pid = static_cast<uint32_t>(part_idx);
    out_vp = pose.point_in_vehicle_space(pid, pt_local);
    const Vec3 d_part = out_vp - pose.model_space[pid].pos;
    out_vel_rel_v = cur_vel_v + cross(cur_omega_v, d_part);
    out_omega_rel_v = cur_omega_v;
}

/* Count how many DtGrainTool descriptors one active vehicle will emit (used to reserve slots
 * cleanly inside Dirt Town's hard 1024-tool GPU buffer on dense maps). */
inline uint32_t count_vehicle_grain_tools_core(const VehicleBlueprint& bp, const ArrangementPose& pose) {
    if (bp.is_external_plugin) return 0u;
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < bp.collision.shape_count && i < kMaxCollidersPerVehicle; ++i) {
        if (grain_shape_is_active(bp.arrangement, pose, bp.collision.shapes[i])) ++n;
    }
    return n;
}

/* Emit watertight DtGrainTool descriptors for one active vehicle.
 * Bucket shell panels are emitted first into [state.bucket_grain_start, state.bucket_grain_end)
 * followed by solid chassis/boom/fork OBBs & cylindrical wheel tools up to state.grain_tool_end.
 * Emits flag = 0u per VF tool so moving buckets/blades wake sleeping loose dirt piles. */
inline uint32_t emit_vehicle_grain_tools_core(
    const VehicleBlueprint& bp,
    const ArrangementPose& pose,
    const Vec3d& veh_pos,
    const Quat& veh_rot,
    const Vec3& veh_vel,
    const Vec3& veh_ang_vel,
    const Vec3& com_local,
    const float actuator_vel[kMaxActuators],
    float wheel_speed_l,
    float wheel_speed_r,
    float live_wheel_radius_m,
    VehicleGrainState& io_grain,
    DtGrainTool* out_tools,
    uint8_t* out_flags,
    uint32_t& io_count,
    uint32_t max_tools
) {
    io_grain.grain_tool_start = io_count;
    io_grain.bucket_grain_start = io_count;
    io_grain.bucket_grain_end = io_count;
    io_grain.grain_tool_end = io_count;

    if (!out_tools || bp.is_external_plugin) return 0u;
    const uint32_t cap = (max_tools < kMaxGrainTools) ? max_tools : kMaxGrainTools;
    if (io_count >= cap) return 0u;

    const Mat3 basis = quat_to_mat3(veh_rot);
    const Vec3 com_w = basis.mul(com_local);
    const uint32_t start_n = io_count;

    auto emit_one = [&](const ColliderShapeDef& s) {
        if (io_count >= cap) return;
        Vec3 vp{};
        Vec3 v_rel_v{};
        Vec3 w_rel_v{};
        compute_part_kinematics_in_vehicle(
            bp.arrangement, bp.anim_rig, pose, actuator_vel,
            wheel_speed_l, wheel_speed_r, live_wheel_radius_m,
            s.parent_part_idx, s.local_pos, vp, v_rel_v, w_rel_v
        );

        Quat vq = s.local_rot;
        if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle) {
            vq = quat_normalize(quat_mul(pose.model_space[s.parent_part_idx].rot, s.local_rot));
        }
        const Mat3 sm = quat_to_mat3(vq);
        const Vec3 ax = normalize_or(basis.mul(sm.right()),   {1.0f, 0.0f, 0.0f});
        const Vec3 ay = normalize_or(basis.mul(sm.up()),      {0.0f, 1.0f, 0.0f});
        const Vec3 az = normalize_or(basis.mul(sm.forward()), {0.0f, 0.0f, 1.0f});

        const Vec3 r_w = basis.mul(vp);
        const Vec3 lin_w = veh_vel + cross(veh_ang_vel, r_w - com_w) + basis.mul(v_rel_v);
        const Vec3 ang_w = veh_ang_vel + basis.mul(w_rel_v);

        // Guard against non-finite or extreme impulse spikes
        const float lv_len = length(lin_w);
        const Vec3 safe_lin = (lv_len > 25.0f) ? (lin_w * (25.0f / lv_len)) : lin_w;
        const float av_len = length(ang_w);
        const Vec3 safe_ang = (av_len > 12.0f) ? (ang_w * (12.0f / av_len)) : ang_w;

        DtGrainTool t{};
        t.pos[0] = static_cast<float>(veh_pos.x + static_cast<double>(r_w.x));
        t.pos[1] = static_cast<float>(veh_pos.y + static_cast<double>(r_w.y));
        t.pos[2] = static_cast<float>(veh_pos.z + static_cast<double>(r_w.z));
        t.flag_0c = 0.0f;

        t.axis_x[0] = ax.x; t.axis_x[1] = ax.y; t.axis_x[2] = ax.z;
        t.hull_plane_count = 0.0f;
        t.axis_y[0] = ay.x; t.axis_y[1] = ay.y; t.axis_y[2] = ay.z;
        t.pad_2c = 0.0f;
        t.axis_z[0] = az.x; t.axis_z[1] = az.y; t.axis_z[2] = az.z;
        t.pad_3c = 0.0f;

        if (s.grain_tool_mode == kGrainToolWheelCyl) {
            const float eff_r = (live_wheel_radius_m > 0.05f) ? live_wheel_radius_m : s.half_extents.y;
            t.half_extents[0] = maxf(s.half_extents.x, kMinGrainWallHalfM);
            t.half_extents[1] = maxf(eff_r, 0.05f);
            t.half_extents[2] = maxf(eff_r, 0.05f);
            t.shape_type = 1.0f; // Cylinder along axis_x
        } else if (s.grain_tool_mode == kGrainToolBucketShell) {
            // Enforce watertight wall thickness >= kMinGrainWallHalfM (0.042 m) so r=0.05 m grains
            // cannot tunnel thin panels, and add seam overlap on in-plane span axes (>= 0.08 m).
            auto pad_shell = [](float h) -> float {
                if (h < kMinGrainWallHalfM) return kMinGrainWallHalfM;
                if (h >= 0.08f) return h + kGrainBucketSeamPadM;
                return h;
            };
            t.half_extents[0] = pad_shell(s.half_extents.x);
            t.half_extents[1] = pad_shell(s.half_extents.y);
            t.half_extents[2] = pad_shell(s.half_extents.z);
            t.shape_type = 0.0f; // OBB
        } else {
            t.half_extents[0] = maxf(s.half_extents.x, 0.02f);
            t.half_extents[1] = maxf(s.half_extents.y, 0.02f);
            t.half_extents[2] = maxf(s.half_extents.z, 0.02f);
            t.shape_type = 0.0f; // OBB
        }

        t.lin_vel[0] = safe_lin.x; t.lin_vel[1] = safe_lin.y; t.lin_vel[2] = safe_lin.z;
        t.hull_mesh_idx = 0.0f;
        t.ang_vel[0] = safe_ang.x; t.ang_vel[1] = safe_ang.y; t.ang_vel[2] = safe_ang.z;
        t.container_id_p1 = 0.0f;

        if (out_flags) out_flags[io_count] = 0u; // Active moving tool wakes sleeping dirt piles
        out_tools[io_count++] = t;
    };

    // Pass 1: bucket/blade shell panels (contiguous range for exact payload force readback)
    io_grain.bucket_grain_start = io_count;
    for (uint32_t i = 0u; i < bp.collision.shape_count && i < kMaxCollidersPerVehicle; ++i) {
        const auto& s = bp.collision.shapes[i];
        if (s.grain_tool_mode != kGrainToolBucketShell) continue;
        if (!grain_shape_is_active(bp.arrangement, pose, s)) continue;
        emit_one(s);
    }
    io_grain.bucket_grain_end = io_count;

    // Pass 2: solid body OBBs & wheel cylinders
    for (uint32_t i = 0u; i < bp.collision.shape_count && i < kMaxCollidersPerVehicle; ++i) {
        const auto& s = bp.collision.shapes[i];
        if (s.grain_tool_mode == kGrainToolBucketShell) continue;
        if (!grain_shape_is_active(bp.arrangement, pose, s)) continue;
        emit_one(s);
    }
    io_grain.grain_tool_end = io_count;
    return io_count - start_n;
}

/* Read back real GPU grain reaction forces from Dirt Town's solver for one vehicle.
 * Computes live smoothed `io_grain.bucket_load_kg`, `io_bucket_load_m3`, and bounded dig resistance
 * `io_grain.grain_drag_force_world` (excluding static gravity weight already modeled in vehicle mass). */
inline void consume_vehicle_grain_forces_core(
    const VehicleBlueprint& bp,
    const ArrangementPose& pose,
    float base_mass_kg,
    const DtGrainToolForce* forces,
    uint32_t force_count,
    float dt,
    VehicleGrainState& io_grain,
    float& io_bucket_load_m3
) {
    if (bp.is_external_plugin) return;
    const float sdt = isfinite_f(dt) ? clampf(dt, 1e-4f, 0.05f) : (1.0f / 60.0f);

    const auto& ce = bp.collision.cutting_edge;
    const bool bucket_equipped = ce.enabled
        && ce.parent_part_idx >= 0
        && static_cast<uint32_t>(ce.parent_part_idx) < bp.arrangement.part_count
        && pose.visible[ce.parent_part_idx] != 0u
        && (ce.required_module_bit == 0u || ((pose.module_mask & ce.required_module_bit) != 0u));

    if (!bucket_equipped) {
        io_grain.bucket_load_kg = 0.0f;
        io_bucket_load_m3 = 0.0f;
        io_grain.grain_drag_force_world = {};
        return;
    }

    const float cap_m3 = maxf(0.05f, ce.bucket_capacity_m3);
    const float density = maxf(800.0f, ce.soil_density_kg_m3);
    const float max_payload_kg = clampf(cap_m3 * density * 1.35f, 100.0f, 1200.0f);

    Vec3 bucket_f{};
    if (forces && io_grain.bucket_grain_start < io_grain.bucket_grain_end) {
        const uint32_t end = (io_grain.bucket_grain_end < force_count) ? io_grain.bucket_grain_end : force_count;
        for (uint32_t i = io_grain.bucket_grain_start; i < end; ++i) {
            if (isfinite_f(forces[i].fx) && isfinite_f(forces[i].fy) && isfinite_f(forces[i].fz)) {
                bucket_f.x += forces[i].fx;
                bucket_f.y += forces[i].fy;
                bucket_f.z += forces[i].fz;
            }
        }
    }

    // Grains resting inside the hollow bucket exert downward (-Y) force on floor/heel panels.
    const float raw_kg = clampf(-bucket_f.y / 9.81f, 0.0f, max_payload_kg);
    const float load_rate = (raw_kg > io_grain.bucket_load_kg) ? 6.5f : 4.5f;
    io_grain.bucket_load_kg = exp_smooth(io_grain.bucket_load_kg, raw_kg, load_rate, sdt);
    if (io_grain.bucket_load_kg < 0.8f && raw_kg < 0.5f) {
        io_grain.bucket_load_kg = 0.0f;
    }
    io_bucket_load_m3 = clampf(io_grain.bucket_load_kg / density, 0.0f, cap_m3);

    // Isolate bucket shell dig drag from undercarriage rolling drag in loose dirt:
    //  - Bucket shell panels [bucket_grain_start, bucket_grain_end): full tactile dig drag (0.38*W horiz, +/-0.25*W vert),
    //    subtracting static payload gravity (-bucket_load_kg * g) so payload weight is never double-counted.
    //  - Undercarriage / chassis tools [bucket_grain_end, grain_tool_end): bounded loose-dirt rolling drag
    //    (0.06*W horiz, [-0.05*W, 0.0] vert) so driving through spilled dirt piles never bogs or buoys the chassis.
    Vec3 body_f{};
    if (forces && io_grain.bucket_grain_end < io_grain.grain_tool_end) {
        const uint32_t start = io_grain.bucket_grain_end;
        const uint32_t end = (io_grain.grain_tool_end < force_count) ? io_grain.grain_tool_end : force_count;
        for (uint32_t i = start; i < end; ++i) {
            if (isfinite_f(forces[i].fx) && isfinite_f(forces[i].fy) && isfinite_f(forces[i].fz)) {
                body_f.x += forces[i].fx;
                body_f.y += forces[i].fy;
                body_f.z += forces[i].fz;
            }
        }
    }

    const float veh_weight_n = maxf(250.0f, base_mass_kg) * 9.81f;
    const float max_bkt_horiz_n = veh_weight_n * 0.38f;
    const float max_bkt_vert_n = veh_weight_n * 0.25f;
    Vec3 clamped_bucket{bucket_f.x, bucket_f.y + io_grain.bucket_load_kg * 9.81f, bucket_f.z};
    const float bh_mag = sqrtf_fast(clamped_bucket.x * clamped_bucket.x + clamped_bucket.z * clamped_bucket.z);
    if (bh_mag > max_bkt_horiz_n && bh_mag > 1e-4f) {
        const float sc = max_bkt_horiz_n / bh_mag;
        clamped_bucket.x *= sc;
        clamped_bucket.z *= sc;
    }
    clamped_bucket.y = clampf(clamped_bucket.y, -max_bkt_vert_n, max_bkt_vert_n);

    const float max_body_horiz_n = veh_weight_n * 0.06f;
    const float max_body_down_n = veh_weight_n * 0.05f;
    Vec3 clamped_body{body_f.x, body_f.y, body_f.z};
    const float yh_mag = sqrtf_fast(clamped_body.x * clamped_body.x + clamped_body.z * clamped_body.z);
    if (yh_mag > max_body_horiz_n && yh_mag > 1e-4f) {
        const float sc = max_body_horiz_n / yh_mag;
        clamped_body.x *= sc;
        clamped_body.z *= sc;
    }
    clamped_body.y = clampf(clamped_body.y, -max_body_down_n, 0.0f);

    const Vec3 target_drag = clamped_bucket + clamped_body;

    io_grain.grain_drag_force_world.x = exp_smooth(io_grain.grain_drag_force_world.x, target_drag.x, 12.0f, sdt);
    io_grain.grain_drag_force_world.y = exp_smooth(io_grain.grain_drag_force_world.y, target_drag.y, 12.0f, sdt);
    io_grain.grain_drag_force_world.z = exp_smooth(io_grain.grain_drag_force_world.z, target_drag.z, 12.0f, sdt);
}

/* Shared cutting-edge lip & heel terrain sample used identically by 3D grain excavation,
 * legacy heightfield dig fallback, and dynamic Jolt bucket cutting-mode gating. */
struct CuttingEdgeTerrainSample {
    bool valid = false;
    Vec3d lip_w{};
    Vec3d heel_w{};
    Vec3 bucket_fwd_w{};
    Vec3 bucket_left_w{};
    Vec3 bucket_up_w{};
    float gy_lip = 0.0f;
    float gy_heel = 0.0f;
    float bkt_pitch = 0.0f;
    float bkt_pitch_rel = 0.0f;
    float lip_pen = 0.0f;
    float heel_pen = 0.0f;
};

inline CuttingEdgeTerrainSample sample_cutting_edge_terrain(
    const VehicleBlueprint& bp,
    const ArrangementPose& pose,
    const Vec3d& veh_pos,
    const Mat3& basis,
    TerrainHeightFn terrain_fn,
    void* terrain_ctx
) {
    CuttingEdgeTerrainSample out{};
    const auto& ce = bp.collision.cutting_edge;
    if (!terrain_fn || !ce.enabled || ce.parent_part_idx < 0) return out;
    const uint32_t bpid = static_cast<uint32_t>(ce.parent_part_idx);
    if (bpid >= bp.arrangement.part_count || bpid >= kMaxPartsPerVehicle) return out;
    if (pose.visible[bpid] == 0u) return out;
    if (ce.required_module_bit != 0u && (pose.module_mask & ce.required_module_bit) == 0u) return out;

    const Vec3 lip_v = pose.point_in_vehicle_space(bpid, ce.lip_center_local);
    const Vec3 heel_v = pose.point_in_vehicle_space(bpid, ce.heel_center_local);
    const Vec3 lip_r_w = basis.mul(lip_v);
    const Vec3 heel_r_w = basis.mul(heel_v);

    out.lip_w = {
        veh_pos.x + static_cast<double>(lip_r_w.x),
        veh_pos.y + static_cast<double>(lip_r_w.y),
        veh_pos.z + static_cast<double>(lip_r_w.z),
    };
    out.heel_w = {
        veh_pos.x + static_cast<double>(heel_r_w.x),
        veh_pos.y + static_cast<double>(heel_r_w.y),
        veh_pos.z + static_cast<double>(heel_r_w.z),
    };

    out.bucket_fwd_w = normalize_or(basis.mul(lip_v - heel_v), basis.forward());
    out.bucket_left_w = normalize_or(basis.mul(pose.dir_in_vehicle_space(bpid, {1.0f, 0.0f, 0.0f})), basis.right());
    // Canonical right-handed frame (+X left, +Y up, +Z forward): cross(+Z fwd, +X left) = +Y up
    out.bucket_up_w = normalize_or(cross(out.bucket_fwd_w, out.bucket_left_w), basis.up());

    const float f_horiz = sqrtf_fast(out.bucket_fwd_w.x * out.bucket_fwd_w.x + out.bucket_fwd_w.z * out.bucket_fwd_w.z);
    out.bkt_pitch = -atan2f_fast(out.bucket_fwd_w.y, maxf(f_horiz, 1e-4f));

    const float gy_lip_c = terrain_fn(out.lip_w.x, out.lip_w.z, static_cast<float>(out.lip_w.y) + 0.5f, terrain_ctx);
    if (!isfinite_f(gy_lip_c)) return out;
    float gy_heel_c = terrain_fn(out.heel_w.x, out.heel_w.z, static_cast<float>(out.heel_w.y) + 0.5f, terrain_ctx);
    if (!isfinite_f(gy_heel_c)) gy_heel_c = gy_lip_c;

    const float dx_lh = static_cast<float>(out.lip_w.x - out.heel_w.x);
    const float dz_lh = static_cast<float>(out.lip_w.z - out.heel_w.z);
    const float horiz_lh = sqrtf_fast(dx_lh * dx_lh + dz_lh * dz_lh);
    // Same sign convention as bkt_pitch: +ve when terrain drops from heel to lip (downhill), -ve when uphill
    const float terrain_slope_pitch = (horiz_lh > 0.05f)
        ? -atan2f_fast(gy_lip_c - gy_heel_c, horiz_lh)
        : 0.0f;

    out.gy_lip = gy_lip_c;
    out.gy_heel = gy_heel_c;
    out.bkt_pitch_rel = out.bkt_pitch - terrain_slope_pitch;
    out.lip_pen = gy_lip_c - static_cast<float>(out.lip_w.y);
    out.heel_pen = gy_heel_c - static_cast<float>(out.heel_w.y);
    out.valid = true;
    return out;
}

/* Fixed 60 Hz 7-point soil cutting -> real 3D physical grain spawning into the hollow bucket cavity.
 * Call right inside the GrainSystem::setTools hook (before GrainSystem::tick consumes pending_spawns).
 * Returns total number of 3D grains spawned this tick. */
inline uint32_t step_vehicle_soil_cutting_grains_core(
    const VehicleBlueprint& bp,
    const ArrangementPose& pose,
    const Vec3d& veh_pos,
    const Quat& veh_rot,
    const Vec3& veh_vel,
    const Vec3& veh_ang_vel,
    const Vec3& com_local,
    const float actuator_vel[kMaxActuators],
    float wheel_speed_l,
    float wheel_speed_r,
    float live_wheel_radius_m,
    TerrainHeightFn terrain_fn,
    void* terrain_ctx,
    GrainTerrainDigFn dig_fn,
    void* dig_ctx,
    GrainSpawnFn spawn_fn,
    void* spawn_ctx,
    VehicleGrainState& io_grain,
    float& io_bucket_load_m3,
    uint32_t& io_bucket_mat_id,
    const float* mat_cut_pa_override = nullptr,
    uint32_t override_count = 0u,
    GrainMatQueryFn mat_query_fn = nullptr,
    void* mat_query_ctx = nullptr
) {
    if (bp.is_external_plugin || !terrain_fn || !dig_fn || !spawn_fn) return 0u;
    const auto& ce = bp.collision.cutting_edge;
    if (!ce.enabled || ce.parent_part_idx < 0) return 0u;
    const uint32_t bpid = static_cast<uint32_t>(ce.parent_part_idx);
    if (bpid >= bp.arrangement.part_count || bpid >= kMaxPartsPerVehicle) return 0u;
    if (pose.visible[bpid] == 0u) return 0u;
    if (ce.required_module_bit != 0u && (pose.module_mask & ce.required_module_bit) == 0u) return 0u;

    const Mat3 basis = quat_to_mat3(veh_rot);
    const Vec3 com_w = basis.mul(com_local);

    const CuttingEdgeTerrainSample cs = sample_cutting_edge_terrain(
        bp, pose, veh_pos, basis, terrain_fn, terrain_ctx
    );
    if (!cs.valid) return 0u;
    const Vec3& bucket_fwd_w = cs.bucket_fwd_w;
    const Vec3& bucket_left_w = cs.bucket_left_w;
    const Vec3& bucket_up_w = cs.bucket_up_w;
    const float bkt_pitch = cs.bkt_pitch;
    const float bkt_pitch_rel = cs.bkt_pitch_rel;
    const float lip_pen_c = cs.lip_pen;
    const float heel_pen_c = cs.heel_pen;

    // Separate rigid-body lip travel from articulated boom/tilt arc velocity so raising/lowering the
    // boom while stationary never masquerades as forward soil cutting!
    Vec3 lip_vp{};
    Vec3 lip_v_rel_v{};
    Vec3 lip_w_rel_v{};
    compute_part_kinematics_in_vehicle(
        bp.arrangement, bp.anim_rig, pose, actuator_vel,
        wheel_speed_l, wheel_speed_r, live_wheel_radius_m,
        ce.parent_part_idx, ce.lip_center_local, lip_vp, lip_v_rel_v, lip_w_rel_v
    );
    const Vec3 lip_r_w = basis.mul(lip_vp);
    const Vec3 lip_rigid_vel_w = veh_vel + cross(veh_ang_vel, lip_r_w - com_w);
    const Vec3 lip_vel_w = lip_rigid_vel_w + basis.mul(lip_v_rel_v);

    const Vec3 veh_fwd_w = basis.forward();
    const Vec3 bucket_fwd_horiz = normalize_or(
        {bucket_fwd_w.x, 0.0f, bucket_fwd_w.z},
        normalize_or({veh_fwd_w.x, 0.0f, veh_fwd_w.z}, {0.0f, 0.0f, 1.0f})
    );
    const float v_rigid_lip_fwd = dot(lip_rigid_vel_w, bucket_fwd_horiz);
    const float v_lip_up = lip_vel_w.y;
    const float v_veh_fwd = dot(veh_vel, veh_fwd_w);

    const bool digging_angle = (bkt_pitch_rel >= -0.06f && bkt_pitch_rel <= 0.55f)
        && (bkt_pitch >= -0.35f && bkt_pitch <= 0.70f);
    const bool edge_leads_heel = (lip_pen_c >= heel_pen_c - 0.025f);
    const bool scooping = digging_angle && edge_leads_heel
        && (v_veh_fwd > 0.10f) && (v_rigid_lip_fwd > 0.08f) && (v_lip_up < 0.22f);
    const bool backdrag = !scooping
        && (bkt_pitch_rel >= 0.12f && bkt_pitch_rel <= 1.05f)
        && (v_veh_fwd < -0.10f) && (v_rigid_lip_fwd < -0.08f) && (v_lip_up < 0.22f);
    if (!scooping && !backdrag) return 0u;

    const float hw = maxf(0.12f, ce.half_width_m * 0.96f); // Spacing <= 0.25 m across 1.62 m S70 lip
    const float sample_rad = clampf((2.0f * hw) / static_cast<float>(kGrainCutSampleCount - 1u), 0.16f, 0.28f);
    const float cap_m3 = maxf(0.05f, ce.bucket_capacity_m3);
    const float cavity_max_x = maxf(0.05f, ce.half_width_m - 0.13f); // Keeps r=0.05 m grains clear of cheek OBBs
    static constexpr float kSampleFrac[kGrainCutSampleCount] = {
        -1.0f, -0.6666667f, -0.3333333f, 0.0f, 0.3333333f, 0.6666667f, 1.0f
    };

    auto next_unit_f = [&]() -> float {
        io_grain.spawn_rng = io_grain.spawn_rng * 1664525u + 1013904223u;
        return static_cast<float>((io_grain.spawn_rng >> 8u) & 0xFFFFu) * (1.0f / 65535.0f);
    };

    uint32_t spawned_total = 0u;
    constexpr uint32_t kMaxSpawnsPerVehicleTick = 96u;
    constexpr uint32_t kMaxSpawnsPerSampleTick = 24u;

    for (uint32_t k = 0u; k < kGrainCutSampleCount && spawned_total < kMaxSpawnsPerVehicleTick; ++k) {
        const float x_local = ce.lip_center_local.x + kSampleFrac[k] * hw;
        const Vec3 pt_local{x_local, ce.lip_center_local.y, ce.lip_center_local.z};
        const Vec3 vp = pose.point_in_vehicle_space(bpid, pt_local);
        const Vec3 r_w = basis.mul(vp);
        const double wx = veh_pos.x + static_cast<double>(r_w.x);
        const double wy = veh_pos.y + static_cast<double>(r_w.y);
        const double wz = veh_pos.z + static_cast<double>(r_w.z);

        const float gy = terrain_fn(wx, wz, static_cast<float>(wy) + 0.5f, terrain_ctx);
        if (!isfinite_f(gy)) continue;
        const float pen = gy - static_cast<float>(wy);
        if (pen <= 0.008f) continue;

        uint32_t queried_mat = io_bucket_mat_id;
        float queried_pa = -1.0f;
        float rate_scale = 1.0f;
        if (mat_query_fn && mat_query_fn(wx, wz, &queried_mat, &queried_pa, mat_query_ctx)) {
            if (queried_mat >= kGroundMaterialSlots) continue;
            rate_scale = soil_cut_rate_scale(queried_mat, mat_cut_pa_override, override_count, queried_pa);
            if (rate_scale <= 0.0f) continue; // Refuse rock/concrete BEFORE carving terrain!
        }

        const float max_depth = scooping ? kMaxCutDepthPerTickM : 0.030f;
        const float depth_mult = scooping ? rate_scale : (rate_scale * 0.55f);
        const float cut_depth = clampf(pen * depth_mult, 0.0f, max_depth);
        if (cut_depth <= 0.002f) continue;
        const float target_y = gy - cut_depth;

        uint32_t carved_mat = queried_mat;
        const float carved_dv = dig_fn(wx, wz, target_y, sample_rad, &carved_mat, dig_ctx);
        if (carved_mat >= kGroundMaterialSlots || !isfinite_f(carved_dv) || carved_dv <= 1e-6f) continue;

        const float post_rate = soil_cut_rate_scale(carved_mat, mat_cut_pa_override, override_count, queried_pa);
        if (post_rate <= 0.0f) continue;

        io_bucket_mat_id = carved_mat;
        float& cut_remainder = io_grain.cut_rem_m3[carved_mat];
        cut_remainder += carved_dv * kSoilSwellFactor;

        // Throttle bucket over-stuffing: once >= 92% rated capacity (or back-dragging), spawn ahead as a windrow!
        const bool windrow_ahead = backdrag || (io_bucket_load_m3 >= 0.92f * cap_m3);

        // Compute lateral cavity anchor clamped safely inside the left/right cheek walls
        const float safe_x = clampf(x_local, -cavity_max_x, cavity_max_x);
        const Vec3 safe_lip_vp = pose.point_in_vehicle_space(bpid, {safe_x, ce.lip_center_local.y, ce.lip_center_local.z});
        const Vec3 safe_lip_r = basis.mul(safe_lip_vp);
        const Vec3 safe_lip_w{
            static_cast<float>(veh_pos.x + static_cast<double>(safe_lip_r.x)),
            static_cast<float>(veh_pos.y + static_cast<double>(safe_lip_r.y)),
            static_cast<float>(veh_pos.z + static_cast<double>(safe_lip_r.z)),
        };

        uint32_t sample_spawns = 0u;
        while (cut_remainder >= kGrainVolumeM3
               && sample_spawns < kMaxSpawnsPerSampleTick
               && spawned_total < kMaxSpawnsPerVehicleTick) {
            const float u0 = next_unit_f();
            const float u1 = next_unit_f();
            const float u2 = next_unit_f();
            const float lat_j = (u2 * 2.0f - 1.0f) * 0.025f;

            Vec3 sp{};
            Vec3 sv{};
            if (!windrow_ahead) {
                // Spawn strictly inside the open hollow bucket cavity:
                //   0.16..0.28 m behind cutting lip along -bucket_fwd
                //   0.125..0.185 m above bucket floor along +bucket_up (clears 0.042 m floor + r=0.05 m)
                const float back_d = lerpf(0.16f, 0.28f, u0);
                const float up_d   = lerpf(0.125f, 0.185f, u1);
                sp = safe_lip_w - bucket_fwd_w * back_d + bucket_up_w * up_d + bucket_left_w * lat_j;
                sv = lip_vel_w * 0.30f + bucket_up_w * 0.35f - bucket_fwd_w * 0.45f;
            } else {
                // Bulldozed windrow ahead of lip when bucket >= 92% full or back-dragging
                const float fwd_d = lerpf(0.14f, 0.26f, u0);
                const float up_d  = lerpf(0.09f, 0.15f, u1);
                sp = safe_lip_w + bucket_fwd_w * fwd_d + bucket_up_w * up_d + bucket_left_w * lat_j;
                sv = lip_vel_w * 0.35f + bucket_up_w * 0.22f + bucket_fwd_w * 0.30f;
            }
            // Keep grain cleanly above newly carved ground so heightfield contact never ejects it downward
            if (sp.y < target_y + 0.07f) sp.y = target_y + 0.07f;

            const float sp_arr[3] = {sp.x, sp.y, sp.z};
            const float sv_arr[3] = {sv.x, sv.y, sv.z};
            if (!spawn_fn(spawn_ctx, sp_arr, sv_arr, carved_mat)) {
                break; // Pending grain spawn queue full — preserve cut_rem_m3 cleanly for next tick
            }
            cut_remainder -= kGrainVolumeM3;
            ++sample_spawns;
            ++spawned_total;
        }
    }
    return spawned_total;
}

} // namespace dt_vf
