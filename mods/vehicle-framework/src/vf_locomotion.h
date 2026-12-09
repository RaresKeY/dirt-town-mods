#pragma once
/* Dirt Town Vehicle Framework — Undercarriage & Locomotion (vf_locomotion.h)
 *
 * Supports BOTH:
 *   - Reusing Dirt Town stock wheels/tracks (StockReuse: references stock machine specs like
 *     "truck", "hauler", "medium_loader", "dozer", "excavator", "bandvagn" including tyre
 *     radius/width/pressure or track path/friction/wear)
 *   - Mounting brand-new custom wheels/tracks (CustomMesh: custom wheel/shoe geometry & tuning)
 *
 * Drives 4 locomotion models:
 *   1. DT_VF_LOCO_WHEELED         (Ackermann 2WD/4WD/AWD — Buggy / Utility trucks)
 *   2. DT_VF_LOCO_SKIDSTEER_WHEEL (4-wheel differential skid-steer)
 *   3. DT_VF_LOCO_TRACKED         (Hydrostatic dual-track pivot & push — Skidsteer / Dozer)
 *   4. DT_VF_LOCO_EXTERNAL        (External physics plugin — Quartz QH-400 Helicopter)
 */

#include "dt_vehicle_framework_api.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

struct UndercarriageSpec {
    uint32_t locomotion_kind;     /* DtVfLocomotionKind */
    uint32_t source;              /* DtVfUndercarriageSource: StockReuse or CustomMesh */
    char stock_donor_class[24];   /* e.g. "truck", "dozer", "bandvagn", "hauler" when StockReuse */
    char custom_mesh_tag[32];     /* e.g. "maverick_32in_knobby", "skid_rubber_track" when CustomMesh */

    float mass_kg;
    float max_speed_mps;
    float max_reverse_mps;
    float drive_force_n;
    float brake_force_n;
    float max_steer_rad;          /* Ackermann front steer angle (wheeled) */
    float pivot_turn_rate_rad;    /* Differential pivot turn rate (tracked / skidsteer) */
    float wheel_radius_m;         /* Wheel or sprocket radius for spin omega */
    float wheel_width_m;
    float track_width_m;          /* Left-right center spacing */
    float wheelbase_m;
    float lateral_grip;           /* Sideways damping factor */
    float rolling_drag;
    float tyre_pressure_bar;      /* Drives TY_0 tyre bulge uniform when reusing stock tyres */
};

/* Stable wire IDs for Dirt Town stock undercarriage donors (0 = blueprint default). */
inline uint8_t stock_donor_id_from_name(const char* donor_class) {
    if (!donor_class || !donor_class[0]) return 0u;
    if (cstr_eq(donor_class, "dozer")) return 1u;
    if (cstr_eq(donor_class, "excavator")) return 2u;
    if (cstr_eq(donor_class, "bandvagn")) return 3u;
    if (cstr_eq(donor_class, "truck")) return 4u;
    if (cstr_eq(donor_class, "medium_loader")) return 5u;
    if (cstr_eq(donor_class, "hauler")) return 6u;
    return 0u;
}

inline const char* stock_donor_name_from_id(uint8_t donor_id) {
    switch (donor_id) {
    case 1u: return "dozer";
    case 2u: return "excavator";
    case 3u: return "bandvagn";
    case 4u: return "truck";
    case 5u: return "medium_loader";
    case 6u: return "hauler";
    default: return "";
    }
}

/* Apply verified Dirt Town stock wheel/track physical parameters atomically when reusing an in-game donor. */
inline bool apply_stock_undercarriage_donor(UndercarriageSpec& spec, const char* donor_class) {
    if (!donor_class || !donor_class[0]) return false;
    UndercarriageSpec next = spec;
    next.source = DT_VF_UNDER_STOCK_REUSE;
    cstr_copy(next.stock_donor_class, sizeof(next.stock_donor_class), donor_class);
    if (cstr_eq(donor_class, "dozer")) {
        next.locomotion_kind = DT_VF_LOCO_TRACKED;
        next.wheel_radius_m = 0.34f;
        next.wheel_width_m = 0.56f;
        next.lateral_grip = 11.5f;
        next.rolling_drag = 1.4f;
        next.pivot_turn_rate_rad = 1.45f;
        spec = next;
        return true;
    }
    if (cstr_eq(donor_class, "excavator")) {
        next.locomotion_kind = DT_VF_LOCO_TRACKED;
        next.wheel_radius_m = 0.32f;
        next.wheel_width_m = 0.60f;
        next.lateral_grip = 12.0f;
        next.rolling_drag = 1.6f;
        next.pivot_turn_rate_rad = 1.25f;
        spec = next;
        return true;
    }
    if (cstr_eq(donor_class, "bandvagn")) {
        next.locomotion_kind = DT_VF_LOCO_TRACKED;
        next.wheel_radius_m = 0.28f;
        next.wheel_width_m = 0.62f;
        next.lateral_grip = 8.5f;
        next.rolling_drag = 0.9f;
        next.pivot_turn_rate_rad = 1.85f;
        spec = next;
        return true;
    }
    if (cstr_eq(donor_class, "truck")) {
        next.locomotion_kind = DT_VF_LOCO_WHEELED;
        next.wheel_radius_m = 0.44f;
        next.wheel_width_m = 0.28f;
        next.lateral_grip = 6.8f;
        next.rolling_drag = 0.28f;
        next.tyre_pressure_bar = 2.2f;
        spec = next;
        return true;
    }
    if (cstr_eq(donor_class, "medium_loader") || cstr_eq(donor_class, "hauler")) {
        next.locomotion_kind = DT_VF_LOCO_WHEELED;
        next.wheel_radius_m = 0.68f;
        next.wheel_width_m = 0.52f;
        next.lateral_grip = 7.4f;
        next.rolling_drag = 0.45f;
        next.tyre_pressure_bar = 3.2f;
        spec = next;
        return true;
    }
    return false;
}

struct DriveControls {
    float throttle = 0.0f;    /* [0..1] */
    float brake = 0.0f;       /* [0..1] (or reverse when stopped) */
    float steer = 0.0f;       /* [-1..+1] left/right */
    float handbrake = 0.0f;   /* [0..1] */
    float actuator_cmd[4] = {}; /* Lift arm, bucket tilt, aux, blade/door */
    float winch_reel = 0.0f;  /* [-1..+1] */
    uint8_t reverse_gear = 0u;
    uint8_t low_range = 0u;
};

struct LocomotionStepOut {
    float wheel_speed_l = 0.0f;
    float wheel_speed_r = 0.0f;
    float steer_rad = 0.0f;
    float effective_load = 0.0f;
    float gravel_scrub = 0.0f;
};

/* Step wheeled, skid-steer, or dual-tracked vehicle dynamics cleanly on terrain. */
inline LocomotionStepOut step_ground_locomotion(
    const UndercarriageSpec& spec,
    const DriveControls& ctrl,
    const Vec3& contact_force_w,
    const Vec3& contact_torque_w,
    const Vec3& chain_force_w,
    const Vec3& chain_torque_w,
    uint32_t grounded_probes,
    float tool_dig_load,
    bool engine_flooded,
    float dt,
    Vec3d& io_pos,
    Quat& io_rot,
    Vec3& io_vel,
    Vec3& io_ang_vel,
    float tyre_spring_scale = 1.0f
) {
    LocomotionStepOut out{};
    dt = clampf(dt, 1.0f / 240.0f, 0.05f);
    const float mass = maxf(250.0f, spec.mass_kg);
    const float inv_mass = 1.0f / mass;
    // Lower tyre pressure (spring_scale < 1.0) enlarges contact patch: +traction, slight +rolling drag.
    const float p_scale = clampf(tyre_spring_scale, 0.35f, 1.75f);
    const float traction_mult = clampf(1.0f + (1.0f - p_scale) * 0.38f, 0.88f, 1.26f);
    const float drag_mult = clampf(1.0f + (1.0f - p_scale) * 0.24f, 0.88f, 1.18f);

    const Mat3 basis = quat_to_mat3(io_rot);
    const Vec3 fwd = basis.forward();
    const Vec3 right = basis.right();
    const Vec3 up = basis.up();

    const float v_fwd = dot(io_vel, fwd);
    const float v_lat = dot(io_vel, right);

    const float thr = engine_flooded ? 0.0f : clampf(ctrl.throttle, 0.0f, 1.0f);
    const float brk = clampf(ctrl.brake, 0.0f, 1.0f);
    const float str = clampf(ctrl.steer, -1.0f, 1.0f);
    const float hbrk = clampf(ctrl.handbrake, 0.0f, 1.0f);
    const float dir_sign = ctrl.reverse_gear ? -1.0f : 1.0f;
    const float max_spd = ctrl.reverse_gear ? spec.max_reverse_mps : (ctrl.low_range ? spec.max_speed_mps * 0.55f : spec.max_speed_mps);

    Vec3 total_force = contact_force_w + chain_force_w;
    total_force.y -= mass * 9.81f; // Gravity
    Vec3 total_torque = contact_torque_w + chain_torque_w;

    if (grounded_probes > 0u) {
        // Drive thrust tapers ONLY when already moving in the commanded direction (allows full reverse braking)
        const float spd_in_dir = v_fwd * dir_sign;
        const float spd_ratio = (spd_in_dir > 0.0f)
            ? clampf(spd_in_dir / maxf(max_spd, 1.0f), 0.0f, 1.2f)
            : 0.0f;
        const float torque_avail = maxf(0.0f, 1.0f - 0.85f * spd_ratio * spd_ratio);
        const float drive_n = dir_sign * thr * spec.drive_force_n * traction_mult * torque_avail * (1.0f - 0.55f * tool_dig_load);
        total_force += fwd * drive_n;

        // Braking, rolling resistance, and static slope-hold when stopped with brake/handbrake.
        // Clamp longitudinal stop force to (|v_fwd| * mass / dt) so braking never overshoots through 0,
        // and cancel ACTUAL net longitudinal force (dot(total_force, fwd)) so slopes never creep uphill.
        const float brake_n = (brk + hbrk) * spec.brake_force_n;
        const float eff_rolling = spec.rolling_drag * drag_mult;
        if (absf(v_fwd) > 0.05f) {
            const float sign_v = (v_fwd > 0.0f) ? 1.0f : -1.0f;
            const float raw_resist = brake_n + eff_rolling * mass * 0.6f + absf(v_fwd) * mass * 0.22f;
            const float max_stop_force = (absf(v_fwd) * mass) / dt;
            total_force -= fwd * (sign_v * minf(raw_resist, max_stop_force));
        } else if (thr < 0.05f) {
            io_vel -= fwd * (v_fwd * clampf(10.0f * dt, 0.0f, 1.0f));
            const float net_fwd = dot(total_force, fwd);
            const float hold_cap = brake_n + eff_rolling * mass * 0.6f;
            total_force -= fwd * clampf(net_fwd, -hold_cap, hold_cap);
        }

        // Lateral tyre/track grip prevents sliding sideways
        const float lat_damp = -v_lat * (spec.lateral_grip * traction_mult) * mass * (1.0f - 0.45f * hbrk);
        total_force += right * lat_damp;

        // Steering yaw dynamics using body-up angular velocity (remains sign-correct on steep slopes/rolls)
        const float body_yaw_rate = dot(io_ang_vel, up);
        if (spec.locomotion_kind == DT_VF_LOCO_TRACKED || spec.locomotion_kind == DT_VF_LOCO_SKIDSTEER_WHEEL) {
            const float target_yaw_rate = str * spec.pivot_turn_rate_rad * (0.45f + 0.55f * maxf(thr, absf(str)));
            const float yaw_err = target_yaw_rate - body_yaw_rate;
            total_torque += up * (yaw_err * mass * 3.8f);
            const float half_track = maxf(0.5f, spec.track_width_m * 0.5f);
            // Canonical right-handed frame (+X left, +Y up, +Z forward):
            // Positive +Y yaw rate turns LEFT -> left (+X) side slows/reverses, right (-X) side speeds up.
            out.wheel_speed_l = v_fwd - target_yaw_rate * half_track;
            out.wheel_speed_r = v_fwd + target_yaw_rate * half_track;
            out.steer_rad = str * 0.45f;
        } else {
            out.steer_rad = str * spec.max_steer_rad;
            const float wb = maxf(1.2f, spec.wheelbase_m);
            const float turn_rate = (absf(v_fwd) > 0.15f)
                ? ((v_fwd / wb) * sinf_fast(out.steer_rad) / maxf(0.35f, cosf_fast(out.steer_rad)))
                : 0.0f;
            const float yaw_err = turn_rate - body_yaw_rate;
            total_torque += up * (yaw_err * mass * 3.2f);
            out.wheel_speed_l = v_fwd;
            out.wheel_speed_r = v_fwd;
        }

        // Upright roll/pitch stabilization torque proportional to inertia
        const Vec3 upright_axis = cross(up, {0.0f, 1.0f, 0.0f});
        total_torque += upright_axis * (mass * 4.2f) - io_ang_vel * (mass * 2.4f);
    } else {
        // Airborne angular damping + preserve steering angle and unloaded wheel coast/throttle spin
        total_torque -= io_ang_vel * (mass * 0.6f);
        out.steer_rad = (spec.locomotion_kind == DT_VF_LOCO_WHEELED) ? (str * spec.max_steer_rad) : (str * 0.45f);
        const float free_spin = (thr > 0.05f) ? (dir_sign * thr * max_spd * 0.55f) : (v_fwd * 0.85f);
        out.wheel_speed_l = free_spin;
        out.wheel_speed_r = free_spin;
    }

    // Integrate linear & angular velocities
    io_vel += total_force * (inv_mass * dt);
    const float inv_inertia = 1.0f / (mass * 1.4f);
    io_ang_vel += total_torque * (inv_inertia * dt);

    // Clamp extreme velocities for numerical stability
    const float spd = length(io_vel);
    if (spd > 65.0f) io_vel = io_vel * (65.0f / spd);
    const float aspd = length(io_ang_vel);
    if (aspd > 8.0f) io_ang_vel = io_ang_vel * (8.0f / aspd);

    io_pos.x += io_vel.x * dt;
    io_pos.y += io_vel.y * dt;
    io_pos.z += io_vel.z * dt;

    // Integrate orientation quaternion
    const float omega = length(io_ang_vel);
    if (omega > 1e-5f) {
        const Quat dq = quat_from_axis_angle(io_ang_vel * (1.0f / omega), omega * dt);
        io_rot = quat_normalize(quat_mul(dq, io_rot));
    }

    // Grade + dig + turn resistance for engine sounds
    const float slope_load = clampf(maxf(0.0f, fwd.y * dir_sign) * 2.4f, 0.0f, 0.7f);
    const float pivot_load = (spec.locomotion_kind != DT_VF_LOCO_WHEELED) ? (absf(str) * 0.35f) : 0.0f;
    out.effective_load = clampf(slope_load + tool_dig_load * 0.85f + pivot_load, 0.0f, 1.0f);
    out.gravel_scrub = (grounded_probes > 0u)
        ? clampf((absf(v_fwd) + absf(v_lat) * 2.5f + absf(io_ang_vel.y) * 1.5f) / 14.0f, 0.0f, 1.0f)
        : 0.0f;
    return out;
}

} // namespace dt_vf
