#pragma once
// Freestanding powertrain, CVT, multi-gear powershift, hydrostatic load-sense governor,
// and turbocharger simulation for Dirt Town vehicles.
// Zero CRT/STL dependency — designed to share 1:1 between the Engine Sound Lab and native Dirt Town mods.

#include "dt_engine_math.h"
#include <stdint.h>

namespace dt_eng {

enum class GearMode : uint32_t {
    Neutral = 0,
    Low = 1,
    High = 2,
    Reverse = 3,
    Count = 4,
};

enum class DrivetrainMode : uint32_t {
    Cvt = 0,                 // Centrifugal clutch + continuous belt (UTV, Snowmobile)
    PowershiftAuto = 1,      // Stepped gears + optional torque converter stall (Hauler, Loader, Truck, Bandvagn, Dirtbike)
    HydrostaticGovernor = 2, // Governed working RPM + hydraulic load-sense surge/lug (Dozer, Excavator)
};

enum class RunningGear : uint32_t {
    Wheels = 0, // Pneumatic tires (motorcycle, UTV, buggy, pickup, loader, hauler)
    Tracks = 1, // Tracked undercarriage (steel crawler tracks or rubber belt tracks)
};

// Generalized ground-contact class shared across Engine Sounds and Vehicle Framework.
// Values match DtEngineContactKind in sdk/dt_engine_sounds_api.h 1:1.
enum class ContactKind : uint32_t {
    Auto = 0,         // Resolve from EngineConfig::default_contact / running_gear
    MotoTires = 1,    // Narrow lightweight 2-wheel knobby dirt/gravel tires
    OffroadTires = 2, // 4-wheel knobby UTV / Baja Buggy / 4x4 pickup tires
    HeavyTires = 3,   // Heavy pneumatic skidsteer / loader / hauler / tractor tires
    RubberTracks = 4, // Articulated rubber belt tracks (Bandvagn, Snowmobile, rubber CTL)
    SteelTracks = 5,  // Heavy steel grouser crawler tracks (Dozer, Excavator, steel CTL)
    None = 6,         // No rolling ground contact (paved, airborne, dyno, rotorcraft)
};

inline bool is_tracked_contact(ContactKind k) {
    return k == ContactKind::RubberTracks || k == ContactKind::SteelTracks;
}

inline bool is_wheeled_contact(ContactKind k) {
    return k == ContactKind::MotoTires || k == ContactKind::OffroadTires || k == ContactKind::HeavyTires;
}

inline RunningGear running_gear_for_contact(ContactKind k) {
    return is_tracked_contact(k) ? RunningGear::Tracks : RunningGear::Wheels;
}

inline ContactKind resolve_default_contact(ContactKind def_k, RunningGear gear) {
    if (def_k != ContactKind::Auto) return def_k;
    return (gear == RunningGear::Tracks) ? ContactKind::SteelTracks : ContactKind::OffroadTires;
}

struct EngineConfig {
    float idle_rpm = 1150.0f;
    float mid_anchor_rpm = 3600.0f;
    float high_anchor_rpm = 7200.0f;
    float redline_rpm = 7950.0f;
    float crank_rpm = 420.0f;
    float cvt_engage_rpm = 2150.0f;    // CVT engage RPM, torque-converter stall RPM, or governor work RPM
    float cvt_shift_rpm = 6700.0f;     // CVT shift target RPM, or governor max load-sense RPM
    float top_speed_mps = 34.0f;       // Top speed in High range
    float max_boost_psi = 14.5f;       // 0.0 for naturally aspirated engines
    float turbo_spool_rate = 5.5f;
    float spool_up_rate = 9.5f;        // Free-rev / spool-up inertia responsiveness
    float engine_brake_rate = 3.2f;
    bool has_cvt = true;
    bool has_turbo = true;

    // Multi-gear powershift & hydrostatic governor extensions (defaults stay UTV CVT-compatible)
    DrivetrainMode drivetrain = DrivetrainMode::Cvt;
    int32_t num_gears = 4;
    float gear_ratios[6] = {6.0f, 3.4f, 2.0f, 1.1f, 0.85f, 0.70f};
    float shift_up_frac = 0.92f;       // Upshift trigger fraction of redline_rpm
    float shift_cut_s = 0.18f;         // Fuel/clutch dip duration during upshift
    float load_rpm_surge = 450.0f;     // Hydrostatic load-sense governor surge RPM (Dozer/Excavator)

    // Ground contact / undercarriage differentiation
    RunningGear running_gear = RunningGear::Wheels;
    ContactKind default_contact = ContactKind::Auto;
    float surface_full_speed_mps = 0.0f; // <= 0 uses contact-class curve derived from top_speed_mps
    float surface_gain_scale = 1.0f;     // Per-vehicle trim multiplier on top of contact-class base gain
};

struct EngineControls {
    float throttle = 0.0f;             // [0..1]
    float brake = 0.0f;                // [0..1]
    float external_load = 0.20f;       // [0..1] hill grade / mud / hydraulic dig/push resistance
    float surface_gravel = 0.85f;      // [0..1] loose gravel/dirt tire or track scrub factor
    GearMode gear = GearMode::High;
    bool cab_camera = false;
    bool trig_ignition = false;
    bool trig_bov = false;             // Manual blow-off test
    bool auto_start_on_throttle = true;
    int32_t running_gear_override = -1;            // -1 = auto, 0 = Wheels, 1 = Tracks
    ContactKind contact_override = ContactKind::Auto; // Explicit live contact override
};

struct EngineState {
    EngineConfig cfg{};

    // Running state
    bool running = false;
    bool cranking = false;
    float crank_timer = 0.0f;
    float rpm = 0.0f;
    float smoothed_throttle = 0.0f;
    float prev_throttle = 0.0f;
    float prev_ext_load = 0.0f;
    float engine_load = 0.0f;          // [0..1] effective combustion load
    float overrun_amount = 0.0f;       // [0..1] closed-throttle decel pumping/burble
    float boost_psi = 0.0f;            // [-4..max_boost_psi] (negative = intake vacuum)
    float turbo_spool = 0.0f;          // [0..1] normalized compressor speed
    float speed_mps = 0.0f;            // Simulated ground speed
    float cvt_ratio = 0.0f;            // [0..1] CVT ratio or normalized gear progress
    float belt_load = 0.0f;            // [0..1] CVT / driveline / hydraulic whine intensity
    int32_t current_gear = 1;          // Active forward gear [1..num_gears] for PowershiftAuto
    float shift_cut_timer = 0.0f;      // Active torque/fuel cut window during gear shift
    float shift_cooldown = 0.0f;       // Debounce between consecutive gear shifts
    float lug_droop_rpm = 0.0f;        // Transient RPM dip when heavy load suddenly bites
    float rev_cut_timer = 0.0f;
    float limiter_phase = 0.0f;

    // One-shot audio edge triggers (cleared each step)
    bool trig_sound_start = false;
    bool trig_sound_stop = false;
    bool trig_sound_bov = false;
    bool trig_sound_limiter = false;
    float last_bov_strength = 0.0f;

    // Listener / view state
    bool cab_camera = false;
    float listener_dist_m = 4.5f;
    float sim_clock = 0.0f;
    RunningGear active_running_gear = RunningGear::Wheels;
    ContactKind active_contact = ContactKind::OffroadTires;

    void reset(bool start_running = false) {
        running = start_running;
        cranking = false;
        crank_timer = 0.0f;
        rpm = start_running ? cfg.idle_rpm : 0.0f;
        smoothed_throttle = 0.0f;
        prev_throttle = 0.0f;
        prev_ext_load = 0.0f;
        engine_load = start_running ? 0.15f : 0.0f;
        overrun_amount = 0.0f;
        boost_psi = start_running ? -2.8f : 0.0f;
        turbo_spool = 0.0f;
        speed_mps = 0.0f;
        cvt_ratio = 0.0f;
        belt_load = 0.0f;
        current_gear = 1;
        shift_cut_timer = 0.0f;
        shift_cooldown = 0.0f;
        lug_droop_rpm = 0.0f;
        rev_cut_timer = 0.0f;
        limiter_phase = 0.0f;
        trig_sound_start = trig_sound_stop = trig_sound_bov = trig_sound_limiter = false;
        last_bov_strength = 0.0f;
        active_contact = resolve_default_contact(cfg.default_contact, cfg.running_gear);
        active_running_gear = running_gear_for_contact(active_contact);
    }

    void step(float dt, const EngineControls& ctrl) {
        dt = clampf(dt, 1.0f / 48000.0f, 0.05f);
        sim_clock += dt;
        cab_camera = ctrl.cab_camera;

        const ContactKind def_c = resolve_default_contact(cfg.default_contact, cfg.running_gear);
        if (ctrl.contact_override != ContactKind::Auto) {
            active_contact = ctrl.contact_override;
        } else if (ctrl.running_gear_override == 0) {
            active_contact = is_wheeled_contact(def_c) ? def_c : ContactKind::OffroadTires;
        } else if (ctrl.running_gear_override == 1) {
            active_contact = is_tracked_contact(def_c) ? def_c : ContactKind::SteelTracks;
        } else {
            active_contact = def_c;
        }
        active_running_gear = running_gear_for_contact(active_contact);

        trig_sound_start = false;
        trig_sound_stop = false;
        trig_sound_bov = false;
        trig_sound_limiter = false;

        float thr = clampf(ctrl.throttle, 0.0f, 1.0f);
        float brk = clampf(ctrl.brake, 0.0f, 1.0f);
        float ext_load = clampf(ctrl.external_load, 0.0f, 1.0f);

        // Ignition toggle & auto-start on throttle
        if (ctrl.trig_ignition) {
            if (running || cranking) {
                running = false;
                cranking = false;
                trig_sound_stop = true;
            } else {
                cranking = true;
                crank_timer = 0.0f;
                trig_sound_start = true;
            }
        } else if (!running && !cranking && ctrl.auto_start_on_throttle && thr > 0.12f) {
            cranking = true;
            crank_timer = 0.0f;
            trig_sound_start = true;
        }

        if (cranking) {
            crank_timer += dt;
            rpm = exp_smooth(rpm, cfg.crank_rpm + 220.0f * smoothstep(0.45f, 0.78f, crank_timer), 9.0f, dt);
            if (crank_timer >= 0.75f) {
                cranking = false;
                running = true;
                rpm = maxf(rpm, cfg.idle_rpm * 1.28f);
            }
        }

        smoothed_throttle = exp_smooth(smoothed_throttle, thr, 16.0f, dt);
        float thr_drop = prev_throttle - thr;
        prev_throttle = thr;
        float load_spike = maxf(0.0f, ext_load - prev_ext_load) / maxf(dt, 1.0f / 240.0f);
        prev_ext_load = ext_load;

        if (!running && !cranking) {
            rpm = exp_smooth(rpm, 0.0f, 3.6f, dt);
            engine_load = exp_smooth(engine_load, 0.0f, 8.0f, dt);
            overrun_amount = exp_smooth(overrun_amount, 0.0f, 10.0f, dt);
            turbo_spool = exp_smooth(turbo_spool, 0.0f, 3.2f, dt);
            boost_psi = exp_smooth(boost_psi, 0.0f, 6.0f, dt);
            speed_mps = move_toward(speed_mps, 0.0f, dt * (2.5f + 16.0f * brk));
            cvt_ratio = exp_smooth(cvt_ratio, 0.0f, 5.0f, dt);
            belt_load = exp_smooth(belt_load, 0.0f, 8.0f, dt);
            shift_cut_timer = 0.0f;
            lug_droop_rpm = 0.0f;
            return;
        }

        if (running) {
            if (shift_cut_timer > 0.0f) shift_cut_timer = maxf(0.0f, shift_cut_timer - dt);
            if (shift_cooldown > 0.0f) shift_cooldown = maxf(0.0f, shift_cooldown - dt);

            bool in_drive = (ctrl.gear != GearMode::Neutral);
            float gear_top = cfg.top_speed_mps;
            if (ctrl.gear == GearMode::Low) gear_top *= 0.56f;
            else if (ctrl.gear == GearMode::Reverse) gear_top *= 0.36f;

            // Resolve active drivetrain mode (preserve backward compatibility with legacy has_cvt flag)
            DrivetrainMode dt_mode = cfg.drivetrain;
            if (dt_mode == DrivetrainMode::Cvt && !cfg.has_cvt) {
                dt_mode = DrivetrainMode::PowershiftAuto;
            }

            float free_rpm = lerpf(cfg.idle_rpm, cfg.redline_rpm * 1.015f, smoothed_throttle);
            float target_rpm = free_rpm;
            float shift_throttle = (shift_cut_timer > 0.0f) ? (smoothed_throttle * 0.15f) : smoothed_throttle;

            if (in_drive && dt_mode == DrivetrainMode::Cvt) {
                // Continuous CVT (UTV / Snowmobile)
                current_gear = 1;
                float drive_force = 0.0f;
                if (rpm > cfg.cvt_engage_rpm * 0.92f) {
                    float rpm_frac = smoothstep(cfg.cvt_engage_rpm * 0.90f, cfg.redline_rpm, rpm);
                    float boost_mult = cfg.has_turbo ? (1.0f + 0.35f * clampf(turbo_spool, 0.0f, 1.0f)) : 1.0f;
                    drive_force = thr * rpm_frac * boost_mult * (ctrl.gear == GearMode::Low ? 1.45f : 1.0f);
                }
                float drag = 0.018f * speed_mps * speed_mps * 0.04f + 0.35f + ext_load * 5.2f + brk * 20.0f;
                speed_mps = clampf(speed_mps + (drive_force * (12.5f - 4.0f * ext_load) - drag) * dt, 0.0f, gear_top);
                if (speed_mps < 0.05f && thr < 0.05f) speed_mps = 0.0f;

                float speed_norm = clampf(speed_mps / maxf(gear_top, 1.0f), 0.0f, 1.0f);
                float belt_rpm = lerpf(cfg.cvt_engage_rpm, cfg.redline_rpm * 0.95f, speed_norm);
                float stall_rpm = lerpf(cfg.idle_rpm, cfg.cvt_shift_rpm + 600.0f * (1.0f - ext_load * 0.35f), smoothed_throttle);
                float engaged = smoothstep(0.5f, 3.5f, speed_mps);
                target_rpm = maxf(lerpf(stall_rpm, maxf(stall_rpm, belt_rpm), engaged),
                                  lerpf(cfg.idle_rpm, belt_rpm, engaged * 0.85f));
                target_rpm = maxf(target_rpm, cfg.idle_rpm);
                cvt_ratio = exp_smooth(cvt_ratio, engaged * speed_norm, 6.0f, dt);
                belt_load = exp_smooth(belt_load, engaged * (0.28f + 0.72f * smoothed_throttle) * (0.45f + 0.55f * speed_norm), 8.0f, dt);

            } else if (in_drive && dt_mode == DrivetrainMode::PowershiftAuto) {
                // Multi-gear Powershift / Automatic with torque-converter stall & crisp up/down shifts
                int32_t max_g = cfg.num_gears;
                if (max_g < 1) max_g = 1;
                if (max_g > 6) max_g = 6;
                if (ctrl.gear == GearMode::Low && max_g > 2) max_g = 2;
                if (ctrl.gear == GearMode::Reverse) max_g = 1;
                if (current_gear < 1) current_gear = 1;
                if (current_gear > max_g) current_gear = max_g;

                float top_ratio = maxf(cfg.gear_ratios[max_g - 1], 0.4f);
                float cur_ratio = maxf(cfg.gear_ratios[current_gear - 1], 0.4f);
                // Top speed of current gear in m/s
                float gear_vmax = maxf(gear_top * (top_ratio / cur_ratio), 1.8f);

                // Scale acceleration & grade drag with vehicle top speed so slow haulers (14 m/s)
                // and fast dirtbikes/trucks (28-32 m/s) share realistic gear timing and hill bogging.
                float accel_scale = clampf(gear_top / 14.5f, 0.75f, 2.35f);
                float gear_mult = clampf(cur_ratio / maxf(cfg.gear_ratios[0], 1.0f), 0.14f, 1.0f);
                float boost_mult = cfg.has_turbo ? (1.0f + 0.32f * clampf(turbo_spool, 0.0f, 1.0f)) : 1.15f;
                float drive_accel = shift_throttle * (1.25f + 8.6f * gear_mult) * boost_mult * accel_scale;
                float speed_norm = clampf(speed_mps / maxf(gear_top, 1.0f), 0.0f, 1.0f);
                float drag = (0.35f + 1.45f * speed_norm * speed_norm + ext_load * 7.2f + brk * 16.0f) * accel_scale;
                speed_mps = clampf(speed_mps + (drive_accel - drag) * dt, 0.0f, gear_top);
                if (speed_mps < 0.04f && thr < 0.05f) speed_mps = 0.0f;

                float wheel_rpm = cfg.idle_rpm + (cfg.redline_rpm - cfg.idle_rpm) * (speed_mps / gear_vmax);
                // Torque converter stall allows heavy trucks to flare to stall_rpm during launch & heavy pulls
                float stall_rpm = maxf(cfg.cvt_engage_rpm, cfg.idle_rpm);
                float tc_slip = (1.0f - smoothstep(0.18f, 0.65f, speed_mps / gear_vmax)) * shift_throttle;
                float tc_rpm = lerpf(cfg.idle_rpm, stall_rpm + 260.0f * ext_load, shift_throttle);
                target_rpm = maxf(wheel_rpm, lerpf(wheel_rpm, tc_rpm, tc_slip));

                if (shift_cut_timer > 0.0f) {
                    // Brief torque/fuel cut on upshift lets RPM drop cleanly into the next gear
                    target_rpm = minf(target_rpm, maxf(wheel_rpm * 0.96f, cfg.idle_rpm * 1.15f));
                } else if (shift_cooldown <= 0.0f) {
                    // Automatic Upshift
                    float up_rpm = cfg.redline_rpm * clampf(cfg.shift_up_frac - 0.08f * (1.0f - smoothed_throttle), 0.72f, 0.96f);
                    if (current_gear < max_g && rpm >= up_rpm && smoothed_throttle > 0.20f) {
                        current_gear += 1;
                        shift_cut_timer = cfg.shift_cut_s;
                        shift_cooldown = maxf(0.28f, cfg.shift_cut_s * 2.3f);
                        if (cfg.has_turbo && boost_psi > 5.0f) {
                            trig_sound_bov = true;
                            last_bov_strength = clampf(turbo_spool * 0.75f, 0.25f, 0.85f);
                            turbo_spool *= 0.78f;
                        }
                    } else if (current_gear > 1) {
                        // Automatic Downshift under heavy hill lugging or braking deceleration (anti-hunt guarded)
                        float prev_ratio = maxf(cfg.gear_ratios[current_gear - 2], 0.4f);
                        float prev_vmax = maxf(gear_top * (top_ratio / prev_ratio), 1.8f);
                        float next_down_rpm = cfg.idle_rpm + (cfg.redline_rpm - cfg.idle_rpm) * (speed_mps / prev_vmax);
                        float down_rpm = lerpf(cfg.idle_rpm, cfg.redline_rpm, 0.34f + 0.28f * ext_load * smoothed_throttle);
                        bool want_down = (wheel_rpm < down_rpm) || (brk > 0.30f && wheel_rpm < lerpf(cfg.idle_rpm, cfg.redline_rpm, 0.52f));
                        if (want_down && next_down_rpm < up_rpm * 0.94f) {
                            current_gear -= 1;
                            shift_cooldown = maxf(0.35f, cfg.shift_cut_s * 2.6f);
                            // Crisp rev-match flare into the lower gear's power band
                            rpm = minf(cfg.redline_rpm * 0.93f, maxf(rpm * 1.16f, next_down_rpm * 0.94f));
                        }
                    }
                }

                cvt_ratio = exp_smooth(cvt_ratio, static_cast<float>(current_gear - 1) / static_cast<float>(max_g > 1 ? max_g - 1 : 1), 8.0f, dt);
                belt_load = exp_smooth(belt_load, (0.20f + 0.75f * shift_throttle) * clampf(speed_mps / maxf(gear_top, 1.0f), 0.0f, 1.0f), 8.0f, dt);

            } else if (in_drive && dt_mode == DrivetrainMode::HydrostaticGovernor) {
                // Hydrostatic / Hydraulic Load-Sense Governor (Dozer / Excavator)
                // Replicates Dirt Town's dozer.toml / excavator.toml up-down load-sense & bite droop!
                current_gear = (ctrl.gear == GearMode::Low) ? 1 : 2;
                float push_speed = gear_top * smoothed_throttle * (1.0f - 0.55f * ext_load);
                speed_mps = exp_smooth(speed_mps, (brk > 0.2f ? 0.0f : push_speed), 3.5f, dt);

                // Sudden blade/bucket impact causes a brief mechanical lug dip before governor fuel rack surges UP
                if (load_spike > 0.8f) {
                    lug_droop_rpm = minf(260.0f, lug_droop_rpm + load_spike * 52.0f * dt);
                }
                lug_droop_rpm = exp_smooth(lug_droop_rpm, 0.0f, 4.2f, dt);

                float work_rpm = maxf(cfg.cvt_engage_rpm, cfg.idle_rpm + 400.0f);
                float base_gov_rpm = lerpf(cfg.idle_rpm, work_rpm, smoothstep(0.05f, 0.65f, smoothed_throttle));
                // Hydraulic load-sense surges RPM up by +load_rpm_surge under heavy dig/push load!
                float surge_rpm = cfg.load_rpm_surge * ext_load * smoothstep(0.10f, 0.50f, smoothed_throttle + ext_load * 0.6f);
                target_rpm = clampf(base_gov_rpm + surge_rpm - lug_droop_rpm, cfg.idle_rpm, cfg.redline_rpm);

                cvt_ratio = exp_smooth(cvt_ratio, clampf(ext_load * 0.7f + smoothed_throttle * 0.3f, 0.0f, 1.0f), 6.0f, dt);
                // Hydraulic pump whine rises distinctly with external_load
                belt_load = exp_smooth(belt_load, clampf(0.18f + 0.82f * ext_load * (0.4f + 0.6f * smoothed_throttle), 0.0f, 1.0f), 7.0f, dt);

            } else {
                // Neutral free-rev
                current_gear = 0;
                speed_mps = move_toward(speed_mps, 0.0f, dt * (2.2f + 16.0f * brk));
                cvt_ratio = exp_smooth(cvt_ratio, 0.0f, 5.0f, dt);
                belt_load = exp_smooth(belt_load, 0.0f, 8.0f, dt);
            }

            // Rev-limiter ignition cut near redline (active in Neutral or top gear)
            bool can_limit = (!in_drive || dt_mode == DrivetrainMode::Cvt || current_gear >= cfg.num_gears);
            if (rev_cut_timer > 0.0f) {
                rev_cut_timer -= dt;
                target_rpm = cfg.redline_rpm * 0.93f;
            } else if (can_limit && rpm >= cfg.redline_rpm * 0.988f && smoothed_throttle > 0.60f) {
                rev_cut_timer = 0.068f;
                trig_sound_limiter = true;
            }

            // Asymmetric RPM spool up vs engine-brake coast down
            float rate = (target_rpm > rpm)
                ? (cfg.spool_up_rate * (in_drive ? (1.0f - 0.35f * ext_load) : 1.35f))
                : (cfg.engine_brake_rate * (shift_cut_timer > 0.0f ? 2.4f : (in_drive ? 0.90f : 1.15f)));
            rpm = exp_smooth(rpm, target_rpm, rate, dt);
            rpm = clampf(rpm, cfg.idle_rpm * 0.85f, cfg.redline_rpm * 1.02f);

            // Subtle organic idle wander when sitting at idle
            if (smoothed_throttle < 0.03f && speed_mps < 0.3f && ext_load < 0.25f) {
                rpm += 22.0f * sinf_fast(sim_clock * 3.7f) + 11.0f * sinf_fast(sim_clock * 7.9f);
            }

            // Engine combustion load & overrun decel burble
            float rpm_norm = clampf((rpm - cfg.idle_rpm) / maxf(cfg.redline_rpm - cfg.idle_rpm, 100.0f), 0.0f, 1.0f);
            float target_load = clampf(
                0.14f + 0.68f * shift_throttle + (in_drive ? 0.26f * ext_load * maxf(shift_throttle, dt_mode == DrivetrainMode::HydrostaticGovernor ? 0.7f : 0.2f) : 0.0f),
                0.0f,
                1.0f
            );
            if (rev_cut_timer > 0.0f || shift_cut_timer > 0.0f) target_load *= 0.28f;
            engine_load = exp_smooth(engine_load, target_load, 12.0f, dt);

            float overrun_target = ((smoothed_throttle < 0.08f || shift_cut_timer > 0.0f) && rpm_norm > 0.22f)
                ? clampf((rpm_norm - 0.18f) * 1.25f * (1.0f - shift_throttle * 4.5f), 0.0f, 1.0f)
                : 0.0f;
            overrun_amount = exp_smooth(overrun_amount, overrun_target, 9.0f, dt);

            // Turbocharger boost spool + blow-off valve trigger
            if (cfg.has_turbo) {
                float exhaust_energy = clampf(
                    (0.18f + 0.82f * rpm_norm) * (0.20f + 0.85f * shift_throttle + 0.30f * ext_load),
                    0.0f,
                    1.0f
                );
                float prev_spool = turbo_spool;
                float spool_rate = (exhaust_energy > turbo_spool) ? cfg.turbo_spool_rate : (cfg.turbo_spool_rate * 0.42f);
                turbo_spool = exp_smooth(turbo_spool, exhaust_energy, spool_rate, dt);
                float target_psi = lerpf(-3.2f, cfg.max_boost_psi, turbo_spool * (0.20f + 0.80f * maxf(shift_throttle, ext_load * 0.65f)));
                boost_psi = exp_smooth(boost_psi, target_psi, 14.0f, dt);

                if ((thr_drop > 0.22f && prev_spool > 0.34f && boost_psi > 2.0f) || ctrl.trig_bov) {
                    trig_sound_bov = true;
                    last_bov_strength = ctrl.trig_bov ? 0.85f : clampf(prev_spool * 1.1f, 0.35f, 1.0f);
                    turbo_spool *= 0.72f;
                }
            } else {
                turbo_spool = 0.0f;
                boost_psi = lerpf(-3.5f, -0.2f, smoothed_throttle);
            }
        }
    }
};

} // namespace dt_eng
