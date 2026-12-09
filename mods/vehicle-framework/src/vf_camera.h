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

struct CameraLookSettings {
    float mouse_sensitivity = 1.0f;
    bool invert_mouse_y = false;
    bool invert_stick_y = false;
};

struct VehicleCameraRigState {
    float chase_yaw_offset = 0.0f;  // Offset around vehicle forward (+ = clockwise / turn RIGHT)
    float chase_elev_rad   = 0.30f; // Elevation angle above horizon (+ = camera higher, looking down)
    float chase_zoom       = 1.0f;  // Distance multiplier [0.55 .. 1.95]
    float cab_look_yaw     = 0.0f;  // + = look RIGHT
    float cab_look_pitch   = -0.10f;// + = look UP (stock cab.pitch_deg = -9 deg slight downward view)

    // Smooth chase-camera exponential follow state (matches Dirt Town controls.toml & QH-400 smooth chase!)
    bool  chase_smooth_init = false;
    Vec3d chase_aim_cur{};
    float chase_base_yaw_cur = 0.0f;
    float chase_zoom_cur = 1.0f;
    double chase_floor_y_cur = 0.0;
    bool  chase_floor_init = false;

    void reset_for_boarding() {
        chase_yaw_offset = 0.0f;
        chase_elev_rad = 0.30f;
        chase_zoom = 1.0f;
        cab_look_yaw = 0.0f;
        cab_look_pitch = -0.10f;
        chase_smooth_init = false;
        chase_aim_cur = {};
        chase_base_yaw_cur = 0.0f;
        chase_zoom_cur = 1.0f;
        chase_floor_y_cur = 0.0;
        chase_floor_init = false;
    }

    void reset_cab_look() {
        cab_look_yaw = 0.0f;
        cab_look_pitch = -0.10f;
    }

    void snap_chase_behind() {
        chase_yaw_offset = 0.0f;
        chase_elev_rad = 0.30f;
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

/* Advance chase camera orbit state from look deltas + mouse wheel + optional gentle drive recenter. */
inline void step_chase_orbit_input(
    VehicleCameraRigState& st,
    float dyaw_rad, float dpitch_rad, float wheel_y,
    float veh_speed_mps, bool hold_free_orbit, float dt
) {
    if (absf(dyaw_rad) > 1e-5f || absf(dpitch_rad) > 1e-5f) {
        // Matches Dirt Town stock mouse_look_callback (chase mode):
        //   chase_yaw  += dyaw_rad   (mouse RIGHT -> turns RIGHT)
        //   chase_elev -= dpitch_rad (mouse UP -> drops elevation so view tilts UP)
        st.chase_yaw_offset = wrap_pi(st.chase_yaw_offset + dyaw_rad);
        st.chase_elev_rad = clampf(st.chase_elev_rad - dpitch_rad, kChaseMinElevRad, kChaseMaxElevRad);
    } else if (!hold_free_orbit && veh_speed_mps > 1.2f) {
        // Gently recenter chase orbit behind vehicle while driving forward
        st.chase_yaw_offset = exp_smooth(st.chase_yaw_offset, 0.0f, 1.15f, dt);
    }
    if (absf(wheel_y) > 0.01f) {
        st.chase_zoom = clampf(st.chase_zoom * (1.0f - wheel_y * 0.10f), 0.55f, 1.95f);
    }
}

/* Advance cab free-look state from look deltas. */
inline void step_cab_look_input(VehicleCameraRigState& st, float dyaw_rad, float dpitch_rad) {
    if (absf(dyaw_rad) > 1e-5f || absf(dpitch_rad) > 1e-5f) {
        // Matches Dirt Town stock mouse_look_callback (cab mode):
        //   cab_yaw   += dyaw_rad   (mouse RIGHT -> looks RIGHT)
        //   cab_pitch += dpitch_rad (mouse UP    -> looks UP)
        st.cab_look_yaw = clampf(st.cab_look_yaw + dyaw_rad, -kCabMaxYawRad, kCabMaxYawRad);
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
    const float base_yaw = atan2f_fast(veh_basis.forward().x, -veh_basis.forward().z);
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
        const double min_y = static_cast<double>(ground_y_at_cam) + 0.45;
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

/* Smooth chase-camera pose solver matching Dirt Town controls.toml (aim_smooth, zoom_smooth, floor_ease)
 * and QH-400 smooth chase feel: damps chassis suspension/heading jitter while keeping mouse/stick orbit instant! */
inline CameraPoseOut solve_chase_camera_pose_smooth(
    const Vec3d& veh_pos, const Mat3& veh_basis,
    float base_dist_m, float aim_height_m, float fov_deg,
    VehicleCameraRigState& st, float dt,
    float ground_y_at_cam, bool has_ground_y
) {
    const float sdt = clampf(dt, 1.0f / 240.0f, 0.05f);
    const Vec3d raw_aim{veh_pos.x, veh_pos.y + static_cast<double>(aim_height_m), veh_pos.z};
    const float raw_base_yaw = atan2f_fast(veh_basis.forward().x, -veh_basis.forward().z);

    // Snap immediately on first frame or after teleport/recall (> 6 m jump)
    const bool teleported = !st.chase_smooth_init
        || (length_sq(raw_aim - st.chase_aim_cur) > 36.0f);
    if (teleported) {
        st.chase_aim_cur = raw_aim;
        st.chase_base_yaw_cur = raw_base_yaw;
        st.chase_zoom_cur = st.chase_zoom;
        st.chase_smooth_init = true;
        st.chase_floor_init = false;
    } else {
        // Horizontal aim tracks quickly (14/s); vertical aim softens suspension bumps (10/s)
        st.chase_aim_cur.x = exp_smooth_d(st.chase_aim_cur.x, raw_aim.x, 14.0f, sdt);
        st.chase_aim_cur.y = exp_smooth_d(st.chase_aim_cur.y, raw_aim.y, 10.0f, sdt);
        st.chase_aim_cur.z = exp_smooth_d(st.chase_aim_cur.z, raw_aim.z, 14.0f, sdt);
        // Vehicle heading follows smoothly (10/s) while user chase_yaw_offset applies with zero lag!
        st.chase_base_yaw_cur = exp_smooth_angle(st.chase_base_yaw_cur, raw_base_yaw, 10.0f, sdt);
        // Zoom smoothing matches Dirt Town controls.toml zoom_smooth = 0.08s (12.5/s)
        st.chase_zoom_cur = exp_smooth(st.chase_zoom_cur, st.chase_zoom, 12.5f, sdt);
    }

    CameraPoseOut out{};
    const float dist = maxf(1.5f, base_dist_m * st.chase_zoom_cur);
    const float cam_yaw = wrap_pi(st.chase_base_yaw_cur + st.chase_yaw_offset);
    const float ce = cosf_fast(st.chase_elev_rad);
    const float se = sinf_fast(st.chase_elev_rad);

    out.pos_x = st.chase_aim_cur.x - static_cast<double>(sinf_fast(cam_yaw) * ce * dist);
    out.pos_y = st.chase_aim_cur.y + static_cast<double>(se * dist);
    out.pos_z = st.chase_aim_cur.z + static_cast<double>(cosf_fast(cam_yaw) * ce * dist);

    // Smooth terrain floor clearance ease (matches controls.toml floor_ease = 0.30)
    if (has_ground_y && isfinite_f(ground_y_at_cam)) {
        const double target_min_y = static_cast<double>(ground_y_at_cam) + 0.45;
        if (!st.chase_floor_init) {
            st.chase_floor_y_cur = target_min_y;
            st.chase_floor_init = true;
        } else {
            // Rise swiftly to avoid terrain clip, ease down gently when leaving a hill
            const float rate = (target_min_y > st.chase_floor_y_cur) ? 18.0f : 6.0f;
            st.chase_floor_y_cur = exp_smooth_d(st.chase_floor_y_cur, target_min_y, rate, sdt);
        }
        if (out.pos_y < st.chase_floor_y_cur) out.pos_y = st.chase_floor_y_cur;
    }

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

/* Compute exact Cab / Cutting-Edge / Rear camera pose anchored to a moving vehicle part. */
inline CameraPoseOut solve_mounted_camera_pose(
    const Vec3d& veh_pos, const Mat3& veh_basis, const Vec3& part_local_pos,
    bool is_cab, bool is_rear, float fov_deg,
    const VehicleCameraRigState& st,
    float seat_heave_m = 0.0f
) {
    CameraPoseOut out{};
    const Vec3 cushioned_local{part_local_pos.x, part_local_pos.y + (is_cab ? seat_heave_m : 0.0f), part_local_pos.z};
    const Vec3 world_off = veh_basis.mul(cushioned_local);
    out.pos_x = veh_pos.x + world_off.x;
    out.pos_y = veh_pos.y + world_off.y;
    out.pos_z = veh_pos.z + world_off.z;

    const Vec3 look_dir = is_rear ? (veh_basis.forward() * -1.0f) : veh_basis.forward();
    float base_yaw = 0.0f, veh_pitch = 0.0f;
    world_dir_to_dt_camera_angles(look_dir, base_yaw, veh_pitch);
    const float veh_roll = atan2f_fast(veh_basis.right().y, maxf(0.15f, veh_basis.up().y));

    out.yaw = wrap_pi(base_yaw + (is_cab ? st.cab_look_yaw : 0.0f));
    out.pitch = clampf(veh_pitch + (is_cab ? st.cab_look_pitch : (is_rear ? -0.18f : -0.22f)), -1.25f, 1.25f);
    out.roll = is_cab ? clampf(veh_roll * 0.45f, -0.45f, 0.45f) : 0.0f;
    out.fov_deg = fov_deg;
    return out;
}

} // namespace dt_vf
