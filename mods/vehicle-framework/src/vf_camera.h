#pragma once
/* Dirt Town Vehicle Framework — Canonical Camera & Mouse/Stick Look Solver (vf_camera.h)
 *
 * Single root source of truth for Dirt Town camera orientation and look input across all
 * vehicle-framework vehicles (Chase Orbit, Cab Free-Look, Cutting-Edge, Rear Camera).
 *
 * Binary-verified Dirt Town DtCamera convention:
 *   - forward(yaw, pitch) = ( +sin(yaw) * cos(pitch), +sin(pitch), -cos(yaw) * cos(pitch) )
 *   - right(yaw)          = ( +cos(yaw),              0,           +sin(yaw) )
 *   - +yaw turns CLOCKWISE from above (looks RIGHT — opposite sign to right-handed +Y quat!)
 *   - +pitch tilts UP (+Y), -pitch tilts DOWN (-Y)
 *   - Converting a world forward direction `dir` to DtCamera:
 *       yaw   = atan2(dir.x, -dir.z)
 *       pitch = atan2(dir.y, hypot(dir.x, dir.z))
 *
 * Binary-verified SDL3 mouse & live Settings convention:
 *   - SDL_MouseMotionEvent: xrel > 0 = RIGHT, yrel > 0 = DOWN (yrel < 0 = UP)
 *   - Stock sensitivity: kLookRadPerPx = 0.14 deg/px = 0.002443461 rad/px, scaled by Settings::mouse
 *   - dyaw_rad   = +xrel * kLookRadPerPx * mouse_sens   (> 0 on mouse RIGHT)
 *   - dpitch_rad = (invert_look ? +yrel : -yrel) * kLookRadPerPx * mouse_sens  (> 0 on mouse UP)
 *   - Cab mode:   cab_yaw += dyaw_rad,   cab_pitch += dpitch_rad
 *   - Chase mode: chase_yaw += dyaw_rad, chase_elev -= dpitch_rad
 *                 cam_pos = aim + (-sin(yaw)*cos(elev), +sin(elev), +cos(yaw)*cos(elev)) * dist
 *                 camera->yaw = yaw, camera->pitch = atan2(aim.y - cam_pos.y, horiz_dist)
 */

#include <stdint.h>
#include "vf_math.h"

namespace dt_vf {

constexpr float kStockMouseLookRadPerPx = 0.14f * kDegToRad; // 0.002443461 rad/px
constexpr float kStockStickLookRadPerS  = 193.4f * kDegToRad; // controls.toml [pad].look_rate_deg
constexpr float kChaseMinElevRad        = -10.0f * kDegToRad; // controls.toml [chase].min_elevation_deg
constexpr float kChaseMaxElevRad        =  78.0f * kDegToRad; // controls.toml [chase].max_elevation_deg
constexpr float kCabMaxYawRad           =  78.0f * kDegToRad; // ~1.36 rad left/right
constexpr float kCabMinPitchRad         = -38.0f * kDegToRad;
constexpr float kCabMaxPitchRad         =  42.0f * kDegToRad;
constexpr float kCabDefaultPitchRad     = -0.10f;             // stock cab.pitch_deg slight downward view
constexpr float kAutoMountedPitch       =  1e9f;              // sentinel: use default cab/rear pitch
constexpr float kChaseFloorClearanceM   =  0.65f;             // comfortable terrain clearance above cam_gy
constexpr float kChaseFloorEaseM        =  0.30f;             // controls.toml floor_ease soft knee
constexpr float kChaseRecenterDelayS    =  1.60f;             // idle cooldown before gentle drive recenter
constexpr float kCabFollowShare         =  0.55f;             // stock Dirt Town horizon stabilization share
constexpr float kCabFollowSmoothS       =  0.16f;             // stock Dirt Town cab pitch/roll smoothing tau

struct CameraLookSettings {
    float mouse_sensitivity = 1.0f;
    bool invert_mouse_y = false;
    bool invert_stick_y = false;
};

struct VehicleCameraRigState {
    float chase_yaw_offset = 0.0f;            // Offset around vehicle forward (+ = clockwise / turn RIGHT)
    float chase_elev_rad   = 0.30f;           // Elevation angle above horizon (+ = camera higher, looking down)
    float chase_zoom       = 1.0f;            // Distance multiplier [0.55 .. 1.95]
    float cab_look_yaw     = 0.0f;            // + = look RIGHT
    float cab_look_pitch   = kCabDefaultPitchRad; // + = look UP

    // Velocity-compensated chase-camera follow state (zero steady-state lag at all speeds & frame rates)
    bool  chase_smooth_init = false;
    Vec3d chase_aim_cur{};
    Vec3d chase_raw_aim_prev{};
    Vec3  chase_vel_est{};
    float chase_base_yaw_cur = 0.0f;
    float chase_zoom_cur = 1.0f;
    float chase_recenter_cooldown_s = 0.0f;
    float chase_floor_lift_m = 0.0f;
    bool  chase_floor_init = false;

    // Horizon-stabilized cab/mounted camera smoothing state (player free-look stays 100% instantaneous)
    bool   cab_smooth_init = false;
    float  cab_pitch_cur = 0.0f;
    float  cab_roll_cur = 0.0f;
    double cab_pos_y_cur = 0.0;

    void reset_for_boarding() {
        chase_yaw_offset = 0.0f;
        chase_elev_rad = 0.30f;
        chase_zoom = 1.0f;
        cab_look_yaw = 0.0f;
        cab_look_pitch = kCabDefaultPitchRad;
        chase_smooth_init = false;
        chase_aim_cur = {};
        chase_raw_aim_prev = {};
        chase_vel_est = {};
        chase_base_yaw_cur = 0.0f;
        chase_zoom_cur = 1.0f;
        chase_recenter_cooldown_s = 0.0f;
        chase_floor_lift_m = 0.0f;
        chase_floor_init = false;
        cab_smooth_init = false;
        cab_pitch_cur = 0.0f;
        cab_roll_cur = 0.0f;
        cab_pos_y_cur = 0.0;
    }

    void reset_cab_look() {
        cab_look_yaw = 0.0f;
        cab_look_pitch = kCabDefaultPitchRad;
        cab_smooth_init = false;
        cab_pitch_cur = 0.0f;
        cab_roll_cur = 0.0f;
        cab_pos_y_cur = 0.0;
    }

    void snap_chase_behind() {
        chase_yaw_offset = 0.0f;
        chase_elev_rad = 0.30f;
        chase_recenter_cooldown_s = 0.0f;
    }
};

struct CameraPoseOut {
    double pos_x = 0.0;
    double pos_y = 0.0;
    double pos_z = 0.0;
    float yaw    = 0.0f;
    float pitch  = 0.0f;
    float roll   = 0.0f;
    float fov_deg = 66.0f;
};

/* Convert world forward vector to Dirt Town DtCamera (yaw, pitch). */
inline void world_dir_to_dt_camera_angles(const Vec3& dir, float& out_yaw, float& out_pitch) {
    out_yaw = atan2f_fast(dir.x, -dir.z);
    const float horiz = sqrtf_fast(dir.x * dir.x + dir.z * dir.z);
    out_pitch = atan2f_fast(dir.y, maxf(horiz, 1e-4f));
}

/* Compute Dirt Town camera forward vector from (yaw, pitch). Matches dirttown.exe camera_basis. */
inline Vec3 dt_camera_forward(float yaw, float pitch) {
    const float cp = cosf_fast(pitch);
    const float sp = sinf_fast(pitch);
    return {sinf_fast(yaw) * cp, sp, -cosf_fast(yaw) * cp};
}

/* Shape raw gamepad right-stick input with Dirt Town controls.toml [pad] radial deadzone & 1.5 power curve. */
inline void shape_gamepad_look_stick(float raw_x, float raw_y, float& out_x, float& out_y,
                                     float deadzone = 0.25f) {
    const float r = sqrtf_fast(raw_x * raw_x + raw_y * raw_y);
    if (r <= deadzone || !isfinite_f(r)) {
        out_x = 0.0f;
        out_y = 0.0f;
        return;
    }
    const float t = clampf((r - deadzone) / maxf(1.0f - deadzone, 0.05f), 0.0f, 1.0f);
    // Exact power curve t^1.5 = t * sqrt(t) with zero CRT powf dependency!
    const float mag = t * sqrtf_fast(t);
    const float inv_r = 1.0f / r;
    out_x = raw_x * inv_r * mag;
    out_y = raw_y * inv_r * mag;
}

/* Compute canonical (dyaw_rad, dpitch_rad) from SDL3 mouse motion & gamepad look stick. */
inline void compute_look_deltas(
    float mouse_dx_px, float mouse_dy_px,
    float stick_x, float stick_y, float dt,
    const CameraLookSettings& cfg,
    float& out_dyaw_rad, float& out_dpitch_rad
) {
    const float sens = clampf(cfg.mouse_sensitivity, 0.05f, 10.0f);
    float dyaw = mouse_dx_px * kStockMouseLookRadPerPx * sens;
    // SDL3 yrel < 0 is mouse UP -> +dpitch_rad (look UP) when invert_mouse_y is false.
    float dpitch = (cfg.invert_mouse_y ? mouse_dy_px : -mouse_dy_px) * kStockMouseLookRadPerPx * sens;

    // Gamepad right-stick: stick_x > 0 is RIGHT, stick_y < 0 is UP.
    if (absf(stick_x) > 0.01f || absf(stick_y) > 0.01f) {
        const float s_dt = clampf(dt, 0.0f, 0.1f);
        dyaw += stick_x * kStockStickLookRadPerS * s_dt;
        dpitch += (cfg.invert_stick_y ? stick_y : -stick_y) * kStockStickLookRadPerS * s_dt;
    }
    out_dyaw_rad = dyaw;
    out_dpitch_rad = dpitch;
}

/* Extract optimal horizontal chassis heading (DtCamera yaw) immune to slope-pitch/roll cross-talk.
 * Uses closest-SO(2) swing-twist projection (fwd.x - right.z, fwd.z + right.x) when upright. */
inline float extract_horizontal_heading_yaw(const Mat3& veh_basis, float fallback_yaw = 0.0f) {
    const Vec3 f = veh_basis.forward();
    const Vec3 r = veh_basis.right();
    const Vec3 u = veh_basis.up();
    if (u.y > 0.10f) {
        const float hx = f.x - r.z;
        const float hz = f.z + r.x;
        if (hx * hx + hz * hz > 0.04f) {
            return atan2f_fast(hx, -hz);
        }
    }
    if (f.x * f.x + f.z * f.z > 0.01f) {
        return atan2f_fast(f.x, -f.z);
    }
    return fallback_yaw;
}

/* Advance chase camera orbit state from look deltas + mouse wheel.
 * Matches vanilla Dirt Town update_camera: holds chosen chase yaw & elevation indefinitely
 * while stopped or driving (at any speed) until look input moves or explicit CameraRecenter
 * calls snap_chase_behind(). Opt-in drive recenter only runs when allow_auto_recenter == true. */
inline void step_chase_orbit_input(
    VehicleCameraRigState& st,
    float dyaw_rad, float dpitch_rad, float wheel_y,
    float veh_speed_mps, bool hold_free_orbit, float dt,
    bool look_active = false,
    bool allow_auto_recenter = false
) {
    const float safe_dt = (isfinite_f(dt) && dt > 0.0f) ? clampf(dt, 1e-5f, 0.1f) : 0.0f;
    const bool has_look = (absf(dyaw_rad) > 1e-5f || absf(dpitch_rad) > 1e-5f);
    if (has_look) {
        // Matches Dirt Town stock mouse_look_callback (chase mode):
        //   chase_yaw  += dyaw_rad   (mouse RIGHT -> turns RIGHT)
        //   chase_elev -= dpitch_rad (mouse UP -> drops elevation so view tilts UP)
        st.chase_yaw_offset = wrap_pi(st.chase_yaw_offset + dyaw_rad);
        st.chase_elev_rad = clampf(st.chase_elev_rad - dpitch_rad, kChaseMinElevRad, kChaseMaxElevRad);
        st.chase_recenter_cooldown_s = kChaseRecenterDelayS;
    } else if (hold_free_orbit || look_active) {
        st.chase_recenter_cooldown_s = maxf(st.chase_recenter_cooldown_s, kChaseRecenterDelayS);
    } else if (safe_dt > 0.0f) {
        if (st.chase_recenter_cooldown_s > 0.0f) {
            st.chase_recenter_cooldown_s = maxf(0.0f, st.chase_recenter_cooldown_s - safe_dt);
        } else if (allow_auto_recenter && veh_speed_mps > 1.2f) {
            // Optional opt-in drive recenter (disabled by default to match vanilla Dirt Town)
            st.chase_yaw_offset = exp_smooth(st.chase_yaw_offset, 0.0f, 1.15f, safe_dt);
        }
    }
    if (absf(wheel_y) > 0.01f) {
        st.chase_zoom = clampf(st.chase_zoom * (1.0f - wheel_y * 0.10f), 0.55f, 1.95f);
    }
}

/* Advance cab free-look state from look deltas (max_yaw_rad supports +/-145 deg trencher cab look). */
inline void step_cab_look_input(VehicleCameraRigState& st, float dyaw_rad, float dpitch_rad,
                                float max_yaw_rad = kCabMaxYawRad) {
    if (absf(dyaw_rad) > 1e-5f || absf(dpitch_rad) > 1e-5f) {
        // Matches Dirt Town stock mouse_look_callback (cab mode):
        //   cab_yaw   += dyaw_rad   (mouse RIGHT -> looks RIGHT)
        //   cab_pitch += dpitch_rad (mouse UP    -> looks UP)
        const float yaw_lim = clampf(max_yaw_rad, 0.25f, kPi);
        st.cab_look_yaw = clampf(st.cab_look_yaw + dyaw_rad, -yaw_lim, yaw_lim);
        st.cab_look_pitch = clampf(st.cab_look_pitch + dpitch_rad, kCabMinPitchRad, kCabMaxPitchRad);
    }
}

/* Compute exact Chase Orbit DtCamera pose with terrain clearance & auto re-aim pitch. */
inline CameraPoseOut solve_chase_camera_pose(
    const Vec3d& veh_pos, const Mat3& veh_basis,
    float base_dist_m, float aim_height_m, float fov_deg,
    const VehicleCameraRigState& st,
    float ground_y_at_cam, bool has_ground_y
) {
    CameraPoseOut out{};
    const float dist = maxf(1.5f, base_dist_m * st.chase_zoom);
    const float base_yaw = extract_horizontal_heading_yaw(veh_basis);
    const float cam_yaw = wrap_pi(base_yaw + st.chase_yaw_offset);
    const float ce = cosf_fast(st.chase_elev_rad);
    const float se = sinf_fast(st.chase_elev_rad);

    // Aim point at vehicle visual center height; orbit sphere matches stock chase camera:
    //   offset = ( -sin(yaw)*cos(elev), +sin(elev), +cos(yaw)*cos(elev) ) * dist
    const Vec3d aim{veh_pos.x, veh_pos.y + static_cast<double>(aim_height_m), veh_pos.z};
    const double ox = -static_cast<double>(sinf_fast(cam_yaw) * ce * dist);
    const double oy =  static_cast<double>(se * dist);
    const double oz =  static_cast<double>(cosf_fast(cam_yaw) * ce * dist);

    out.pos_x = aim.x + ox;
    out.pos_y = aim.y + oy;
    out.pos_z = aim.z + oz;

    if (has_ground_y && isfinite_f(ground_y_at_cam)) {
        const double min_y = static_cast<double>(ground_y_at_cam) + static_cast<double>(kChaseFloorClearanceM);
        if (out.pos_y < min_y) out.pos_y = min_y;
    }

    // Re-aim pitch directly from final camera position to aim point (matches Dirt Town chase_pitch).
    const float dx = static_cast<float>(aim.x - out.pos_x);
    const float dy = static_cast<float>(aim.y - out.pos_y);
    const float dz = static_cast<float>(aim.z - out.pos_z);
    const float horiz = sqrtf_fast(dx * dx + dz * dz);
    out.yaw = cam_yaw;
    out.pitch = clampf(atan2f_fast(dy, maxf(horiz, 0.05f)), -1.42f, 1.10f);
    out.roll = 0.0f;
    out.fov_deg = fov_deg;
    return out;
}

/* Velocity-compensated chase-camera pose solver (internal implementation).
 * Uses velocity feedforward (vel_smooth_s = 0.25 s) so steady-state tracking error is EXACTLY zero
 * across all speeds (0..35+ m/s) and frame rates (no dt >= 1/240 clamp!), while cleanly filtering
 * high-frequency suspension jolts and keeping player orbit input 100% instantaneous. */
inline CameraPoseOut solve_chase_camera_pose_smooth_impl(
    const Vec3d& veh_pos, const Mat3& veh_basis,
    float base_dist_m, float aim_height_m, float fov_deg,
    VehicleCameraRigState& st, float dt,
    float ground_y_at_cam, bool has_ground_y,
    const Vec3& veh_vel, bool use_veh_vel
) {
    const bool paused = !isfinite_f(dt) || dt <= 0.0f;
    const float sdt = paused ? 0.0f : clampf(dt, 1e-5f, 0.05f);
    const Vec3d raw_aim{veh_pos.x, veh_pos.y + static_cast<double>(aim_height_m), veh_pos.z};
    const float raw_base_yaw = extract_horizontal_heading_yaw(
        veh_basis, st.chase_smooth_init ? st.chase_base_yaw_cur : 0.0f);

    // Snap immediately on first frame or after teleport/recall (> 6 m jump)
    const bool teleported = !st.chase_smooth_init
        || (length_sq(raw_aim - st.chase_aim_cur) > 36.0f);
    if (teleported) {
        st.chase_aim_cur = raw_aim;
        st.chase_raw_aim_prev = raw_aim;
        st.chase_vel_est = use_veh_vel ? veh_vel : Vec3{};
        st.chase_base_yaw_cur = raw_base_yaw;
        st.chase_zoom_cur = st.chase_zoom;
        st.chase_smooth_init = true;
        st.chase_floor_init = false;
        st.chase_floor_lift_m = 0.0f;
    } else if (sdt > 0.0f) {
        // Estimate smoothed vehicle velocity (tau = 0.25 s -> rate = 4.0 / s)
        Vec3 inst_vel{};
        bool have_vel = false;
        if (use_veh_vel && isfinite_f(veh_vel.x) && isfinite_f(veh_vel.y) && isfinite_f(veh_vel.z)) {
            inst_vel = veh_vel;
            have_vel = true;
        } else {
            const Vec3 disp = raw_aim - st.chase_raw_aim_prev;
            const float max_step = maxf(2.0f, 90.0f * sdt);
            if (length_sq(disp) <= max_step * max_step) {
                const float inv_dt = 1.0f / sdt;
                inst_vel = {
                    clampf(disp.x * inv_dt, -80.0f, 80.0f),
                    clampf(disp.y * inv_dt, -30.0f, 30.0f),
                    clampf(disp.z * inv_dt, -80.0f, 80.0f),
                };
                have_vel = true;
            }
        }
        st.chase_raw_aim_prev = raw_aim;

        constexpr float kVelSmoothRate = 4.0f; // 1 / 0.25 s
        if (have_vel) {
            st.chase_vel_est.x = exp_smooth(st.chase_vel_est.x, inst_vel.x, kVelSmoothRate, sdt);
            st.chase_vel_est.y = exp_smooth(st.chase_vel_est.y, inst_vel.y, kVelSmoothRate, sdt);
            st.chase_vel_est.z = exp_smooth(st.chase_vel_est.z, inst_vel.z, kVelSmoothRate, sdt);
        }

        // Exact discrete velocity-feedforward exponential tracker:
        //   pred = cur + vel_est * dt; cur_next = exp_smooth(pred, raw_aim, rate, dt)
        // Guarantees ZERO steady-state tracking lag for any constant speed and any dt!
        constexpr float kAimRateXZ = 12.0f;
        constexpr float kAimRateY  =  9.0f;
        const double sdt_d = static_cast<double>(sdt);
        const double pred_x = st.chase_aim_cur.x + static_cast<double>(st.chase_vel_est.x) * sdt_d;
        const double pred_y = st.chase_aim_cur.y + static_cast<double>(st.chase_vel_est.y) * sdt_d;
        const double pred_z = st.chase_aim_cur.z + static_cast<double>(st.chase_vel_est.z) * sdt_d;
        st.chase_aim_cur.x = exp_smooth_d(pred_x, raw_aim.x, kAimRateXZ, sdt);
        st.chase_aim_cur.y = exp_smooth_d(pred_y, raw_aim.y, kAimRateY,  sdt);
        st.chase_aim_cur.z = exp_smooth_d(pred_z, raw_aim.z, kAimRateXZ, sdt);

        // Smooth horizontal chassis heading (10/s) while player chase_yaw_offset applies with zero lag!
        st.chase_base_yaw_cur = exp_smooth_angle(st.chase_base_yaw_cur, raw_base_yaw, 10.0f, sdt);
        // Zoom smoothing matches Dirt Town controls.toml zoom_smooth = 0.08 s (12.5/s)
        st.chase_zoom_cur = exp_smooth(st.chase_zoom_cur, st.chase_zoom, 12.5f, sdt);
    }

    CameraPoseOut out{};
    const float dist = maxf(1.5f, base_dist_m * st.chase_zoom_cur);
    const float cam_yaw = wrap_pi(st.chase_base_yaw_cur + st.chase_yaw_offset);
    const float ce = cosf_fast(st.chase_elev_rad);
    const float se = sinf_fast(st.chase_elev_rad);

    out.pos_x = st.chase_aim_cur.x - static_cast<double>(sinf_fast(cam_yaw) * ce * dist);
    const double raw_pos_y = st.chase_aim_cur.y + static_cast<double>(se * dist);
    out.pos_z = st.chase_aim_cur.z + static_cast<double>(cosf_fast(cam_yaw) * ce * dist);

    // Smooth C1 soft-knee terrain floor lift (clearance >= cam_gy + 0.65 m, zero C0 clamp kink)
    const bool valid_ground = has_ground_y && isfinite_f(ground_y_at_cam);
    float raw_lift = 0.0f;
    double min_y = raw_pos_y;
    if (valid_ground) {
        min_y = static_cast<double>(ground_y_at_cam) + static_cast<double>(kChaseFloorClearanceM);
        const float d = static_cast<float>(min_y - raw_pos_y);
        constexpr float e = kChaseFloorEaseM;
        if (d >= e) {
            raw_lift = d;
        } else if (d > -e) {
            const float u = (d + e) / (2.0f * e);
            raw_lift = e * u * u;
        }
    }
    if (!st.chase_floor_init) {
        if (valid_ground) {
            st.chase_floor_lift_m = raw_lift;
            st.chase_floor_init = true;
        }
    } else if (sdt > 0.0f) {
        const float delta = raw_lift - st.chase_floor_lift_m;
        const float blend = clampf(delta * 4.0f + 0.5f, 0.0f, 1.0f);
        const float lift_rate = lerpf(7.5f, 13.5f, blend);
        st.chase_floor_lift_m = exp_smooth(st.chase_floor_lift_m, raw_lift, lift_rate, sdt);
    }
    if (valid_ground) {
        const float hard_need = maxf(0.0f, static_cast<float>(min_y - raw_pos_y));
        if (st.chase_floor_lift_m < hard_need) {
            st.chase_floor_lift_m = hard_need;
        }
    }
    out.pos_y = raw_pos_y + static_cast<double>(maxf(0.0f, st.chase_floor_lift_m));

    const float dx = static_cast<float>(st.chase_aim_cur.x - out.pos_x);
    const float dy = static_cast<float>(st.chase_aim_cur.y - out.pos_y);
    const float dz = static_cast<float>(st.chase_aim_cur.z - out.pos_z);
    const float horiz = sqrtf_fast(dx * dx + dz * dz);
    out.yaw = cam_yaw;
    out.pitch = clampf(atan2f_fast(dy, maxf(horiz, 0.05f)), -1.42f, 1.10f);
    out.roll = 0.0f;
    out.fov_deg = fov_deg;
    return out;
}

/* Backwards-compatible 9-arg chase solver (estimates velocity cleanly from raw aim deltas). */
inline CameraPoseOut solve_chase_camera_pose_smooth(
    const Vec3d& veh_pos, const Mat3& veh_basis,
    float base_dist_m, float aim_height_m, float fov_deg,
    VehicleCameraRigState& st, float dt,
    float ground_y_at_cam, bool has_ground_y
) {
    return solve_chase_camera_pose_smooth_impl(
        veh_pos, veh_basis, base_dist_m, aim_height_m, fov_deg,
        st, dt, ground_y_at_cam, has_ground_y, Vec3{}, false);
}

/* Velocity-supplied 10-arg chase solver (feeds live vehicle world velocity directly into tracker). */
inline CameraPoseOut solve_chase_camera_pose_smooth(
    const Vec3d& veh_pos, const Mat3& veh_basis,
    float base_dist_m, float aim_height_m, float fov_deg,
    VehicleCameraRigState& st, float dt,
    float ground_y_at_cam, bool has_ground_y,
    const Vec3& veh_vel
) {
    return solve_chase_camera_pose_smooth_impl(
        veh_pos, veh_basis, base_dist_m, aim_height_m, fov_deg,
        st, dt, ground_y_at_cam, has_ground_y, veh_vel, true);
}

/* Compute horizon-stabilized Cab / Cutting-Edge / Rear camera pose anchored to a moving vehicle part.
 * When dt > 0, filters chassis pitch/roll (follow_share ~0.55, follow_smooth ~0.16 s) and vertical heave
 * (clamped within +/-6 cm inside the cab) while keeping player cab_look_yaw/cab_look_pitch 100% instantaneous! */
inline CameraPoseOut solve_mounted_camera_pose(
    const Vec3d& veh_pos, const Mat3& veh_basis, const Vec3& part_local_pos,
    bool is_cab, bool is_rear, float fov_deg,
    VehicleCameraRigState& st,
    float seat_heave_m = 0.0f,
    float dt = 0.0f,
    float default_pitch_rad = kAutoMountedPitch,
    float base_yaw_offset_rad = 0.0f,
    bool allow_look_offset = false
) {
    CameraPoseOut out{};
    const Vec3 cushioned_local{part_local_pos.x, part_local_pos.y + (is_cab ? seat_heave_m : 0.0f), part_local_pos.z};
    const Vec3 world_off = veh_basis.mul(cushioned_local);
    const double raw_pos_x = veh_pos.x + world_off.x;
    const double raw_pos_y = veh_pos.y + world_off.y;
    const double raw_pos_z = veh_pos.z + world_off.z;

    const Vec3 look_dir = is_rear ? (veh_basis.forward() * -1.0f) : veh_basis.forward();
    float raw_yaw = 0.0f, raw_veh_pitch = 0.0f;
    world_dir_to_dt_camera_angles(look_dir, raw_yaw, raw_veh_pitch);
    const float horiz_yaw = extract_horizontal_heading_yaw(veh_basis, raw_yaw);
    const float base_yaw = wrap_pi((is_rear ? wrap_pi(horiz_yaw + kPi) : horiz_yaw) + base_yaw_offset_rad);
    const float raw_veh_roll = atan2f_fast(veh_basis.right().y, maxf(0.15f, veh_basis.up().y));

    double eff_pos_y = raw_pos_y;
    float eff_veh_pitch = raw_veh_pitch;
    float eff_veh_roll = is_cab ? clampf(raw_veh_roll * 0.45f, -0.45f, 0.45f) : 0.0f;

    if (is_cab) {
        const float target_pitch = raw_veh_pitch * kCabFollowShare;
        const float target_roll  = clampf(raw_veh_roll * kCabFollowShare, -0.45f, 0.45f);
        if (isfinite_f(dt) && dt > 0.0f) {
            const float sdt = clampf(dt, 1e-5f, 0.05f);
            if (!st.cab_smooth_init || absd(raw_pos_y - st.cab_pos_y_cur) > 1.0) {
                st.cab_pitch_cur = target_pitch;
                st.cab_roll_cur  = target_roll;
                st.cab_pos_y_cur = raw_pos_y;
                st.cab_smooth_init = true;
            } else {
                constexpr float kFollowRate = 1.0f / kCabFollowSmoothS;
                st.cab_pitch_cur = exp_smooth(st.cab_pitch_cur, target_pitch, kFollowRate, sdt);
                st.cab_roll_cur  = exp_smooth(st.cab_roll_cur,  target_roll,  kFollowRate, sdt);
                st.cab_pos_y_cur = exp_smooth_d(st.cab_pos_y_cur, raw_pos_y, 12.0f, sdt);
                // Keep neck/seat vertical heave within +/-6 cm so eye point never clips cab floor/roof
                const double lo_y = raw_pos_y - 0.06;
                const double hi_y = raw_pos_y + 0.06;
                if (st.cab_pos_y_cur < lo_y) st.cab_pos_y_cur = lo_y;
                if (st.cab_pos_y_cur > hi_y) st.cab_pos_y_cur = hi_y;
            }
            eff_pos_y     = st.cab_pos_y_cur;
            eff_veh_pitch = st.cab_pitch_cur;
            eff_veh_roll  = st.cab_roll_cur;
        } else if (st.cab_smooth_init) {
            // Paused freeze: retain horizon-stabilized angles while staying inside cab bounds
            const double lo_y = raw_pos_y - 0.06;
            const double hi_y = raw_pos_y + 0.06;
            eff_pos_y     = (st.cab_pos_y_cur < lo_y) ? lo_y : ((st.cab_pos_y_cur > hi_y) ? hi_y : st.cab_pos_y_cur);
            eff_veh_pitch = st.cab_pitch_cur;
            eff_veh_roll  = st.cab_roll_cur;
        }
    }

    const bool free_look = is_cab || allow_look_offset;
    const bool has_default_pitch = isfinite_f(default_pitch_rad) && absf(default_pitch_rad) <= 4.0f;
    const float user_pitch = free_look
        ? (has_default_pitch ? (default_pitch_rad + (st.cab_look_pitch - kCabDefaultPitchRad)) : st.cab_look_pitch)
        : (has_default_pitch ? default_pitch_rad : (is_rear ? -0.18f : -0.22f));

    out.pos_x = raw_pos_x;
    out.pos_y = eff_pos_y;
    out.pos_z = raw_pos_z;
    out.yaw   = wrap_pi(base_yaw + (free_look ? st.cab_look_yaw : 0.0f));
    out.pitch = clampf(eff_veh_pitch + user_pitch, -1.25f, 1.25f);
    out.roll  = eff_veh_roll;
    out.fov_deg = fov_deg;
    return out;
}

/* Stateless const overload of solve_mounted_camera_pose for read-only rig queries. */
inline CameraPoseOut solve_mounted_camera_pose(
    const Vec3d& veh_pos, const Mat3& veh_basis, const Vec3& part_local_pos,
    bool is_cab, bool is_rear, float fov_deg,
    const VehicleCameraRigState& st,
    float seat_heave_m = 0.0f,
    float /*dt*/ = 0.0f,
    float default_pitch_rad = kAutoMountedPitch,
    float base_yaw_offset_rad = 0.0f,
    bool allow_look_offset = false
) {
    VehicleCameraRigState tmp = st;
    return solve_mounted_camera_pose(
        veh_pos, veh_basis, part_local_pos, is_cab, is_rear, fov_deg,
        tmp, seat_heave_m, 0.0f, default_pitch_rad, base_yaw_offset_rad, allow_look_offset);
}

} // namespace dt_vf
