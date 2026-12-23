#pragma once
// RIDGE 10 Hang Glider — Authentic Weight-Shift Flight Physics, Soaring & Deploy State Machine.
// Pure freestanding C++20 (host-testable under ASan+UBSan, zero game-pointer dependencies).

#include "r10_math.h"
#include <stdint.h>

namespace r10 {

enum class GliderPhase : uint8_t {
    Stowed = 0u,
    Deploying = 1u,
    Flying = 2u,
};

struct GliderSettings {
    bool enabled = true;
    bool ridge_lift = true;
    bool thermals = true;
    bool show_hud = true;
    bool invert_pitch = false;
    bool default_first_person = false;
    bool deploy_diagnostics = false;
    float min_deploy_agl_m = 0.35f; // Low enough to deploy cleanly from a normal running jump
    float wind_speed_mps = 4.8f;    // Ambient valley breeze for hillside ridge lift
    float audio_volume = 0.85f;
};

struct GliderInput {
    float pitch_axis = 0.0f;  // +1 = W / stick up (pull bar in -> faster/dive); -1 = S / stick down (push out -> slow/flare)
    float roll_axis = 0.0f;   // +1 = D / stick right (bank right); -1 = A / stick left (bank left)
    bool speed_tuck = false;  // Sprint / Shift: tighter VG sail trim for fast penetration glide
    bool jump_held = false;
    bool jump_pressed = false; // Rising edge of native player.jump across any control scheme
    bool valid_record = false;
};

enum class DeployDiagnostic : uint8_t {
    WorldTick,
    WalkerMissing,
    Paused,
    InputMissing,
    JumpEdge,
    Disabled,
    NotControllingWalker,
    Riding,
    AvatarState,
    JoltInactive,
    JumpGrounded,
    JumpTakeoffGrace,
    JumpCooldown,
    JumpTerrainMissing,
    JumpClearance,
    Ready,
    JumpAccepted,
};
static_assert(static_cast<uint8_t>(DeployDiagnostic::JumpAccepted) < 32u);

struct DeployTrace {
    uint32_t seen = 0u;

    DeployDiagnostic pending[static_cast<uint8_t>(DeployDiagnostic::JumpAccepted) + 1u]{};
    uint8_t count = 0u;

    void record(DeployDiagnostic event) {
        const uint8_t index = static_cast<uint8_t>(event);
        if (index > static_cast<uint8_t>(DeployDiagnostic::JumpAccepted)) return;
        const uint32_t bit = 1u << index;
        if ((seen & bit) != 0u) return;
        seen |= bit;
        pending[count++] = event;
    }

    // The animated title screen steps a Walker too. Only a gameplay render
    // confirms that the pending events came from a playable world.
    template <typename Emit>
    void render(bool gameplay, Emit emit) {
        if (!gameplay) seen = 0u;
        else for (uint8_t i = 0u; i < count; ++i) emit(pending[i]);
        count = 0u;
    }
};

enum class DeployGate : uint8_t { Ineligible, TakeoffGrace, Cooldown, Clearance, Ready };

inline GliderInput read_walker_input(uintptr_t begin, uintptr_t end_or_count, int32_t index, uint32_t stride,
                                     float ref_cam_yaw, bool& previous_jump, bool vec_size_abi = false) {
    constexpr uint32_t kActionTailSize = 0x0Cu;
    GliderInput out{};
    if (stride < kActionTailSize || stride % alignof(float) != 0 || !is_aligned_user_ptr(begin, alignof(float))
        || index < 0) {
        return out;
    }
    uintptr_t count = 0u;
    if (vec_size_abi) {
        count = end_or_count;
    } else {
        if (!is_aligned_user_ptr(end_or_count, alignof(float)) || end_or_count <= begin) return out;
        const uintptr_t bytes = end_or_count - begin;
        if (bytes % stride != 0) return out;
        count = bytes / stride;
    }
    if (static_cast<uintptr_t>(index) >= count) return out;

    // Staging expanded the fields before the trailing movement and action values.
    const auto* actions = reinterpret_cast<const uint8_t*>(
        begin + static_cast<uintptr_t>(index) * stride + stride - kActionTailSize);
    float move_wx, move_wz;
    __builtin_memcpy(&move_wx, actions, sizeof(move_wx));
    __builtin_memcpy(&move_wz, actions + 4u, sizeof(move_wz));
    if (isfinite_f(move_wx) && isfinite_f(move_wz)) {
        const float sy = sinf_fast(ref_cam_yaw);
        const float cy = cosf_fast(ref_cam_yaw);
        out.pitch_axis = clampf(move_wx * sy - move_wz * cy, -1.0f, 1.0f);
        out.roll_axis = clampf(move_wx * cy + move_wz * sy, -1.0f, 1.0f);
    }
    out.speed_tuck = actions[8u] != 0u || actions[9u] != 0u;
    out.jump_held = actions[10u] != 0u;
    out.jump_pressed = out.jump_held && !previous_jump;
    previous_jump = out.jump_held;
    out.valid_record = true;
    return out;
}

struct GroundProbe {
    float terrain_y = 0.0f;
    float water_y = -1000.0f;
    Vec3 terrain_normal{0.0f, 1.0f, 0.0f};
    bool terrain_valid = false;
    bool water_valid = false;
    bool forward_blocked = false;
    float forward_hit_dist_m = 999.0f;
    Vec3 forward_hit_normal{0.0f, 1.0f, 0.0f};
};

struct GliderAudioEvents {
    bool trigger_deploy = false;
    bool trigger_touchdown = false;
    float airspeed_mps = 0.0f;
    float dive_factor = 0.0f;   // 0..1 high-speed cable hum
    float stall_factor = 0.0f;  // 0..1 sail luffing flutter
    bool active = false;
};

// Render-frame interpolated pose evaluated from (prev tick T-1, curr tick T, engine_alpha).
// Uses exact double-precision LERP + unit-quaternion SLERP matching Dirt Town's World::interpolate_for_render
// so the wing, swinging harness, chase/FP camera, and seated pilot move in zero-lag lockstep at any FPS.
struct GliderRenderPose {
    Vec3d pos{0.0, 0.0, 0.0};
    Mat3 basis{};
    Vec3 wing_scale{1.0f, 1.0f, 1.0f};
    Vec3 vel{0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float bank = 0.0f;
    float weight_pitch = 0.0f;
    float weight_roll = 0.0f;
    float deploy_t = 0.0f;
    float airspeed_mps = 0.0f;
    float agl_m = 0.0f;
    float lift_g = 1.0f;
    float stall_factor = 0.0f;
    float sail_billow_phase = 0.0f;
    bool active = false;
};

struct GliderState {
    // Physical RIDGE 10 wing constants (10.1 m span, 17.7 m^2 Dacron sail, 105 kg all-up mass)
    static constexpr float kWingspanM = 10.1f;
    static constexpr float kWingAreaM2 = 17.7f;
    static constexpr float kAspectRatio = (kWingspanM * kWingspanM) / kWingAreaM2; // ~5.76
    static constexpr float kAllUpMassKg = 105.0f;
    static constexpr float kAirDensity = 1.225f;
    static constexpr float kGravity = 9.81f;
    static constexpr float kDeployDurationSec = 0.38f;
    static constexpr float kStowGraceSec = 0.42f;
    static constexpr float kPilotFootDropM = 1.65f; // Distance from glider wing root to pilot boots below

    GliderPhase phase = GliderPhase::Stowed;
    float deploy_t = 0.0f;         // 0..1 smooth wing unfold progress
    float flight_time = 0.0f;      // Seconds since current deploy
    float stow_cooldown = 0.0f;    // Brief cooldown after stow so landing/release doesn't instantly redeploy

    // World kinematics of glider root (keel / wing center)
    Vec3d pos{0.0, 0.0, 0.0};
    Vec3 vel{0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;              // Dirt Town heading (+RIGHT clockwise from above, 0 = North -Z)
    float pitch = 0.0f;            // Wing nose attitude (+UP rad)
    float bank = 0.0f;             // Wing roll (+RIGHT wing down rad)
    float roll_rate = 0.0f;

    // Weight-shift pilot pendulum controls (smoothed [-1..+1])
    float weight_pitch = 0.0f;     // +1 = pulled in (dive/fast), -1 = pushed out (slow/flare)
    float weight_roll = 0.0f;      // +1 = shifted right (bank right), -1 = shifted left

    // Live aerodynamic telemetry (for HUD, audio, sail flex shader, and unit tests)
    float airspeed_mps = 0.0f;
    float vertical_speed_mps = 0.0f;
    float agl_m = 0.0f;
    float aoa_deg = 7.0f;
    float lift_g = 1.0f;           // Normal load factor (1.0 in steady glide)
    float ridge_lift_mps = 0.0f;
    float thermal_lift_mps = 0.0f;
    float stall_factor = 0.0f;     // 0..1 sail luff / stall onset
    float flare_factor = 0.0f;     // 0..1 ground-flare cushion active
    float sail_billow_phase = 0.0f;

    // Extended soaring telemetry (updated each fixed step, reset cleanly in reset_stowed())
    float last_ridge_lift_mps = 0.0f;
    float last_thermal_lift_mps = 0.0f;
    bool speed_tuck_active = false;
    float glide_ratio = 0.0f;      // Clamped [0..99.9]: horizontal groundspeed / sink rate (99.9 when climbing)
    float wind_speed_mps = 0.0f;   // Active ambient wind speed (m/s)
    float wind_dir_deg = 0.0f;     // Meteorological wind-from compass bearing in [0..360) deg (0=N, 90=E, 315=NW)

    // On-foot jump tracking (detects clean mid-air jump rising edge without hijacking normal jump)
    bool on_foot_deploy_ready = false;
    float airborne_time = 0.0f;
    float queued_jump_time = 0.0f;
    float ground_clearance_m = 0.0f;

    // Hand-off velocity written back to Walker when landing or stowing
    Vec3 stow_exit_vel{0.0f, 0.0f, 0.0f};
    bool just_stowed = false;
    bool landed_soft = false;

    // Previous fixed-tick (T-1) snapshot for engine-alpha render interpolation (matches World::interpolate_for_render)
    Vec3d prev_pos{0.0, 0.0, 0.0};
    Mat3 prev_basis{};
    Vec3 prev_vel{0.0f, 0.0f, 0.0f};
    float prev_yaw = 0.0f;
    float prev_pitch = 0.0f;
    float prev_bank = 0.0f;
    float prev_weight_pitch = 0.0f;
    float prev_weight_roll = 0.0f;
    float prev_deploy_t = 0.0f;
    float prev_airspeed_mps = 0.0f;
    float prev_agl_m = 0.0f;
    float prev_lift_g = 1.0f;
    float prev_stall_factor = 0.0f;
    float prev_sail_billow_phase = 0.0f;
    bool has_prev_pose = false;

    // Live interpolated render pose (updated once per render frame from Dirt Town's live render_interp_alpha)
    GliderRenderPose render_pose{};

    bool is_active() const { return phase != GliderPhase::Stowed; }

    static float bearing_deg_from_rad(float rad) {
        if (!isfinite_f(rad) || absf(rad) > 1e5f) return 0.0f;
        float d = wrap_pi(rad) * kRad2Deg;
        if (d < 0.0f) d += 360.0f;
        if (d >= 360.0f) d -= 360.0f;
        return d;
    }

    static float compute_glide_ratio(const Vec3& v) {
        const float horiz_spd = sqrtf_fast(v.x * v.x + v.z * v.z);
        if (v.y >= 0.0f) return 99.9f;
        const float sink_mps = -v.y;
        if (sink_mps <= 1e-4f) return 99.9f;
        return clampf(horiz_spd / sink_mps, 0.0f, 99.9f);
    }

    void snapshot_prev() {
        prev_pos = pos;
        prev_basis = world_basis();
        prev_vel = vel;
        prev_yaw = yaw;
        prev_pitch = pitch;
        prev_bank = bank;
        prev_weight_pitch = weight_pitch;
        prev_weight_roll = weight_roll;
        prev_deploy_t = deploy_t;
        prev_airspeed_mps = airspeed_mps;
        prev_agl_m = agl_m;
        prev_lift_g = lift_g;
        prev_stall_factor = stall_factor;
        prev_sail_billow_phase = sail_billow_phase;
        has_prev_pose = true;
    }

    void snap_prev_to_curr() {
        snapshot_prev();
        render_pose = eval_render_pose(1.0f);
    }

    void clear_on_foot_deploy() {
        on_foot_deploy_ready = false;
        airborne_time = 0.0f;
        queued_jump_time = 0.0f;
        ground_clearance_m = 0.0f;
    }

    void reset_stowed() {
        phase = GliderPhase::Stowed;
        deploy_t = 0.0f;
        flight_time = 0.0f;
        stow_cooldown = 0.0f;
        vel = {};
        pitch = 0.0f;
        bank = 0.0f;
        roll_rate = 0.0f;
        weight_pitch = 0.0f;
        weight_roll = 0.0f;
        airspeed_mps = 0.0f;
        vertical_speed_mps = 0.0f;
        agl_m = 0.0f;
        aoa_deg = 7.0f;
        lift_g = 1.0f;
        ridge_lift_mps = 0.0f;
        thermal_lift_mps = 0.0f;
        last_ridge_lift_mps = 0.0f;
        last_thermal_lift_mps = 0.0f;
        speed_tuck_active = false;
        glide_ratio = 0.0f;
        wind_speed_mps = 0.0f;
        wind_dir_deg = 0.0f;
        stall_factor = 0.0f;
        flare_factor = 0.0f;
        clear_on_foot_deploy();
        just_stowed = false;
        landed_soft = false;
        has_prev_pose = false;
        render_pose = {};
    }

    // Update on-foot airborne detector; returns true if player can deploy right now on jump_pressed.
    bool update_on_foot_can_deploy(
        bool on_foot_eligible,
        bool on_ground,
        float feet_agl_m,
        float vertical_vel_mps,
        const GliderInput& input,
        const GliderSettings& cfg,
        float dt,
        DeployGate* gate = nullptr) {
        just_stowed = false;
        landed_soft = false;
        if (stow_cooldown > 0.0f) stow_cooldown = maxf(0.0f, stow_cooldown - dt);
        if (!on_foot_eligible || on_ground || !cfg.enabled) {
            clear_on_foot_deploy();
            if (gate) *gate = DeployGate::Ineligible;
            return false;
        }
        ground_clearance_m = maxf(0.0f, feet_agl_m);
        airborne_time += dt;

        // Require takeoff grace as well as clearance so the initial Jump stays a normal jump.
        const bool past_takeoff = airborne_time >= 0.11f;
        const bool high_enough = (feet_agl_m >= cfg.min_deploy_agl_m) || (vertical_vel_mps < -1.5f && feet_agl_m >= 0.25f);
        on_foot_deploy_ready = stow_cooldown <= 0.0f && past_takeoff && high_enough;
        if (gate) {
            *gate = on_foot_deploy_ready ? DeployGate::Ready
                : stow_cooldown > 0.0f ? DeployGate::Cooldown
                : !past_takeoff ? DeployGate::TakeoffGrace : DeployGate::Clearance;
        }
        // Never queue takeoff itself. Retain an airborne tap briefly while the
        // grace and clearance checks catch up, without bypassing either one.
        queued_jump_time = maxf(0.0f, queued_jump_time - dt);
        if (stow_cooldown > 0.0f) queued_jump_time = 0.0f;
        else if (input.jump_pressed && airborne_time > dt) queued_jump_time = 0.10f;
        if (!on_foot_deploy_ready || (!input.jump_pressed && queued_jump_time <= 0.0f)) return false;
        queued_jump_time = 0.0f;
        return true;
    }

    // Deploy RIDGE 10 smoothly around the airborne player's current position, velocity & facing yaw.
    void begin_deploy(const Vec3d& walker_feet_pos, const Vec3& walker_vel, float facing_yaw, GliderAudioEvents& ev) {
        clear_on_foot_deploy();
        phase = GliderPhase::Deploying;
        deploy_t = 0.0f;
        flight_time = 0.0f;
        just_stowed = false;
        landed_soft = false;

        yaw = wrap_pi(facing_yaw);
        // Place glider wing root cleanly 1.68 m above the pilot's feet so pilot drops smoothly into harness
        pos = {walker_feet_pos.x, walker_feet_pos.y + 1.68, walker_feet_pos.z};

        const Vec3 fwd{sinf_fast(yaw), 0.0f, -cosf_fast(yaw)};
        const float horiz_spd = sqrtf_fast(walker_vel.x * walker_vel.x + walker_vel.z * walker_vel.z);
        // Guarantee a brisk, satisfying initial airspeed catch (~10.5 m/s) even from a standing jump off a ridge!
        const float init_fwd_spd = maxf(horiz_spd, 10.5f);
        Vec3 launch_dir = fwd;
        if (horiz_spd > 2.5f) {
            const Vec3 vdir = normalize_or({walker_vel.x, 0.0f, walker_vel.z}, fwd);
            if (dot(vdir, fwd) > 0.2f) {
                launch_dir = normalize_or(lerpv(fwd, vdir, 0.45f), fwd);
                yaw = atan2f_fast(launch_dir.x, -launch_dir.z);
            }
        }
        // Arrest steep falling velocity gently on canopy inflation (realistic fabric air-catch)
        const float caught_vy = clampf(walker_vel.y * 0.35f + 0.85f, -3.2f, 2.2f);
        vel = {launch_dir.x * init_fwd_spd, caught_vy, launch_dir.z * init_fwd_spd};
        pitch = clampf(atan2f_fast(caught_vy, init_fwd_spd) * 0.45f, -0.22f, 0.16f);
        bank = 0.0f;
        roll_rate = 0.0f;
        weight_pitch = 0.0f;
        weight_roll = 0.0f;
        airspeed_mps = length(vel);
        vertical_speed_mps = vel.y;
        lift_g = 1.0f;
        ridge_lift_mps = 0.0f;
        thermal_lift_mps = 0.0f;
        last_ridge_lift_mps = 0.0f;
        last_thermal_lift_mps = 0.0f;
        speed_tuck_active = false;
        glide_ratio = compute_glide_ratio(vel);
        wind_speed_mps = 0.0f;
        wind_dir_deg = 0.0f;
        stall_factor = 0.0f;
        flare_factor = 0.0f;
        snap_prev_to_curr();
        ev.trigger_deploy = true;
    }

    // Deterministic gentle sunlit thermal field (produces occasional wide soaring columns over open terrain).
    static float sample_thermal_mps(double wx, double wz, float agl, bool enabled) {
        if (!enabled || agl < 4.0f || agl > 240.0f) return 0.0f;
        // 190 m cell grid with smooth cosine domes
        const float gx = static_cast<float>(wx) * (kTwoPi / 190.0f);
        const float gz = static_cast<float>(wz) * (kTwoPi / 190.0f);
        const float wave = sinf_fast(gx + 0.7f * sinf_fast(gz * 0.5f)) * cosf_fast(gz - 0.5f * cosf_fast(gx * 0.5f));
        const float core = smoothstep(0.58f, 0.96f, wave);
        const float alt_env = smoothstep(4.0f, 18.0f, agl) * (1.0f - smoothstep(170.0f, 240.0f, agl));
        return core * alt_env * 2.4f;
    }

    void stow_now(bool soft_landing, const Vec3& exit_v, GliderAudioEvents& ev) {
        phase = GliderPhase::Stowed;
        deploy_t = 0.0f;
        stow_cooldown = 0.32f;
        speed_tuck_active = false;
        just_stowed = true;
        landed_soft = soft_landing;
        stow_exit_vel = exit_v;
        ev.trigger_touchdown = true;
        ev.active = false;
    }

    // Main aerodynamic & state step (dt in seconds, typically 1/60s).
    void step(const GliderInput& raw_in, const GroundProbe& probe, const GliderSettings& cfg, float dt, GliderAudioEvents& ev) {
        ev = {};
        just_stowed = false;
        landed_soft = false;
        if (phase == GliderPhase::Stowed) return;

        dt = clampf(dt, 0.001f, 0.05f);
        flight_time += dt;

        // Deploy animation ramp (0 -> 1 over 0.38s)
        if (phase == GliderPhase::Deploying) {
            deploy_t = minf(1.0f, deploy_t + dt / kDeployDurationSec);
            if (deploy_t >= 1.0f) phase = GliderPhase::Flying;
        }

        // Manual mid-air stow when pressing Jump again (after deploy grace period)
        if (flight_time >= kStowGraceSec && raw_in.jump_pressed) {
            const Vec3 exit_v{
                clampf(vel.x, -16.0f, 16.0f),
                clampf(vel.y, -10.0f, 6.0f),
                clampf(vel.z, -16.0f, 16.0f),
            };
            stow_now(false, exit_v, ev);
            return;
        }

        // Smooth pilot weight-shift inputs (feels physical — like shifting body mass on a hang strap)
        const float pitch_cmd = clampf(cfg.invert_pitch ? -raw_in.pitch_axis : raw_in.pitch_axis, -1.0f, 1.0f);
        const float roll_cmd = clampf(raw_in.roll_axis, -1.0f, 1.0f);
        weight_pitch += (pitch_cmd - weight_pitch) * damp_factor(6.5f, dt);
        weight_roll  += (roll_cmd  - weight_roll)  * damp_factor(7.0f, dt);

        // Compute AGL & ambient wind/lift environment
        const float pilot_feet_y = static_cast<float>(pos.y) - kPilotFootDropM;
        agl_m = probe.terrain_valid ? maxf(0.0f, pilot_feet_y - probe.terrain_y) : 25.0f;

        // Ambient steady valley breeze blowing from NW (+0.707, 0, +0.707 -> SE)
        const float eff_wind_spd = (cfg.ridge_lift && cfg.wind_speed_mps > 0.0f) ? cfg.wind_speed_mps : 0.0f;
        const Vec3 wind_vel{0.7071f * eff_wind_spd, 0.0f, 0.7071f * eff_wind_spd};
        wind_speed_mps = eff_wind_spd;
        // Meteorological wind-from bearing (0=N, 90=E, 180=S, 270=W): breeze moving SE (+X,+Z) blows FROM NW (315 deg).
        wind_dir_deg = (eff_wind_spd > 0.01f) ? bearing_deg_from_rad(atan2f_fast(-wind_vel.x, wind_vel.z)) : 0.0f;

        // Hillside ridge updraft: wind blowing into an upslope terrain face creates smooth rising air
        ridge_lift_mps = 0.0f;
        if (cfg.ridge_lift && probe.terrain_valid) {
            // Upwind slope normal opposes wind horizontal direction: dot(wind, -n_horiz) > 0 means windward slope!
            const float upslope = -(wind_vel.x * probe.terrain_normal.x + wind_vel.z * probe.terrain_normal.z);
            if (upslope > 0.05f) {
                const float height_decay = expf_fast(-agl_m / 42.0f);
                ridge_lift_mps = clampf(upslope * 1.45f * height_decay, 0.0f, 5.2f);
            }
        }
        thermal_lift_mps = sample_thermal_mps(pos.x, pos.z, agl_m, cfg.thermals);
        last_ridge_lift_mps = ridge_lift_mps;
        last_thermal_lift_mps = thermal_lift_mps;
        const float updraft_y = ridge_lift_mps + thermal_lift_mps;

        // Wing roll dynamics (weight-shift bank up to +/- 52 deg, with mild dihedral self-leveling)
        constexpr float kMaxBankRad = 52.0f * kDeg2Rad;
        const float target_bank = weight_roll * kMaxBankRad;
        const float bank_resp = raw_in.speed_tuck ? 5.2f : 4.2f;
        const float prev_bank = bank;
        bank += (target_bank - bank) * damp_factor(bank_resp, dt);
        bank = clampf(bank, -kMaxBankRad, kMaxBankRad);
        roll_rate = (bank - prev_bank) / dt;

        // Coordinated bank-to-turn yaw rate: r = g * tan(bank) / V_eff
        const float horiz_spd = sqrtf_fast(vel.x * vel.x + vel.z * vel.z);
        const float v_turn = maxf(horiz_spd, 8.5f);
        const float turn_rate = clampf((kGravity * tanf_fast(bank)) / v_turn, -1.65f, 1.65f);
        yaw = wrap_pi(yaw + turn_rate * dt);

        // Relative airspeed vector (relative to moving airmass)
        const Vec3 air_vel{vel.x - wind_vel.x * 0.25f, vel.y - updraft_y, vel.z - wind_vel.z * 0.25f};
        const Vec3 fwd_h{sinf_fast(yaw), 0.0f, -cosf_fast(yaw)};
        const float v_fwd_air = maxf(0.5f, air_vel.x * fwd_h.x + air_vel.z * fwd_h.z);
        const float speed_air = maxf(1.0f, length(air_vel));
        airspeed_mps = speed_air;

        // Weight-shift target pitch & glide polar:
        //   weight_pitch =  0 (neutral trim):  target airspeed ~12.2 m/s (best glide L/D ~11.5:1)
        //   weight_pitch = +1 (pull bar in):   nose pitches down, accelerates to 22-26 m/s
        //   weight_pitch = -1 (push bar out):  nose pitches up, slows to min-sink (~9.2 m/s),
        //                                      flare cushion near ground, or gentle stall buffet high up!
        speed_tuck_active = raw_in.speed_tuck;
        const float vg_bonus = speed_tuck_active ? 1.0f : 0.0f;
        // Authentic flex-wing weight-shift AoA:
        //   trim (0):    6.2 deg -> CL ~ 0.62 -> 1.0 G @ 12.2 m/s, L/D ~ 11:1
        //   pull in (+1): 1.0 deg -> CL ~ 0.22 -> fast 21-24 m/s dive (-15 deg pitch)
        //   push out (-1): 11.4 deg -> CL ~ 1.02 -> slow min-sink / flare
        const float trim_alpha_deg = 6.2f - 5.2f * weight_pitch - 0.8f * vg_bonus;
        // Extra flare push-out authority close to ground (AGL < 3.5 m) when pulling back
        const float near_ground = 1.0f - smoothstep(0.4f, 3.8f, agl_m);
        flare_factor = (weight_pitch < -0.25f) ? (near_ground * smoothstep(-0.25f, -0.90f, weight_pitch)) : 0.0f;
        const float eff_alpha_deg = clampf(trim_alpha_deg + flare_factor * 4.5f, 0.6f, 17.5f);
        aoa_deg = eff_alpha_deg;

        // Soft stall onset when pushing bar all the way out at low airspeed (< 8.3 m/s) away from ground
        const float low_spd_stall = smoothstep(8.6f, 6.4f, speed_air) * (1.0f - 0.65f * near_ground);
        const float high_aoa_stall = smoothstep(13.2f, 17.0f, eff_alpha_deg);
        stall_factor = clampf(maxf(low_spd_stall, high_aoa_stall * (1.0f - 0.5f * flare_factor)), 0.0f, 1.0f);

        // Aerodynamic lift & drag coefficients (realistic sport flex-wing polar)
        const float alpha_rad = eff_alpha_deg * kDeg2Rad;
        // Lift slope dCL/dalpha ~ 4.4 / rad, CL0 ~ 0.14, soft peak around 1.28 then gentle mush
        float cl = 0.14f + 4.45f * alpha_rad;
        if (eff_alpha_deg > 12.8f) {
            const float over = eff_alpha_deg - 12.8f;
            cl = maxf(0.68f, 1.13f - 0.07f * over);
        }
        // Ground effect within ~6 m AGL reduces induced drag & boosts lift slightly
        const float ge = 1.0f - smoothstep(0.2f, 6.5f, agl_m);
        cl *= (1.0f + 0.12f * ge + 0.14f * flare_factor);

        // Parasitic drag CD0 + induced drag CL^2 / (pi * e * AR)
        const float cd0 = 0.022f - 0.004f * vg_bonus + 0.026f * stall_factor;
        const float oswald_e = 0.82f;
        const float cd_ind = (cl * cl) / (kPi * oswald_e * kAspectRatio) * (1.0f - 0.34f * ge);
        const float cd = cd0 + cd_ind + 0.065f * flare_factor;

        // Dynamic pressure q = 0.5 * rho * V^2 (scaled by deploy unfold factor)
        const float deploy_wing = smoothstep(0.0f, 0.85f, deploy_t);
        const float q = 0.5f * kAirDensity * speed_air * speed_air;
        const float lift_N = q * kWingAreaM2 * cl * (0.55f + 0.45f * deploy_wing);
        const float drag_N = q * kWingAreaM2 * cd;

        // Flight path angle gamma relative to airmass
        const float gamma = atan2f_fast(air_vel.y, v_fwd_air);
        const float cg = cosf_fast(gamma);
        const float sg = sinf_fast(gamma);
        const float cb = cosf_fast(bank);

        // Longitudinal & vertical accelerations in heading plane:
        //   Tangential gravity (-g * sin(gamma)) converts dive altitude directly into forward airspeed!
        const float lift_accel = clampf(lift_N / kAllUpMassKg, 0.0f, 26.0f);
        const float drag_accel = clampf(drag_N / kAllUpMassKg, 0.0f, 18.0f);
        lift_g = clampf(lift_accel / kGravity, 0.25f, 2.6f);

        float a_fwd = -kGravity * sg - drag_accel * cg;
        float a_y   =  lift_accel * cg * cb - drag_accel * sg - kGravity;

        // Pitch-speed energy coupling (pulling bar in dives & accelerates smoothly to 20-25 m/s;
        // pushing out bleeds airspeed cleanly into minimum sink or ground flare!)
        const float target_v_fwd = 12.2f + 10.8f * maxf(0.0f, weight_pitch) + 3.5f * vg_bonus
                                 - 3.4f * maxf(0.0f, -weight_pitch) - 2.8f * flare_factor;
        const float v_err = target_v_fwd - v_fwd_air;
        a_fwd += clampf(v_err * 0.95f, -4.5f, 5.5f);

        // Vertical phugoid damping: tracks true polar sink rate (-V * CD / CL) + updraft + dive/flare trim.
        // Flare cushions sink rate smoothly toward a gentle touchdown (-0.55 m/s) without floating indefinitely.
        const float steady_sink = -speed_air * (cd / maxf(cl * maxf(cb, 0.35f), 0.25f));
        const float flare_cushion = flare_factor * smoothstep(8.2f, 14.0f, speed_air) * maxf(0.0f, -vel.y - 0.55f) * 1.4f;
        const float desired_vy = steady_sink + updraft_y
                               - 3.8f * maxf(0.0f, weight_pitch) * smoothstep(8.0f, 18.0f, speed_air)
                               + flare_cushion
                               - 2.4f * stall_factor;
        a_y += clampf((desired_vy - vel.y) * 2.15f, -7.5f, 7.5f);

        // Integrate speed in heading-aligned frame and damp only lateral sideslip (keel weathercock stability)
        const float new_v_fwd = clampf(v_fwd_air + a_fwd * dt, 4.8f, 29.0f);
        const float new_vy = clampf(vel.y + a_y * dt, -14.0f, 8.5f);
        const Vec3 right_h{cosf_fast(yaw), 0.0f, sinf_fast(yaw)};
        const float v_lat = air_vel.x * right_h.x + air_vel.z * right_h.z;
        const float new_v_lat = v_lat * (1.0f - damp_factor(8.0f, dt));

        vel.x = fwd_h.x * new_v_fwd + right_h.x * new_v_lat + wind_vel.x * 0.25f;
        vel.y = new_vy;
        vel.z = fwd_h.z * new_v_fwd + right_h.z * new_v_lat + wind_vel.z * 0.25f;
        vertical_speed_mps = vel.y;
        airspeed_mps = length(vel);
        glide_ratio = compute_glide_ratio(vel);

        // Visual wing pitch attitude = flight path angle + angle of attack offset + gentle stall nose-drop
        const float flight_gamma = atan2f_fast(vel.y, maxf(new_v_fwd, 4.0f));
        const float target_pitch = clampf(
            flight_gamma + (eff_alpha_deg - 7.5f) * kDeg2Rad * 0.65f - stall_factor * 0.14f,
            -0.58f, 0.34f);
        pitch += (target_pitch - pitch) * damp_factor(6.5f, dt);

        // Advance world position
        pos.x += static_cast<double>(vel.x * dt);
        pos.y += static_cast<double>(vel.y * dt);
        pos.z += static_cast<double>(vel.z * dt);

        sail_billow_phase += dt * (2.5f + airspeed_mps * 0.35f + stall_factor * 14.0f);
        if (sail_billow_phase > 1000.0f) sail_billow_phase -= 1000.0f;

        // 1) Water splashdown -> cleanly stow glider into Dirt Town swimming!
        const float new_feet_y = static_cast<float>(pos.y) - kPilotFootDropM;
        if (probe.water_valid && new_feet_y <= probe.water_y + 0.15f) {
            const Vec3 splash_v{
                clampf(vel.x * 0.45f, -6.0f, 6.0f),
                clampf(vel.y * 0.35f, -4.0f, 1.0f),
                clampf(vel.z * 0.45f, -6.0f, 6.0f),
            };
            stow_now(true, splash_v, ev);
            return;
        }

        // 2) Terrain foot touchdown (after brief deploy clearance grace) -> smooth running foot landing!
        if (probe.terrain_valid) {
            agl_m = maxf(0.0f, new_feet_y - probe.terrain_y);
            if (flight_time >= 0.25f && new_feet_y <= probe.terrain_y + 0.22f && vel.y <= 0.4f) {
                pos.y = static_cast<double>(probe.terrain_y + kPilotFootDropM);
                // Preserve satisfying forward run-out momentum, bounded safe so player never ragdolls on touchdown
                const float run_scale = (flare_factor > 0.3f) ? 0.45f : 0.58f;
                const Vec3 run_v{
                    clampf(vel.x * run_scale, -7.2f, 7.2f),
                    0.0f,
                    clampf(vel.z * run_scale, -7.2f, 7.2f),
                };
                stow_now(true, run_v, ev);
                return;
            }
        }

        // 3) Forward obstacle impact (cliff wall / building / tree trunk) -> safe deflect/stow!
        // plugin_main.cpp reports inner raycast hits (<= 2.2 m) at 1.5 m and outer warning hits (<= 4.5 m) at 3.5 m.
        // Trigger impact/scrape strictly at <= 1.65 m so 1.5 m inner hits execute reliably while 3.5 m ridge-soaring stays smooth.
        if (probe.forward_blocked && probe.forward_hit_dist_m <= 1.65f) {
            const Vec3 hit_n = normalize_or(probe.forward_hit_normal, -normalize_or(vel, fwd_h));
            const float vn = dot(vel, hit_n);
            if (vn < -4.2f) {
                // Hard head-on obstacle collision -> stow cleanly with mild bounce back
                const Vec3 bounce_v{
                    clampf(hit_n.x * 3.0f, -5.0f, 5.0f),
                    clampf(vel.y * 0.3f, -3.5f, 1.5f),
                    clampf(hit_n.z * 3.0f, -5.0f, 5.0f),
                };
                stow_now(false, bounce_v, ev);
                return;
            }
            // Glancing scrape: slide smoothly along obstacle normal
            if (vn < 0.0f) {
                vel = vel - hit_n * (vn * 1.15f);
                pos.x += static_cast<double>(hit_n.x * 0.15f);
                pos.z += static_cast<double>(hit_n.z * 0.15f);
                vertical_speed_mps = vel.y;
                airspeed_mps = length(vel);
                glide_ratio = compute_glide_ratio(vel);
            }
        }

        // Populate continuous audio telemetry
        ev.active = true;
        ev.airspeed_mps = airspeed_mps;
        ev.dive_factor = smoothstep(14.5f, 24.5f, airspeed_mps);
        ev.stall_factor = stall_factor;
    }

    // Current glider world rotation basis (+X right, +Y up, -Z forward).
    Mat3 world_basis() const {
        return basis_from_ypb(yaw, pitch, bank);
    }

    // Smooth wing unfold scale for an arbitrary deploy_t in [0..1] (0.20 -> 1.0 along span X, 0.70 -> 1.0 along Z).
    static Vec3 wing_deploy_scale_for(float t) {
        const float u = smoothstep(0.0f, 1.0f, t);
        // Overshoot-free crisp pneumatic unfold
        const float sx = lerpf(0.20f, 1.0f, u);
        const float sy = lerpf(0.68f, 1.0f, u);
        const float sz = lerpf(0.70f, 1.0f, u);
        return {sx, sy, sz};
    }

    Vec3 wing_deploy_scale() const {
        return wing_deploy_scale_for(deploy_t);
    }

    // Evaluate smooth render pose at Dirt Town's live engine interpolation alpha in [0..1].
    // Mirrors Dirt Town's 3.0 m/tick (d2 > 9.0) snap guard so large teleports never streak across frames.
    GliderRenderPose eval_render_pose(float engine_alpha) const {
        GliderRenderPose rp{};
        rp.active = is_active();
        if (!rp.active) return rp;

        const Mat3 curr_basis = world_basis();
        const float a = clampf(engine_alpha, 0.0f, 1.0f);
        const Vec3 delta = pos - prev_pos;
        const bool snap = (!has_prev_pose) || (a >= 1.0f) || (length_sq(delta) > 9.0f);
        if (snap) {
            rp.pos = pos;
            rp.basis = curr_basis;
            rp.vel = vel;
            rp.yaw = yaw;
            rp.pitch = pitch;
            rp.bank = bank;
            rp.weight_pitch = weight_pitch;
            rp.weight_roll = weight_roll;
            rp.deploy_t = deploy_t;
            rp.wing_scale = wing_deploy_scale_for(deploy_t);
            rp.airspeed_mps = airspeed_mps;
            rp.agl_m = agl_m;
            rp.lift_g = lift_g;
            rp.stall_factor = stall_factor;
            rp.sail_billow_phase = sail_billow_phase;
            return rp;
        }

        rp.pos = lerp_vec3d(prev_pos, pos, a);
        rp.basis = mat3_slerp(prev_basis, curr_basis, a);
        rp.vel = lerpv(prev_vel, vel, a);
        rp.yaw = lerp_angle(prev_yaw, yaw, a);
        rp.pitch = lerpf(prev_pitch, pitch, a);
        rp.bank = lerpf(prev_bank, bank, a);
        rp.weight_pitch = lerpf(prev_weight_pitch, weight_pitch, a);
        rp.weight_roll = lerpf(prev_weight_roll, weight_roll, a);
        rp.deploy_t = lerpf(prev_deploy_t, deploy_t, a);
        rp.wing_scale = wing_deploy_scale_for(rp.deploy_t);
        rp.airspeed_mps = lerpf(prev_airspeed_mps, airspeed_mps, a);
        rp.agl_m = lerpf(prev_agl_m, agl_m, a);
        rp.lift_g = lerpf(prev_lift_g, lift_g, a);
        rp.stall_factor = lerpf(prev_stall_factor, stall_factor, a);
        float target_phase = sail_billow_phase;
        if (target_phase < prev_sail_billow_phase) target_phase += 1000.0f;
        rp.sail_billow_phase = lerpf(prev_sail_billow_phase, target_phase, a);
        if (rp.sail_billow_phase >= 1000.0f) rp.sail_billow_phase -= 1000.0f;
        return rp;
    }

    void update_render_pose(float engine_alpha) {
        render_pose = eval_render_pose(engine_alpha);
    }
};

// Pure-math soaring variometer signal mapper ready for audio oscillator synthesis.
//   climb_mps >= +0.15 m/s  : rising lift tone (620..1500 Hz) with rhythmic beep cadence (1.5..6.5 Hz)
//   -2.0 < climb_mps < +0.15: silent deadband so steady trim glide stays quiet
//   climb_mps <= -2.0 m/s   : continuous low sink tone (360..180 Hz, out_duty_hz = 0)
inline void compute_vario_signal(float climb_mps, float& out_freq_hz, float& out_duty_hz) {
    if (!isfinite_f(climb_mps)) {
        out_freq_hz = 0.0f;
        out_duty_hz = 0.0f;
        return;
    }
    if (climb_mps >= 0.15f) {
        const float t = clampf((climb_mps - 0.15f) / 4.85f, 0.0f, 1.0f);
        out_freq_hz = lerpf(620.0f, 1500.0f, t);
        out_duty_hz = lerpf(1.5f, 6.5f, t);
    } else if (climb_mps <= -2.0f) {
        const float t = clampf((-climb_mps - 2.0f) / 6.0f, 0.0f, 1.0f);
        out_freq_hz = lerpf(360.0f, 180.0f, t);
        out_duty_hz = 0.0f;
    } else {
        out_freq_hz = 0.0f;
        out_duty_hz = 0.0f;
    }
}

} // namespace r10
