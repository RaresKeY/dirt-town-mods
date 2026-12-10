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

/* Result of post-step dynamic rigid-body safety clamping / under-terrain rescue. */
struct DynamicBodySafetyResult {
    bool pos_rescued = false;
    bool vel_clamped = false;
    bool ang_vel_clamped = false;
    bool non_finite_sanitized = false;

    bool any_changed() const {
        return pos_rescued || vel_clamped || ang_vel_clamped || non_finite_sanitized;
    }
};

/* Sanitize & bound a Jolt Dynamic body's kinematics (fall speed, angular speed, NaN/Inf, and
 * under-terrain tunneling rescue) using the vehicle's PhysicsSafetyDef envelope. */
inline DynamicBodySafetyResult clamp_dynamic_body_safety(
    const PhysicsSafetyDef& safety,
    Vec3d& io_pos,
    Quat& io_rot,
    Vec3& io_vel,
    Vec3& io_ang_vel,
    bool has_terrain_y = false,
    float terrain_y = 0.0f
) {
    DynamicBodySafetyResult out{};
    if (!isfinite_f(io_vel.x) || !isfinite_f(io_vel.y) || !isfinite_f(io_vel.z)) {
        io_vel = {};
        out.non_finite_sanitized = true;
        out.vel_clamped = true;
    }
    if (!isfinite_f(io_ang_vel.x) || !isfinite_f(io_ang_vel.y) || !isfinite_f(io_ang_vel.z)) {
        io_ang_vel = {};
        out.non_finite_sanitized = true;
        out.ang_vel_clamped = true;
    }
    if (!isfinite_f(io_rot.x) || !isfinite_f(io_rot.y) || !isfinite_f(io_rot.z) || !isfinite_f(io_rot.w)) {
        io_rot = quat_identity();
        out.non_finite_sanitized = true;
    } else {
        io_rot = quat_normalize(io_rot);
    }

    const float max_fall = safety.effective_max_fall_speed();
    if (io_vel.y < -max_fall) {
        io_vel.y = -max_fall;
        out.vel_clamped = true;
    }
    const float max_lin = maxf(65.0f, max_fall * 1.4f);
    const float lin_spd = length(io_vel);
    if (lin_spd > max_lin && lin_spd > 1e-4f) {
        io_vel = io_vel * (max_lin / lin_spd);
        out.vel_clamped = true;
    }

    const float max_w = safety.effective_max_ang_vel();
    const float ang_spd = length(io_ang_vel);
    if (ang_spd > max_w && ang_spd > 1e-4f) {
        io_ang_vel = io_ang_vel * (max_w / ang_spd);
        out.ang_vel_clamped = true;
    }

    if (safety.effective_under_terrain_rescue()
        && has_terrain_y && isfinite_f(terrain_y)
        && isfinite_d(io_pos.x) && isfinite_d(io_pos.y) && isfinite_d(io_pos.z)) {
        const float sink_limit = safety.effective_rescue_sink_m();
        if (static_cast<float>(io_pos.y) < terrain_y - sink_limit) {
            io_pos.y = static_cast<double>(terrain_y) + 0.35;
            if (io_vel.y < 0.0f) io_vel.y = 0.0f;
            io_vel.x *= 0.5f;
            io_vel.z *= 0.5f;
            io_ang_vel = io_ang_vel * 0.25f;
            out.pos_rescued = true;
            out.vel_clamped = true;
            out.ang_vel_clamped = true;
        }
    }
    return out;
}

inline DynamicBodySafetyResult clamp_dynamic_body_safety(
    const PhysicsSafetyDef& safety,
    Vec3d& io_pos,
    Quat& io_rot,
    Vec3& io_vel,
    Vec3& io_ang_vel,
    TerrainHeightFn terrain_fn,
    void* terrain_ctx
) {
    bool has_gy = false;
    float gy = 0.0f;
    if (terrain_fn && isfinite_d(io_pos.x) && isfinite_d(io_pos.y) && isfinite_d(io_pos.z)) {
        const float qy = terrain_fn(io_pos.x, io_pos.z, static_cast<float>(io_pos.y) + 4.0f, terrain_ctx);
        if (isfinite_f(qy)) {
            has_gy = true;
            gy = qy;
        }
    }
    return clamp_dynamic_body_safety(safety, io_pos, io_rot, io_vel, io_ang_vel, has_gy, gy);
}

/* Cast a single wheel/track contact ray against BOTH the full Jolt world (bridges, ramps, slabs,
 * trailers, rocks, terrain heightfield) and Dirt Town's analytic terrain heightfield safety net.
 * Uses a 3-point longitudinal contact-patch feeler on wheeled/front stations and optional lateral
 * feelers on wide crawler pads so tracks straddle trench edges smoothly without cliff-snapping! */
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
    SurfaceContactHit& out_hit,
    const Vec3& veh_right = {1.0f, 0.0f, 0.0f},
    float lateral_feeler_half_width_m = 0.0f
) {
    out_hit = SurfaceContactHit{};
    float best_dist = max_ray_len + 1.0f;
    bool has_center_hit = false;
    float center_raw_d = max_ray_len;

    auto eval_single_ray = [&](const Vec3d& org, float len_bias, bool is_arc_feeler) {
        SurfaceContactHit jhit{};
        if (surface_fn && surface_fn(org, ray_down, max_ray_len, ignore_body_a, ignore_body_b, jhit, surface_ctx) && jhit.hit) {
            const bool wall_too_tall = is_arc_feeler && has_center_hit
                && ((center_raw_d - jhit.dist_m) > wheel_radius_m * 0.92f);
            const float eff_d = jhit.dist_m + len_bias;
            if (!wall_too_tall && eff_d < best_dist && jhit.hit_normal.y > 0.25f && dot(jhit.hit_normal, ray_down) < -0.15f) {
                best_dist = eff_d;
                out_hit = jhit;
                out_hit.dist_m = maxf(0.0f, eff_d);
            }
        }
        // Reject heightfield fallback when vehicle is tilted past ~81 deg or inverted (-ray_down.y <= 0.15)
        // so rolled/upside-down chassis never receive phantom upward wheel suspension or traction!
        if (terrain_fn && -ray_down.y > 0.15f) {
            // 3-iteration fixed-point refinement along org + ray_down * t for accurate steep-slope & trench-lip contact
            const float dy_down = -ray_down.y;
            const bool nearly_vertical = (ray_down.x * ray_down.x + ray_down.z * ray_down.z) < 1e-4f;
            float t = clampf(max_ray_len * 0.5f, 0.0f, max_ray_len);
            float gy = 0.0f;
            double tx = org.x, tz = org.z;
            bool valid_hf = false;
            for (int iter = 0; iter < 3; ++iter) {
                const float t_sample = clampf(t, 0.0f, max_ray_len);
                tx = org.x + static_cast<double>(ray_down.x * t_sample);
                tz = org.z + static_cast<double>(ray_down.z * t_sample);
                const float ref_y = static_cast<float>(org.y) - dy_down * t_sample + 0.5f;
                const float h = terrain_fn(tx, tz, ref_y, terrain_ctx);
                if (!isfinite_f(h)) {
                    valid_hf = false;
                    break;
                }
                gy = h;
                valid_hf = true;
                const float t_next = (static_cast<float>(org.y) - gy) / dy_down;
                if (nearly_vertical || absf(t_next - t) < 0.002f || iter == 2) {
                    t = t_next;
                    break;
                }
                t = (iter == 0) ? t_next : lerpf(t, t_next, 0.75f);
            }
            if (valid_hf) {
                const float td = t;
                const bool wall_too_tall = is_arc_feeler && has_center_hit
                    && ((center_raw_d - td) > wheel_radius_m * 0.92f);
                const float eff_d = td + len_bias;
                if (!wall_too_tall && td >= -0.35f && td <= max_ray_len && eff_d < best_dist) {
                    const float t_hit = maxf(0.0f, td);
                    tx = org.x + static_cast<double>(ray_down.x * t_hit);
                    tz = org.z + static_cast<double>(ray_down.z * t_hit);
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
                        static_cast<float>(tx),
                        gy,
                        static_cast<float>(tz),
                    };
                    out_hit.hit_normal = nrm;
                    out_hit.hit_body_id = 0xFFFFFFFFu;
                }
            }
        }
    };

    // Center ray (exact hub centerline)
    eval_single_ray(ray_origin, 0.0f, false);
    if (out_hit.hit) {
        has_center_hit = true;
        center_raw_d = best_dist;
    }

    // Optional front/rear circular tyre-arc feelers so wheels/tracks climb curbs, berms, and ramp lips smoothly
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
        eval_single_ray(fwd_org, arc_bias, true);
        eval_single_ray(back_org, arc_bias, true);

        // 2nd outer circular-arc climber feeler at 0.72*r (sagitta r*(1 - sqrt(1 - 0.72^2)) ~= 0.3060*r):
        // smoothly climbs 12-35 cm terrain steps & berms forward/reverse with zero effect on flat ground.
        const float dx_arc2 = wheel_radius_m * 0.72f;
        const float arc_bias2 = wheel_radius_m * 0.3060f;
        const Vec3d fwd_org2{
            ray_origin.x + static_cast<double>(veh_fwd.x * dx_arc2),
            ray_origin.y + static_cast<double>(veh_fwd.y * dx_arc2),
            ray_origin.z + static_cast<double>(veh_fwd.z * dx_arc2),
        };
        const Vec3d back_org2{
            ray_origin.x - static_cast<double>(veh_fwd.x * dx_arc2),
            ray_origin.y - static_cast<double>(veh_fwd.y * dx_arc2),
            ray_origin.z - static_cast<double>(veh_fwd.z * dx_arc2),
        };
        eval_single_ray(fwd_org2, arc_bias2, true);
        eval_single_ray(back_org2, arc_bias2, true);
    }

    // Optional inner/outer lateral pad feelers for wide crawler tracks (straddles trench edges cleanly)
    if (lateral_feeler_half_width_m > 0.02f) {
        const float lat_off = clampf(lateral_feeler_half_width_m * 0.85f, 0.02f, 0.55f);
        const Vec3d left_org{
            ray_origin.x + static_cast<double>(veh_right.x * lat_off),
            ray_origin.y + static_cast<double>(veh_right.y * lat_off),
            ray_origin.z + static_cast<double>(veh_right.z * lat_off),
        };
        const Vec3d right_org{
            ray_origin.x - static_cast<double>(veh_right.x * lat_off),
            ray_origin.y - static_cast<double>(veh_right.y * lat_off),
            ray_origin.z - static_cast<double>(veh_right.z * lat_off),
        };
        // Tiny 4 mm tie-break bias keeps center ray authoritative on flat ground while pad edges catch trench lips
        eval_single_ray(left_org, 0.004f, false);
        eval_single_ray(right_org, 0.004f, false);
    }

    return out_hit.hit;
}

/* Main Vehicle Framework 2.0 Dynamic Rigid-Body Solver (60 Hz lockstep, pre-Jolt step).
 * Reads live Jolt body kinematics (pos, rot, vel, ang_vel) and applies all suspension, traction,
 * braking, steering, anti-roll, cutting-edge, generalized excavation drag/wall/vertical reactions,
 * GPU grain, winch, and water impulses cleanly to the Jolt Dynamic Body through `sink`! */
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
    const ExcavationLoadFeedback& ex,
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
    if (spec.susp_zeta_comp > 0.05f) zeta_comp = clampf(spec.susp_zeta_comp, 0.15f, 2.0f);
    if (spec.susp_zeta_reb  > 0.05f) zeta_reb  = clampf(spec.susp_zeta_reb,  0.15f, 2.5f);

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
    const float lat_feeler_hw = (is_tracked && spec.track_pad_half_width_m > 0.02f)
        ? spec.track_pad_half_width_m
        : 0.0f;

    for (uint32_t i = 0u; i < st_count; ++i) {
        const auto& st = stations[i];
        const Vec3 mount_w = basis.mul(st.mount_local);
        const Vec3 r_mount_com = mount_w - com_w;
        const Vec3 mount_vel = vel + cross(ang_vel, r_mount_com);
        const float v_up_st = dot(mount_vel, up);
        // Scale start margin upward with downward station velocity so high-speed drops never start below thin decks!
        const float base_margin = minf(0.18f, st.wheel_radius_m * 0.45f);
        const float fall_margin = clampf(-v_up_st * dt * 1.5f, 0.0f, 0.65f);
        const float start_margin = maxf(base_margin, fall_margin);
        const Vec3d ray_org{
            pos.x + static_cast<double>(mount_w.x + up.x * start_margin),
            pos.y + static_cast<double>(mount_w.y + up.y * start_margin),
            pos.z + static_cast<double>(mount_w.z + up.z * start_margin),
        };
        const float max_cast = start_margin + st.rest_length_m + st.wheel_radius_m;
        // Use 3-point tyre arc feeler on wheeled stations and front/rear track end stations;
        // add lateral pad feelers across wide crawler tracks to straddle trench lips cleanly.
        const bool feeler = !is_tracked || (i < 2u || i + 2u >= st_count);
        if (!sample_station_surface_contact(
                ray_org, ray_down, fwd, max_cast, st.wheel_radius_m, feeler,
                jolt_solid_body_id, jolt_walk_body_id,
                surface_fn, surface_ctx, terrain_fn, world_ctx, hits[i],
                right, lat_feeler_hw)) {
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

        // Suspension support axis shifts smoothly from 0.55/0.45 (flat) to 0.35/0.65 on steep banks (>= 15 deg)
        constexpr float kCos15 = 0.965926f;
        const float slope_t = clampf((1.0f - clampf(nrm.y, 0.0f, 1.0f)) / (1.0f - kCos15), 0.0f, 1.0f);
        const float nrm_w = lerpf(0.45f, 0.65f, slope_t);
        const Vec3 susp_axis = normalize_or(up * (1.0f - nrm_w) + nrm * nrm_w, up);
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

        // Progressive bump-stop stiffness in last 25% of travel (smooth bottom-out cushion, zero launch!)
        const float bump_start = st.rest_length_m * 0.75f;
        const float bump_comp = maxf(0.0f, comp - bump_start);
        const float bump_frac = clampf(bump_comp / maxf(st.rest_length_m * 0.25f, 0.02f), 0.0f, 2.0f);
        const float f_spring = (comp * k_i) + (bump_comp * k_i * (1.2f + 1.8f * bump_frac));
        const float j_spring = f_spring * dt;

        // Tempered per-station 1-tick damping cap (0.55..0.65 instead of 0.85 across 8 stations) so heavy
        // landings compress suspension organically instead of freezing in 1 tick while remaining oscillation-free!
        const float eff_m_n = compute_effective_mass_along(r_com, susp_axis, basis, inv_mass, inv_inertia_local);
        const float eff_m_n_share = minf(eff_m_n, m_i * 1.15f);
        const float damp_cap_frac = is_wheeled_ack ? 0.55f : (is_tracked ? 0.65f : 0.62f);
        const float max_damp = damp_cap_frac * eff_m_n_share * absf(v_n);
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
    // Pass 2: Cutting-Edge / Bucket Contact + Generalized Excavation + Grain/Winch Forces
    // ------------------------------------------------------------------------
    float tool_dig_load = 0.0f;
    float applied_drag_n = 0.0f;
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
        // 2 rear heel support points mirror vf_collision.h so cutting-mode buckets penetrate soil 2-6 cm cleanly
        // without ever letting the bucket floor/heel sink through terrain while jolt_boom_cutting_mode == 1u.
        static constexpr float kHeelFrac[2] = {-0.75f, 0.75f};
        for (int k = 0; k < 2; ++k) {
            const Vec3 p_loc{
                col.cutting_edge.heel_center_local.x + kHeelFrac[k] * hw,
                col.cutting_edge.heel_center_local.y,
                col.cutting_edge.heel_center_local.z,
            };
            const Vec3 r_w = basis.mul(pose.point_in_vehicle_space(bpid, p_loc));
            const Vec3 r_com = r_w - com_w;
            const double wx = pos.x + r_w.x;
            const double wy = pos.y + r_w.y;
            const double wz = pos.z + r_w.z;
            const float gy = terrain_fn(wx, wz, static_cast<float>(wy) + 0.5f, world_ctx);
            if (!isfinite_f(gy)) continue;
            const float pen = gy - static_cast<float>(wy);
            if (pen > 0.0f) {
                const Vec3 pt_vel = vel + cross(ang_vel, r_com);
                const float eff_m = compute_effective_mass_along(r_com, {0.0f, 1.0f, 0.0f}, basis, inv_mass, inv_inertia_local);
                const float j_raw = (pen * 14000.0f - pt_vel.y * 1600.0f) * dt;
                const float j_i = clampf(j_raw, 0.0f, minf(veh_weight_n * 0.30f * dt, eff_m * (maxf(-pt_vel.y, 0.0f) + 9.81f * dt)));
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
            if (!ex.suppress_cutting_edge_drag && v_h > 0.05f) {
                const float j_drag = minf(tool_dig_load * veh_weight_n * 0.36f * dt, v_h * mass * 0.55f);
                sink.push_point_impulse(jolt_solid_body_id, {-(vel.x / v_h) * j_drag, 0.0f, -(vel.z / v_h) * j_drag}, com_world);
                applied_drag_n += j_drag / dt;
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
    const float ex_cut_load = clampf(ex.cut_load_norm, 0.0f, 1.0f);
    const float ex_sub_frac = clampf(ex.submerged_frac, 0.0f, 1.0f);
    const float eff_dig_load = clampf(maxf(ex.suppress_cutting_edge_drag ? 0.0f : tool_dig_load, ex_cut_load), 0.0f, 1.0f);
    res.tool_dig_load = maxf(tool_dig_load, ex_cut_load);

    // Apply GPU grain drag & powered winch pull through CoM
    const Vec3 ext_force = grain_drag_force_world + winch_force_world;
    const Vec3 ext_torque = winch_torque_world;
    const float grain_oppose = maxf(0.0f, -dot(grain_drag_force_world, fwd * dir_sign));
    applied_drag_n += grain_oppose;
    if (length_sq(ext_force) > 1e-4f) {
        sink.push_point_impulse(jolt_solid_body_id, ext_force * dt, com_world);
    }
    if (length_sq(ext_torque) > 1e-4f) {
        sink.push_angular_impulse(jolt_solid_body_id, ext_torque * dt);
    }

    // Apply generalized excavation resistance (trencher boom, blade, ripper, etc.) at drag_lever_world when provided!
    Vec3d ex_pt_world = com_world;
    Vec3 r_ex_com{};
    if (ex.has_drag_lever
        && isfinite_f(ex.drag_lever_world.x)
        && isfinite_f(ex.drag_lever_world.y)
        && isfinite_f(ex.drag_lever_world.z)) {
        const Vec3 cand{
            static_cast<float>(static_cast<double>(ex.drag_lever_world.x) - com_world.x),
            static_cast<float>(static_cast<double>(ex.drag_lever_world.y) - com_world.y),
            static_cast<float>(static_cast<double>(ex.drag_lever_world.z) - com_world.z),
        };
        if (length_sq(cand) <= 64.0f) {
            ex_pt_world = {
                static_cast<double>(ex.drag_lever_world.x),
                static_cast<double>(ex.drag_lever_world.y),
                static_cast<double>(ex.drag_lever_world.z),
            };
            r_ex_com = cand;
        }
    }
    const Vec3 tool_vel = vel + cross(ang_vel, r_ex_com);
    if (ex.drag_force_n > 1.0f && isfinite_f(ex.drag_force_n)) {
        const float vf_com = dot(vel, fwd);
        const float vf_tool = dot(tool_vel, fwd);
        const float move_v = (absf(vf_com) > 0.02f) ? vf_com : vf_tool;
        if (absf(move_v) > 0.02f) {
            const float m_eff_ex_fwd = compute_effective_mass_along(r_ex_com, fwd, basis, inv_mass, inv_inertia_local);
            const float max_j_drag = 0.65f * m_eff_ex_fwd * absf(move_v);
            const float j_drag = minf(ex.drag_force_n * dt, max_j_drag);
            const float sign_f = (move_v > 0.0f) ? 1.0f : -1.0f;
            sink.push_point_impulse(jolt_solid_body_id, fwd * (-sign_f * j_drag), ex_pt_world);
            applied_drag_n += j_drag / dt;
        }
    }
    // Vertical refusal / plunge-bite reaction at drag_lever_world (active even during stationary plunging!)
    if (absf(ex.vertical_reaction_n) > 1.0f && isfinite_f(ex.vertical_reaction_n)) {
        const Vec3 v_dir{0.0f, 1.0f, 0.0f};
        const float m_eff_v = compute_effective_mass_along(r_ex_com, v_dir, basis, inv_mass, inv_inertia_local);
        const float max_vert_n = veh_weight_n * 0.75f;
        const float vert_n = clampf(ex.vertical_reaction_n, -max_vert_n, max_vert_n);
        const float sign_v = (vert_n >= 0.0f) ? 1.0f : -1.0f;
        const float v_along = tool_vel.y * sign_v;
        const float vel_taper = clampf(1.0f - maxf(0.0f, v_along) * 1.25f, 0.15f, 1.0f);
        const float j_raw = vert_n * vel_taper * dt;
        const float j_cap = m_eff_v * (maxf(-v_along, 0.0f) + 9.81f * dt * 1.5f);
        const float j_vert = clampf(j_raw, -j_cap, j_cap);
        sink.push_point_impulse(jolt_solid_body_id, {0.0f, j_vert, 0.0f}, ex_pt_world);
    }
    // Lateral trench-wall restoring impulse at drag_lever_world (opposes sideways sweeping of buried boom/ripper!)
    if (ex.lateral_wall_resist_n_per_mps > 1.0f && isfinite_f(ex.lateral_wall_resist_n_per_mps)) {
        const float v_lat_tool = dot(tool_vel, right);
        if (absf(v_lat_tool) > 1e-4f) {
            const float m_eff_lat_tool = compute_effective_mass_along(r_ex_com, right, basis, inv_mass, inv_inertia_local);
            const float j_lat_raw = -v_lat_tool * ex.lateral_wall_resist_n_per_mps * dt;
            const float j_lat_cap = 0.65f * m_eff_lat_tool * absf(v_lat_tool);
            const float j_lat_wall = clampf(j_lat_raw, -j_lat_cap, j_lat_cap);
            sink.push_point_impulse(jolt_solid_body_id, right * j_lat_wall, ex_pt_world);
        }
    }
    // Direct yaw trench-wall damping around body up axis
    if (ex.yaw_wall_damp_nm_per_rad > 1.0f && isfinite_f(ex.yaw_wall_damp_nm_per_rad)) {
        const float yaw_w = dot(ang_vel, up);
        if (absf(yaw_w) > 1e-4f) {
            const float max_j_yaw = 0.65f * I_yaw * absf(yaw_w);
            const float j_yaw_wall = clampf(-yaw_w * ex.yaw_wall_damp_nm_per_rad * dt, -max_j_yaw, max_j_yaw);
            sink.push_angular_impulse(jolt_solid_body_id, up * j_yaw_wall);
        }
    }

    // ------------------------------------------------------------------------
    // Pass 3: Per-Station Coulomb Friction-Circle Traction, Braking, Slope-Hold & Steering
    // ------------------------------------------------------------------------
    const float v_fwd = dot(vel, fwd);
    const float v_lat = dot(vel, right);
    const float body_yaw_rate = dot(ang_vel, up);

    if (res.grounded_stations > 0u && sum_jn > 1e-4f) {
        const float inv_ng = 1.0f / static_cast<float>(res.grounded_stations);
        const bool is_heavy_tracked = is_tracked && (base_mass >= 8000.0f);

        // Power-limited drive force ceiling
        float avail_drive_n = spec.drive_force_n;
        if (spec.power_kw > 1.0f) {
            const float p_watts = spec.power_kw * 1000.0f;
            const float v_floor = (spec.power_v_floor_mps > 0.05f)
                ? spec.power_v_floor_mps
                : (is_tracked ? 0.65f : 1.40f);
            avail_drive_n = minf(avail_drive_n, p_watts / maxf(absf(v_fwd), v_floor));
        }
        // Generalized excavation drive penalty (applies to ALL digging/trenching machines without bypass)
        const float dig_pen = clampf(1.0f - 0.55f * eff_dig_load, 0.30f, 1.0f);
        const float max_drive_imp_per_st = avail_drive_n * traction_mult * dig_pen * dt * inv_ng;
        const float max_brake_imp_per_st = maxf(spec.brake_force_n, veh_weight_n * 1.15f) * dt * inv_ng;

        // Tempered diff-drive velocity servo & hydrostatic drag droop so Pass 3 never erases earth dig drag!
        const float base_drive_servo = (spec.drive_servo_gain > 0.0f)
            ? clampf(spec.drive_servo_gain, 0.08f, 0.88f)
            : (is_heavy_tracked ? 0.42f : 0.68f);
        const float k_drive_servo = base_drive_servo * lerpf(1.0f, 0.35f, eff_dig_load);
        const float drag_droop = clampf((applied_drag_n / maxf(1.0f, avail_drive_n * traction_mult * dig_pen)) * 0.35f, 0.0f, 0.45f);

        // Target left/right track/wheel speeds for hydrostatic tracked & skid-steer drivetrains
        const float half_track = maxf(0.45f, spec.track_width_m * 0.5f);
        const float v_lin_cmd = dir_sign * thr * max_spd * (1.0f - drag_droop);
        const float turn_damp = clampf(1.0f - 0.65f * ex_sub_frac - 0.30f * eff_dig_load, 0.22f, 1.0f);
        const float yaw_assist_sub_scale = clampf(1.0f - 0.78f * ex_sub_frac, 0.15f, 1.0f);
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

            // Longitudinal impulse: drive, hydrostatic neutral coast/hold, service brake, or rolling resistance
            float j_fwd = 0.0f;
            if (is_diff_drive) {
                if (hbrk > 0.5f || (brk > 0.05f && thr < 0.05f) || hydro_neutral_hold) {
                    const float g_slope_imp = mass * 9.81f * (-dot({0.0f, 1.0f, 0.0f}, w_fwd)) * dt * st.weight_share;
                    const float roll_imp = (spec.rolling_drag * drag_mult * mass * 0.65f) * dt * inv_ng;
                    const bool active_braking = (hbrk > 0.5f) || (brk > 0.05f && thr < 0.05f);
                    float hold_strength = 0.68f;
                    float stop_cap = max_brake_imp_per_st;
                    if (active_braking) {
                        const float brk_gain = (spec.brake_servo_gain > 0.0f)
                            ? clampf(spec.brake_servo_gain, 0.15f, 0.88f)
                            : (is_heavy_tracked ? 0.68f : 0.78f);
                        hold_strength = (hbrk > 0.5f) ? maxf(brk_gain, 0.75f) : clampf(brk * brk_gain, 0.15f, brk_gain);
                        stop_cap = max_brake_imp_per_st;
                    } else {
                        // Neutral hydrostatic coast-down: honor spec.rolling_drag + softer retarding cap
                        // so heavy crawlers settle with authentic mass while still holding slopes at standstill!
                        const float coast_gain = (spec.brake_servo_gain > 0.0f)
                            ? clampf(spec.brake_servo_gain, 0.10f, 0.85f)
                            : (is_heavy_tracked ? 0.38f : 0.58f);
                        hold_strength = coast_gain;
                        const float coast_scale = is_heavy_tracked ? 0.42f : 0.65f;
                        stop_cap = minf(max_brake_imp_per_st, max_brake_imp_per_st * coast_scale + roll_imp);
                    }
                    float j_stop = -v_pt_fwd * m_eff_fwd * hold_strength - g_slope_imp;
                    if (!active_braking && absf(v_pt_fwd) > 0.02f) {
                        const float sign_v = (v_pt_fwd > 0.0f) ? 1.0f : -1.0f;
                        j_stop -= sign_v * minf(roll_imp, absf(v_pt_fwd) * m_eff_fwd * 0.35f);
                    }
                    j_fwd = clampf(j_stop, -stop_cap, stop_cap);
                } else {
                    const float v_target = (st.side < 0) ? v_cmd_l : v_cmd_r;
                    const float v_err = v_target - v_pt_fwd;
                    // Tempered proportional velocity tracking impulse bounded by engine/hydrostatic rimpull
                    j_fwd = clampf(v_err * m_eff_fwd * k_drive_servo, -max_drive_imp_per_st, max_drive_imp_per_st);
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

        // Differential steering assist torque (tracks & 4-wheel skid-steer), scaled by undercarriage
        // mass/tuning AND submerged-tool resistance so buried trencher booms resist turning out of walls!
        if (is_diff_drive) {
            const float target_yaw = (hbrk > 0.5f) ? 0.0f : pivot_yaw_cmd;
            const float yaw_err = target_yaw - body_yaw_rate;
            const float base_yaw_gain = (spec.yaw_assist_gain > 0.0f)
                ? clampf(spec.yaw_assist_gain, 0.05f, 0.65f)
                : (is_heavy_tracked ? 0.24f : (is_tracked ? 0.36f : 0.40f));
            const float straight_yaw_damp = is_heavy_tracked ? 0.30f : 0.48f;
            const float yaw_gain = ((absf(str) > 0.02f) ? base_yaw_gain : straight_yaw_damp) * yaw_assist_sub_scale;
            const float max_yaw_accel = (is_heavy_tracked ? 2.6f : (is_tracked ? 4.0f : 5.2f)) * yaw_assist_sub_scale;
            const float max_yaw_imp = I_yaw * max_yaw_accel * dt;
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

        // Rate-based dt-scaled grounded pitch/roll damper (natural inertia on rough dirt, cliffs, and landings!)
        const float default_pr_rate = is_wheeled_ack ? 1.4f : 2.2f;
        const float pr_rate = (spec.grounded_pr_damp_rate > 0.0f) ? spec.grounded_pr_damp_rate : default_pr_rate;
        const float pr_damp = clampf(pr_rate * dt, 0.0f, 0.35f);
        const Vec3 ang_local = basis.mul_transpose(ang_vel);
        const Vec3 damp_local{
            -ang_local.x * I_pitch * pr_damp,
            0.0f,
            -ang_local.z * I_roll * pr_damp,
        };
        sink.push_angular_impulse(jolt_solid_body_id, basis.mul(damp_local));
    } else {
        // Airborne: rate-based dt-scaled gentle gyro damping (genuine fall/jump/rollover inertia) + free wheel spin
        const float air_pr_rate = (spec.airborne_ang_damp_rate > 0.0f) ? spec.airborne_ang_damp_rate : 0.45f;
        const float air_yaw_rate = (spec.airborne_ang_damp_rate > 0.0f)
            ? (spec.airborne_ang_damp_rate * (0.35f / 0.45f))
            : 0.35f;
        const float air_pr_damp = clampf(air_pr_rate * dt, 0.0f, 0.35f);
        const float air_yaw_damp = clampf(air_yaw_rate * dt, 0.0f, 0.35f);
        const Vec3 ang_local = basis.mul_transpose(ang_vel);
        const Vec3 air_damp_local{
            -ang_local.x * I_pitch * air_pr_damp,
            -ang_local.y * I_yaw * air_yaw_damp,
            -ang_local.z * I_roll * air_pr_damp,
        };
        sink.push_angular_impulse(jolt_solid_body_id, basis.mul(air_damp_local));
        const float free_spin = (thr > 0.05f) ? (dir_sign * thr * max_spd * 0.55f) : (v_fwd * 0.85f);
        res.loco.wheel_speed_l = free_spin;
        res.loco.wheel_speed_r = free_spin;
    }

    // Engine sound load, gravel scrub & lateral skid telemetry
    const float slope_load = clampf(maxf(0.0f, fwd.y * dir_sign) * 2.4f, 0.0f, 0.7f);
    const float pivot_load = is_diff_drive ? (absf(str) * 0.35f) : 0.0f;
    res.loco.effective_load = clampf(slope_load + eff_dig_load * 0.85f + pivot_load, 0.0f, 1.0f);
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

/* Backwards-compatible scalar overload forwarding to the generalized ExcavationLoadFeedback solver. */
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
    ExcavationLoadFeedback ex{};
    if (is_trencher) {
        ex.drag_force_n = maxf(0.0f, external_dig_drag_n);
        ex.yaw_wall_damp_nm_per_rad = maxf(0.0f, external_yaw_wall_damp_nm);
        ex.suppress_cutting_edge_drag = true;
        const float w_n = maxf(250.0f, spec.mass_kg) * 9.81f;
        if (ex.drag_force_n > 1.0f) {
            ex.cut_load_norm = clampf(ex.drag_force_n / maxf(1.0f, w_n * 0.12f), 0.0f, 1.0f);
        }
        if (ex.yaw_wall_damp_nm_per_rad > 1.0f) {
            const float ry = (spec.inertia_radius_m.y > 0.1f) ? spec.inertia_radius_m.y : 2.05f;
            const float ref_damp = maxf(1.0f, maxf(250.0f, spec.mass_kg) * ry * ry * 1.4f);
            ex.submerged_frac = clampf(ex.yaw_wall_damp_nm_per_rad / ref_damp, 0.0f, 1.0f);
        }
    }
    return step_dynamic_vehicle_impulses(
        jolt_solid_body_id, jolt_walk_body_id,
        col, pose, spec, ctrl,
        pos, rot, vel, ang_vel,
        com_local, payload_mass_kg, tyre_spring_scale,
        grain_drag_force_world, winch_force_world, winch_torque_world,
        ex, allow_dynamic_tool_submerge, dt,
        surface_fn, surface_ctx,
        terrain_fn, water_fn, world_ctx, sink
    );
}

} // namespace dt_vf
