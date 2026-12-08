#pragma once
// Quartz QH-400 Utility Helicopter — 6-DOF Flight Physics & Dirt Town-Inspired Control Engine.
//
// Control philosophy inspired directly by Dirt Town's tactile heavy-equipment controls:
//   1) Dual-Hand (Default, Excavator / Mode-2):
//        Left Hand:  W/S = Collective Up/Down, A/D = Anti-Torque Yaw Slew
//        Right Hand: Up/Down/Left/Right = Cyclic Pitch & Roll (or hold LMB + Mouse!)
//        Mouse:      Free orbital camera (Dirt Town "classic") + Scroll Zoom
//   2) Farm-Sim Mouse-Cyclic (Dirt Town "farm sim" mouse-stick):
//        W/S = Collective, A/D = Yaw Slew, Mouse = Smooth Virtual Cyclic Stick (RMB = Orbit Cam)
//   3) Classic Heli (WASD Cyclic):
//        W/S/A/D = Cyclic Pitch & Roll, Shift/Ctrl (or Up/Down) = Collective, Q/E = Yaw Pedals
//
// Shared Dirt Town universal machine controls across all layouts:
//   F = Board/Exit | I = Turbine Ignition | C = Chase/Cab Cam | V = Snap Behind
//   Space (hold) / J (toggle) = Hold Grade Hover Lock | N = SAS Auto-Level / Float (Manual)
//   L = Searchlights & Warning Lights | O = Crew Doors | P = Wipers | B = Rotor Brake
//   Tab = Switch Control Layout | H = Controls Card | Backspace / F8 = Summon/Recover

#include "qh400_bindings.h"
#include "qh400_math.h"
#include "qh400_mesh_format.h"

namespace qh {

struct ControlSnapshot {
    // Raw keyboard state flags (used by standalone unit tests; runtime populates logical axes via HeliBindings)
    bool k_w{}, k_s{}, k_a{}, k_d{};
    bool k_up{}, k_down{}, k_left{}, k_right{};
    bool k_q{}, k_e{};
    bool k_shift{}, k_ctrl{};
    bool k_space{};
    bool mouse_lmb{}, mouse_rmb{};
    float mouse_dx{}, mouse_dy{}, mouse_wheel{};

    // Gamepad analog [-1..1]
    float pad_ls_x{}, pad_ls_y{};
    float pad_rs_x{}, pad_rs_y{};
    float pad_lt{}, pad_rt{};
    float pad_dpad_x{}, pad_dpad_y{};
    bool pad_lb{}, pad_rb{};

    // Logical rebound flight channels (when use_logical_axes == true)
    bool use_logical_axes = false;
    MouseCyclicMode mouse_cyclic = MouseCyclicMode::HoldLmb;
    bool invert_mouse_y = false;
    float act_collective = 0.0f; // [-1..1] +up/-down
    float act_yaw = 0.0f;        // [-1..1] +right/-left
    float act_pitch = 0.0f;      // [-1..1] +back(flare)/-fwd(nose down)
    float act_roll = 0.0f;       // [-1..1] +right/-left
    float pad_orbit_x = 0.0f;    // [-1..1] camera look X
    float pad_orbit_y = 0.0f;    // [-1..1] camera look Y
    bool act_hover_hold = false;

    // One-shot edge triggers consumed each frame
    bool trig_board{};
    bool trig_ignition{};
    bool trig_camera{};
    bool trig_snap_behind{};
    bool trig_hover_toggle{};
    bool trig_sas_toggle{};
    bool trig_lights{};
    bool trig_doors{};
    bool trig_wipers{};
    bool trig_rotor_brake{};
    bool trig_layout_cycle{};
    bool trig_help{};
    bool trig_recover{};
};

struct GroundSample {
    float ground_y;
    float water_y; // < -1e20f if dry
};

using GroundQueryFn = GroundSample (*)(double x, double z, float ref_y, void* user);

struct HeliState {
    // Authoritative world pose (right-handed Y-up, -Z nose forward — identical to Dirt Town & Godot!)
    Vec3d pos{0.0, 0.0, 0.0};
    Mat3 basis = Mat3::identity();
    Vec3 vel{0.0f, 0.0f, 0.0f};       // World linear velocity (m/s)
    Vec3 ang_vel{0.0f, 0.0f, 0.0f};   // World angular velocity (rad/s)

    // Spawn & status
    bool spawned = false;
    bool occupied = false;
    bool grounded = true;
    bool was_grounded = true;
    bool crashed = false;
    const char* crash_reason = "";

    // Flight modes & toggles (Dirt Town-aligned)
    ControlLayout layout = ControlLayout::DualHand;
    bool sas_enabled = true;          // N toggles SAS <-> Float (Raw Manual)
    bool hover_lock_toggle = false;   // J toggles persistent Hold Grade / Hover Lock
    bool hover_trim_active = false;   // Space held OR J active in air
    bool cab_camera = false;          // C toggles Chase <-> Cab cockpit
    bool help_open = false;           // H toggles compact controls card (hidden by default like vanilla cars!)
    bool landing_lights = false;      // L toggles twin chin searchlights
    bool doors_open = false;          // O toggles crew doors
    bool wipers_on = false;           // P toggles curved-glass wipers
    bool rotor_brake = false;         // B toggles rotor brake on pad

    // Powertrain & rotor dynamics
    bool turbine_running = false;
    bool prev_turbine_running = false;
    float turbine_n2 = 0.0f;          // 0..1.05 gas-generator core
    float rotor_nr = 0.0f;            // 0..1.12 normalized main rotor RPM (1.0 = 390 RPM)
    float rotor_rpm = 0.0f;
    float tail_rpm = 0.0f;
    float torque_pct = 0.0f;
    float fuel_pct = 86.0f;
    float itt_c = 210.0f;
    bool low_rpm_warning = false;

    // Pilot controls & aerodynamic telemetry
    float collective = 0.0f;          // Retained collective pitch [0..1]
    float cyclic_pitch = 0.0f;        // +1 pull back (nose up), -1 push fwd (nose down)
    float cyclic_roll = 0.0f;         // +1 bank right, -1 bank left
    float pedal_cmd = 0.0f;           // +1 yaw right, -1 yaw left
    float virtual_stick_x = 0.0f;     // Smooth Farm-Sim / LMB mouse cyclic [-1..1]
    float virtual_stick_y = 0.0f;
    float disc_pitch = 0.0f;          // Lagged rotor tip-path-plane tilt (rad)
    float disc_roll = 0.0f;

    float airspeed = 0.0f;
    float horizontal_speed = 0.0f;
    float climb_rate = 0.0f;
    float altitude_agl = 0.0f;
    float pitch_rad = 0.0f;
    float bank_rad = 0.0f;
    float heading_rad = 0.0f;
    float vrs_amount = 0.0f;
    float blade_slap = 0.0f;
    float hover_hold_y = 0.0f;        // Locked target altitude when Hold Grade is active

    // Animation clocks & smoothed mechanical states
    float sim_clock = 0.0f;
    float main_rotor_phase = 0.0f;
    float tail_rotor_phase = 0.0f;
    float door_frac = 0.0f;
    float door_handle_frac = 0.0f;
    float wiper_phase = 0.0f;
    float wiper_sweep = 0.0f;
    float dome_level = 0.0f;
    float last_touchdown_speed = 0.0f; // > 0 on touchdown frame for audio one-shot
    bool trig_sound_start = false;
    bool trig_sound_stop = false;
    uint32_t idle_ground_tick = 0u;

    // Chase / Cab camera state (Dirt Town controls.toml feel!)
    float chase_yaw_offset = 0.0f;
    float chase_pitch_rad = 0.30f;    // ~17 deg chase elevation
    float chase_distance = 13.4f;     // Matches Dirt Town chase.drive.distance = 13.4!
    float cab_look_yaw = 0.0f;
    float cab_look_pitch = -0.10f;
    Vec3d cam_pos{0.0, 2.0, 12.0};
    bool cam_initialized = false;

    // External sling-load force/torque (world N / N*m around CG) populated each tick before step()
    Vec3 ext_force{0.0f, 0.0f, 0.0f};
    Vec3 ext_torque_world{0.0f, 0.0f, 0.0f};
    Vec3 sling_pull_local{0.0f, 0.0f, 0.0f};
    float sling_tension_n = 0.0f;

    void place_on_pad(double x, double z, float yaw_rad, GroundQueryFn ground_fn, void* user) {
        GroundSample g = ground_fn ? ground_fn(x, z, 1e9f, user) : GroundSample{0.0f, -1e30f};
        float gy = g.ground_y;
        if (g.water_y > gy && g.water_y > -1e20f) gy = g.water_y + 0.25f;
        pos = {x, static_cast<double>(gy) + 0.02, z};
        basis = Mat3::rot_y(yaw_rad);
        vel = {0.0f, 0.0f, 0.0f};
        ang_vel = {0.0f, 0.0f, 0.0f};
        crashed = false;
        crash_reason = "";
        grounded = true;
        was_grounded = true;
        collective = 0.0f;
        hover_lock_toggle = false;
        hover_trim_active = false;
        cyclic_pitch = cyclic_roll = pedal_cmd = 0.0f;
        virtual_stick_x = virtual_stick_y = 0.0f;
        disc_pitch = disc_roll = 0.0f;
        rotor_brake = false;
        vrs_amount = blade_slap = 0.0f;
        airspeed = horizontal_speed = climb_rate = altitude_agl = 0.0f;
        spawned = true;
        cam_initialized = false;
        extract_angles();
    }

    void extract_angles() {
        Vec3 fwd = -basis.c2;
        Vec3 right = basis.c0;
        pitch_rad = asinf_fast(clampf(fwd.y, -0.9995f, 0.9995f));
        heading_rad = atan2f_fast(-fwd.x, -fwd.z);
        Vec3 h_r = cross(fwd, Vec3{0.0f, 1.0f, 0.0f});
        float hl = length(h_r);
        Vec3 right0 = (hl > 1e-3f) ? (h_r * (1.0f / hl)) : normalize(Vec3{right.x, 0.0f, right.z});
        if (length(right0) < 1e-4f) right0 = {1.0f, 0.0f, 0.0f};
        Vec3 up0 = normalize(cross(right0, fwd));
        bank_rad = atan2f_fast(-dot(right, up0), dot(right, right0));
    }

    Vec3d local_to_world(const Vec3& local_pt) const {
        Vec3 w = basis.mul(local_pt);
        return {pos.x + w.x, pos.y + w.y, pos.z + w.z};
    }

    float ige_fraction() const {
        constexpr float kIgeHeight = 9.5f;
        if (altitude_agl < 0.0f || altitude_agl >= kIgeHeight) return 0.0f;
        float u = 1.0f - (altitude_agl / kIgeHeight);
        return u * u;
    }

    bool nav_lights_on() const {
        return !crashed && (occupied || turbine_running || landing_lights || rotor_nr > 0.05f);
    }

    float beacon_pulse() const {
        if (crashed || (!turbine_running && rotor_nr <= 0.04f && !landing_lights)) return 0.0f;
        float s = 0.5f + 0.5f * sinf_fast(sim_clock * 5.4f);
        float p = s * s * s;
        return 0.18f + 0.82f * p;
    }

    float strobe_flash() const {
        if (crashed || (!turbine_running && rotor_nr <= 0.12f && !landing_lights)) return 0.0f;
        float t = fposmod(sim_clock, 1.35f);
        if ((t >= 0.00f && t < 0.065f) || (t >= 0.155f && t < 0.220f)) return 1.0f;
        return 0.0f;
    }

    void step(float dt, const ControlSnapshot& in, GroundQueryFn ground_fn, void* user) {
        dt = clampf(dt, 0.001f, 0.05f);
        sim_clock += dt;
        last_touchdown_speed = 0.0f;
        trig_sound_start = false;
        trig_sound_stop = false;

        // Edge-triggered cockpit controls (only while occupied)
        if (occupied) {
            if (in.trig_layout_cycle) {
                layout = static_cast<ControlLayout>((static_cast<uint32_t>(layout) + 1u) % static_cast<uint32_t>(ControlLayout::Count));
                virtual_stick_x = virtual_stick_y = 0.0f;
            }
            if (in.trig_help) help_open = !help_open;
            if (in.trig_camera) {
                cab_camera = !cab_camera;
                cab_look_yaw = 0.0f;
                cab_look_pitch = -0.10f;
            }
            if (in.trig_snap_behind) {
                chase_yaw_offset = 0.0f;
                chase_pitch_rad = 0.28f;
                cab_look_yaw = 0.0f;
                cab_look_pitch = -0.10f;
            }
            if (in.trig_lights) landing_lights = !landing_lights;
            if (in.trig_doors) {
                doors_open = !doors_open;
                door_handle_frac = 1.0f;
            }
            if (in.trig_wipers) wipers_on = !wipers_on;
            if (in.trig_sas_toggle && !crashed) sas_enabled = !sas_enabled;
            if (in.trig_hover_toggle && !crashed && !grounded) {
                hover_lock_toggle = !hover_lock_toggle;
                if (hover_lock_toggle) hover_hold_y = static_cast<float>(pos.y);
            }
            if (in.trig_ignition && !crashed) {
                turbine_running = !turbine_running;
                if (turbine_running) rotor_brake = false;
            }
            if (in.trig_rotor_brake && !crashed) {
                if (!turbine_running && grounded && rotor_nr <= 0.55f)
                    rotor_brake = !rotor_brake;
                else
                    rotor_brake = false;
            }
            // Allow Backspace recovery anytime while seated (matches Dirt Town's vehicle respawn key,
            // even when wedged/stuck upright or mildly tilted).
            if (in.trig_recover) {
                const float saved_heading = heading_rad;
                const bool was_occupied = occupied;
                turbine_running = false;
                prev_turbine_running = false;
                turbine_n2 = 0.0f;
                rotor_nr = 0.0f;
                rotor_rpm = 0.0f;
                tail_rpm = 0.0f;
                torque_pct = 0.0f;
                low_rpm_warning = false;
                place_on_pad(pos.x, pos.z, saved_heading, ground_fn, user);
                occupied = was_occupied;
                idle_ground_tick = 0u;
                return;
            }
        }

        // Parse pilot control axes according to the active Dirt Town control layout!
        float cmd_pitch = 0.0f;
        float cmd_roll = 0.0f;
        float cmd_pedal = 0.0f;
        float cmd_coll_rate = 0.0f;
        bool orbit_mouse = false;
        bool mouse_cyclic_active = false;

        if (occupied && !crashed) {
            if (in.use_logical_axes) {
                cmd_coll_rate = clampf(in.act_collective, -1.0f, 1.0f);
                cmd_pedal = clampf(in.act_yaw, -1.0f, 1.0f);
                cmd_pitch = clampf(in.act_pitch, -1.0f, 1.0f);
                cmd_roll = clampf(in.act_roll, -1.0f, 1.0f);

                float mdx = in.mouse_dx;
                float mdy = in.invert_mouse_y ? -in.mouse_dy : in.mouse_dy;
                if (in.mouse_cyclic == MouseCyclicMode::HoldLmb) {
                    if (in.mouse_lmb) {
                        mouse_cyclic_active = true;
                        virtual_stick_x = clampf(virtual_stick_x + mdx * 0.0042f, -1.0f, 1.0f);
                        virtual_stick_y = clampf(virtual_stick_y + mdy * 0.0042f, -1.0f, 1.0f);
                        cmd_roll = clampf(cmd_roll + virtual_stick_x, -1.0f, 1.0f);
                        cmd_pitch = clampf(cmd_pitch + virtual_stick_y, -1.0f, 1.0f);
                    } else {
                        virtual_stick_x = exp_smooth(virtual_stick_x, 0.0f, 12.0f, dt);
                        virtual_stick_y = exp_smooth(virtual_stick_y, 0.0f, 12.0f, dt);
                        orbit_mouse = true;
                    }
                } else if (in.mouse_cyclic == MouseCyclicMode::Always) {
                    if (in.mouse_rmb) {
                        orbit_mouse = true;
                        virtual_stick_x = exp_smooth(virtual_stick_x, 0.0f, 3.0f, dt);
                        virtual_stick_y = exp_smooth(virtual_stick_y, 0.0f, 3.0f, dt);
                    } else {
                        mouse_cyclic_active = true;
                        virtual_stick_x = clampf(virtual_stick_x + mdx * 0.0036f, -1.0f, 1.0f);
                        virtual_stick_y = clampf(virtual_stick_y + mdy * 0.0036f, -1.0f, 1.0f);
                        if (sas_enabled && absf(in.mouse_dx) < 0.01f && absf(in.mouse_dy) < 0.01f) {
                            virtual_stick_x = exp_smooth(virtual_stick_x, 0.0f, 0.85f, dt);
                            virtual_stick_y = exp_smooth(virtual_stick_y, 0.0f, 0.85f, dt);
                        }
                    }
                    cmd_roll = clampf(cmd_roll + virtual_stick_x, -1.0f, 1.0f);
                    cmd_pitch = clampf(cmd_pitch + virtual_stick_y, -1.0f, 1.0f);
                } else {
                    virtual_stick_x = exp_smooth(virtual_stick_x, 0.0f, 12.0f, dt);
                    virtual_stick_y = exp_smooth(virtual_stick_y, 0.0f, 12.0f, dt);
                    orbit_mouse = true;
                }
            } else {
                if (layout == ControlLayout::DualHand) {
                    cmd_coll_rate = (in.k_w ? 1.0f : 0.0f) - (in.k_s ? 1.0f : 0.0f);
                    cmd_pedal = (in.k_d ? 1.0f : 0.0f) - (in.k_a ? 1.0f : 0.0f);
                    cmd_pitch = (in.k_down ? 1.0f : 0.0f) - (in.k_up ? 1.0f : 0.0f);
                    cmd_roll = (in.k_right ? 1.0f : 0.0f) - (in.k_left ? 1.0f : 0.0f);
                    if (in.k_shift) cmd_coll_rate = 1.0f;
                    if (in.k_ctrl) cmd_coll_rate = -1.0f;
                    if (in.mouse_lmb) {
                        mouse_cyclic_active = true;
                        virtual_stick_x = clampf(virtual_stick_x + in.mouse_dx * 0.0042f, -1.0f, 1.0f);
                        virtual_stick_y = clampf(virtual_stick_y + in.mouse_dy * 0.0042f, -1.0f, 1.0f);
                        cmd_roll = clampf(cmd_roll + virtual_stick_x, -1.0f, 1.0f);
                        cmd_pitch = clampf(cmd_pitch + virtual_stick_y, -1.0f, 1.0f);
                    } else {
                        virtual_stick_x = exp_smooth(virtual_stick_x, 0.0f, 12.0f, dt);
                        virtual_stick_y = exp_smooth(virtual_stick_y, 0.0f, 12.0f, dt);
                        orbit_mouse = true;
                    }
                } else if (layout == ControlLayout::FarmSimMouse) {
                    cmd_coll_rate = (in.k_w ? 1.0f : 0.0f) - (in.k_s ? 1.0f : 0.0f);
                    cmd_pedal = (in.k_d ? 1.0f : 0.0f) - (in.k_a ? 1.0f : 0.0f);
                    if (in.mouse_rmb) {
                        orbit_mouse = true;
                        virtual_stick_x = exp_smooth(virtual_stick_x, 0.0f, 3.0f, dt);
                        virtual_stick_y = exp_smooth(virtual_stick_y, 0.0f, 3.0f, dt);
                    } else {
                        mouse_cyclic_active = true;
                        virtual_stick_x = clampf(virtual_stick_x + in.mouse_dx * 0.0036f, -1.0f, 1.0f);
                        virtual_stick_y = clampf(virtual_stick_y + in.mouse_dy * 0.0036f, -1.0f, 1.0f);
                        if (sas_enabled && absf(in.mouse_dx) < 0.01f && absf(in.mouse_dy) < 0.01f) {
                            virtual_stick_x = exp_smooth(virtual_stick_x, 0.0f, 0.85f, dt);
                            virtual_stick_y = exp_smooth(virtual_stick_y, 0.0f, 0.85f, dt);
                        }
                    }
                    cmd_roll = clampf(virtual_stick_x + ((in.k_right ? 1.0f : 0.0f) - (in.k_left ? 1.0f : 0.0f)), -1.0f, 1.0f);
                    cmd_pitch = clampf(virtual_stick_y + ((in.k_down ? 1.0f : 0.0f) - (in.k_up ? 1.0f : 0.0f)), -1.0f, 1.0f);
                } else {
                    cmd_pitch = (in.k_s ? 1.0f : 0.0f) - (in.k_w ? 1.0f : 0.0f);
                    cmd_roll = (in.k_d ? 1.0f : 0.0f) - (in.k_a ? 1.0f : 0.0f);
                    cmd_pedal = (in.k_e ? 1.0f : 0.0f) - (in.k_q ? 1.0f : 0.0f);
                    cmd_coll_rate = ((in.k_shift || in.k_up) ? 1.0f : 0.0f) - ((in.k_ctrl || in.k_down) ? 1.0f : 0.0f);
                    orbit_mouse = true;
                }

                // Blend native SDL3 Gamepad (Dirt Town Mode-2 / Classic Triggers) seamlessly!
                float pad_coll = clampf(-in.pad_ls_y + (in.pad_rt - in.pad_lt), -1.0f, 1.0f);
                if (absf(pad_coll) > 0.08f) cmd_coll_rate = pad_coll;
                float pad_yaw = clampf(in.pad_ls_x + ((in.pad_rb ? 1.0f : 0.0f) - (in.pad_lb ? 1.0f : 0.0f)), -1.0f, 1.0f);
                if (absf(pad_yaw) > 0.08f) cmd_pedal = pad_yaw;
                if (!in.pad_lb && (absf(in.pad_rs_x) > 0.08f || absf(in.pad_rs_y) > 0.08f)) {
                    cmd_roll = clampf(cmd_roll + in.pad_rs_x, -1.0f, 1.0f);
                    cmd_pitch = clampf(cmd_pitch + in.pad_rs_y, -1.0f, 1.0f);
                }
            }

            // Friendly auto-ignition if player holds Collective Up while cold on pad!
            if (!turbine_running && grounded && cmd_coll_rate > 0.25f) {
                turbine_running = true;
                rotor_brake = false;
            }

            // Camera orbit & zoom (Dirt Town feel: smooth 0.14 deg/px mouse + D-pad orbit!)
            if (orbit_mouse) {
                float mdy_cam = in.invert_mouse_y ? -in.mouse_dy : in.mouse_dy;
                if (cab_camera) {
                    cab_look_yaw = clampf(cab_look_yaw - in.mouse_dx * 0.0024f, -1.35f, 1.35f);
                    cab_look_pitch = clampf(cab_look_pitch - mdy_cam * 0.0024f, -0.85f, 0.75f);
                } else {
                    chase_yaw_offset = wrap_pi(chase_yaw_offset + in.mouse_dx * 0.0026f);
                    chase_pitch_rad = clampf(chase_pitch_rad + mdy_cam * 0.0024f, -0.18f, 1.28f);
                }
            }
            float orbit_x = in.use_logical_axes ? in.pad_orbit_x : in.pad_dpad_x;
            float orbit_y = in.use_logical_axes ? in.pad_orbit_y : in.pad_dpad_y;
            if (absf(orbit_x) > 0.1f || absf(orbit_y) > 0.1f) {
                if (cab_camera) {
                    cab_look_yaw = clampf(cab_look_yaw - orbit_x * dt * 1.9f, -1.35f, 1.35f);
                    cab_look_pitch = clampf(cab_look_pitch + orbit_y * dt * 1.4f, -0.85f, 0.75f);
                } else {
                    chase_yaw_offset = wrap_pi(chase_yaw_offset + orbit_x * dt * 1.9f);
                    chase_pitch_rad = clampf(chase_pitch_rad + orbit_y * dt * 1.4f, -0.18f, 1.28f);
                }
            }
            if (absf(in.mouse_wheel) > 0.01f && !cab_camera) {
                chase_distance = clampf(chase_distance * (1.0f - in.mouse_wheel * 0.10f), 6.5f, 34.0f);
            }

            // Hover Hold / Hold Grade (Space held OR J toggled while airborne!)
            bool prev_hover = hover_trim_active;
            bool hover_held = in.use_logical_axes ? in.act_hover_hold : in.k_space;
            hover_trim_active = (hover_held || hover_lock_toggle) && !grounded && rotor_nr > 0.72f;
            if (hover_trim_active && !prev_hover) {
                hover_hold_y = static_cast<float>(pos.y);
            }
            if (grounded) hover_lock_toggle = false;

            if (absf(cmd_coll_rate) > 0.05f) {
                collective = clampf(collective + cmd_coll_rate * dt * 0.48f, 0.0f, 1.0f);
                if (hover_trim_active) hover_hold_y = static_cast<float>(pos.y);
            } else if (hover_trim_active) {
                float alt_err = clampf(hover_hold_y - static_cast<float>(pos.y), -8.0f, 8.0f);
                float target_vs = clampf(alt_err * 1.25f, -5.0f, 5.0f);
                float h_spd_now = sqrtf_fast(vel.x * vel.x + vel.z * vel.z);
                float lift_mult = (1.0f + 0.21f * ige_fraction()) * (1.0f + 0.16f * smoothstep(4.5f, 16.0f, h_spd_now));
                float nr2_now = maxf(0.5f, rotor_nr * rotor_nr);
                float hover_ff = clampf((1.0f / (lift_mult * nr2_now) - 0.05f) / 1.53f, 0.35f, 0.80f);
                float target_col = clampf(hover_ff + (target_vs - climb_rate) * 0.095f, 0.22f, 0.92f);
                collective = exp_smooth(collective, target_col, 6.2f, dt);
            } else if (grounded && !turbine_running) {
                collective = move_toward(collective, 0.0f, dt * 0.35f);
            }
        } else {
            hover_trim_active = false;
            hover_lock_toggle = false;
            if (!occupied && grounded && !turbine_running) {
                collective = move_toward(collective, 0.0f, dt * 0.4f);
            }
        }

        // Smooth pilot control response
        float stick_rate = mouse_cyclic_active ? 14.0f : 4.6f;
        cyclic_pitch = move_toward(cyclic_pitch, cmd_pitch, dt * stick_rate);
        cyclic_roll = move_toward(cyclic_roll, cmd_roll, dt * stick_rate);
        pedal_cmd = move_toward(pedal_cmd, cmd_pedal, dt * 4.2f);

        // One-shot turbine audio triggers
        if (turbine_running && !prev_turbine_running) trig_sound_start = true;
        if (!turbine_running && prev_turbine_running) trig_sound_stop = true;
        prev_turbine_running = turbine_running;

        // Fast idle early-out when parked, cold, unoccupied, and stationary on ground:
        // avoids 12 terrain/water queries & full 6-DOF integration every frame while still
        // waking up immediately if terrain beneath the pad is excavated.
        const float lin_sq = vel.x * vel.x + vel.y * vel.y + vel.z * vel.z;
        const float ang_sq = ang_vel.x * ang_vel.x + ang_vel.y * ang_vel.y + ang_vel.z * ang_vel.z;
        const bool parked_cold = !occupied && grounded && !crashed && !turbine_running
            && !trig_sound_start && !trig_sound_stop
            && rotor_nr < 0.001f && turbine_n2 < 0.001f
            && collective < 0.001f && lin_sq < 1e-4f && ang_sq < 1e-4f;
        bool skip_physics = false;
        if (parked_cold) {
            skip_physics = true;
            if (ground_fn && ((idle_ground_tick++ & 15u) == 0u)) {
                GroundSample cg = ground_fn(pos.x, pos.z, static_cast<float>(pos.y) + 3.0f, user);
                float surf_y = cg.ground_y;
                if (cg.water_y > surf_y && cg.water_y > -1e20f) surf_y = cg.water_y;
                if (absf(static_cast<float>(pos.y) - surf_y) > 0.15f) {
                    skip_physics = false;
                }
            }
        } else {
            idle_ground_tick = 0u;
        }

        if (skip_physics) {
            rotor_nr = 0.0f;
            turbine_n2 = 0.0f;
            torque_pct = exp_smooth(torque_pct, 0.0f, 6.5f, dt);
            itt_c = exp_smooth(itt_c, 210.0f, 1.8f, dt);
            low_rpm_warning = false;
            airspeed = 0.0f;
            horizontal_speed = 0.0f;
            climb_rate = 0.0f;
        } else {
            // 1) Powertrain: slow realistic twin-turbine N2 spool & high-inertia 4-blade main rotor NR (~10.5 s!)
            step_powertrain(dt);

            // 2) 6-DOF aerodynamic forces + live 4-skid Dirt Town terrain contact physics!
            step_physics(dt, ground_fn, user);
        }

        // 3) Advance rotors, doors, wipers & cabin dome glow
        rotor_rpm = rotor_nr * 390.0f;
        tail_rpm = rotor_rpm * 5.38f;
        main_rotor_phase = fposmod(main_rotor_phase + rotor_rpm * (kTau / 60.0f) * dt, kTau);
        tail_rotor_phase = fposmod(tail_rotor_phase + tail_rpm * (kTau / 60.0f) * dt, kTau);

        door_frac = move_toward(door_frac, doors_open ? 1.0f : 0.0f, dt * 1.15f);
        door_handle_frac = move_toward(door_handle_frac, 0.0f, dt * 3.8f);
        if (wipers_on) {
            wiper_phase = fposmod(wiper_phase + dt * 0.78f, 1.0f);
            wiper_sweep = 0.5f * (1.0f - cosf_fast(wiper_phase * kTau));
        } else if (wiper_sweep > 0.002f) {
            wiper_sweep = move_toward(wiper_sweep, 0.0f, dt * 1.4f);
            wiper_phase = 0.0f;
        }
        float dome_target = doors_open ? 1.0f : ((occupied && grounded && !turbine_running) ? 0.55f : 0.14f);
        dome_level = move_toward(dome_level, dome_target, dt * 2.2f);
    }

    // Compute smooth Chase or Pilot Cab camera pose matching Dirt Town's Camera struct!
    void compute_camera(float dt, GroundQueryFn ground_fn, void* user,
                        double out_pos[3], float& out_yaw, float& out_pitch, float& out_roll, float& out_fov) {
        if (cab_camera) {
            // Pilot eye cleanly seated inside the CRS Quartz QH-400 cockpit (-0.44, 1.84, -0.64),
            // looking at the 6-pack & center stack cleanly clear of seat backrest (-0.29) and top visor!
            Vec3d eye = local_to_world({-0.44f, 1.84f, -0.64f});
            Mat3 look_local = Mat3::rot_y(cab_look_yaw).mul(Mat3::rot_x(cab_look_pitch));
            Mat3 look_world = basis.mul(look_local);
            Vec3 fwd = -look_world.c2;
            out_pos[0] = eye.x;
            out_pos[1] = eye.y;
            out_pos[2] = eye.z;
            // Full 360-deg airframe-locked YXZ Euler extraction matching Dirt Town's DtCamera
            // (cam_right = right0 * cos(roll) + up0 * sin(roll)) so cockpit rotates 1:1 on barrel rolls.
            float horiz = sqrtf_fast(fwd.x * fwd.x + fwd.z * fwd.z);
            Vec3 right0;
            if (horiz > 1e-3f) {
                out_yaw = atan2f_fast(fwd.x, -fwd.z);
                right0 = {cosf_fast(out_yaw), 0.0f, sinf_fast(out_yaw)};
            } else {
                Vec3 h_right{look_world.c0.x, 0.0f, look_world.c0.z};
                float hl = length(h_right);
                right0 = (hl > 1e-4f) ? (h_right * (1.0f / hl)) : Vec3{1.0f, 0.0f, 0.0f};
                out_yaw = atan2f_fast(right0.z, right0.x);
            }
            out_pitch = asinf_fast(clampf(fwd.y, -0.9995f, 0.9995f));
            Vec3 up0 = normalize(cross(right0, fwd));
            out_roll = atan2f_fast(dot(look_world.c0, up0), dot(look_world.c0, right0));
            out_fov = 78.0f; // Panoramic cab FOV matching Dirt Town cab.fov_deg = 80
            cam_pos = eye;
            cam_initialized = true;
            return;
        }

        // Smooth Dirt Town orbital Chase camera!
        // Auto-follow helicopter heading gently in forward cruise unless user is actively orbiting.
        float speed_follow = smoothstep(5.0f, 18.0f, horizontal_speed);
        chase_yaw_offset = exp_smooth(chase_yaw_offset, 0.0f, 0.45f * speed_follow, dt);

        float cam_yaw = wrap_pi(-heading_rad + chase_yaw_offset);
        Vec3d aim = local_to_world({0.0f, 1.85f, 0.25f});
        float cp = cosf_fast(chase_pitch_rad);
        float sp = sinf_fast(chase_pitch_rad);
        // Dirt Town Camera fwd = (sin(yaw)*cos(p), sin(p), -cos(yaw)*cos(p)) -> back vector is (-sin(yaw)*cp, +sp, +cos(yaw)*cp)
        Vec3 offset{
            -sinf_fast(cam_yaw) * cp * chase_distance,
            sp * chase_distance,
            cosf_fast(cam_yaw) * cp * chase_distance,
        };
        Vec3d desired{aim.x + offset.x, aim.y + offset.y, aim.z + offset.z};
        if (ground_fn) {
            GroundSample cg = ground_fn(desired.x, desired.z, static_cast<float>(desired.y) + 8.0f, user);
            float floor_y = cg.ground_y + 1.5f;
            if (cg.water_y > cg.ground_y && cg.water_y > -1e20f) floor_y = cg.water_y + 1.5f;
            if (desired.y < static_cast<double>(floor_y)) desired.y = static_cast<double>(floor_y);
        }
        if (!cam_initialized) {
            cam_pos = desired;
            cam_initialized = true;
        } else {
            float alpha = 1.0f - expf_fast(-11.0f * dt);
            cam_pos.x += (desired.x - cam_pos.x) * alpha;
            cam_pos.y += (desired.y - cam_pos.y) * alpha;
            cam_pos.z += (desired.z - cam_pos.z) * alpha;
        }
        Vec3 to_aim{
            static_cast<float>(aim.x - cam_pos.x),
            static_cast<float>(aim.y - cam_pos.y),
            static_cast<float>(aim.z - cam_pos.z),
        };
        Vec3 dir = normalize(to_aim);
        out_pos[0] = cam_pos.x;
        out_pos[1] = cam_pos.y;
        out_pos[2] = cam_pos.z;
        out_yaw = atan2f_fast(dir.x, -dir.z);
        out_pitch = asinf_fast(clampf(dir.y, -0.995f, 0.995f));
        out_roll = 0.0f;
        out_fov = 60.0f;
    }

    // Local-space pilot hand/foot grip targets matching the articulated cockpit controls.
    void compute_control_grips(Vec3& out_left_hand, Vec3& out_right_hand,
                               Vec3& out_left_foot, Vec3& out_right_foot) const {
        Mat3 cyc_r = Mat3::rot_x(cyclic_pitch * 0.24f).mul(Mat3::rot_z(-cyclic_roll * 0.24f));
        Mat3 col_r = Mat3::rot_x(clampf(collective, 0.0f, 1.0f) * 0.50f);
        out_left_hand  = Vec3{-0.75f, 0.94f, -0.44f} + col_r.mul(Vec3{0.0f, 0.28f, -0.52f});
        out_right_hand = Vec3{-0.44f, 0.87f, -1.16f} + cyc_r.mul(Vec3{0.0f, 0.56f, 0.10f});
        out_left_foot  = Vec3{-0.56f, 0.98f, -1.56f + pedal_cmd * 0.045f};
        out_right_foot = Vec3{-0.30f, 0.98f, -1.56f - pedal_cmd * 0.045f};
    }

    // Build all articulated part local-to-helicopter transforms (including live 3D cockpit gauges!)
    void compute_part_matrices(const qh_mesh::PartDesc* parts, uint32_t part_count,
                               Mat3 out_rot[qh_mesh::kMaxParts], Vec3 out_pos[qh_mesh::kMaxParts]) const {
        using namespace qh_mesh;
        float door_s = door_frac * door_frac * (3.0f - 2.0f * door_frac);
        float door_ang = door_s * 58.0f * kDegToRad;
        float handle_ang = door_handle_frac * 18.0f * kDegToRad;
        float wiper_ang = wiper_sweep * 48.0f * kDegToRad;
        Vec3 wiper_ax_l = normalize({-0.14f, 0.71f, -0.69f});
        Vec3 wiper_ax_r = normalize({0.14f, 0.71f, -0.69f});
        // Exact CRS Near_Body_Detail pilot 6-pack bezel slope (11.48 deg)
        constexpr float kSinDash = 0.19901f;
        constexpr float kCosDash = 0.98000f;
        const Vec3 dash_nrm{0.0f, kSinDash, kCosDash};

        Mat3 cyc_r = Mat3::rot_x(cyclic_pitch * 0.24f).mul(Mat3::rot_z(-cyclic_roll * 0.24f));
        Mat3 col_r = Mat3::rot_x(clampf(collective, 0.0f, 1.0f) * 0.50f);

        // Live 3D gauge needle angles around dash_nrm (+angle = CCW left, -angle = CW right),
        // matching CRS cockpit_faces.py (-135..+135 deg CW scale on 270-deg dials; 360-deg CW on ALT & HDG!).
        auto dial_ang = [&](float frac) -> float {
            return (135.0f - clampf(frac, 0.0f, 1.0f) * 270.0f) * kDegToRad;
        };
        float ias_kmh = airspeed * 3.6f;
        float spd_ang  = dial_ang(ias_kmh / 240.0f);
        float alt_m    = maxf(0.0f, static_cast<float>(pos.y));
        float alt_10m  = -(alt_m / 100.0f) * kTau;
        float alt_100m = -(alt_m / 1000.0f) * kTau;
        float hdg_deg  = -heading_rad / kDegToRad;
        float hdg_ang  = -hdg_deg * kDegToRad;
        float vsi_ang  = dial_ang((clampf(climb_rate, -12.0f, 12.0f) + 12.0f) / 24.0f);
        float nr_ang   = dial_ang((rotor_nr * 100.0f) / 120.0f);
        float trq_ang  = dial_ang(torque_pct / 120.0f);
        float fuel_ang = dial_ang(fuel_pct / 100.0f);
        float itt_ang  = dial_ang((itt_c - 200.0f) / 700.0f);

        for (uint32_t i = 0; i < part_count && i < kMaxParts; ++i) {
            Vec3 orig{parts[i].origin[0], parts[i].origin[1], parts[i].origin[2]};
            Mat3 lr = Mat3::identity();
            Vec3 lo{0.0f, 0.0f, 0.0f};
            switch (i) {
                case PART_MAIN_ROTOR: lr = Mat3::rot_y(main_rotor_phase); break;
                case PART_TAIL_ROTOR: lr = Mat3::rot_x(tail_rotor_phase); break;
                case PART_LEFT_DOOR: lr = Mat3::rot_y(-door_ang); break;
                case PART_RIGHT_DOOR: lr = Mat3::rot_y(door_ang); break;
                case PART_LEFT_DOOR_HANDLE: lr = Mat3::rot_y(-handle_ang); break;
                case PART_RIGHT_DOOR_HANDLE: lr = Mat3::rot_y(handle_ang); break;
                case PART_LEFT_WIPER: lr = Mat3::rot_axis(wiper_ax_l, wiper_ang); break;
                case PART_RIGHT_WIPER: lr = Mat3::rot_axis(wiper_ax_r, -wiper_ang); break;
                case PART_PILOT_CYCLIC:
                case PART_COPILOT_CYCLIC: lr = cyc_r; break;
                case PART_PILOT_COLLECTIVE: lr = col_r; break;
                case PART_PEDAL_LEFT:
                case PART_COPEDAL_LEFT: lo = {0.0f, 0.0f, pedal_cmd * 0.045f}; break;
                case PART_PEDAL_RIGHT:
                case PART_COPEDAL_RIGHT: lo = {0.0f, 0.0f, -pedal_cmd * 0.045f}; break;
                case PART_SWEPT_MAIN_DISC:
                    lr = Mat3::rot_x(disc_pitch * 0.45f).mul(Mat3::rot_z(-disc_roll * 0.45f));
                    break;
                case PART_NEEDLE_RPM:    lr = Mat3::rot_axis(dash_nrm, nr_ang); break;
                case PART_NEEDLE_SPEED:  lr = Mat3::rot_axis(dash_nrm, spd_ang); break;
                case PART_NEEDLE_ALT:    lr = Mat3::rot_axis(dash_nrm, alt_10m); break;
                case PART_NEEDLE_ALT100: lr = Mat3::rot_axis(dash_nrm, alt_100m); break;
                case PART_NEEDLE_HDG:    lr = Mat3::rot_axis(dash_nrm, hdg_ang); break;
                case PART_NEEDLE_VSI:    lr = Mat3::rot_axis(dash_nrm, vsi_ang); break;
                case PART_NEEDLE_TRQ:    lr = Mat3::rot_axis(dash_nrm, trq_ang); break;
                case PART_NEEDLE_FUEL:   lr = Mat3::rot_axis(dash_nrm, fuel_ang); break;
                case PART_NEEDLE_ITT:    lr = Mat3::rot_axis(dash_nrm, itt_ang); break;
                case PART_ATTITUDE_BALL:
                case PART_TURN_COORD:    break; // Analytic shader instruments rendered in bezel frame
                case PART_BELLY_HOOK: {
                    Vec3 lv = basis.mul_transpose(vel);
                    float sway_z = clampf(-lv.z * 0.015f, -0.22f, 0.22f);
                    float sway_x = clampf(lv.x * 0.018f, -0.22f, 0.22f);
                    if (sling_tension_n > 80.0f && sling_pull_local.y < -0.1f) {
                        sway_x = clampf(atan2f_fast(sling_pull_local.x, -sling_pull_local.y), -0.65f, 0.65f);
                        sway_z = clampf(atan2f_fast(-sling_pull_local.z, -sling_pull_local.y), -0.65f, 0.65f);
                    }
                    lr = Mat3::rot_z(sway_x).mul(Mat3::rot_x(sway_z));
                    break;
                }
                default: break;
            }
            int32_t pid = parts[i].parent_id;
            if (pid >= 0 && static_cast<uint32_t>(pid) < i) {
                Vec3 p_orig{parts[pid].origin[0], parts[pid].origin[1], parts[pid].origin[2]};
                Vec3 rel_orig = orig - p_orig;
                out_rot[i] = out_rot[pid].mul(lr);
                out_pos[i] = out_pos[pid] + out_rot[pid].mul(rel_orig + lo);
            } else {
                out_rot[i] = lr;
                out_pos[i] = orig + lo;
            }
        }
    }

private:
    void step_powertrain(float dt) {
        float n2_target = (turbine_running && !crashed) ? clampf(0.98f + 0.06f * collective, 0.66f, 1.04f) : 0.0f;
        float n2_rate = turbine_running ? (turbine_n2 < 0.62f ? 0.28f : 0.18f) : 0.34f;
        turbine_n2 = move_toward(turbine_n2, n2_target, dt * n2_rate);

        float drag_trq = 0.034f * rotor_nr + 0.048f * rotor_nr * rotor_nr * (0.42f + 1.15f * collective * collective);
        if (rotor_brake && grounded && !turbine_running && rotor_nr <= 0.55f)
            drag_trq += 0.22f * maxf(rotor_nr, 0.25f);

        float autorot = 0.0f;
        if (!grounded && !crashed && vel.y < -1.5f && collective < 0.38f) {
            float desc = clampf(-vel.y, 0.0f, 18.0f);
            float pwin = 1.0f - smoothstep(0.18f, 0.42f, collective);
            autorot = 0.0115f * desc * pwin * clampf(rotor_nr, 0.35f, 1.05f);
        }

        float drive_trq = 0.0f;
        if (turbine_running && !crashed && turbine_n2 > 0.22f) {
            float clutch = smoothstep(0.22f, 0.64f, turbine_n2);
            float gov_err = 1.0f - rotor_nr;
            float spool = lerpf(0.088f, 0.168f, smoothstep(0.0f, 0.55f, rotor_nr));
            float gov = drag_trq + clampf(gov_err * 1.10f, -0.08f, 0.19f);
            drive_trq = minf(clutch * (rotor_nr < 0.86f ? spool : gov), 0.185f * clutch);
        }

        rotor_nr = clampf(rotor_nr + (drive_trq + autorot - drag_trq) * dt, 0.0f, 1.12f);
        if (!turbine_running && rotor_nr < 0.004f) {
            rotor_nr = 0.0f;
            rotor_brake = false;
        }

        float demand = (14.0f + 94.0f * (collective * sqrtf_fast(maxf(collective, 0.0f)))) * clampf(rotor_nr, 0.0f, 1.08f);
        float spool_trq = (drive_trq / 0.135f) * 32.0f;
        float raw_trq = turbine_running ? clampf(maxf(demand, spool_trq), 0.0f, 118.0f) : 0.0f;
        torque_pct = exp_smooth(torque_pct, raw_trq, 6.5f, dt);
        float itt_target = 210.0f + (turbine_running ? (390.0f * turbine_n2 + 2.4f * torque_pct) : 120.0f * turbine_n2);
        itt_c = exp_smooth(itt_c, itt_target, 1.8f, dt);
        if (turbine_running && !crashed)
            fuel_pct = maxf(2.0f, fuel_pct - dt * (0.004f + 0.011f * (torque_pct / 100.0f)));
        low_rpm_warning = (!grounded && rotor_nr < 0.88f) || (turbine_running && collective > 0.45f && rotor_nr < 0.85f);
    }

    void step_physics(float dt, GroundQueryFn ground_fn, void* user) {
        constexpr float kMass = 1350.0f;
        constexpr float kG = 9.81f;
        constexpr float kWeight = kMass * kG;
        constexpr Vec3 kInvInertia{1.0f / 4200.0f, 1.0f / 6800.0f, 1.0f / 2600.0f};

        // Measure AGL & terrain elevation beneath center + 4 skid corners + tail bumper!
        GroundSample center_g = ground_fn ? ground_fn(pos.x, pos.z, static_cast<float>(pos.y) + 3.0f, user)
                                          : GroundSample{0.0f, -1e30f};
        float surface_y = center_g.ground_y;
        if (center_g.water_y > surface_y && center_g.water_y > -1e20f)
            surface_y = center_g.water_y;
        altitude_agl = static_cast<float>(pos.y) - surface_y;

        Vec3 local_v = basis.mul_transpose(vel);
        Vec3 local_w = basis.mul_transpose(ang_vel);
        float h_spd = sqrtf_fast(vel.x * vel.x + vel.z * vel.z);
        float fwd_spd = maxf(0.0f, -local_v.z);

        // Rotor disc flapping lag
        disc_pitch = exp_smooth(disc_pitch, cyclic_pitch * (8.5f * kDegToRad), 9.5f, dt);
        disc_roll = exp_smooth(disc_roll, cyclic_roll * (8.5f * kDegToRad), 9.5f, dt);

        Vec3 force = Vec3{0.0f, -kWeight, 0.0f} + ext_force;
        Vec3 local_torque = basis.mul_transpose(ext_torque_world);
        ext_force = {0.0f, 0.0f, 0.0f};
        ext_torque_world = {0.0f, 0.0f, 0.0f};

        float thrust_n = 0.0f;
        if (!crashed) {
            float nr2 = rotor_nr * rotor_nr;
            float base_ratio = lerpf(0.05f, 1.58f, clampf(collective, 0.0f, 1.0f));
            float ige_mult = 1.0f + 0.21f * ige_fraction();
            float etl_mult = 1.0f + 0.16f * smoothstep(4.5f, 16.0f, h_spd);

            float vrs_target = 0.0f;
            if (!grounded && altitude_agl > 6.5f && vel.y < -4.6f && h_spd < 5.5f && rotor_nr > 0.6f) {
                vrs_target = smoothstep(4.6f, 9.5f, -vel.y) * (1.0f - smoothstep(1.5f, 5.5f, h_spd));
            }
            vrs_amount = exp_smooth(vrs_amount, vrs_target, 3.5f, dt);
            float vrs_mult = 1.0f - 0.24f * vrs_amount;
            float inflow_damp = clampf(1.0f - local_v.y * 0.022f, 0.72f, 1.24f);

            thrust_n = kWeight * base_ratio * nr2 * ige_mult * etl_mult * vrs_mult * inflow_damp;
            Vec3 disc_n_local = Mat3::rot_x(disc_pitch).mul(Mat3::rot_z(-disc_roll)).mul(Vec3{0.0f, 1.0f, 0.0f});
            force += basis.mul(disc_n_local) * thrust_n;

            float g_load = thrust_n / kWeight;
            float flare_slap = smoothstep(0.25f, 0.9f, absf(cyclic_pitch) + absf(cyclic_roll)) * smoothstep(6.0f, 26.0f, h_spd) * 0.55f;
            blade_slap = clampf(maxf(0.0f, g_load - 0.95f) * 1.15f + flare_slap + vrs_amount * 0.9f, 0.0f, 1.0f);

            // Anisotropic fuselage drag (~200 km/h cruise)
            Vec3 drag_local{
                -local_v.x * (56.0f + 3.4f * absf(local_v.x)),
                -local_v.y * (48.0f + 4.2f * absf(local_v.y)),
                -local_v.z * (18.0f + 1.35f * absf(local_v.z)),
            };
            if (hover_trim_active) {
                drag_local.x -= local_v.x * 460.0f;
                drag_local.z -= local_v.z * 420.0f;
            }
            force += basis.mul(drag_local);

            // Control moments + ground resonance + SAS / Float (Manual)
            float auth = clampf(nr2, 0.0f, 1.15f);
            if (grounded && rotor_nr > 0.20f && rotor_nr < 0.50f) {
                float res_amp = (1.0f - absf((rotor_nr - 0.35f) / 0.15f)) * 180.0f;
                local_torque.z += sinf_fast(sim_clock * 29.0f) * res_amp;
                local_torque.x += cosf_fast(sim_clock * 23.0f) * res_amp * 0.6f;
            }
            if (vrs_amount > 0.05f) {
                local_torque.x += sinf_fast(sim_clock * 19.0f) * 1400.0f * vrs_amount;
                local_torque.z += cosf_fast(sim_clock * 23.0f) * 1600.0f * vrs_amount;
            }

            extract_angles();
            float ground_scale = (grounded && collective < 0.36f) ? 0.25f : 1.0f;
            if (sas_enabled) {
                float t_pitch = cyclic_pitch * (28.0f * kDegToRad);
                float t_bank = cyclic_roll * (42.0f * kDegToRad);
                float pitch_err = wrap_pi(t_pitch - pitch_rad);
                float bank_err = wrap_pi(t_bank - bank_rad);
                local_torque.x += (pitch_err * 17500.0f - local_w.x * 7600.0f) * auth * ground_scale;
                local_torque.z += (-bank_err * 12400.0f - local_w.z * 5400.0f) * auth * ground_scale;
            } else {
                local_torque.x += (cyclic_pitch * 7800.0f - local_w.x * 4600.0f) * auth * ground_scale;
                local_torque.z += (-cyclic_roll * 6200.0f - local_w.z * 3200.0f) * auth * ground_scale;
            }

            float unmixed = sas_enabled ? 0.14f : 1.0f;
            float main_react = (!grounded && rotor_nr > 0.3f) ? (-(collective - 0.32f) * 3400.0f * nr2 * unmixed) : 0.0f;
            float bank_coord = -sinf_fast(bank_rad) * smoothstep(8.0f, 26.0f, fwd_spd) * 0.42f;
            float yaw_ground = (grounded && thrust_n < kWeight * 0.85f) ? 0.16f : 1.0f;
            if (sas_enabled) {
                float yaw_rate_cmd = -pedal_cmd * 1.48f + bank_coord;
                local_torque.y += ((yaw_rate_cmd - local_w.y) * 9800.0f + main_react) * auth * yaw_ground;
            } else {
                local_torque.y += (-pedal_cmd * 9200.0f - local_w.y * 4200.0f + main_react) * auth * yaw_ground;
            }

            // Weathercock tail fin & horizontal stabilizer pitch damping
            local_torque.y += clampf(-local_v.x * fwd_spd * 26.0f, -5500.0f, 5500.0f);
            local_torque.x += clampf(-local_v.y * fwd_spd * 8.0f, -3200.0f, 3200.0f);
        }

        // 4-point skid + tail-bumper spring-damper contact against Dirt Town's live dynamic terrain!
        static constexpr Vec3 kContacts[5] = {
            {-1.12f, 0.0f, -1.56f},
            { 1.12f, 0.0f, -1.56f},
            {-1.12f, 0.0f,  1.45f},
            { 1.12f, 0.0f,  1.45f},
            { 0.00f, 1.46f, 5.18f},
        };
        int hit_count = 0;
        float worst_pen = 0.0f;
        float worst_impact = 0.0f;
        bool hit_water = false;

        for (int ci = 0; ci < 5; ++ci) {
            Vec3 r_world = basis.mul(kContacts[ci]);
            double wx = pos.x + r_world.x;
            double wy = pos.y + r_world.y;
            double wz = pos.z + r_world.z;
            GroundSample gs = ground_fn ? ground_fn(wx, wz, static_cast<float>(wy) + 2.5f, user) : GroundSample{0.0f, -1e30f};
            float pen = gs.ground_y - static_cast<float>(wy);
            if (gs.water_y > gs.ground_y + 0.45f && static_cast<float>(wy) < gs.water_y - 0.15f) {
                hit_water = true;
            }
            if (pen > 0.0f) {
                ++hit_count;
                if (pen > worst_pen) worst_pen = pen;
                Vec3 pt_vel = vel + cross(ang_vel, r_world);
                float closing = -pt_vel.y;
                if (closing > worst_impact) worst_impact = closing;

                // Softly damped landing skid spring + high lateral skid friction
                float k_spring = (ci < 4) ? 26000.0f : 12000.0f;
                float k_damp = (ci < 4) ? 4600.0f : 2200.0f;
                float fn = maxf(0.0f, pen * k_spring + closing * k_damp);
                Vec3 f_contact{
                    -pt_vel.x * 1650.0f,
                    fn,
                    -pt_vel.z * 1650.0f,
                };
                force += f_contact;
                Vec3 r_cg = r_world - basis.mul(Vec3{0.0f, 1.45f, 0.0f});
                Vec3 t_world = cross(r_cg, f_contact);
                local_torque += basis.mul_transpose(t_world);
            }
        }

        if (hit_water && !crashed) {
            crashed = true;
            crash_reason = "Water ditching (Backspace to recover)";
            turbine_running = false;
            collective = 0.0f;
        }
        bool now_grounded = (hit_count > 0) || (altitude_agl < 0.14f && absf(vel.y) < 0.65f);
        if (now_grounded && !was_grounded && !crashed) {
            if (worst_impact > 9.5f || basis.c1.y < 0.52f) {
                crashed = true;
                crash_reason = "Hard landing impact (Backspace to recover)";
                turbine_running = false;
                collective = 0.0f;
            } else if (worst_impact > 0.5f) {
                last_touchdown_speed = worst_impact;
            }
        }
        grounded = now_grounded;
        was_grounded = now_grounded;

        // Extra calm damping when resting idle on ground
        if (grounded && rotor_nr < 0.22f) {
            local_torque -= local_w * 3400.0f;
            force.x -= vel.x * 2600.0f;
            force.z -= vel.z * 2600.0f;
        }

        // Semi-implicit Euler integration
        vel += force * (dt / kMass);
        Vec3 local_alpha{
            local_torque.x * kInvInertia.x,
            local_torque.y * kInvInertia.y,
            local_torque.z * kInvInertia.z,
        };
        local_w += local_alpha * dt;
        // Clamp extreme tumble rates for rock-solid numerical stability
        local_w.x = clampf(local_w.x, -4.5f, 4.5f);
        local_w.y = clampf(local_w.y, -4.5f, 4.5f);
        local_w.z = clampf(local_w.z, -4.5f, 4.5f);
        ang_vel = basis.mul(local_w);

        pos.x += static_cast<double>(vel.x * dt);
        pos.y += static_cast<double>(vel.y * dt);
        pos.z += static_cast<double>(vel.z * dt);

        // Hard floor clamp so skids can never tunnel underground on steep slopes or lag spikes
        if (worst_pen > 0.22f) {
            pos.y += static_cast<double>(worst_pen - 0.12f);
            if (vel.y < 0.0f) vel.y *= 0.25f;
        }

        // Integrate orientation via axis-angle step & re-orthonormalize
        float w_mag = length(ang_vel);
        if (w_mag > 1e-5f) {
            basis = Mat3::rot_axis(ang_vel * (1.0f / w_mag), w_mag * dt).mul(basis);
            basis.orthonormalize();
        }

        extract_angles();
        airspeed = length(vel);
        horizontal_speed = sqrtf_fast(vel.x * vel.x + vel.z * vel.z);
        climb_rate = vel.y;
        altitude_agl = maxf(0.0f, static_cast<float>(pos.y) - surface_y);
    }
};

} // namespace qh
