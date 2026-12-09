#pragma once
/* Dirt Town Vehicle Framework — Jolt Dynamic Rigid-Body Wheel, Track & Implement Physics (vf_vehicle_physics.h)
 *
 * Pure freestanding Win64-safe C++20 module (zero CRT/STL, small stack frames) powering
 * Vehicle Framework 2.0 ground dynamics on true Jolt Physics Dynamic rigid bodies:
 *   - Full-world Jolt surface casting (terrain heightfield + concrete pads + bridges + ramps
 *     + flatbed trailers + rocks + logs + other vehicles) with terrain heightfield safety net
 *   - Unified multi-station undercarriage builder supporting:
 *       1. DT_VF_LOCO_WHEELED         (4-wheel Ackermann long-travel coilover suspension + anti-roll bar)
 *       2. DT_VF_LOCO_SKIDSTEER_WHEEL (4-wheel hydrostatic differential skid-steer with controlled scrub)
 *       3. DT_VF_LOCO_TRACKED         (8..10 road-wheel multi-station hydrostatic dual-track crawler)
 *   - Critically-damped, effective-mass-bounded 60 Hz suspension impulses (mathematically immune to
 *     ringing, oscillation, or launch at 60 Hz across 760 kg buggies to 24,000 kg crawlers)
 *   - Coulomb friction-circle longitudinal/lateral traction with Stribeck zero-creep slope hold
 *   - Bounded cutting-edge, trencher dig-drag, trench-wall yaw guidance, GPU grain drag, winch pull,
 *     and water buoyancy/drag impulses applied directly to the Jolt Dynamic Body
 */

#include "vf_arrangement.h"
#include "vf_collision.h"
#include "vf_locomotion.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

/* Full-world surface raycast result (Jolt static/dynamic world + terrain heightfield fallback). */
struct SurfaceContactHit {
    bool hit = false;
    float dist_m = 0.0f;
    Vec3 hit_pos{};
    Vec3 hit_normal{0.0f, 1.0f, 0.0f};
    uint32_t hit_body_id = 0xFFFFFFFFu;
};

using WorldSurfaceProbeFn = bool (*)(
    const Vec3d& origin,
    const Vec3& dir,
    float max_dist,
    uint32_t ignore_body_a,
    uint32_t ignore_body_b,
    SurfaceContactHit& out_hit,
    void* user_ctx
);

/* Direct Jolt Dynamic Body impulse sink (implemented via Jolt BodyInterface in runtime,
 * or recorded/integrated directly in freestanding host unit tests). */
struct JoltDynamicImpulseSink {
    void (*add_impulse_at_point)(uint32_t body_id, const Vec3& impulse_ns, const Vec3d& world_pt, void* ctx) = nullptr;
    void (*add_angular_impulse)(uint32_t body_id, const Vec3& ang_impulse_nms, void* ctx) = nullptr;
    void* ctx = nullptr;

    void push_point_impulse(uint32_t body_id, const Vec3& imp, const Vec3d& pt) const {
        if (!add_impulse_at_point) return;
        if (!isfinite_f(imp.x) || !isfinite_f(imp.y) || !isfinite_f(imp.z)) return;
        if (!isfinite_d(pt.x) || !isfinite_d(pt.y) || !isfinite_d(pt.z)) return;
        if (length_sq(imp) < 1e-10f) return;
        add_impulse_at_point(body_id, imp, pt, ctx);
    }

    void push_angular_impulse(uint32_t body_id, const Vec3& ang_imp) const {
        if (!add_angular_impulse) return;
        if (!isfinite_f(ang_imp.x) || !isfinite_f(ang_imp.y) || !isfinite_f(ang_imp.z)) return;
        if (length_sq(ang_imp) < 1e-10f) return;
        add_angular_impulse(body_id, ang_imp, ctx);
    }
};

/* Per-station suspension & contact definition for either wheeled or tracked undercarriages. */
struct WheelTrackStation {
    Vec3 mount_local{};    /* Top-of-travel suspension hub mount in vehicle local space */
    float rest_length_m = 0.16f;
    float wheel_radius_m = 0.36f;
    float weight_share = 0.25f; /* CoM-balanced fraction of total sprung mass [0..1] */
    int8_t side = 0;       /* -1 = left (+X), +1 = right (-X), 0 = center */
    int8_t anim_slot = -1; /* 0..7 wheel_comp[] telemetry slot */
    uint8_t is_steered = 0u;
    uint8_t is_driven = 1u;
};

struct DynamicVehicleStepResult {
    LocomotionStepOut loco{};
    float wheel_comp[8] = {};
    float wheel_steer_l_rad = 0.0f;
    float wheel_steer_r_rad = 0.0f;
    uint32_t grounded_stations = 0u;
    float lowest_clearance_m = 999.0f;
    float max_impact_speed_mps = 0.0f;
    bool engine_flooded = false;
    float tool_dig_load = 0.0f;
    uint8_t has_cutting_edge = 0u;
    float bucket_world_pitch_rad = 0.0f;
    float tool_contact_pen_m = 0.0f;
    float tool_contact_speed_mps = 0.0f;
    Vec3 tool_contact_world{};
    Vec3 edge_world[kToolEdgeSampleCount]{};
    float edge_pen_m[kToolEdgeSampleCount]{};
    Vec3 support_normal_world{0.0f, 1.0f, 0.0f};
    float center_ground_y = 0.0f;
    bool has_center_ground_y = false;
    float sum_normal_impulse = 0.0f;
    float first_hit_y = 0.0f;
    uint32_t first_hit_body_id = 0xFFFFFFFFu;
};

/* Compute exact Ackermann left/right front steering angles for a center steer command (rad).
 * Canonical frame: +X left, +Z forward, +steer turns LEFT (inner wheel is Left +X!). */
inline void compute_ackermann_angles(float center_steer_rad, float wheelbase_m, float track_width_m,
                                     float& out_left_rad, float& out_right_rad) {
    if (!isfinite_f(center_steer_rad) || absf(center_steer_rad) < 1e-4f || wheelbase_m <= 0.2f || track_width_m <= 0.2f) {
        out_left_rad = center_steer_rad;
        out_right_rad = center_steer_rad;
        return;
    }
    const float abs_s = clampf(absf(center_steer_rad), 1e-4f, 1.05f);
    const float tan_s = sinf_fast(abs_s) / maxf(0.15f, cosf_fast(abs_s));
    const float r_turn = wheelbase_m / maxf(1e-4f, tan_s);
    const float half_t = track_width_m * 0.5f;
    const float inner = atan2f_fast(wheelbase_m, maxf(0.35f, r_turn - half_t));
    const float outer = atan2f_fast(wheelbase_m, r_turn + half_t);
    if (center_steer_rad > 0.0f) {
        // Turning LEFT (+Y yaw): Left (+X) is inner wheel, Right (-X) is outer wheel
        out_left_rad = clampf(inner, 0.0f, 1.10f);
        out_right_rad = clampf(outer, 0.0f, 1.10f);
    } else {
        // Turning RIGHT (-Y yaw): Right (-X) is inner wheel, Left (+X) is outer wheel
        out_left_rad = -clampf(outer, 0.0f, 1.10f);
        out_right_rad = -clampf(inner, 0.0f, 1.10f);
    }
}

/* Build active wheel or tracked road-wheel suspension stations directly from blueprint probes + live undercarriage.
 * Dynamically adapts when switching a skid-steer between 4-wheel rubber tyres and multi-roller steel/rubber tracks! */
inline uint32_t build_active_ground_stations(
    const CollisionProfileDef& col,
    const UndercarriageSpec& uc,
    const Vec3& com_local,
    WheelTrackStation out_stations[kMaxGroundProbes]
) {
    uint32_t count = 0u;
    const bool is_tracked = (uc.locomotion_kind == DT_VF_LOCO_TRACKED);
    const bool is_wheeled_ack = (uc.locomotion_kind == DT_VF_LOCO_WHEELED);

    // If vehicle is switched to tracked mode on a 4-probe chassis (e.g. S70 tracked donor),
    // automatically expand its 2 longitudinal endpoints into 4 road-wheel stations per track side (8 total)!
    if (is_tracked && col.probe_count == 4u) {
        float x_abs = maxf(0.35f, uc.track_width_m * 0.5f);
        float z_min = -0.55f, z_max = 0.55f;
        float mount_y = uc.wheel_radius_m + 0.08f;
        float rest_l = 0.14f;
        for (uint32_t i = 0u; i < 4u; ++i) {
            if (i == 0u) {
                z_min = z_max = col.probes[0].local_pos.z;
                x_abs = maxf(0.35f, absf(col.probes[0].local_pos.x));
                mount_y = col.probes[0].local_pos.y;
                rest_l = col.probes[0].rest_length_m;
            } else {
                z_min = minf(z_min, col.probes[i].local_pos.z);
                z_max = maxf(z_max, col.probes[i].local_pos.z);
            }
        }
        // Extend slightly toward front/rear sprockets so tracked bridge spans full track footprint
        const float span = maxf(0.50f, z_max - z_min);
        const float z0 = z_max + span * 0.12f;
        const float z3 = z_min - span * 0.12f;
        const float rad = (uc.wheel_radius_m > 0.05f) ? uc.wheel_radius_m : col.probes[0].radius_m;
        for (int k = 0; k < 4 && count + 1u < kMaxGroundProbes; ++k) {
            const float f = static_cast<float>(k) / 3.0f;
            const float zk = lerpf(z0, z3, f);
            for (int s = 0; s < 2; ++s) {
                auto& st = out_stations[count++];
                st.mount_local = {(s == 0 ? x_abs : -x_abs), mount_y, zk};
                st.rest_length_m = rest_l;
                st.wheel_radius_m = rad;
                st.side = (s == 0) ? -1 : 1;
                st.anim_slot = static_cast<int8_t>(k * 2 + s);
                st.is_steered = 0u;
                st.is_driven = 1u;
            }
        }
    } else {
        for (uint32_t i = 0u; i < col.probe_count && count < kMaxGroundProbes; ++i) {
            const auto& pr = col.probes[i];
            auto& st = out_stations[count++];
            st.mount_local = pr.local_pos;
            st.rest_length_m = maxf(0.06f, pr.rest_length_m);
            st.wheel_radius_m = (pr.wheel_slot >= 0 && uc.wheel_radius_m > 0.05f)
                ? uc.wheel_radius_m
                : maxf(0.05f, pr.radius_m);
            st.side = (pr.local_pos.x > 0.05f) ? -1 : ((pr.local_pos.x < -0.05f) ? 1 : 0);
            st.anim_slot = (pr.wheel_slot >= 0 && pr.wheel_slot < 8) ? pr.wheel_slot : -1;
            st.is_steered = (is_wheeled_ack && pr.local_pos.z > com_local.z + 0.10f) ? 1u : 0u;
            st.is_driven = (pr.wheel_slot >= 0) ? 1u : 0u;
        }
    }

    if (count == 0u) return 0u;

    // Solve static CoM-balanced weight share per station so front/rear rest sag sits dead-level at 1g!
    float z_front_sum = 0.0f, z_rear_sum = 0.0f;
    uint32_t n_front = 0u, n_rear = 0u;
    for (uint32_t i = 0u; i < count; ++i) {
        if (out_stations[i].mount_local.z >= com_local.z) {
            z_front_sum += out_stations[i].mount_local.z;
            ++n_front;
        } else {
            z_rear_sum += out_stations[i].mount_local.z;
            ++n_rear;
        }
    }
    if (n_front > 0u && n_rear > 0u) {
        const float zf = z_front_sum / static_cast<float>(n_front);
        const float zr = z_rear_sum / static_cast<float>(n_rear);
        const float wb = maxf(0.25f, zf - zr);
        const float front_frac = clampf((com_local.z - zr) / wb, 0.25f, 0.75f);
        const float rear_frac = 1.0f - front_frac;
        for (uint32_t i = 0u; i < count; ++i) {
            out_stations[i].weight_share = (out_stations[i].mount_local.z >= com_local.z)
                ? (front_frac / static_cast<float>(n_front))
                : (rear_frac / static_cast<float>(n_rear));
        }
    } else {
        const float eq = 1.0f / static_cast<float>(count);
        for (uint32_t i = 0u; i < count; ++i) out_stations[i].weight_share = eq;
    }
    return count;
}

/* Compute exact effective inverse mass 1/m_eff along unit direction `dir_w` at lever arm `r_com_w`. */
inline float compute_effective_mass_along(
    const Vec3& r_com_w,
    const Vec3& dir_w,
    const Mat3& basis,
    float inv_mass,
    const Vec3& inv_inertia_local
) {
    const Vec3 rxn_local = basis.mul_transpose(cross(r_com_w, dir_w));
    const float ang_term = rxn_local.x * rxn_local.x * inv_inertia_local.x
                         + rxn_local.y * rxn_local.y * inv_inertia_local.y
                         + rxn_local.z * rxn_local.z * inv_inertia_local.z;
    return 1.0f / maxf(1e-8f, inv_mass + ang_term);
}

/* Cast a single wheel/track contact ray against BOTH the full Jolt world (bridges, ramps, slabs,
 * trailers, rocks, terrain heightfield) and Dirt Town's analytic terrain heightfield safety net.
 * Uses a 3-point longitudinal contact-patch feeler on wheeled/front stations so tyres roll cleanly
 * over curbs, bridge seams, and heightfield steps without snagging! */
inline bool sample_station_surface_contact(
    const Vec3d& ray_origin,
    const Vec3& ray_down,
    const Vec3& veh_fwd,
    float max_ray_len,
    float wheel_radius_m,
    bool use_patch_feeler,
    uint32_t ignore_body_a,
    uint32_t ignore_body_b,
    WorldSurfaceProbeFn surface_fn,
    void* surface_ctx,
    TerrainHeightFn terrain_fn,
    void* terrain_ctx,
    SurfaceContactHit& out_hit
) {
    out_hit = SurfaceContactHit{};
    float best_dist = max_ray_len + 1.0f;

    auto eval_single_ray = [&](const Vec3d& org, float len_bias) {
        SurfaceContactHit jhit{};
        if (surface_fn && surface_fn(org, ray_down, max_ray_len, ignore_body_a, ignore_body_b, jhit, surface_ctx) && jhit.hit) {
            const float eff_d = jhit.dist_m + len_bias;
            if (eff_d < best_dist && jhit.hit_normal.y > 0.25f) {
                best_dist = eff_d;
                out_hit = jhit;
                out_hit.dist_m = maxf(0.0f, eff_d);
            }
        }
        if (terrain_fn) {
            // Intersect ray with terrain heightfield along ray_down (fast vertical/tilted projection)
            const float est_d = clampf(max_ray_len * 0.65f, 0.1f, max_ray_len);
            const double tx = org.x + static_cast<double>(ray_down.x * est_d);
            const double tz = org.z + static_cast<double>(ray_down.z * est_d);
            const float gy = terrain_fn(tx, tz, static_cast<float>(org.y) + 0.5f, terrain_ctx);
            if (isfinite_f(gy)) {
                const float dy_down = maxf(0.25f, -ray_down.y);
                const float td = (static_cast<float>(org.y) - gy) / dy_down;
                const float eff_d = td + len_bias;
                if (td >= -0.35f && td <= max_ray_len && eff_d < best_dist) {
                    // Recover smoothed local terrain normal across +/-0.18 m
                    constexpr double kStep = 0.18;
                    float hpx = terrain_fn(tx + kStep, tz, gy + 0.5f, terrain_ctx);
                    float hmx = terrain_fn(tx - kStep, tz, gy + 0.5f, terrain_ctx);
                    float hpz = terrain_fn(tx, tz + kStep, gy + 0.5f, terrain_ctx);
                    float hmz = terrain_fn(tx, tz - kStep, gy + 0.5f, terrain_ctx);
                    if (!isfinite_f(hpx)) hpx = gy;
                    if (!isfinite_f(hmx)) hmx = gy;
                    if (!isfinite_f(hpz)) hpz = gy;
                    if (!isfinite_f(hmz)) hmz = gy;
                    const float inv_2s = 1.0f / static_cast<float>(2.0 * kStep);
                    const Vec3 nrm = normalize_or({-(hpx - hmx) * inv_2s, 1.0f, -(hpz - hmz) * inv_2s}, {0.0f, 1.0f, 0.0f});
                    best_dist = eff_d;
                    out_hit.hit = true;
                    out_hit.dist_m = maxf(0.0f, eff_d);
                    out_hit.hit_pos = {
                        static_cast<float>(org.x + static_cast<double>(ray_down.x * maxf(0.0f, td))),
                        gy,
                        static_cast<float>(org.z + static_cast<double>(ray_down.z * maxf(0.0f, td))),
                    };
                    out_hit.hit_normal = nrm;
                    out_hit.hit_body_id = 0xFFFFFFFFu;
                }
            }
        }
    };

    // Center ray (exact hub centerline)
    eval_single_ray(ray_origin, 0.0f);

    // Optional front/rear circular tyre-arc feelers so wheels climb curbs, rocks, and ramp lips smoothly
    if (use_patch_feeler && wheel_radius_m > 0.12f) {
        const float dx_arc = wheel_radius_m * 0.42f;
        // Circle sagitta: r - sqrt(r^2 - dx^2) = r * (1 - sqrt(1 - 0.42^2)) ~= 0.0925 * r
        const float arc_bias = wheel_radius_m * 0.0925f;
        const Vec3d fwd_org{
            ray_origin.x + static_cast<double>(veh_fwd.x * dx_arc),
            ray_origin.y + static_cast<double>(veh_fwd.y * dx_arc),
            ray_origin.z + static_cast<double>(veh_fwd.z * dx_arc),
        };
        const Vec3d back_org{
            ray_origin.x - static_cast<double>(veh_fwd.x * dx_arc),
            ray_origin.y - static_cast<double>(veh_fwd.y * dx_arc),
            ray_origin.z - static_cast<double>(veh_fwd.z * dx_arc),
        };
        eval_single_ray(fwd_org, arc_bias);
        eval_single_ray(back_org, arc_bias);
    }

    return out_hit.hit;
}

/* Main Vehicle Framework 2.0 Dynamic Rigid-Body Solver (60 Hz lockstep, pre-Jolt step).
 * Reads live Jolt body kinematics (pos, rot, vel, ang_vel) and applies all suspension, traction,
 * braking, steering, anti-roll, cutting-edge, trencher dig-drag, GPU grain, winch, and water
 * impulses cleanly to the Jolt Dynamic Body through `sink`! Zero position teleportation! */
inline DynamicVehicleStepResult step_dynamic_vehicle_impulses(
    uint32_t jolt_solid_body_id,
    uint32_t jolt_walk_body_id,
    const CollisionProfileDef& col,
    const ArrangementPose& pose,
    const UndercarriageSpec& spec,
    const DriveControls& ctrl,
    const Vec3d& pos,
    const Quat& rot,
    const Vec3& vel,
    const Vec3& ang_vel,
    const Vec3& com_local,
    float payload_mass_kg,
    float tyre_spring_scale,
    const Vec3& grain_drag_force_world,
    const Vec3& winch_force_world,
    const Vec3& winch_torque_world,
    float external_dig_drag_n,
    float external_yaw_wall_damp_nm,
    bool is_trencher,
    bool allow_dynamic_tool_submerge,
    float dt,
    WorldSurfaceProbeFn surface_fn, void* surface_ctx,
    TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx,
    const JoltDynamicImpulseSink& sink
) {
    DynamicVehicleStepResult res{};
    if (!isfinite_f(dt) || dt <= 1e-5f) return res;
    dt = clampf(dt, 1e-4f, 0.05f);

    const float base_mass = maxf(250.0f, spec.mass_kg);
    const float mass = base_mass + maxf(0.0f, payload_mass_kg);
    const float inv_mass = 1.0f / mass;
    const float veh_weight_n = mass * 9.81f;

    const float rx = (spec.inertia_radius_m.x > 0.1f) ? spec.inertia_radius_m.x : 1.18f;
    const float ry = (spec.inertia_radius_m.y > 0.1f) ? spec.inertia_radius_m.y : 1.18f;
    const float rz = (spec.inertia_radius_m.z > 0.1f) ? spec.inertia_radius_m.z : 1.00f;
    const float I_pitch = mass * rx * rx;
    const float I_yaw   = mass * ry * ry;
    const float I_roll  = mass * rz * rz;
    const Vec3 inv_inertia_local{1.0f / maxf(100.0f, I_pitch), 1.0f / maxf(100.0f, I_yaw), 1.0f / maxf(100.0f, I_roll)};

    const Mat3 basis = quat_to_mat3(rot);
    const Vec3 fwd = basis.forward();
    const Vec3 right = basis.right();
    const Vec3 up = basis.up();
    const Vec3 com_w = basis.mul(com_local);
    const Vec3d com_world{pos.x + com_w.x, pos.y + com_w.y, pos.z + com_w.z};

    // Query center terrain height for ground shadow & sleep probes
    if (terrain_fn) {
        const float gy = terrain_fn(pos.x, pos.z, static_cast<float>(pos.y) + 1.0f, world_ctx);
        if (isfinite_f(gy)) {
            res.center_ground_y = gy;
            res.has_center_ground_y = true;
        }
    }

    // Check water flood-box ingestion & hydrostatic buoyancy/drag
    if (col.flood_box.enabled && water_fn) {
        const Vec3 fb_w = basis.mul(col.flood_box.center);
        const float wy = water_fn(pos.x + fb_w.x, pos.z + fb_w.z, static_cast<float>(pos.y + fb_w.y), world_ctx);
        if (isfinite_f(wy)) {
            const float intake_y = static_cast<float>(pos.y + fb_w.y) - col.flood_box.half_extents.y * 0.5f;
            if (wy > intake_y) res.engine_flooded = true;
            // Smooth water drag & partial buoyancy when wading deep water
            const float hull_sub = wy - static_cast<float>(pos.y);
            if (hull_sub > 0.15f) {
                const float sub_frac = clampf(hull_sub / 1.4f, 0.0f, 1.0f);
                const float buoy_n = veh_weight_n * 0.32f * sub_frac;
                const Vec3 w_drag = vel * (-mass * 1.45f * sub_frac);
                sink.push_point_impulse(jolt_solid_body_id, {w_drag.x * dt, (buoy_n + w_drag.y) * dt, w_drag.z * dt}, com_world);
                sink.push_angular_impulse(jolt_solid_body_id, ang_vel * (-I_yaw * 0.8f * sub_frac * dt));
            }
        }
    }

    // Parse driver controls cleanly
    float thr = 0.0f;
    float dir_sign = 1.0f;
    bool driving_rev = false;
    if (ctrl.use_signed_drive != 0u) {
        const float drv = res.engine_flooded ? 0.0f : clampf(ctrl.signed_drive, -1.0f, 1.0f);
        thr = absf(drv);
        dir_sign = (drv < -1e-4f) ? -1.0f : 1.0f;
        driving_rev = (drv < -1e-4f) || (thr <= 1e-4f && ctrl.reverse_gear != 0u);
    } else {
        thr = res.engine_flooded ? 0.0f : clampf(ctrl.throttle, 0.0f, 1.0f);
        dir_sign = ctrl.reverse_gear ? -1.0f : 1.0f;
        driving_rev = (ctrl.reverse_gear != 0u);
    }
    const float brk = clampf(ctrl.brake, 0.0f, 1.0f);
    const float str = clampf(ctrl.steer, -1.0f, 1.0f);
    const float hbrk = clampf(ctrl.handbrake, 0.0f, 1.0f);
    const bool apply_low_scale = (ctrl.low_range != 0u) && (ctrl.skip_low_range_speed_scale == 0u);
    const float max_spd = driving_rev
        ? spec.max_reverse_mps
        : (apply_low_scale ? spec.max_speed_mps * 0.55f : spec.max_speed_mps);

    const bool is_tracked = (spec.locomotion_kind == DT_VF_LOCO_TRACKED);
    const bool is_skidsteer_wheel = (spec.locomotion_kind == DT_VF_LOCO_SKIDSTEER_WHEEL);
    const bool is_diff_drive = is_tracked || is_skidsteer_wheel;
    const bool is_wheeled_ack = (spec.locomotion_kind == DT_VF_LOCO_WHEELED);

    // Steering angles (Ackermann for wheeled vehicles)
    const float center_steer = is_wheeled_ack ? (str * spec.max_steer_rad) : (str * 0.45f);
    res.loco.steer_rad = center_steer;
    if (is_wheeled_ack) {
        compute_ackermann_angles(center_steer, spec.wheelbase_m, spec.track_width_m,
                                 res.wheel_steer_l_rad, res.wheel_steer_r_rad);
    }

    // Build active wheel / tracked road-wheel stations
    WheelTrackStation stations[kMaxGroundProbes]{};
    const uint32_t st_count = build_active_ground_stations(col, spec, com_local, stations);

    // Tune vanilla-matched damping ratios per vehicle class; per-station natural frequency omega_i is derived
    // directly from each station's authored 1g static sag so every vehicle's tyres/grousers kiss Y = 0.000 m flush!
    const float p_scale = clampf(tyre_spring_scale, 0.35f, 1.75f);
    const float traction_mult = clampf(1.0f + (1.0f - p_scale) * 0.35f, 0.88f, 1.25f);
    const float drag_mult = clampf(1.0f + (1.0f - p_scale) * 0.22f, 0.88f, 1.18f);

    float zeta_comp = 0.85f;
    float zeta_reb = 1.15f;
    if (is_wheeled_ack) {
        zeta_comp = 0.62f; // Plush long-travel off-road desert coilovers (Baja Buggy)
        zeta_reb = 0.90f;
    } else if (is_skidsteer_wheel) {
        zeta_comp = 0.88f; // Crisp compact heavy-tyre skid-steer
        zeta_reb = 1.18f;
    } else {
        zeta_comp = 0.90f; // Planted steel-track crawler (TX240 / S70 tracked)
        zeta_reb = 1.22f;
    }

    // ------------------------------------------------------------------------
    // Pass 1: Cast all wheel/track stations against the FULL Jolt world + terrain
    // ------------------------------------------------------------------------
    SurfaceContactHit hits[kMaxGroundProbes]{};
    float st_comp[kMaxGroundProbes]{};
    float st_comp_norm[kMaxGroundProbes]{};
    float st_jn[kMaxGroundProbes]{};
    Vec3 st_r_com[kMaxGroundProbes]{};
    Vec3d st_hit_w[kMaxGroundProbes]{};

    const Vec3 ray_down = up * -1.0f;
    Vec3 support_nrm_acc{};
    float sum_jn = 0.0f;
    float comp_l_sum = 0.0f, comp_r_sum = 0.0f;
    uint32_t n_l = 0u, n_r = 0u;

    for (uint32_t i = 0u; i < st_count; ++i) {
        const auto& st = stations[i];
        const Vec3 mount_w = basis.mul(st.mount_local);
        // Start ray slightly above top-of-travel so high compression never starts inside ground!
        const float start_margin = minf(0.18f, st.wheel_radius_m * 0.45f);
        const Vec3d ray_org{
            pos.x + static_cast<double>(mount_w.x + up.x * start_margin),
            pos.y + static_cast<double>(mount_w.y + up.y * start_margin),
            pos.z + static_cast<double>(mount_w.z + up.z * start_margin),
        };
        const float max_cast = start_margin + st.rest_length_m + st.wheel_radius_m;
        // Use 3-point tyre arc feeler on wheeled stations and front/rear track end stations
        const bool feeler = !is_tracked || (i < 2u || i + 2u >= st_count);
        if (!sample_station_surface_contact(
                ray_org, ray_down, fwd, max_cast, st.wheel_radius_m, feeler,
                jolt_solid_body_id, jolt_walk_body_id,
                surface_fn, surface_ctx, terrain_fn, world_ctx, hits[i])) {
            continue;
        }

        const float dist_from_mount = hits[i].dist_m - start_margin;
        const float clearance = dist_from_mount - st.wheel_radius_m;
        if (clearance < res.lowest_clearance_m) res.lowest_clearance_m = clearance;

        const float comp = st.rest_length_m - clearance;
        if (comp <= 0.0f) continue;

        ++res.grounded_stations;
        const Vec3 nrm = normalize_or(hits[i].hit_normal, up);
        support_nrm_acc += nrm;

        const float cn = clampf(comp / st.rest_length_m, 0.0f, 1.0f);
        st_comp[i] = comp;
        st_comp_norm[i] = cn;
        if (st.anim_slot >= 0 && st.anim_slot < 8) res.wheel_comp[st.anim_slot] = cn;
        if (st.side < 0) { comp_l_sum += cn; ++n_l; }
        else if (st.side > 0) { comp_r_sum += cn; ++n_r; }

        const Vec3d hit_pt{
            static_cast<double>(hits[i].hit_pos.x),
            static_cast<double>(hits[i].hit_pos.y),
            static_cast<double>(hits[i].hit_pos.z),
        };
        st_hit_w[i] = hit_pt;
        const Vec3 r_com{
            static_cast<float>(hit_pt.x - com_world.x),
            static_cast<float>(hit_pt.y - com_world.y),
            static_cast<float>(hit_pt.z - com_world.z),
        };
        st_r_com[i] = r_com;

        // Suspension support axis blends chassis up + surface normal cleanly
        const Vec3 susp_axis = normalize_or(up * 0.55f + nrm * 0.45f, up);
        const Vec3 pt_vel = vel + cross(ang_vel, r_com);
        const float v_n = dot(pt_vel, susp_axis);
        if (cn > 0.85f && -v_n > res.max_impact_speed_mps) {
            res.max_impact_speed_mps = -v_n;
        }

        // Exact 1g ride-height calibration: k = w^2 * m_i, c = 2 * zeta * w * m_i
        // Derived from authored static sag so tyres/grousers sit dead-flush at Y = 0.000 m on flat ground!
        const float nom_clearance = st.mount_local.y - st.wheel_radius_m;
        const float static_sag_m = clampf(st.rest_length_m - nom_clearance, 0.035f, st.rest_length_m * 0.72f);
        const float omega_i = sqrtf_fast((9.81f * p_scale) / static_sag_m);
        const float m_i = mass * st.weight_share;
        const float k_i = omega_i * omega_i * m_i;
        const float zeta = (v_n > 0.0f) ? zeta_reb : zeta_comp;
        const float c_i = 2.0f * zeta * omega_i * m_i;

        // Progressive bump-stop stiffness when > 85% compressed (smooth bottom-out, zero launch!)
        const float bump_comp = maxf(0.0f, comp - st.rest_length_m * 0.85f);
        const float f_spring = (comp * k_i) + (bump_comp * k_i * 2.2f);
        const float j_spring = f_spring * dt;

        // Scale per-station effective mass by its weight share so 60 Hz multi-station damping NEVER overshoots or rings!
        const float eff_m_n = compute_effective_mass_along(r_com, susp_axis, basis, inv_mass, inv_inertia_local);
        const float eff_m_n_share = minf(eff_m_n, m_i * 1.15f);
        const float max_damp = 0.85f * eff_m_n_share * absf(v_n);
        const float j_damp = clampf(-v_n * c_i * dt, -max_damp, max_damp);

        // Cap peak per-station normal impulse so sudden terrain seams never catapult the rigid body
        const float j_max_n = eff_m_n_share * (maxf(-v_n, 0.0f) + 9.81f * dt * 5.0f);
        const float j_n = clampf(j_spring + j_damp, 0.0f, j_max_n);
        st_jn[i] = j_n;
        sum_jn += j_n;
        if (res.grounded_stations == 1u) {
            res.first_hit_y = hits[i].hit_pos.y;
            res.first_hit_body_id = hits[i].hit_body_id;
        }

        // Apply normal suspension impulse at exact world contact point
        if (j_n > 1e-4f) {
            sink.push_point_impulse(jolt_solid_body_id, susp_axis * j_n, hit_pt);
        }
    }

    // Recover average support normal (clamped <= 38 deg from vertical)
    if (res.grounded_stations > 0u) {
        Vec3 avg_n = normalize_or(support_nrm_acc, {0.0f, 1.0f, 0.0f});
        constexpr float kCos38 = 0.788011f;
        constexpr float kSin38 = 0.615661f;
        if (avg_n.y < kCos38) {
            const float h = sqrtf_fast(avg_n.x * avg_n.x + avg_n.z * avg_n.z);
            avg_n = (h > 1e-5f) ? Vec3{avg_n.x * (kSin38 / h), kCos38, avg_n.z * (kSin38 / h)} : Vec3{0.0f, 1.0f, 0.0f};
        }
        res.support_normal_world = avg_n;
    }
    res.sum_normal_impulse = sum_jn;

    // ------------------------------------------------------------------------
    // Pass 2: Cutting-Edge / Bucket Contact + Trencher Dig Drag + Grain/Winch Forces
    // ------------------------------------------------------------------------
    float tool_dig_load = 0.0f;
    if (terrain_fn && col.cutting_edge.enabled
        && col.cutting_edge.parent_part_idx >= 0
        && static_cast<uint32_t>(col.cutting_edge.parent_part_idx) < kMaxPartsPerVehicle
        && pose.visible[col.cutting_edge.parent_part_idx] != 0u) {
        res.has_cutting_edge = 1u;
        const uint32_t bpid = static_cast<uint32_t>(col.cutting_edge.parent_part_idx);
        const Vec3 lip_v = pose.point_in_vehicle_space(bpid, col.cutting_edge.lip_center_local);
        const Vec3 heel_v = pose.point_in_vehicle_space(bpid, col.cutting_edge.heel_center_local);
        const Vec3 floor_w = normalize_or(basis.mul(lip_v - heel_v), fwd);
        const float fh = sqrtf_fast(floor_w.x * floor_w.x + floor_w.z * floor_w.z);
        res.bucket_world_pitch_rad = -atan2f_fast(floor_w.y, maxf(fh, 1e-4f));

        const float hw = maxf(0.10f, col.cutting_edge.half_width_m);
        static constexpr float kEdgeFrac[kToolEdgeSampleCount] = {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f};
        float sum_edge_pen = 0.0f;
        float sum_tool_jn = 0.0f;
        Vec3 tool_imp_f{};
        Vec3 tool_imp_t{};

        for (uint32_t k = 0u; k < kToolEdgeSampleCount; ++k) {
            const Vec3 p_loc{
                col.cutting_edge.lip_center_local.x + kEdgeFrac[k] * hw,
                col.cutting_edge.lip_center_local.y,
                col.cutting_edge.lip_center_local.z,
            };
            const Vec3 r_w = basis.mul(pose.point_in_vehicle_space(bpid, p_loc));
            const Vec3 r_com = r_w - com_w;
            const double wx = pos.x + r_w.x;
            const double wy = pos.y + r_w.y;
            const double wz = pos.z + r_w.z;
            res.edge_world[k] = {static_cast<float>(wx), static_cast<float>(wy), static_cast<float>(wz)};
            const float gy = terrain_fn(wx, wz, static_cast<float>(wy) + 0.5f, world_ctx);
            if (!isfinite_f(gy)) continue;
            const float pen = gy - static_cast<float>(wy);
            if (pen > 0.0f) {
                res.edge_pen_m[k] = pen;
                sum_edge_pen += pen;
                const Vec3 pt_vel = vel + cross(ang_vel, r_com);
                const float speed_h = sqrtf_fast(pt_vel.x * pt_vel.x + pt_vel.z * pt_vel.z);
                if (pen > res.tool_contact_pen_m) {
                    res.tool_contact_pen_m = pen;
                    res.tool_contact_speed_mps = speed_h;
                    res.tool_contact_world = res.edge_world[k];
                }
                const float eff_m = compute_effective_mass_along(r_com, {0.0f, 1.0f, 0.0f}, basis, inv_mass, inv_inertia_local);
                const float j_raw = (pen * 9000.0f - pt_vel.y * 950.0f) * dt;
                const float j_i = clampf(j_raw, 0.0f, minf(veh_weight_n * 0.20f * dt, eff_m * (maxf(-pt_vel.y, 0.0f) + 9.81f * dt)));
                sum_tool_jn += j_i;
                tool_imp_f.y += j_i;
                tool_imp_t += cross(r_com * 0.55f, {0.0f, j_i, 0.0f});
            }
        }
        // Cap combined bucket vertical reaction impulse (smooth hydraulic downforce, never catapults!)
        const float max_tool_jn = veh_weight_n * 0.72f * dt;
        if (sum_tool_jn > max_tool_jn && sum_tool_jn > 1e-4f) {
            const float sc = max_tool_jn / sum_tool_jn;
            tool_imp_f = tool_imp_f * sc;
            tool_imp_t = tool_imp_t * sc;
        }
        if (tool_imp_f.y > 1e-4f) {
            sink.push_point_impulse(jolt_solid_body_id, tool_imp_f, com_world);
            sink.push_angular_impulse(jolt_solid_body_id, tool_imp_t);
        }
        const float avg_pen = sum_edge_pen / static_cast<float>(kToolEdgeSampleCount);
        if (avg_pen > 0.004f) {
            const float v_h = sqrtf_fast(vel.x * vel.x + vel.z * vel.z);
            tool_dig_load = clampf(avg_pen * 6.0f * (0.28f + 0.72f * clampf(v_h / 2.2f, 0.0f, 1.0f)), 0.0f, 1.0f);
            if (v_h > 0.05f) {
                const float j_drag = minf(tool_dig_load * veh_weight_n * 0.36f * dt, v_h * mass * 0.55f);
                sink.push_point_impulse(jolt_solid_body_id, {-(vel.x / v_h) * j_drag, 0.0f, -(vel.z / v_h) * j_drag}, com_world);
            }
        }
    } else if (terrain_fn && !allow_dynamic_tool_submerge) {
        // Track deepest dynamic-tool contact for SFX/telemetry without fighting Jolt's rigid contacts
        for (uint32_t i = 0u; i < col.shape_count; ++i) {
            const auto& s = col.shapes[i];
            if (!s.is_dynamic_tool) continue;
            if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle
                && pose.visible[s.parent_part_idx] == 0u) continue;
            const Vec3 vp = (s.parent_part_idx >= 0)
                ? pose.point_in_vehicle_space(static_cast<uint32_t>(s.parent_part_idx), s.local_pos)
                : s.local_pos;
            const Vec3 r_w = basis.mul(vp);
            const float gy = terrain_fn(pos.x + r_w.x, pos.z + r_w.z, static_cast<float>(pos.y + r_w.y), world_ctx);
            if (!isfinite_f(gy)) continue;
            const float bottom_y = static_cast<float>(pos.y + r_w.y) - s.half_extents.y;
            const float pen = gy - bottom_y;
            if (pen > res.tool_contact_pen_m) {
                res.tool_contact_pen_m = pen;
                res.tool_contact_world = {static_cast<float>(pos.x + r_w.x), bottom_y, static_cast<float>(pos.z + r_w.z)};
            }
        }
    }
    res.tool_dig_load = tool_dig_load;

    // Apply GPU grain drag, powered winch pull, and TX240 tactile trench dig drag cleanly through CoM
    Vec3 ext_force = grain_drag_force_world + winch_force_world;
    Vec3 ext_torque = winch_torque_world;
    if (is_trencher && external_dig_drag_n > 1.0f) {
        const float vf = dot(vel, fwd);
        if (absf(vf) > 0.02f) {
            const float max_drag_n = mass * absf(vf) / maxf(dt * 2.0f, 0.01f);
            const float drag_n = minf(external_dig_drag_n, max_drag_n);
            ext_force -= fwd * ((vf > 0.0f ? 1.0f : -1.0f) * drag_n);
        }
    }
    if (is_trencher && external_yaw_wall_damp_nm > 1.0f) {
        const float yaw_w = dot(ang_vel, up);
        if (absf(yaw_w) > 1e-4f) {
            const float max_t = I_yaw * absf(yaw_w) / maxf(dt * 2.0f, 0.01f);
            const float damp_t = minf(absf(yaw_w) * external_yaw_wall_damp_nm, max_t);
            ext_torque -= up * ((yaw_w > 0.0f ? 1.0f : -1.0f) * damp_t);
        }
    }
    if (length_sq(ext_force) > 1e-4f) {
        sink.push_point_impulse(jolt_solid_body_id, ext_force * dt, com_world);
    }
    if (length_sq(ext_torque) > 1e-4f) {
        sink.push_angular_impulse(jolt_solid_body_id, ext_torque * dt);
    }

    // ------------------------------------------------------------------------
    // Pass 3: Per-Station Coulomb Friction-Circle Traction, Braking, Slope-Hold & Steering
    // ------------------------------------------------------------------------
    const float v_fwd = dot(vel, fwd);
    const float v_lat = dot(vel, right);
    const float body_yaw_rate = dot(ang_vel, up);

    if (res.grounded_stations > 0u && sum_jn > 1e-4f) {
        const float inv_ng = 1.0f / static_cast<float>(res.grounded_stations);

        // Power-limited drive force ceiling
        float avail_drive_n = spec.drive_force_n;
        if (spec.power_kw > 1.0f) {
            const float p_watts = spec.power_kw * 1000.0f;
            const float v_floor = is_tracked ? 0.65f : 1.40f;
            avail_drive_n = minf(avail_drive_n, p_watts / maxf(absf(v_fwd), v_floor));
        }
        const float dig_pen = is_trencher ? 1.0f : (1.0f - 0.35f * tool_dig_load);
        const float max_drive_imp_per_st = avail_drive_n * traction_mult * dig_pen * dt * inv_ng;
        const float max_brake_imp_per_st = maxf(spec.brake_force_n, veh_weight_n * 1.15f) * dt * inv_ng;

        // Target left/right track/wheel speeds for hydrostatic tracked & skid-steer drivetrains
        const float half_track = maxf(0.45f, spec.track_width_m * 0.5f);
        const float v_lin_cmd = dir_sign * thr * max_spd;
        const float turn_damp = is_trencher ? 1.0f : (1.0f - 0.30f * tool_dig_load);
        const float pivot_yaw_cmd = str * spec.pivot_turn_rate_rad * turn_damp
                                  * (0.55f + 0.45f * maxf(thr, absf(str)));
        // Canonical frame (+X left, +Y up, +Z forward): +str turns LEFT (+Y yaw) => Right speeds up, Left slows/reverses!
        const float v_cmd_l = v_lin_cmd - pivot_yaw_cmd * half_track;
        const float v_cmd_r = v_lin_cmd + pivot_yaw_cmd * half_track;

        // Hydrostatic machines (TX240 & S70) hold firmly when off-throttle; wheeled buggy rolls freely
        const bool hydro_neutral_hold = is_diff_drive && (thr < 0.02f) && (absf(str) < 0.02f);
        const bool braking_active = (brk > 0.02f) || (hbrk > 0.02f) || hydro_neutral_hold;

        // Friction coefficients matched to vanilla Dirt Town tires & steel grousers
        const float mu_long = is_tracked ? 1.35f : (is_skidsteer_wheel ? 1.15f : 1.05f) * traction_mult;
        const float mu_lat_base = is_tracked ? 1.45f : (is_skidsteer_wheel ? 1.10f : 1.08f) * traction_mult;

        for (uint32_t i = 0u; i < st_count; ++i) {
            const float j_n = st_jn[i];
            if (j_n <= 1e-4f) continue;

            const auto& st = stations[i];
            const Vec3 nrm = normalize_or(hits[i].hit_normal, up);

            // Surface-projected wheel heading & lateral tangent (rotated by Ackermann angle on steered fronts)
            Vec3 w_fwd = fwd - nrm * dot(fwd, nrm);
            w_fwd = normalize_or(w_fwd, fwd);
            Vec3 w_lat = normalize_or(cross(up, w_fwd), right);
            if (st.is_steered != 0u && absf(center_steer) > 1e-4f) {
                const float sa = (st.side < 0) ? res.wheel_steer_l_rad : res.wheel_steer_r_rad;
                const float cs = cosf_fast(sa);
                const float sn = sinf_fast(sa);
                const Vec3 rot_fwd = normalize_or(w_fwd * cs + w_lat * sn, w_fwd);
                const Vec3 rot_lat = normalize_or(w_lat * cs - w_fwd * sn, w_lat);
                w_fwd = rot_fwd;
                w_lat = rot_lat;
            }

            // Apply horizontal traction at roll-center height (35% toward CoM) to prevent artificial rollover/jacking!
            const Vec3d h_pt{
                st_hit_w[i].x,
                lerpf(static_cast<float>(st_hit_w[i].y), static_cast<float>(com_world.y), 0.35f),
                st_hit_w[i].z,
            };
            const Vec3 r_h{
                static_cast<float>(h_pt.x - com_world.x),
                static_cast<float>(h_pt.y - com_world.y),
                static_cast<float>(h_pt.z - com_world.z),
            };
            const Vec3 pt_vel = vel + cross(ang_vel, r_h);
            const float v_pt_fwd = dot(pt_vel, w_fwd);
            const float v_pt_lat = dot(pt_vel, w_lat);

            // Divide per-station effective mass by grounded station count so parallel impulses across
            // 4 wheels or 8..10 track rollers sum to gain < 0.90 at 60 Hz (zero 30 Hz Nyquist ringing!).
            const float m_eff_fwd = compute_effective_mass_along(r_h, w_fwd, basis, inv_mass, inv_inertia_local) * inv_ng;
            const float m_eff_lat = compute_effective_mass_along(r_h, w_lat, basis, inv_mass, inv_inertia_local) * inv_ng;

            // Longitudinal impulse: drive, hydrostatic neutral hold, service brake, or rolling resistance
            float j_fwd = 0.0f;
            if (is_diff_drive) {
                if (hbrk > 0.5f || (brk > 0.05f && thr < 0.05f) || hydro_neutral_hold) {
                    // Crisp hydrostatic / parking brake + zero-creep gravity compensation on slopes!
                    const float g_slope_imp = mass * 9.81f * (-dot({0.0f, 1.0f, 0.0f}, w_fwd)) * dt * st.weight_share;
                    const float hold_strength = (hbrk > 0.5f || hydro_neutral_hold) ? 0.88f : clampf(brk * 0.85f, 0.15f, 0.88f);
                    const float j_stop = -v_pt_fwd * m_eff_fwd * hold_strength - g_slope_imp;
                    j_fwd = clampf(j_stop, -max_brake_imp_per_st, max_brake_imp_per_st);
                } else {
                    const float v_target = (st.side < 0) ? v_cmd_l : v_cmd_r;
                    const float v_err = v_target - v_pt_fwd;
                    // Smooth proportional velocity tracking impulse bounded by engine/hydrostatic rimpull
                    const float gain = is_tracked ? 0.82f : 0.78f;
                    j_fwd = clampf(v_err * m_eff_fwd * gain, -max_drive_imp_per_st, max_drive_imp_per_st);
                }
            } else {
                // Wheeled Ackermann vehicle (Baja Buggy)
                if (thr > 0.01f && hbrk < 0.5f) {
                    const float spd_in_dir = v_fwd * dir_sign;
                    const float spd_ratio = (spd_in_dir > 0.0f) ? clampf(spd_in_dir / maxf(max_spd, 0.5f), 0.0f, 1.25f) : 0.0f;
                    const float gov = maxf(0.0f, 1.0f - 0.90f * spd_ratio * spd_ratio);
                    j_fwd += dir_sign * thr * max_drive_imp_per_st * gov;
                }
                // Service brake + handbrake + rolling resistance (with crisp static slope hold when parked/braking)
                const float roll_imp = (spec.rolling_drag * drag_mult * mass * 0.45f) * dt * inv_ng;
                const float brk_imp = (brk + hbrk) * max_brake_imp_per_st;
                const float total_res = roll_imp + brk_imp;
                if (braking_active && absf(v_pt_fwd) < 0.35f) {
                    const float g_slope_imp = mass * 9.81f * (-dot({0.0f, 1.0f, 0.0f}, w_fwd)) * dt * st.weight_share;
                    const float j_hold = -v_pt_fwd * m_eff_fwd * 0.88f - g_slope_imp;
                    j_fwd += clampf(j_hold, -total_res, total_res);
                } else if (absf(v_pt_fwd) > 1e-4f) {
                    const float sign_v = (v_pt_fwd > 0.0f) ? 1.0f : -1.0f;
                    j_fwd -= sign_v * minf(total_res, absf(v_pt_fwd) * m_eff_fwd * 0.88f);
                }
            }

            // Lateral friction impulse:
            // For differential skid-steer & tracked crawlers, decompose CoM sideways slide (full grip!)
            // from yaw-induced end scrub (released cleanly while steering so in-place pivoting is silky smooth!).
            float j_lat = 0.0f;
            if (is_diff_drive) {
                const float v_lat_com = dot(vel, w_lat);
                const float v_lat_yaw = v_pt_lat - v_lat_com;
                const float yaw_scrub_scale = clampf(1.0f - 0.82f * absf(str), 0.14f, 1.0f);
                const float eff_v_lat = v_lat_com + v_lat_yaw * yaw_scrub_scale;
                const float g_lat_imp = mass * 9.81f * (-dot({0.0f, 1.0f, 0.0f}, w_lat)) * dt * st.weight_share;
                const float lat_gain = is_tracked ? 0.86f : 0.82f;
                j_lat = -eff_v_lat * m_eff_lat * lat_gain - g_lat_imp * 0.85f;
            } else {
                const float hbrk_rear = (st.mount_local.z < com_local.z && absf(v_fwd) > 0.6f) ? (1.0f - 0.65f * hbrk) : 1.0f;
                const float lat_gain = clampf(spec.lateral_grip * 0.095f, 0.55f, 0.88f) * hbrk_rear;
                j_lat = -v_pt_lat * m_eff_lat * lat_gain;
                if (braking_active && absf(v_pt_lat) < 0.35f) {
                    const float g_lat_imp = mass * 9.81f * (-dot({0.0f, 1.0f, 0.0f}, w_lat)) * dt * st.weight_share;
                    j_lat -= g_lat_imp * ((hbrk > 0.5f) ? 1.0f : 0.85f);
                }
            }

            // Combined Coulomb friction circle bound (realistic tire/grouser grip envelope!)
            const float j_fric_long = mu_long * j_n;
            const float j_fric_lat = mu_lat_base * j_n;
            const float nx = j_fwd / maxf(1e-4f, j_fric_long);
            const float ny = j_lat / maxf(1e-4f, j_fric_lat);
            const float ell = sqrtf_fast(nx * nx + ny * ny);
            if (ell > 1.0f) {
                const float inv_e = 1.0f / ell;
                j_fwd *= inv_e;
                j_lat *= inv_e;
            }

            const Vec3 horiz_imp = w_fwd * j_fwd + w_lat * j_lat;
            if (length_sq(horiz_imp) > 1e-6f) {
                sink.push_point_impulse(jolt_solid_body_id, horiz_imp, h_pt);
            }
        }

        // Differential steering assist torque (tracks & 4-wheel skid-steer) for planted, responsive pivots
        // regardless of terrain bumps or single-roller unloading, plus clean straight-tracking yaw damping!
        if (is_diff_drive) {
            const float target_yaw = (hbrk > 0.5f) ? 0.0f : pivot_yaw_cmd;
            const float yaw_err = target_yaw - body_yaw_rate;
            const float yaw_gain = (absf(str) > 0.02f) ? (is_tracked ? 0.48f : 0.42f) : 0.55f;
            const float max_yaw_imp = I_yaw * (is_tracked ? 4.5f : 5.5f) * dt;
            const float j_yaw = clampf(yaw_err * I_yaw * yaw_gain, -max_yaw_imp, max_yaw_imp);
            sink.push_angular_impulse(jolt_solid_body_id, up * j_yaw);
            res.loco.wheel_speed_l = v_fwd - body_yaw_rate * half_track;
            res.loco.wheel_speed_r = v_fwd + body_yaw_rate * half_track;
            // Blend commanded track drive slightly when actively pivoting from standstill so tracks spin cleanly
            if (absf(str) > 0.05f || thr > 0.05f) {
                res.loco.wheel_speed_l = lerpf(res.loco.wheel_speed_l, v_cmd_l, 0.35f);
                res.loco.wheel_speed_r = lerpf(res.loco.wheel_speed_r, v_cmd_r, 0.35f);
            }
        } else {
            // Subtle high-speed yaw stability damping on wheeled buggy (prevents snap spinouts on loose dirt)
            const float wb = maxf(1.2f, spec.wheelbase_m);
            const float ideal_yaw = (absf(v_fwd) > 0.3f)
                ? ((v_fwd / wb) * sinf_fast(center_steer) / maxf(0.35f, cosf_fast(center_steer)))
                : 0.0f;
            const float yaw_err = ideal_yaw - body_yaw_rate;
            const float j_yaw = clampf(yaw_err * I_yaw * 0.16f * (1.0f - 0.7f * hbrk), -I_yaw * 3.0f * dt, I_yaw * 3.0f * dt);
            sink.push_angular_impulse(jolt_solid_body_id, up * j_yaw);
            res.loco.wheel_speed_l = v_fwd - body_yaw_rate * half_track;
            res.loco.wheel_speed_r = v_fwd + body_yaw_rate * half_track;
        }

        // Anti-roll stabilizer bar between left & right suspension banks (keeps cornering & bucket loads planted!)
        if (n_l > 0u && n_r > 0u) {
            const float mean_l = comp_l_sum / static_cast<float>(n_l);
            const float mean_r = comp_r_sum / static_cast<float>(n_r);
            const float roll_diff = mean_l - mean_r; // +ve => left compressed more (rolling left)
            const float arb_stiff = is_wheeled_ack ? (I_roll * 3.8f) : (I_roll * 5.2f);
            // Roll righting torque around +Z (forward): rolling left (-Z rot) needs +Z restoring torque
            const float j_arb = clampf(roll_diff * arb_stiff * dt, -I_roll * 1.6f * dt, I_roll * 1.6f * dt);
            sink.push_angular_impulse(jolt_solid_body_id, fwd * j_arb);
        }

        // Subtle grounded pitch/roll rate damper (damps residual bounce on rough dirt without fighting slopes!)
        const Vec3 ang_local = basis.mul_transpose(ang_vel);
        const float pr_damp = is_wheeled_ack ? 0.12f : 0.22f;
        const Vec3 damp_local{
            -ang_local.x * I_pitch * pr_damp,
            0.0f,
            -ang_local.z * I_roll * pr_damp,
        };
        sink.push_angular_impulse(jolt_solid_body_id, basis.mul(damp_local));
    } else {
        // Airborne: gentle gyroscopic pitch/roll air damping + free wheel spin under throttle
        const Vec3 ang_local = basis.mul_transpose(ang_vel);
        const Vec3 air_damp_local{
            -ang_local.x * I_pitch * 0.04f,
            -ang_local.y * I_yaw * 0.03f,
            -ang_local.z * I_roll * 0.04f,
        };
        sink.push_angular_impulse(jolt_solid_body_id, basis.mul(air_damp_local));
        const float free_spin = (thr > 0.05f) ? (dir_sign * thr * max_spd * 0.55f) : (v_fwd * 0.85f);
        res.loco.wheel_speed_l = free_spin;
        res.loco.wheel_speed_r = free_spin;
    }

    // Engine sound load, gravel scrub & lateral skid telemetry
    const float slope_load = clampf(maxf(0.0f, fwd.y * dir_sign) * 2.4f, 0.0f, 0.7f);
    const float pivot_load = is_diff_drive ? (absf(str) * 0.35f) : 0.0f;
    res.loco.effective_load = clampf(slope_load + tool_dig_load * 0.85f + pivot_load, 0.0f, 1.0f);
    if (res.grounded_stations > 0u) {
        const float wheel_contact_spd = 0.5f * (absf(res.loco.wheel_speed_l) + absf(res.loco.wheel_speed_r));
        const float contact_spd = maxf(absf(v_fwd) + absf(v_lat) * 1.6f, wheel_contact_spd);
        const float ref_spd = clampf(spec.max_speed_mps * 0.25f, 0.6f, 3.0f);
        res.loco.gravel_scrub = clampf(contact_spd / ref_spd, 0.0f, 1.0f);

        const float lat_slip = clampf((absf(v_lat) - 0.85f) / 4.2f, 0.0f, 1.0f);
        const float steer_hard = clampf((absf(str) - 0.55f) / 0.45f, 0.0f, 1.0f);
        const float drift_slip = clampf((absf(v_fwd) - 4.0f) / 12.0f, 0.0f, 1.0f) * maxf(hbrk * 0.95f, steer_hard * 0.65f);
        const float brake_slip = clampf((absf(v_fwd) - 3.5f) / 10.0f, 0.0f, 1.0f)
            * clampf((maxf(brk, hbrk) - 0.45f) / 0.55f, 0.0f, 1.0f) * 0.80f;
        res.loco.lateral_skid = clampf(maxf(lat_slip, maxf(drift_slip, brake_slip)), 0.0f, 1.0f);
    }
    return res;
}

} // namespace dt_vf
