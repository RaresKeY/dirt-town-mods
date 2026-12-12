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

// A door exit is a teleport. Position the body before the kinematic sync,
// then repeat the same Walker sample so the seat-to-door delta is never
// interpreted as one tick of player motion when the body wakes up.
template <typename Position, typename Sync, typename Wake>
inline void dismount_crew(const Vec3d& dest, float yaw, uint32_t body_id,
                          Position position, Sync sync, Wake wake) {
    const bool has_body = body_id != 0xFFFFFFFFu;
    if (has_body) {
        alignas(32) const double pos[4] = {dest.x, dest.y, dest.z, 0.0};
        alignas(16) const float rot[4] = {0.0f, sinf_fast(-0.5f * yaw), 0.0f, cosf_fast(-0.5f * yaw)};
        position(body_id, pos, rot);
    }
    sync(dest, yaw);
    sync(dest, yaw);
    if (has_body) wake(body_id);
}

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
    bool act_refuel = false;     // Held refuel button (seated or on foot beside grounded cold/idle heli)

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

struct ObstacleHit {
    bool hit = false;
    float fraction = 1.0f; // [0..1] along probed ray
    Vec3 normal{0.0f, 1.0f, 0.0f};
};

using ObstacleRayFn = ObstacleHit (*)(const Vec3d& origin, const Vec3& dir, float max_dist, void* user);

// Fast 5-step binary search refiner for boolean Jolt obstacle raycasts (~3.1% interval precision,
// max 6 total ray probes on hit and only 1 probe on normal clear-air miss).
template <typename ProbeFn>
inline ObstacleHit refine_obstacle_ray_fraction(ProbeFn&& probe_hits, float max_dist, const Vec3& ndir) {
    ObstacleHit out{};
    if (max_dist <= 0.01f) return out;
    if (!probe_hits(max_dist)) return out;
    float lo = 0.0f;
    float hi = 1.0f;
    for (int step = 0; step < 5; ++step) {
        const float mid = 0.5f * (lo + hi);
        if (probe_hits(max_dist * mid)) {
            hi = mid;
        } else {
            lo = mid;
        }
    }
    out.hit = true;
    out.fraction = 0.5f * (lo + hi);
    out.normal = -ndir;
    return out;
}

struct HeliState {
    // Authoritative world pose (right-handed Y-up, -Z nose forward — identical to Dirt Town & Godot!)
    Vec3d pos{0.0, 0.0, 0.0};
    Mat3 basis = Mat3::identity();
    Vec3 vel{0.0f, 0.0f, 0.0f};       // World linear velocity (m/s)
    Vec3 ang_vel{0.0f, 0.0f, 0.0f};   // World angular velocity (rad/s)

    // Spawn & status
    bool spawned = false;
    bool occupied = false;
    int32_t local_seat = 0;           // 0 = pilot (-X), 1 = co-pilot (+X) when occupied
    bool controls_locked_passenger = false; // true when seated as co-pilot while another player pilots seat 0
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
    bool fuel_exhausted = false;
    bool refueling = false;
    bool refuel_latch = false;        // Latched by MOD SETTINGS Refuel / Forward Station pad

    // Obstacle & rotor-strike feedback state
    bool trig_sound_strike = false;
    float last_strike_intensity = 0.0f;
    float rotor_strike_timer = 0.0f;
    float rotor_damage = 0.0f;
    float strike_cooldown = 0.0f;
    uint32_t obstacle_probe_phase = 0u;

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
    float avionics_level = 0.0f;      // Smoothly ramped cockpit avionics/backlighting bus [0..1]
    bool avionics_initialized = false;
    float last_touchdown_speed = 0.0f; // > 0 on touchdown frame for audio one-shot
    bool trig_sound_start = false;
    bool trig_sound_stop = false;
    bool trig_sound_switch = false;   // Crisp cockpit toggle switch click one-shot
    bool trig_sound_door = false;     // Crew door mechanical latch click/thump one-shot
    bool trig_sound_wiper = false;    // Subtle cab wiper sweep/toggle click one-shot
    uint32_t idle_ground_tick = 0u;

    // Chase / Cab camera state (Dirt Town controls.toml feel!)
    float chase_yaw_offset = 0.0f;
    float chase_pitch_rad = 0.30f;    // ~17 deg chase elevation
    float chase_distance = 13.4f;     // Matches Dirt Town chase.drive.distance = 13.4!
    float cab_look_yaw = 0.0f;
    float cab_look_pitch = -0.10f;
    Vec3d cam_pos{0.0, 2.0, 12.0};
    bool cam_initialized = false;

    // Previous fixed-tick (T-1) snapshot & engine-alpha interpolated render pose (matches Dirt Town World::interpolate_for_render)
    Vec3d prev_pos{0.0, 0.0, 0.0};
    Mat3 prev_basis = Mat3::identity();
    float prev_heading_rad = 0.0f;
    float prev_pitch_rad = 0.0f;
    float prev_bank_rad = 0.0f;
    float prev_altitude_agl = 0.0f;
    float prev_main_rotor_phase = 0.0f;
    float prev_tail_rotor_phase = 0.0f;
    float prev_disc_pitch = 0.0f;
    float prev_disc_roll = 0.0f;
    float prev_door_frac = 0.0f;
    float prev_door_handle_frac = 0.0f;
    float prev_wiper_sweep = 0.0f;
    float prev_cyclic_pitch = 0.0f;
    float prev_cyclic_roll = 0.0f;
    float prev_collective = 0.0f;
    float prev_pedal_cmd = 0.0f;
    float prev_airspeed = 0.0f;
    float prev_climb_rate = 0.0f;
    float prev_rotor_nr = 0.0f;
    float prev_torque_pct = 0.0f;
    float prev_fuel_pct = 86.0f;
    float prev_itt_c = 210.0f;
    float prev_yaw_rate = 0.0f;
    float prev_lateral_slip = 0.0f;
    float prev_avionics_level = 0.0f;
    bool has_prev_pose = false;

    Vec3d render_pos{0.0, 0.0, 0.0};
    Mat3 render_basis = Mat3::identity();
    float render_heading_rad = 0.0f;
    float render_pitch_rad = 0.0f;
    float render_bank_rad = 0.0f;
    float render_altitude_agl = 0.0f;
    float render_main_rotor_phase = 0.0f;
    float render_tail_rotor_phase = 0.0f;
    float render_disc_pitch = 0.0f;
    float render_disc_roll = 0.0f;
    float render_door_frac = 0.0f;
    float render_door_handle_frac = 0.0f;
    float render_wiper_sweep = 0.0f;
    float render_cyclic_pitch = 0.0f;
    float render_cyclic_roll = 0.0f;
    float render_collective = 0.0f;
    float render_pedal_cmd = 0.0f;
    float render_airspeed = 0.0f;
    float render_climb_rate = 0.0f;
    float render_rotor_nr = 0.0f;
    float render_torque_pct = 0.0f;
    float render_fuel_pct = 86.0f;
    float render_itt_c = 210.0f;
    float render_yaw_rate = 0.0f;
    float render_lateral_slip = 0.0f;
    float render_avionics_level = 0.0f;
    bool has_render_pose = false;

    float body_yaw_rate() const {
        return basis.mul_transpose(ang_vel).y;
    }

    float body_lateral_slip() const {
        return basis.mul_transpose(vel).x;
    }

    float target_avionics_power() const {
        return (!crashed && (turbine_running || turbine_n2 > 0.08f || landing_lights)) ? 1.0f : 0.0f;
    }

    void snapshot_prev() {
        prev_pos = pos;
        prev_basis = basis;
        prev_heading_rad = heading_rad;
        prev_pitch_rad = pitch_rad;
        prev_bank_rad = bank_rad;
        prev_altitude_agl = altitude_agl;
        prev_main_rotor_phase = main_rotor_phase;
        prev_tail_rotor_phase = tail_rotor_phase;
        prev_disc_pitch = disc_pitch;
        prev_disc_roll = disc_roll;
        prev_door_frac = door_frac;
        prev_door_handle_frac = door_handle_frac;
        prev_wiper_sweep = wiper_sweep;
        prev_cyclic_pitch = cyclic_pitch;
        prev_cyclic_roll = cyclic_roll;
        prev_collective = collective;
        prev_pedal_cmd = pedal_cmd;
        prev_airspeed = airspeed;
        prev_climb_rate = climb_rate;
        prev_rotor_nr = rotor_nr;
        prev_torque_pct = torque_pct;
        prev_fuel_pct = fuel_pct;
        prev_itt_c = itt_c;
        prev_yaw_rate = body_yaw_rate();
        prev_lateral_slip = body_lateral_slip();
        prev_avionics_level = avionics_initialized ? avionics_level : target_avionics_power();
        has_prev_pose = true;
    }

    void snap_render_pose() {
        snapshot_prev();
        has_render_pose = false;
    }

    static float interp_rotor_phase(float prev_p, float curr_p, float a) {
        float target = curr_p;
        if (target < prev_p) target += kTau;
        return fposmod(lerpf(prev_p, target, a), kTau);
    }

    // Evaluate smooth render pose at Dirt Town's live engine render_interp_alpha in [0..1].
    // Mirrors Dirt Town's 3.0 m/tick (d2 > 9.0) snap guard so pad summons / teleports never streak.
    void update_render_pose(float engine_alpha) {
        if (!spawned) { has_render_pose = false; return; }
        const float a = clampf(engine_alpha, 0.0f, 1.0f);
        const Vec3 dp{
            static_cast<float>(pos.x - prev_pos.x),
            static_cast<float>(pos.y - prev_pos.y),
            static_cast<float>(pos.z - prev_pos.z),
        };
        const float curr_yaw_rate = body_yaw_rate();
        const float curr_lat_slip = body_lateral_slip();
        const float curr_avionics = avionics_initialized ? avionics_level : target_avionics_power();
        const bool snap = !has_prev_pose || a >= 1.0f || dot(dp, dp) > 9.0f;
        if (snap) {
            render_pos = pos;
            render_basis = basis;
            render_heading_rad = heading_rad;
            render_pitch_rad = pitch_rad;
            render_bank_rad = bank_rad;
            render_altitude_agl = altitude_agl;
            render_main_rotor_phase = main_rotor_phase;
            render_tail_rotor_phase = tail_rotor_phase;
            render_disc_pitch = disc_pitch;
            render_disc_roll = disc_roll;
            render_door_frac = door_frac;
            render_door_handle_frac = door_handle_frac;
            render_wiper_sweep = wiper_sweep;
            render_cyclic_pitch = cyclic_pitch;
            render_cyclic_roll = cyclic_roll;
            render_collective = collective;
            render_pedal_cmd = pedal_cmd;
            render_airspeed = airspeed;
            render_climb_rate = climb_rate;
            render_rotor_nr = rotor_nr;
            render_torque_pct = torque_pct;
            render_fuel_pct = fuel_pct;
            render_itt_c = itt_c;
            render_yaw_rate = curr_yaw_rate;
            render_lateral_slip = curr_lat_slip;
            render_avionics_level = curr_avionics;
            has_render_pose = true;
            return;
        }
        render_pos = lerp_vec3d(prev_pos, pos, a);
        render_basis = mat3_slerp(prev_basis, basis, a);
        render_heading_rad = lerp_angle(prev_heading_rad, heading_rad, a);
        render_pitch_rad = lerpf(prev_pitch_rad, pitch_rad, a);
        render_bank_rad = lerpf(prev_bank_rad, bank_rad, a);
        render_altitude_agl = lerpf(prev_altitude_agl, altitude_agl, a);
        render_main_rotor_phase = interp_rotor_phase(prev_main_rotor_phase, main_rotor_phase, a);
        render_tail_rotor_phase = interp_rotor_phase(prev_tail_rotor_phase, tail_rotor_phase, a);
        render_disc_pitch = lerpf(prev_disc_pitch, disc_pitch, a);
        render_disc_roll = lerpf(prev_disc_roll, disc_roll, a);
        render_door_frac = lerpf(prev_door_frac, door_frac, a);
        render_door_handle_frac = lerpf(prev_door_handle_frac, door_handle_frac, a);
        render_wiper_sweep = lerpf(prev_wiper_sweep, wiper_sweep, a);
        render_cyclic_pitch = lerpf(prev_cyclic_pitch, cyclic_pitch, a);
        render_cyclic_roll = lerpf(prev_cyclic_roll, cyclic_roll, a);
        render_collective = lerpf(prev_collective, collective, a);
        render_pedal_cmd = lerpf(prev_pedal_cmd, pedal_cmd, a);
        render_airspeed = lerpf(prev_airspeed, airspeed, a);
        render_climb_rate = lerpf(prev_climb_rate, climb_rate, a);
        render_rotor_nr = lerpf(prev_rotor_nr, rotor_nr, a);
        render_torque_pct = lerpf(prev_torque_pct, torque_pct, a);
        render_fuel_pct = lerpf(prev_fuel_pct, fuel_pct, a);
        render_itt_c = lerpf(prev_itt_c, itt_c, a);
        render_yaw_rate = lerpf(prev_yaw_rate, curr_yaw_rate, a);
        render_lateral_slip = lerpf(prev_lateral_slip, curr_lat_slip, a);
        render_avionics_level = lerpf(prev_avionics_level, curr_avionics, a);
        has_render_pose = true;
    }

    Vec3d display_pos() const { return has_render_pose ? render_pos : pos; }
    Mat3 display_basis() const { return has_render_pose ? render_basis : basis; }
    float display_heading_rad() const { return has_render_pose ? render_heading_rad : heading_rad; }
    float display_pitch_rad() const { return has_render_pose ? render_pitch_rad : pitch_rad; }
    float display_bank_rad() const { return has_render_pose ? render_bank_rad : bank_rad; }
    float display_altitude_agl() const { return has_render_pose ? render_altitude_agl : altitude_agl; }
    float display_main_rotor_phase() const { return has_render_pose ? render_main_rotor_phase : main_rotor_phase; }
    float display_tail_rotor_phase() const { return has_render_pose ? render_tail_rotor_phase : tail_rotor_phase; }
    float display_pedal_cmd() const { return has_render_pose ? render_pedal_cmd : pedal_cmd; }
    float display_airspeed() const { return has_render_pose ? render_airspeed : airspeed; }
    float display_climb_rate() const { return has_render_pose ? render_climb_rate : climb_rate; }
    float display_rotor_nr() const { return has_render_pose ? render_rotor_nr : rotor_nr; }
    float display_torque_pct() const { return has_render_pose ? render_torque_pct : torque_pct; }
    float display_fuel_pct() const { return has_render_pose ? render_fuel_pct : fuel_pct; }
    float display_itt_c() const { return has_render_pose ? render_itt_c : itt_c; }
    float display_yaw_rate() const { return has_render_pose ? render_yaw_rate : body_yaw_rate(); }
    float display_lateral_slip() const { return has_render_pose ? render_lateral_slip : body_lateral_slip(); }
    float display_avionics_level() const {
        if (has_render_pose) return render_avionics_level;
        return avionics_initialized ? avionics_level : target_avionics_power();
    }

    Vec3d display_local_to_world(const Vec3& local_pt) const {
        const Vec3d dp = display_pos();
        const Vec3 w = display_basis().mul(local_pt);
        return {dp.x + w.x, dp.y + w.y, dp.z + w.z};
    }

    // Apply full-refresh-rate camera orbit & zoom in hook_update_camera (decoupled from 60 Hz physics tick!).
    void apply_render_camera_look(float mouse_dx, float mouse_dy, float mouse_wheel,
                                  float orbit_x, float orbit_y, bool allow_mouse_orbit,
                                  bool invert_mouse_y, float dt, float pad_zoom = 0.0f) {
        if (!occupied) return;
        const float rdt = clampf(dt, 0.0f, 0.05f);
        if (allow_mouse_orbit) {
            const float mdy_cam = invert_mouse_y ? -mouse_dy : mouse_dy;
            if (cab_camera) {
                cab_look_yaw = clampf(cab_look_yaw - mouse_dx * 0.0024f, -1.35f, 1.35f);
                cab_look_pitch = clampf(cab_look_pitch - mdy_cam * 0.0024f, -0.85f, 0.75f);
            } else {
                chase_yaw_offset = wrap_pi(chase_yaw_offset + mouse_dx * 0.0026f);
                chase_pitch_rad = clampf(chase_pitch_rad + mdy_cam * 0.0024f, -0.18f, 1.28f);
            }
        }
        if (absf(orbit_x) > 0.05f || absf(orbit_y) > 0.05f) {
            if (cab_camera) {
                cab_look_yaw = clampf(cab_look_yaw - orbit_x * 1.9f * rdt, -1.35f, 1.35f);
                cab_look_pitch = clampf(cab_look_pitch + orbit_y * 1.5f * rdt, -0.85f, 0.75f);
            } else {
                chase_yaw_offset = wrap_pi(chase_yaw_offset + orbit_x * 2.1f * rdt);
                chase_pitch_rad = clampf(chase_pitch_rad - orbit_y * 1.4f * rdt, -0.18f, 1.28f);
            }
        }
        if (!cab_camera && absf(mouse_wheel) > 0.01f) {
            chase_distance = clampf(chase_distance * (1.0f - mouse_wheel * 0.10f), 6.5f, 34.0f);
        }
        if (!cab_camera && absf(pad_zoom) > 0.05f) {
            chase_distance = clampf(chase_distance * (1.0f - pad_zoom * rdt * 1.6f), 6.5f, 34.0f);
        }
    }

    // External sling-load force/torque (world N / N*m around CG) populated each tick before step()
    Vec3 ext_force{0.0f, 0.0f, 0.0f};
    Vec3 ext_torque_world{0.0f, 0.0f, 0.0f};
    Vec3 sling_pull_local{0.0f, 0.0f, 0.0f};
    float sling_tension_n = 0.0f;

    // Seat Hips anchor on the physical QH-400 seat pan (qh400_mesh.qh4m: Y=1.23, Z in [-0.90..-0.56])
    // Places Drive_Truck eye at Y=1.84m (matching cab_eye_local_pos) with 0 overstretch across all controls.
    static Vec3 seat_local_pos(int32_t seat) {
        return (seat == 1) ? Vec3{0.44f, 1.24f, -0.82f} : Vec3{-0.44f, 1.24f, -0.82f};
    }

    static Vec3 cab_eye_local_pos(int32_t seat) {
        return (seat == 1) ? Vec3{0.44f, 1.84f, -0.64f} : Vec3{-0.44f, 1.84f, -0.64f};
    }

    static Vec3 exit_local_pos(int32_t seat) {
        return (seat == 1) ? Vec3{2.70f, 0.20f, -0.45f} : Vec3{-2.70f, 0.20f, -0.45f};
    }

    // Pick pilot (0) or co-pilot (1) seat based on occupancy and which crew door the player approaches.
    int32_t pick_board_seat(const Vec3d& player_world, bool pilot_seat_occupied) const {
        if (pilot_seat_occupied) return 1;
        const Vec3 rel_w{
            static_cast<float>(player_world.x - pos.x),
            static_cast<float>(player_world.y - pos.y),
            static_cast<float>(player_world.z - pos.z),
        };
        const Vec3 rel_local = basis.mul_transpose(rel_w);
        return (rel_local.x > 0.35f) ? 1 : 0;
    }

    bool can_refuel_now() const {
        return spawned && !crashed && grounded
            && (!turbine_running || (rotor_nr < 0.25f && collective < 0.12f))
            && fuel_pct < 99.95f;
    }

    // F7 checks the same rotor spans and landing points used by the flight model.
    static constexpr float kMainRotorR = 4.65f;
    static constexpr float kSin8[8] = {0.0f, 0.70710678f, 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f};
    static constexpr float kCos8[8] = {1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f};
    static constexpr Vec3 kContacts[5] = {
        {-1.12f, 0.0f, -1.56f},
        { 1.12f, 0.0f, -1.56f},
        {-1.12f, 0.0f,  1.45f},
        { 1.12f, 0.0f,  1.45f},
        { 0.00f, 1.46f, 5.18f},
    };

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
        rotor_damage = 0.0f;
        rotor_strike_timer = 0.0f;
        strike_cooldown = 0.0f;
        refueling = false;
        refuel_latch = false;
        airspeed = horizontal_speed = climb_rate = altitude_agl = 0.0f;
        avionics_level = target_avionics_power();
        avionics_initialized = true;
        spawned = true;
        cam_initialized = false;
        extract_angles();
        snap_render_pose();
    }

    // Restore an exact saved 3D pose (preserving elevated altitude and non-level pitch/roll).
    void restore_pose(const Vec3d& saved_pos, const Mat3& saved_basis, GroundQueryFn ground_fn, void* user) {
        pos = saved_pos;
        basis = saved_basis;
        basis.orthonormalize();
        vel = {0.0f, 0.0f, 0.0f};
        ang_vel = {0.0f, 0.0f, 0.0f};
        crashed = false;
        crash_reason = "";
        collective = 0.0f;
        hover_lock_toggle = false;
        hover_trim_active = false;
        cyclic_pitch = cyclic_roll = pedal_cmd = 0.0f;
        virtual_stick_x = virtual_stick_y = 0.0f;
        disc_pitch = disc_roll = 0.0f;
        rotor_brake = false;
        vrs_amount = blade_slap = 0.0f;
        rotor_damage = 0.0f;
        rotor_strike_timer = 0.0f;
        strike_cooldown = 0.0f;
        refueling = false;
        refuel_latch = false;
        airspeed = horizontal_speed = climb_rate = 0.0f;
        GroundSample g = ground_fn ? ground_fn(pos.x, pos.z, static_cast<float>(pos.y) + 4.0f, user)
                                   : GroundSample{static_cast<float>(pos.y), -1e30f};
        float surf_y = g.ground_y;
        if (g.water_y > surf_y && g.water_y > -1e20f) surf_y = g.water_y;
        if (pos.y < static_cast<double>(surf_y) + 0.01) {
            pos.y = static_cast<double>(surf_y) + 0.02;
        }
        altitude_agl = maxf(0.0f, static_cast<float>(pos.y) - surf_y);
        grounded = (altitude_agl < 0.25f);
        was_grounded = grounded;
        avionics_level = target_avionics_power();
        avionics_initialized = true;
        spawned = true;
        cam_initialized = false;
        extract_angles();
        snap_render_pose();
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

    void step(float dt, const ControlSnapshot& in, GroundQueryFn ground_fn, void* user,
              ObstacleRayFn obstacle_fn = nullptr, void* obstacle_user = nullptr) {
        dt = clampf(dt, 0.001f, 0.05f);
        has_render_pose = false;
        sim_clock += dt;
        last_touchdown_speed = 0.0f;
        last_strike_intensity = 0.0f;
        trig_sound_start = false;
        trig_sound_stop = false;
        trig_sound_strike = false;
        trig_sound_switch = false;
        trig_sound_door = false;
        trig_sound_wiper = false;
        refueling = false;
        if (rotor_strike_timer > 0.0f) rotor_strike_timer = maxf(0.0f, rotor_strike_timer - dt);
        if (strike_cooldown > 0.0f) strike_cooldown = maxf(0.0f, strike_cooldown - dt);

        const bool pilot_active = occupied && !controls_locked_passenger;

        // Edge-triggered cockpit controls (camera/help available to both seats; airframe systems strictly to pilot)
        if (occupied) {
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
        }
        if (pilot_active) {
            if (in.trig_lights) {
                landing_lights = !landing_lights;
                trig_sound_switch = true;
            }
            if (in.trig_doors) {
                doors_open = !doors_open;
                door_handle_frac = 1.0f;
                trig_sound_door = true;
            }
            if (in.trig_wipers) {
                wipers_on = !wipers_on;
                trig_sound_switch = true;
                trig_sound_wiper = true;
            }
            if (in.trig_layout_cycle) {
                layout = static_cast<ControlLayout>((static_cast<uint32_t>(layout) + 1u) % static_cast<uint32_t>(ControlLayout::Count));
                virtual_stick_x = virtual_stick_y = 0.0f;
            }
            if (in.trig_sas_toggle && !crashed) {
                sas_enabled = !sas_enabled;
                trig_sound_switch = true;
            }
            if (in.trig_hover_toggle && !crashed && !grounded) {
                hover_lock_toggle = !hover_lock_toggle;
                if (hover_lock_toggle) hover_hold_y = static_cast<float>(pos.y);
                trig_sound_switch = true;
            }
            if (in.trig_ignition && !crashed) {
                trig_sound_switch = true;
                if (turbine_running) {
                    turbine_running = false;
                } else if (fuel_pct > 0.01f) {
                    turbine_running = true;
                    fuel_exhausted = false;
                    rotor_brake = false;
                } else {
                    fuel_exhausted = true;
                }
            }
            if (in.trig_rotor_brake && !crashed) {
                if (!turbine_running && grounded && rotor_nr <= 0.55f) {
                    rotor_brake = !rotor_brake;
                    trig_sound_switch = true;
                } else {
                    if (rotor_brake) trig_sound_switch = true;
                    rotor_brake = false;
                }
            }
            // Allow Backspace recovery anytime while seated (matches Dirt Town's vehicle respawn key,
            // even when wedged/stuck upright or mildly tilted).
            if (in.trig_recover) {
                const float saved_heading = heading_rad;
                const bool was_occupied = occupied;
                const int32_t saved_seat = local_seat;
                turbine_running = false;
                prev_turbine_running = false;
                turbine_n2 = 0.0f;
                rotor_nr = 0.0f;
                rotor_rpm = 0.0f;
                tail_rpm = 0.0f;
                torque_pct = 0.0f;
                low_rpm_warning = false;
                if (fuel_pct < 25.0f) {
                    fuel_pct = 25.0f;
                    fuel_exhausted = false;
                }
                place_on_pad(pos.x, pos.z, saved_heading, ground_fn, user);
                occupied = was_occupied;
                local_seat = saved_seat;
                idle_ground_tick = 0u;
                return;
            }
        }

        // Ground refueling when landed with turbine off / low idle (works seated or on foot!)
        if ((in.act_refuel || refuel_latch) && can_refuel_now()) {
            refueling = true;
            fuel_pct = minf(100.0f, fuel_pct + dt * 18.0f);
            fuel_exhausted = false;
            if (fuel_pct >= 99.95f) {
                fuel_pct = 100.0f;
                refuel_latch = false;
            }
        } else if (!can_refuel_now()) {
            refuel_latch = false;
        }

        // Parse pilot control axes according to the active Dirt Town control layout!
        float cmd_pitch = 0.0f;
        float cmd_roll = 0.0f;
        float cmd_pedal = 0.0f;
        float cmd_coll_rate = 0.0f;
        bool orbit_mouse = false;
        bool mouse_cyclic_active = false;

        if (pilot_active && !crashed) {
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

            // Friendly auto-ignition if player holds Collective Up while cold on pad (only with fuel!)
            if (!turbine_running && grounded && cmd_coll_rate > 0.25f) {
                if (fuel_pct > 0.01f) {
                    turbine_running = true;
                    fuel_exhausted = false;
                    rotor_brake = false;
                } else {
                    fuel_exhausted = true;
                }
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
                    chase_pitch_rad = clampf(chase_pitch_rad - orbit_y * dt * 1.4f, -0.18f, 1.28f);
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
            // Passenger in co-pilot seat (or crashed seated occupant) still gets smooth camera orbit & zoom!
            if (occupied) {
                float mdy_cam = in.invert_mouse_y ? -in.mouse_dy : in.mouse_dy;
                if (cab_camera) {
                    cab_look_yaw = clampf(cab_look_yaw - in.mouse_dx * 0.0024f, -1.35f, 1.35f);
                    cab_look_pitch = clampf(cab_look_pitch - mdy_cam * 0.0024f, -0.85f, 0.75f);
                } else {
                    chase_yaw_offset = wrap_pi(chase_yaw_offset + in.mouse_dx * 0.0026f);
                    chase_pitch_rad = clampf(chase_pitch_rad + mdy_cam * 0.0024f, -0.18f, 1.28f);
                }
                float orbit_x = in.use_logical_axes ? in.pad_orbit_x : in.pad_dpad_x;
                float orbit_y = in.use_logical_axes ? in.pad_orbit_y : in.pad_dpad_y;
                if (absf(orbit_x) > 0.1f || absf(orbit_y) > 0.1f) {
                    if (cab_camera) {
                        cab_look_yaw = clampf(cab_look_yaw - orbit_x * dt * 1.9f, -1.35f, 1.35f);
                        cab_look_pitch = clampf(cab_look_pitch + orbit_y * dt * 1.4f, -0.85f, 0.75f);
                    } else {
                        chase_yaw_offset = wrap_pi(chase_yaw_offset + orbit_x * dt * 1.9f);
                        chase_pitch_rad = clampf(chase_pitch_rad - orbit_y * dt * 1.4f, -0.18f, 1.28f);
                    }
                }
                if (absf(in.mouse_wheel) > 0.01f && !cab_camera) {
                    chase_distance = clampf(chase_distance * (1.0f - in.mouse_wheel * 0.10f), 6.5f, 34.0f);
                }
            }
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
            && !trig_sound_start && !trig_sound_stop && !refueling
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

            // 2) 6-DOF aerodynamic forces + live 4-skid Dirt Town terrain & obstacle/rotor-strike contact physics!
            step_physics(dt, ground_fn, user, obstacle_fn, obstacle_user);
        }

        // 3) Advance rotors, doors, wipers & cabin dome glow
        rotor_rpm = rotor_nr * 390.0f;
        tail_rpm = rotor_rpm * 5.38f;
        main_rotor_phase = fposmod(main_rotor_phase + rotor_rpm * (kTau / 60.0f) * dt, kTau);
        tail_rotor_phase = fposmod(tail_rotor_phase + tail_rpm * (kTau / 60.0f) * dt, kTau);

        door_frac = move_toward(door_frac, doors_open ? 1.0f : 0.0f, dt * 1.15f);
        door_handle_frac = move_toward(door_handle_frac, 0.0f, dt * 3.8f);
        if (wipers_on) {
            const float prev_wp = wiper_phase;
            wiper_phase = fposmod(wiper_phase + dt * 0.78f, 1.0f);
            wiper_sweep = 0.5f * (1.0f - cosf_fast(wiper_phase * kTau));
            if (occupied && cab_camera && ((prev_wp < 0.5f && wiper_phase >= 0.5f) || wiper_phase < prev_wp)) {
                trig_sound_wiper = true;
            }
        } else if (wiper_sweep > 0.002f) {
            wiper_sweep = move_toward(wiper_sweep, 0.0f, dt * 1.4f);
            wiper_phase = 0.0f;
        }
        const float avionics_tgt = target_avionics_power();
        avionics_level = move_toward(avionics_level, avionics_tgt, dt * (avionics_tgt > avionics_level ? 4.5f : 2.8f));
        avionics_initialized = true;
        float dome_target = doors_open ? 1.0f : ((occupied && (turbine_running || landing_lights)) ? 0.25f : 0.0f);
        dome_level = move_toward(dome_level, dome_target, dt * 2.2f);
    }

    // Advance visual & audio telemetry for remote MP proxy helicopters driven by replicated state.
    void step_remote_proxy(float dt, bool remote_occupied, GroundQueryFn ground_fn, void* user) {
        dt = clampf(dt, 0.001f, 0.05f);
        has_render_pose = false;
        sim_clock += dt;
        last_touchdown_speed = 0.0f;
        last_strike_intensity = 0.0f;
        trig_sound_start = false;
        trig_sound_stop = false;
        trig_sound_strike = false;
        trig_sound_switch = false;
        trig_sound_door = false;
        trig_sound_wiper = false;
        refueling = false;
        if (rotor_strike_timer > 0.0f) rotor_strike_timer = maxf(0.0f, rotor_strike_timer - dt);
        if (strike_cooldown > 0.0f) strike_cooldown = maxf(0.0f, strike_cooldown - dt);

        basis.orthonormalize();
        extract_angles();

        rotor_rpm = clampf(rotor_rpm, 0.0f, 600.0f);
        rotor_nr = clampf(rotor_rpm / 390.0f, 0.0f, 1.15f);
        tail_rpm = rotor_rpm * 5.38f;
        main_rotor_phase = fposmod(main_rotor_phase + rotor_rpm * (kTau / 60.0f) * dt, kTau);
        tail_rotor_phase = fposmod(tail_rotor_phase + tail_rpm * (kTau / 60.0f) * dt, kTau);

        turbine_running = (rotor_nr > 0.04f || collective > 0.05f);
        if (turbine_running && !prev_turbine_running && rotor_nr < 0.55f) trig_sound_start = true;
        if (!turbine_running && prev_turbine_running) trig_sound_stop = true;
        prev_turbine_running = turbine_running;

        float n2_target = turbine_running ? clampf(0.66f + 0.38f * rotor_nr, 0.0f, 1.04f) : 0.0f;
        if (turbine_running && rotor_nr >= 0.55f && turbine_n2 < 0.05f) {
            turbine_n2 = n2_target; // Mid-flight join / sync: turbine is already spooled up!
        } else {
            const float n2_rate = (turbine_running && rotor_nr > 0.25f) ? 2.4f : 0.55f;
            turbine_n2 = move_toward(turbine_n2, n2_target, dt * n2_rate);
        }

        airspeed = length(vel);
        horizontal_speed = sqrtf_fast(vel.x * vel.x + vel.z * vel.z);
        climb_rate = vel.y;

        GroundSample cg = ground_fn ? ground_fn(pos.x, pos.z, static_cast<float>(pos.y) + 3.0f, user)
                                    : GroundSample{0.0f, -1e30f};
        float surf_y = cg.ground_y;
        if (cg.water_y > surf_y && cg.water_y > -1e20f) surf_y = cg.water_y;
        altitude_agl = maxf(0.0f, static_cast<float>(pos.y) - surf_y);
        bool now_grounded = (altitude_agl < 0.25f && absf(vel.y) < 0.8f);
        if (now_grounded && !was_grounded && -vel.y > 0.5f) {
            last_touchdown_speed = -vel.y;
        }
        grounded = now_grounded;
        was_grounded = now_grounded;

        float raw_trq = turbine_running
            ? clampf((14.0f + 94.0f * (collective * sqrtf_fast(maxf(collective, 0.0f)))) * clampf(rotor_nr, 0.0f, 1.08f), 0.0f, 118.0f)
            : 0.0f;
        torque_pct = exp_smooth(torque_pct, raw_trq, 6.5f, dt);
        float itt_target = 210.0f + (turbine_running ? (390.0f * turbine_n2 + 2.4f * torque_pct) : 120.0f * turbine_n2);
        itt_c = exp_smooth(itt_c, itt_target, 1.8f, dt);

        float speed_slap = smoothstep(6.0f, 24.0f, horizontal_speed) * 0.38f;
        float coll_slap = maxf(0.0f, collective - 0.50f) * 1.15f;
        float desc_slap = (!grounded && vel.y < -3.5f && horizontal_speed < 6.0f)
            ? smoothstep(3.5f, 8.5f, -vel.y) * 0.65f
            : 0.0f;
        blade_slap = clampf((speed_slap + coll_slap + desc_slap) * smoothstep(0.28f, 0.72f, rotor_nr), 0.0f, 1.0f);
        low_rpm_warning = (!grounded && rotor_nr < 0.88f);

        disc_pitch = exp_smooth(disc_pitch, clampf(pitch_rad * 0.40f, -0.18f, 0.18f), 8.0f, dt);
        disc_roll = exp_smooth(disc_roll, clampf(bank_rad * 0.35f, -0.18f, 0.18f), 8.0f, dt);

        door_frac = move_toward(door_frac, doors_open ? 1.0f : 0.0f, dt * 1.15f);
        door_handle_frac = move_toward(door_handle_frac, 0.0f, dt * 3.8f);
        if (wipers_on) {
            wiper_phase = fposmod(wiper_phase + dt * 0.78f, 1.0f);
            wiper_sweep = 0.5f * (1.0f - cosf_fast(wiper_phase * kTau));
        } else if (wiper_sweep > 0.002f) {
            wiper_sweep = move_toward(wiper_sweep, 0.0f, dt * 1.4f);
            wiper_phase = 0.0f;
        }
        const float avionics_tgt = target_avionics_power();
        avionics_level = move_toward(avionics_level, avionics_tgt, dt * (avionics_tgt > avionics_level ? 4.5f : 2.8f));
        avionics_initialized = true;
        float dome_target = doors_open ? 1.0f : ((remote_occupied && (turbine_running || landing_lights)) ? 0.25f : 0.0f);
        dome_level = move_toward(dome_level, dome_target, dt * 2.2f);
    }

    // Compute smooth Chase or Pilot Cab camera pose matching Dirt Town's Camera struct!
    // Uses engine-alpha interpolated pose + velocity feed-forward chase tracking (zero high-speed shudder!).
    void compute_camera(float dt, GroundQueryFn ground_fn, void* user,
                        double out_pos[3], float& out_yaw, float& out_pitch, float& out_roll, float& out_fov) {
        const Mat3 r_basis = display_basis();
        const float r_heading = display_heading_rad();

        if (cab_camera) {
            // Pilot (-0.44) or Co-Pilot (+0.44) eye seated cleanly inside the CRS Quartz QH-400 cockpit,
            // looking at the 6-pack & center stack cleanly clear of seat backrest (-0.29) and top visor!
            Vec3d eye = display_local_to_world(cab_eye_local_pos(local_seat));
            Mat3 look_local = Mat3::rot_y(cab_look_yaw).mul(Mat3::rot_x(cab_look_pitch));
            Mat3 look_world = r_basis.mul(look_local);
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

        // Smooth Dirt Town orbital Chase camera with velocity feed-forward (zero high-speed lag/shudder!).
        const float sdt = clampf(dt, 0.0f, 0.05f);
        float speed_follow = smoothstep(5.0f, 18.0f, horizontal_speed);
        chase_yaw_offset = exp_smooth(chase_yaw_offset, 0.0f, 0.45f * speed_follow, sdt);

        float cam_yaw = wrap_pi(-r_heading + chase_yaw_offset);
        Vec3d aim = display_local_to_world({0.0f, 1.85f, 0.25f});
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
        const Vec3 cam_jump{
            static_cast<float>(desired.x - cam_pos.x),
            static_cast<float>(desired.y - cam_pos.y),
            static_cast<float>(desired.z - cam_pos.z),
        };
        if (!cam_initialized || dot(cam_jump, cam_jump) > 2500.0f) {
            cam_pos = desired;
            cam_initialized = true;
        } else {
            // Velocity feed-forward cancels high-speed steady lag & frame-dt shudder completely,
            // while residual damping preserves gentle orbital chase ease during turns and flares!
            cam_pos.x += static_cast<double>(vel.x * sdt);
            cam_pos.y += static_cast<double>(vel.y * sdt);
            cam_pos.z += static_cast<double>(vel.z * sdt);
            float alpha = 1.0f - expf_fast(-14.0f * sdt);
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

    // Local-space pilot (seat=0) or co-pilot (seat=1) hand/foot grip targets matching articulated controls.
    void compute_control_grips(Vec3& out_left_hand, Vec3& out_right_hand,
                               Vec3& out_left_foot, Vec3& out_right_foot, int32_t seat = 0) const {
        Mat3 cyc_r = Mat3::rot_x(cyclic_pitch * 0.24f).mul(Mat3::rot_z(-cyclic_roll * 0.24f));
        Mat3 col_r = Mat3::rot_x(clampf(collective, 0.0f, 1.0f) * 0.50f);
        if (seat == 1) {
            // Co-pilot (+X seat): right hand on PART_COPILOT_CYCLIC (+0.44, 0.87, -1.16),
            // left hand anchored statically on the center-console upper grab edge (cleanly clear of PART_BODY,
            // since qh400_mesh.qh4m has no PART_COPILOT_COLLECTIVE),
            // feet on PART_COPEDAL_LEFT (+0.30) & PART_COPEDAL_RIGHT (+0.56) front pads (Z=-1.50).
            out_left_hand  = Vec3{0.14f, 1.32f, -1.02f};
            out_right_hand = Vec3{0.44f, 0.87f, -1.16f} + cyc_r.mul(Vec3{0.0f, 0.56f, 0.10f});
            out_left_foot  = Vec3{0.30f, 0.98f, -1.50f + pedal_cmd * 0.045f};
            out_right_foot = Vec3{0.56f, 0.98f, -1.50f - pedal_cmd * 0.045f};
        } else {
            out_left_hand  = Vec3{-0.75f, 0.94f, -0.44f} + col_r.mul(Vec3{0.0f, 0.28f, -0.52f});
            out_right_hand = Vec3{-0.44f, 0.87f, -1.16f} + cyc_r.mul(Vec3{0.0f, 0.56f, 0.10f});
            out_left_foot  = Vec3{-0.56f, 0.98f, -1.50f + pedal_cmd * 0.045f};
            out_right_foot = Vec3{-0.30f, 0.98f, -1.50f - pedal_cmd * 0.045f};
        }
    }

    // Build all articulated part local-to-helicopter transforms (including live 3D cockpit gauges!)
    void compute_part_matrices(const qh_mesh::PartDesc* parts, uint32_t part_count,
                               Mat3 out_rot[qh_mesh::kMaxParts], Vec3 out_pos[qh_mesh::kMaxParts]) const {
        using namespace qh_mesh;
        const float use_door    = has_render_pose ? render_door_frac : door_frac;
        const float use_handle  = has_render_pose ? render_door_handle_frac : door_handle_frac;
        const float use_wiper   = has_render_pose ? render_wiper_sweep : wiper_sweep;
        const float use_cyc_p   = has_render_pose ? render_cyclic_pitch : cyclic_pitch;
        const float use_cyc_r   = has_render_pose ? render_cyclic_roll : cyclic_roll;
        const float use_coll    = has_render_pose ? render_collective : collective;
        const float use_pedal   = has_render_pose ? render_pedal_cmd : pedal_cmd;
        const float use_mrotor  = has_render_pose ? render_main_rotor_phase : main_rotor_phase;
        const float use_trotor  = has_render_pose ? render_tail_rotor_phase : tail_rotor_phase;
        const float use_dpitch  = has_render_pose ? render_disc_pitch : disc_pitch;
        const float use_droll   = has_render_pose ? render_disc_roll : disc_roll;
        const Vec3d use_pos     = display_pos();
        const float use_heading = display_heading_rad();

        float door_s = use_door * use_door * (3.0f - 2.0f * use_door);
        float door_ang = door_s * 58.0f * kDegToRad;
        float handle_ang = use_handle * 18.0f * kDegToRad;
        float wiper_ang = use_wiper * 48.0f * kDegToRad;
        Vec3 wiper_ax_l = normalize({-0.14f, 0.71f, -0.69f});
        Vec3 wiper_ax_r = normalize({0.14f, 0.71f, -0.69f});
        // Exact CRS Near_Body_Detail pilot 6-pack bezel slope (11.48 deg)
        constexpr float kSinDash = 0.19901f;
        constexpr float kCosDash = 0.98000f;
        const Vec3 dash_nrm{0.0f, kSinDash, kCosDash};

        Mat3 cyc_r = Mat3::rot_x(use_cyc_p * 0.24f).mul(Mat3::rot_z(-use_cyc_r * 0.24f));
        Mat3 col_r = Mat3::rot_x(clampf(use_coll, 0.0f, 1.0f) * 0.50f);

        // Live 3D gauge needle angles around dash_nrm (+angle = CCW left, -angle = CW right),
        // render-interpolated across all 9 signals so needles never step at 60 Hz on high-refresh monitors!
        auto dial_ang = [&](float frac) -> float {
            return (135.0f - clampf(frac, 0.0f, 1.0f) * 270.0f) * kDegToRad;
        };
        const float ias_kmh = display_airspeed() * 3.6f;
        const float spd_ang  = dial_ang(ias_kmh / 240.0f);
        const float alt_m    = maxf(0.0f, static_cast<float>(use_pos.y));
        const float alt_10m  = -(alt_m / 100.0f) * kTau;
        const float alt_100m = -(alt_m / 1000.0f) * kTau;
        const float hdg_deg  = -use_heading / kDegToRad;
        const float hdg_ang  = -hdg_deg * kDegToRad;
        const float vsi_ang  = dial_ang((clampf(display_climb_rate(), -12.0f, 12.0f) + 12.0f) / 24.0f);
        const float nr_ang   = dial_ang((display_rotor_nr() * 100.0f) / 120.0f);
        const float trq_ang  = dial_ang(display_torque_pct() / 120.0f);
        const float fuel_ang = dial_ang(display_fuel_pct() / 100.0f);
        const float itt_ang  = dial_ang((display_itt_c() - 200.0f) / 700.0f);

        for (uint32_t i = 0; i < part_count && i < kMaxParts; ++i) {
            Vec3 orig{parts[i].origin[0], parts[i].origin[1], parts[i].origin[2]};
            Mat3 lr = Mat3::identity();
            Vec3 lo{0.0f, 0.0f, 0.0f};
            switch (i) {
                case PART_MAIN_ROTOR: lr = Mat3::rot_y(use_mrotor); break;
                case PART_TAIL_ROTOR: lr = Mat3::rot_x(use_trotor); break;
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
                case PART_COPEDAL_LEFT: lo = {0.0f, 0.0f, use_pedal * 0.045f}; break;
                case PART_PEDAL_RIGHT:
                case PART_COPEDAL_RIGHT: lo = {0.0f, 0.0f, -use_pedal * 0.045f}; break;
                case PART_SWEPT_MAIN_DISC:
                    lr = Mat3::rot_x(use_dpitch * 0.45f).mul(Mat3::rot_z(-use_droll * 0.45f));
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
        if (turbine_running && !crashed) {
            fuel_pct = maxf(0.0f, fuel_pct - dt * (0.004f + 0.011f * (torque_pct / 100.0f)));
            if (fuel_pct <= 0.0001f) {
                fuel_pct = 0.0f;
                turbine_running = false;
                prev_turbine_running = false;
                fuel_exhausted = true;
                trig_sound_stop = true;
            }
        }
        low_rpm_warning = (!grounded && rotor_nr < 0.88f) || (turbine_running && collective > 0.45f && rotor_nr < 0.85f);
    }

    // Terrain-cliff & Jolt world-obstacle collision probes for main rotor perimeter, tail rotor, nose & cabin.
    void step_obstacle_and_rotor_probes(float dt, GroundQueryFn ground_fn, void* user,
                                        ObstacleRayFn obstacle_fn, void* obstacle_user,
                                        Vec3& io_force, Vec3& io_local_torque) {
        const Vec3 cg_world = basis.mul(Vec3{0.0f, 1.45f, 0.0f});
        const Vec3 hub_local{0.0f, 3.44f, 0.0f};
        const Vec3d hub_world = local_to_world(hub_local);
        auto apply_rotor_strike = [&](const Vec3& arm_world, const Vec3& push_n_in, float pen_m, bool is_tail, bool inner_disc) {
            Vec3 push_n = normalize(push_n_in);
            float closing = maxf(0.0f, -dot(vel, push_n));
            float tip_factor = clampf(rotor_nr, 0.10f, 1.15f);
            float intensity = clampf(0.28f + pen_m * 0.85f + closing * 0.08f, 0.20f, 1.0f) * tip_factor;

            // Realistic deflection bounce + positional pushback + angular kick around CG
            float bounce_dv = clampf(1.8f + closing * 0.55f + pen_m * 3.8f, 1.2f, 9.0f);
            vel += push_n * bounce_dv;
            if (pen_m > 0.02f) {
                float push_dist = minf(pen_m + 0.06f, 0.75f);
                pos.x += static_cast<double>(push_n.x * push_dist);
                pos.y += static_cast<double>(push_n.y * push_dist);
                pos.z += static_cast<double>(push_n.z * push_dist);
            }
            Vec3 kick_t = cross(arm_world - cg_world, push_n * (4200.0f * intensity));
            if (is_tail) {
                // Tail strike kicks nose aggressively in yaw
                io_local_torque.y += (arm_world.x >= 0.0f ? -1.0f : 1.0f) * 6500.0f * intensity;
            }
            io_local_torque += basis.mul_transpose(kick_t);

            if (rotor_nr > 0.10f) {
                float nr_droop = is_tail ? (0.08f * intensity) : ((inner_disc ? 0.24f : 0.14f) * intensity);
                rotor_nr = maxf(0.0f, rotor_nr - nr_droop);
                torque_pct = minf(120.0f, torque_pct + (is_tail ? 24.0f : 38.0f) * intensity);
                blade_slap = 1.0f;
                rotor_strike_timer = 1.8f;

                if (strike_cooldown <= 0.0f) {
                    trig_sound_strike = true;
                    last_strike_intensity = maxf(last_strike_intensity, intensity);
                    strike_cooldown = 0.25f;
                    rotor_damage += is_tail ? (0.35f * intensity) : ((inner_disc ? 0.85f : 0.45f) * intensity);

                    // Severe main rotor strike cuts turbine -> emergency autorotation!
                    bool severe = !is_tail && rotor_nr >= 0.35f
                        && (pen_m > 0.45f || inner_disc || rotor_damage >= 0.90f);
                    if (severe && turbine_running) {
                        turbine_running = false;
                        prev_turbine_running = false;
                        rotor_nr = maxf(0.0f, rotor_nr * 0.72f);
                        trig_sound_stop = true;
                    }
                    if (!crashed && (rotor_damage >= 2.2f || (pen_m > 1.8f && closing > 8.5f))) {
                        crashed = true;
                        crash_reason = is_tail
                            ? "Tail rotor strike (Backspace to recover)"
                            : "Main rotor strike (Backspace to recover)";
                        turbine_running = false;
                        collective = 0.0f;
                    }
                }
            }
        };

        // 1) Main rotor disc perimeter probes (terrain slopes/cliffs + staggered Jolt world rays)
        const uint32_t ray_parity = (obstacle_probe_phase++) & 1u;
        for (int k = 0; k < 8; ++k) {
            Vec3 radial_local{kCos8[k] * kMainRotorR, 0.0f, kSin8[k] * kMainRotorR};
            Vec3 rim_local = hub_local + radial_local;
            Vec3 arm_w = basis.mul(rim_local);
            Vec3d rim_w{pos.x + arm_w.x, pos.y + arm_w.y, pos.z + arm_w.z};

            if (ground_fn) {
                GroundSample gs = ground_fn(rim_w.x, rim_w.z, static_cast<float>(rim_w.y) + 3.0f, user);
                float pen = gs.ground_y - static_cast<float>(rim_w.y);
                if (pen > 0.0f) {
                    Vec3 radial_w = basis.mul(radial_local);
                    Vec3 push_n = normalize(Vec3{-radial_w.x * 0.55f, 1.0f, -radial_w.z * 0.55f});
                    apply_rotor_strike(arm_w, push_n, pen, false, pen > 0.55f);
                }
            }
            if (obstacle_fn && ((static_cast<uint32_t>(k) & 1u) == ray_parity) && (rotor_nr > 0.08f || !grounded)) {
                Vec3 dir_w = normalize(basis.mul(radial_local));
                ObstacleHit hit = obstacle_fn(hub_world, dir_w, kMainRotorR, obstacle_user);
                if (hit.hit) {
                    float pen = (1.0f - clampf(hit.fraction, 0.0f, 1.0f)) * kMainRotorR;
                    Vec3 nrm = (length(hit.normal) > 0.1f) ? hit.normal : (-dir_w);
                    apply_rotor_strike(arm_w, nrm, maxf(pen, 0.18f), false, hit.fraction < 0.78f);
                }
            }
        }

        // 2) Tail rotor probes (CAD center {0.26, 2.86, 5.42}, disc radius 0.88m)
        static constexpr Vec3 kTailProbes[2] = {
            {0.26f, 1.98f, 5.42f}, // Bottom blade tip
            {0.26f, 2.86f, 6.28f}, // Aft blade tip
        };
        for (int ti = 0; ti < 2; ++ti) {
            Vec3 arm_w = basis.mul(kTailProbes[ti]);
            Vec3d pw{pos.x + arm_w.x, pos.y + arm_w.y, pos.z + arm_w.z};
            if (ground_fn) {
                GroundSample gs = ground_fn(pw.x, pw.z, static_cast<float>(pw.y) + 3.0f, user);
                float pen = gs.ground_y - static_cast<float>(pw.y);
                if (pen > 0.0f) {
                    apply_rotor_strike(arm_w, Vec3{0.0f, 1.0f, 0.0f} - basis.c2 * 0.45f, pen, true, false);
                }
            }
        }
        if (obstacle_fn && (rotor_nr > 0.08f || !grounded)) {
            Vec3d tail_root = local_to_world({0.0f, 1.85f, 1.95f});
            Vec3 tail_span = basis.mul(Vec3{0.26f, 1.01f, 4.30f});
            float tail_len = length(tail_span);
            if (tail_len > 0.1f) {
                Vec3 tail_dir = tail_span * (1.0f / tail_len);
                ObstacleHit th = obstacle_fn(tail_root, tail_dir, tail_len, obstacle_user);
                if (th.hit) {
                    float pen = (1.0f - clampf(th.fraction, 0.0f, 1.0f)) * tail_len;
                    Vec3 nrm = (length(th.normal) > 0.1f) ? th.normal : (-tail_dir);
                    apply_rotor_strike(basis.mul(Vec3{0.26f, 2.86f, 5.42f}), nrm, maxf(pen, 0.15f), true, false);
                }
            }
        }

        // 3) Nose & cabin hull probes against steep cliffs/hillsides and solid Jolt world obstacles
        static constexpr Vec3 kHullProbes[4] = {
            { 0.00f, 1.15f, -2.15f}, // Nose
            {-0.95f, 1.35f, -0.35f}, // Port cabin shoulder
            { 0.95f, 1.35f, -0.35f}, // Starboard cabin shoulder
            { 0.00f, 2.35f, -0.15f}, // Upper cabin roof
        };
        for (int hi = 0; hi < 4; ++hi) {
            Vec3 arm_w = basis.mul(kHullProbes[hi]);
            Vec3d pw{pos.x + arm_w.x, pos.y + arm_w.y, pos.z + arm_w.z};
            if (ground_fn) {
                GroundSample gs = ground_fn(pw.x, pw.z, static_cast<float>(pw.y) + 3.0f, user);
                float pen = gs.ground_y - static_cast<float>(pw.y);
                if (pen > 0.0f) {
                    // Derive cliff/slope normal from local finite differences so steep hills deflect laterally!
                    float hx_p = ground_fn(pw.x + 0.5, pw.z, static_cast<float>(pw.y) + 4.0f, user).ground_y;
                    float hx_m = ground_fn(pw.x - 0.5, pw.z, static_cast<float>(pw.y) + 4.0f, user).ground_y;
                    float hz_p = ground_fn(pw.x, pw.z + 0.5, static_cast<float>(pw.y) + 4.0f, user).ground_y;
                    float hz_m = ground_fn(pw.x, pw.z - 0.5, static_cast<float>(pw.y) + 4.0f, user).ground_y;
                    Vec3 slope_n = normalize({-(hx_p - hx_m), 1.0f, -(hz_p - hz_m)});

                    Vec3 pt_vel = vel + cross(ang_vel, arm_w);
                    float closing = maxf(0.0f, -dot(pt_vel, slope_n));
                    float fn = pen * 28000.0f + closing * 5200.0f;
                    Vec3 f_imp = slope_n * fn;
                    io_force += f_imp;
                    io_local_torque += basis.mul_transpose(cross(arm_w - cg_world, f_imp));
                    if (pen > 0.08f) {
                        float push = minf(pen, 0.65f);
                        pos.x += static_cast<double>(slope_n.x * push);
                        pos.y += static_cast<double>(slope_n.y * push);
                        pos.z += static_cast<double>(slope_n.z * push);
                        if (closing > 0.5f) {
                            vel += slope_n * (closing * 1.28f);
                        }
                    }
                    if (closing > 1.2f && strike_cooldown <= 0.0f) {
                        trig_sound_strike = true;
                        last_strike_intensity = clampf(closing * 0.12f, 0.20f, 1.0f);
                        strike_cooldown = 0.25f;
                        rotor_strike_timer = maxf(rotor_strike_timer, 1.0f);
                    }
                    if (!crashed && closing > 10.5f) {
                        crashed = true;
                        crash_reason = "Terrain collision impact (Backspace to recover)";
                        turbine_running = false;
                        collective = 0.0f;
                    }
                }
            }
        }

        if (obstacle_fn && (!grounded || length(vel) > 0.8f)) {
            Vec3d cab_c = local_to_world({0.0f, 1.25f, -0.10f});
            struct CabinRay { Vec3 local_dir; float dist; };
            static constexpr CabinRay kCabRays[4] = {
                {{ 0.0f,  0.0f, -1.0f}, 2.20f}, // Nose forward
                {{-1.0f,  0.0f,  0.0f}, 1.20f}, // Port side
                {{ 1.0f,  0.0f,  0.0f}, 1.20f}, // Starboard side
                {{ 0.0f,  1.0f,  0.0f}, 1.65f}, // Roof upward
            };
            for (int ri = 0; ri < 4; ++ri) {
                Vec3 dir_w = normalize(basis.mul(kCabRays[ri].local_dir));
                ObstacleHit oh = obstacle_fn(cab_c, dir_w, kCabRays[ri].dist, obstacle_user);
                if (oh.hit) {
                    Vec3 nrm = (length(oh.normal) > 0.1f) ? normalize(oh.normal) : (-dir_w);
                    float pen = (1.0f - clampf(oh.fraction, 0.0f, 1.0f)) * kCabRays[ri].dist;
                    float closing = maxf(0.0f, -dot(vel, nrm));
                    float bounce = maxf(closing * 1.35f, 1.2f + pen * 3.0f);
                    vel += nrm * bounce;
                    float push = minf(pen + 0.08f, 0.70f);
                    pos.x += static_cast<double>(nrm.x * push);
                    pos.y += static_cast<double>(nrm.y * push);
                    pos.z += static_cast<double>(nrm.z * push);
                    Vec3 arm_w = dir_w * (kCabRays[ri].dist * clampf(oh.fraction, 0.2f, 1.0f));
                    io_local_torque += basis.mul_transpose(cross(arm_w, nrm * (2600.0f + closing * 420.0f)));
                    if (strike_cooldown <= 0.0f) {
                        trig_sound_strike = true;
                        last_strike_intensity = clampf(0.25f + closing * 0.10f, 0.25f, 1.0f);
                        strike_cooldown = 0.25f;
                        rotor_strike_timer = maxf(rotor_strike_timer, 1.1f);
                    }
                    if (!crashed && closing > 11.0f) {
                        crashed = true;
                        crash_reason = "Obstacle impact (Backspace to recover)";
                        turbine_running = false;
                        collective = 0.0f;
                    }
                }
            }
        }
        (void)dt;
    }

    void step_physics(float dt, GroundQueryFn ground_fn, void* user,
                      ObstacleRayFn obstacle_fn = nullptr, void* obstacle_user = nullptr) {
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

        // World obstacle & rotor-strike probes (main rotor rim, tail rotor, nose & cabin)
        step_obstacle_and_rotor_probes(dt, ground_fn, user, obstacle_fn, obstacle_user, force, local_torque);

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
