#pragma once
// RIDGE 10 Hang Glider — Canonical Dirt Town Camera Solver (Chase & 1st-Person Pilot View).
//
// Binary-verified Dirt Town DtCamera convention:
//   - +yaw   turns RIGHT (clockwise viewed from above); yaw = 0 faces North (-Z)
//   - +pitch looks UP (radians)
//   - forward(yaw, pitch) = (+sin(yaw)*cos(pitch), +sin(pitch), -cos(yaw)*cos(pitch))
//   - Mouse +xrel turns RIGHT (+yaw); mouse -yrel (up) looks UP (+pitch) when invert_y == false

#include "r10_flight.h"
#include "r10_math.h"
#include "r10_pose.h"

namespace r10 {

struct DtCamera {
    double pos_x;
    double pos_y;
    double pos_z;
    double pad_18;
    float yaw;
    float pitch;
    float fov_y_deg;
    float roll;
};

struct GliderCameraState {
    bool initialized = false;
    bool first_person = false;

    // Chase orbit offsets relative to glider heading (yaw_off = 0 means directly behind tail looking forward)
    float orbit_yaw_off = 0.0f;
    float orbit_pitch = -0.18f; // Slight downward look over the 10.1 m sail into terrain ahead
    float orbit_dist = 6.8f;
    float mouse_idle_sec = 0.0f;

    // 1st-person free-look offsets relative to glider heading (slight -9 deg pitch frames control bar & horizon)
    float fp_yaw_off = 0.0f;
    float fp_pitch_off = -0.16f;

    // Smoothed camera pose
    Vec3d smooth_pos{0.0, 0.0, 0.0};
    float smooth_yaw = 0.0f;
    float smooth_pitch = -0.18f;
    float smooth_roll = 0.0f;
    float smooth_fov = 70.0f;

    void reset(bool default_fp, float initial_yaw) {
        initialized = false;
        first_person = default_fp;
        orbit_yaw_off = 0.0f;
        orbit_pitch = -0.18f;
        orbit_dist = 6.8f;
        mouse_idle_sec = 0.0f;
        fp_yaw_off = 0.0f;
        fp_pitch_off = -0.16f;
        smooth_yaw = wrap_pi(initial_yaw);
        smooth_pitch = default_fp ? -0.16f : -0.18f;
        smooth_roll = 0.0f;
        smooth_fov = default_fp ? 82.0f : 70.0f;
    }

    void toggle_view() {
        first_person = !first_person;
        fp_yaw_off = 0.0f;
        fp_pitch_off = -0.16f;
    }

    // Apply mouse / right-stick look input strictly matching Dirt Town's verified sign convention:
    //   +dx_rad turns RIGHT (+yaw)
    //   -dy_rad (mouse up) looks UP (+pitch) when invert_y == false
    void apply_look(float dx_rad, float dy_rad, float wheel_delta, bool invert_y) {
        const float dp = invert_y ? dy_rad : -dy_rad;
        if (absf(dx_rad) > 1e-5f || absf(dy_rad) > 1e-5f) {
            mouse_idle_sec = 0.0f;
        }
        if (first_person) {
            fp_yaw_off   = clampf(fp_yaw_off + dx_rad, -1.65f, 1.65f);
            fp_pitch_off = clampf(fp_pitch_off + dp, -0.78f, 0.58f);
        } else {
            orbit_yaw_off = wrap_pi(orbit_yaw_off + dx_rad);
            orbit_pitch   = clampf(orbit_pitch + dp, -1.20f, 0.65f);
            if (absf(wheel_delta) > 1e-4f) {
                orbit_dist = clampf(orbit_dist - wheel_delta * 0.65f, 3.6f, 12.5f);
            }
        }
    }

    // Canonical camera forward vector matching Dirt Town's DtCamera math.
    static Vec3 camera_forward(float yaw, float pitch) {
        const float cp = cosf_fast(pitch);
        return {sinf_fast(yaw) * cp, sinf_fast(pitch), -cosf_fast(yaw) * cp};
    }

    // Update DtCamera from live glider state and terrain clearance callback.
    using TerrainHeightFn = float (*)(double x, double z, float hint_y, void* user);

    void update(const GliderState& g, DtCamera& cam, float dt, TerrainHeightFn terrain_fn, void* terrain_user) {
        dt = clampf(dt, 0.0f, 0.05f);
        mouse_idle_sec += dt;

        const Mat3 basis = g.world_basis();
        const float spd_t = smoothstep(9.0f, 24.0f, g.airspeed_mps);

        if (first_person) {
            // Eye anchor right inside prone harness head looking ahead past the pilot's hands on the bar
            const HarnessPose hp = compute_harness_pose(g.weight_pitch, g.weight_roll, g.deploy_t);
            const Vec3d eye_w = g.pos + basis.mul(hp.pilot_eye_glider);
            const float target_yaw = wrap_pi(g.yaw + fp_yaw_off);
            const float target_pitch = clampf(g.pitch * 0.45f + fp_pitch_off, -1.10f, 0.70f);
            const float target_roll = g.bank * 0.55f;
            const float target_fov = lerpf(82.0f, 89.0f, spd_t);

            if (!initialized || dt <= 0.0f) {
                smooth_pos = eye_w;
                smooth_yaw = target_yaw;
                smooth_pitch = target_pitch;
                smooth_roll = target_roll;
                smooth_fov = target_fov;
                initialized = true;
            } else {
                smooth_pos = eye_w; // Rigidly attached to pilot head in 1st person (zero swim/clip)
                smooth_yaw = wrap_pi(smooth_yaw + wrap_pi(target_yaw - smooth_yaw) * damp_factor(18.0f, dt));
                smooth_pitch += (target_pitch - smooth_pitch) * damp_factor(18.0f, dt);
                smooth_roll  += (target_roll - smooth_roll) * damp_factor(12.0f, dt);
                smooth_fov   += (target_fov - smooth_fov) * damp_factor(5.0f, dt);
            }
        } else {
            // Gently re-center chase orbit behind flight path after 1.6s of hands-off mouse
            if (mouse_idle_sec > 1.6f && dt > 0.0f) {
                orbit_yaw_off = wrap_pi(orbit_yaw_off * (1.0f - damp_factor(2.2f, dt)));
                orbit_pitch += (-0.18f - orbit_pitch) * damp_factor(1.1f, dt);
            }

            const float desired_yaw = wrap_pi(g.yaw + orbit_yaw_off);
            const float desired_pitch = clampf(orbit_pitch + g.pitch * 0.25f, -1.20f, 0.65f);
            const float desired_roll = g.bank * 0.16f; // Subtle dynamic bank horizon feel
            const float desired_fov = lerpf(68.0f, 78.0f, spd_t);

            // Pivot gently between keel and pilot chest so both 10.1 m wing and pilot hands frame cleanly
            const Vec3d pivot_w = g.pos + Vec3{0.0f, -0.55f, 0.0f};
            const Vec3 look_fwd = camera_forward(desired_yaw, desired_pitch);
            Vec3d desired_pos{
                pivot_w.x - static_cast<double>(look_fwd.x * orbit_dist),
                pivot_w.y - static_cast<double>(look_fwd.y * orbit_dist) + 0.55,
                pivot_w.z - static_cast<double>(look_fwd.z * orbit_dist),
            };

            // Prevent camera from dipping below terrain
            if (terrain_fn) {
                const float ty = terrain_fn(desired_pos.x, desired_pos.z, static_cast<float>(desired_pos.y) + 4.0f, terrain_user);
                if (isfinite_f(ty) && desired_pos.y < static_cast<double>(ty) + 0.65) {
                    desired_pos.y = static_cast<double>(ty) + 0.65;
                }
            }

            if (!initialized || dt <= 0.0f) {
                smooth_pos = desired_pos;
                smooth_yaw = desired_yaw;
                smooth_pitch = desired_pitch;
                smooth_roll = desired_roll;
                smooth_fov = desired_fov;
                initialized = true;
            } else {
                const float p_k = damp_factor(14.0f, dt);
                smooth_pos.x += (desired_pos.x - smooth_pos.x) * p_k;
                smooth_pos.y += (desired_pos.y - smooth_pos.y) * p_k;
                smooth_pos.z += (desired_pos.z - smooth_pos.z) * p_k;
                smooth_yaw = wrap_pi(smooth_yaw + wrap_pi(desired_yaw - smooth_yaw) * damp_factor(14.0f, dt));
                smooth_pitch += (desired_pitch - smooth_pitch) * damp_factor(14.0f, dt);
                smooth_roll  += (desired_roll - smooth_roll) * damp_factor(8.0f, dt);
                smooth_fov   += (desired_fov - smooth_fov) * damp_factor(5.0f, dt);
            }
        }

        cam.pos_x = smooth_pos.x;
        cam.pos_y = smooth_pos.y;
        cam.pos_z = smooth_pos.z;
        cam.yaw = smooth_yaw;
        cam.pitch = smooth_pitch;
        cam.roll = smooth_roll;
        cam.fov_y_deg = smooth_fov;
    }
};

} // namespace r10
