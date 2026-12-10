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

#include "dt_engine_sounds_api.h"
#include "dt_vehicle_framework_api.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

/* Per-vehicle rigid-body safety envelope (clamps extreme fall/spin and rescues under-terrain tunneling).
 * Zero-initialized blueprints (clear_blueprint memset) resolve cleanly to safe defaults via effective_*(). */
struct PhysicsSafetyDef {
    float max_fall_speed_mps = 48.0f;          /* <= 0 => default 48.0 m/s */
    float max_ang_vel_rad_s = 12.0f;           /* <= 0 => default 12.0 rad/s */
    float under_terrain_rescue_sink_m = 1.25f; /* <= 0 => default 1.25 m */
    bool  enable_under_terrain_rescue = true;
    bool  disable_under_terrain_rescue = false; /* Explicit opt-out surviving memset-zeroed blueprints */
    uint8_t default_init_tag = 1u;              /* 1 when value-initialized, 0 when memset-zeroed */
    uint8_t pad_safety = 0u;

    float effective_max_fall_speed() const {
        return (isfinite_f(max_fall_speed_mps) && max_fall_speed_mps > 0.0f)
            ? clampf(max_fall_speed_mps, 5.0f, 150.0f)
            : 48.0f;
    }
    float effective_max_ang_vel() const {
        return (isfinite_f(max_ang_vel_rad_s) && max_ang_vel_rad_s > 0.0f)
            ? clampf(max_ang_vel_rad_s, 1.0f, 40.0f)
            : 12.0f;
    }
    float effective_rescue_sink_m() const {
        return (isfinite_f(under_terrain_rescue_sink_m) && under_terrain_rescue_sink_m > 0.0f)
            ? clampf(under_terrain_rescue_sink_m, 0.25f, 10.0f)
            : 1.25f;
    }
    bool effective_under_terrain_rescue() const {
        if (disable_under_terrain_rescue) return false;
        return (default_init_tag == 0u) ? true : enable_under_terrain_rescue;
    }
};

/* Generalized tactile earth-engagement feedback passed from any digging/ripping/trenching/grading tool
 * into the dynamic or standalone vehicle physics step (zero-initialized = inactive). */
struct ExcavationLoadFeedback {
    float cut_load_norm = 0.0f;                /* Normalized cutting/dig load [0..1] */
    float drag_force_n = 0.0f;                 /* Longitudinal/resisting earth drag magnitude (N) */
    Vec3  drag_lever_world{};                  /* World application point of buried boom/blade/ripper */
    bool  has_drag_lever = false;              /* true => apply drag/wall/vertical impulses at drag_lever_world */
    float lateral_wall_resist_n_per_mps = 0.0f;/* Opposes sideways sweeping of buried boom/ripper (N / (m/s)) */
    float yaw_wall_damp_nm_per_rad = 0.0f;     /* Trench-wall yaw damping (N*m / (rad/s)) */
    float submerged_frac = 0.0f;               /* Fraction of tool buried in earth [0..1] */
    float vertical_reaction_n = 0.0f;          /* Upward/bite reaction at drag_lever_world (e.g. concrete refusal or plunge) */
    bool  suppress_cutting_edge_drag = false;  /* Replaces vehicle-specific bypass: suppress generic lip drag */
};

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

    // Weight distribution, rotational inertia, power curve & actuator smoothing (0 => safe automatic defaults)
    Vec3 com_local;               /* Center of mass in vehicle local coords (+X left, +Y up, +Z forward) */
    Vec3 inertia_radius_m;        /* Principal gyration radii (pitch X, yaw Y, roll Z) in metres */
    float power_kw;               /* Wheel/hydrostatic power ceiling (kW); 0 => unthrottled drive_force_n */
    float throttle_rise_s;        /* Throttle/hydrostatic stroke ramp time constant (s) */
    float steer_rise_s;           /* Steering/counter-rotation ramp time constant (s) */
    float brake_rise_s;           /* Brake ramp time constant (s) */

    // Generalized dynamic-body tuning (0 => automatic class defaults)
    float drive_servo_gain = 0.0f;        /* Diff-drive proportional velocity gain (default 0.42 heavy tracked, 0.68 compact) */
    float brake_servo_gain = 0.0f;        /* Diff-drive coast/brake hold gain (default 0.38 coast / 0.68 brake heavy tracked) */
    float yaw_assist_gain = 0.0f;         /* Diff-drive yaw assist gain (default 0.24 heavy tracked, 0.36/0.40 compact) */
    float grounded_pr_damp_rate = 0.0f;   /* Grounded pitch/roll damping rate in 1/s (default 2.2 tracked/skid, 1.4 wheeled) */
    float airborne_ang_damp_rate = 0.0f;  /* Airborne pitch/roll gyro damping rate in 1/s (default 0.45; yaw 0.35 ratio) */
    float track_pad_half_width_m = 0.0f;  /* >0 adds inner/outer lateral pad feelers on crawler tracks */
    float power_v_floor_mps = 0.0f;       /* Power-curve speed floor (default 0.65 tracked, 1.40 wheeled/skid) */
    float susp_zeta_comp = 0.0f;          /* Compression damping ratio override (0 => class default) */
    float susp_zeta_reb = 0.0f;           /* Rebound damping ratio override (0 => class default) */
    PhysicsSafetyDef safety{};            /* Speed/spin clamp & under-terrain rescue envelope */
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
    float throttle = 0.0f;      /* [0..1] */
    float brake = 0.0f;         /* [0..1] (or reverse when stopped) */
    float steer = 0.0f;         /* [-1..+1] left/right */
    float handbrake = 0.0f;     /* [0..1] */
    float actuator_cmd[6] = {}; /* Raw manual operator cmds: lift/boom, bucket/chain, door, conveyor/aux, shift, safety lock */
    float grade_follow_boom_cmd = 0.0f; /* Separate S70 grade-follow boom assist [-0.85..+0.85]; never overwrites actuator_cmd[0] */
    float winch_reel = 0.0f;    /* [-1..+1] */
    float signed_drive = 0.0f;  /* [-1..+1] continuous signed drive command when use_signed_drive != 0 */
    uint8_t reverse_gear = 0u;
    uint8_t low_range = 0u;
    uint8_t use_signed_drive = 0u;
    uint8_t skip_low_range_speed_scale = 0u; /* 1 when caller already applied speed_range_idx scaling */
};

inline bool cstr_contains_ci(const char* haystack, const char* needle) {
    if (!haystack || !needle || !needle[0]) return false;
    auto low = [](char c) -> char { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c; };
    for (size_t i = 0u; haystack[i]; ++i) {
        size_t j = 0u;
        while (needle[j] && haystack[i + j] && low(haystack[i + j]) == low(needle[j])) ++j;
        if (!needle[j]) return true;
    }
    return false;
}

inline uint8_t parse_engine_contact_kind(const char* name) {
    if (!name || !name[0]) return DT_ENG_CONTACT_AUTO;
    if (cstr_eq(name, "moto_tires")) return DT_ENG_CONTACT_MOTO_TIRES;
    if (cstr_eq(name, "offroad_tires")) return DT_ENG_CONTACT_OFFROAD_TIRES;
    if (cstr_eq(name, "heavy_tires")) return DT_ENG_CONTACT_HEAVY_TIRES;
    if (cstr_eq(name, "rubber_tracks")) return DT_ENG_CONTACT_RUBBER_TRACKS;
    if (cstr_eq(name, "steel_tracks")) return DT_ENG_CONTACT_STEEL_TRACKS;
    if (cstr_eq(name, "none")) return DT_ENG_CONTACT_NONE;
    return DT_ENG_CONTACT_AUTO;
}

/* Infer the live DtEngineContactKind for any framework vehicle from its active UndercarriageSpec
 * (tracking live StockReuse <-> CustomMesh & Wheels <-> Tracks swaps automatically). */
inline uint8_t infer_engine_contact_kind(const UndercarriageSpec& u, uint8_t explicit_default = DT_ENG_CONTACT_AUTO) {
    if (u.locomotion_kind == DT_VF_LOCO_EXTERNAL) {
        return DT_ENG_CONTACT_NONE;
    }
    if (u.locomotion_kind == DT_VF_LOCO_TRACKED) {
        if (u.source == DT_VF_UNDER_STOCK_REUSE) {
            if (cstr_eq(u.stock_donor_class, "bandvagn") || cstr_eq(u.stock_donor_class, "snowmobile")) {
                return DT_ENG_CONTACT_RUBBER_TRACKS;
            }
            if (cstr_eq(u.stock_donor_class, "dozer") || cstr_eq(u.stock_donor_class, "excavator")) {
                return DT_ENG_CONTACT_STEEL_TRACKS;
            }
        }
        if (cstr_contains_ci(u.custom_mesh_tag, "rubber") || cstr_contains_ci(u.custom_mesh_tag, "belt")) {
            return DT_ENG_CONTACT_RUBBER_TRACKS;
        }
        if (cstr_contains_ci(u.custom_mesh_tag, "steel") || cstr_contains_ci(u.custom_mesh_tag, "grouser")) {
            return DT_ENG_CONTACT_STEEL_TRACKS;
        }
        if (explicit_default == DT_ENG_CONTACT_RUBBER_TRACKS || explicit_default == DT_ENG_CONTACT_STEEL_TRACKS) {
            return explicit_default;
        }
        return (u.mass_kg < 5500.0f) ? DT_ENG_CONTACT_RUBBER_TRACKS : DT_ENG_CONTACT_STEEL_TRACKS;
    }
    // Wheeled or 4-wheel skidsteer
    if (u.source == DT_VF_UNDER_STOCK_REUSE) {
        if (cstr_eq(u.stock_donor_class, "hauler") || cstr_eq(u.stock_donor_class, "medium_loader")) {
            return DT_ENG_CONTACT_HEAVY_TIRES;
        }
        if (cstr_eq(u.stock_donor_class, "truck")) {
            return DT_ENG_CONTACT_OFFROAD_TIRES;
        }
    }
    if (explicit_default == DT_ENG_CONTACT_MOTO_TIRES ||
        explicit_default == DT_ENG_CONTACT_OFFROAD_TIRES ||
        explicit_default == DT_ENG_CONTACT_HEAVY_TIRES) {
        return explicit_default;
    }
    if (u.mass_kg < 350.0f && u.wheel_width_m > 0.01f && u.wheel_width_m < 0.18f) {
        return DT_ENG_CONTACT_MOTO_TIRES;
    }
    if (u.locomotion_kind == DT_VF_LOCO_SKIDSTEER_WHEEL || u.mass_kg >= 2500.0f || u.wheel_radius_m >= 0.55f) {
        return DT_ENG_CONTACT_HEAVY_TIRES;
    }
    return DT_ENG_CONTACT_OFFROAD_TIRES;
}

struct LocomotionStepOut {
    float wheel_speed_l = 0.0f;
    float wheel_speed_r = 0.0f;
    float steer_rad = 0.0f;
    float effective_load = 0.0f;
    float gravel_scrub = 0.0f;
    float lateral_skid = 0.0f;
};

/* Effective center of mass in vehicle space, incorporating any carried payload (e.g. dirt in bucket). */
inline Vec3 compute_effective_com_local(
    const UndercarriageSpec& spec,
    float payload_mass_kg = 0.0f,
    const Vec3& payload_pos_local = {}
) {
    Vec3 base_com = spec.com_local;
    if (base_com.y <= 0.05f) base_com.y = 0.55f;
    if (payload_mass_kg <= 1.0f) return base_com;
    const float base_m = maxf(250.0f, spec.mass_kg);
    const float tot_m = base_m + payload_mass_kg;
    Vec3 eff = (base_com * base_m + payload_pos_local * payload_mass_kg) * (1.0f / tot_m);
    // Keep effective CoG safely inside chassis stability envelope so full loads squat nose cleanly without flipping.
    const float max_z = maxf(0.26f, spec.wheelbase_m * 0.36f);
    eff.z = clampf(eff.z, -max_z, max_z);
    eff.y = clampf(eff.y, 0.28f, 1.45f);
    return eff;
}

/* Step wheeled, skid-steer, or dual-tracked vehicle dynamics cleanly on terrain with
 * diagonal principal inertia tensor, power-limited torque curve, and weight transfer. */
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
    float tyre_spring_scale = 1.0f,
    float payload_mass_kg = 0.0f,
    const Vec3& support_normal_w = {0.0f, 1.0f, 0.0f},
    const ExcavationLoadFeedback* excavation = nullptr
) {
    LocomotionStepOut out{};
    if (!isfinite_f(dt) || dt <= 0.0f) return out;
    dt = clampf(dt, 1e-5f, 0.05f);
    const float base_mass = maxf(250.0f, spec.mass_kg);
    const float mass = base_mass + maxf(0.0f, payload_mass_kg);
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

    float thr = 0.0f;
    float dir_sign = 1.0f;
    bool driving_rev = false;
    if (ctrl.use_signed_drive != 0u) {
        const float drv = engine_flooded ? 0.0f : clampf(ctrl.signed_drive, -1.0f, 1.0f);
        thr = absf(drv);
        dir_sign = (drv < -1e-4f) ? -1.0f : 1.0f;
        driving_rev = (drv < -1e-4f) || (thr <= 1e-4f && ctrl.reverse_gear != 0u);
    } else {
        thr = engine_flooded ? 0.0f : clampf(ctrl.throttle, 0.0f, 1.0f);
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

    Vec3 total_force = contact_force_w + chain_force_w;
    total_force.y -= mass * 9.81f; // Gravity (base vehicle + carried payload)
    Vec3 total_torque = contact_torque_w + chain_torque_w;

    // Principal body-space moments of inertia (I_x = pitch, I_y = yaw, I_z = roll)
    const float rx = (spec.inertia_radius_m.x > 0.1f) ? spec.inertia_radius_m.x : 1.18f;
    const float ry = (spec.inertia_radius_m.y > 0.1f) ? spec.inertia_radius_m.y : 1.18f;
    const float rz = (spec.inertia_radius_m.z > 0.1f) ? spec.inertia_radius_m.z : 1.00f;
    const float I_pitch = mass * rx * rx;
    const float I_yaw   = mass * ry * ry;
    const float I_roll  = mass * rz * rz;

    const float ex_cut_load = excavation ? clampf(excavation->cut_load_norm, 0.0f, 1.0f) : 0.0f;
    const float ex_sub_frac = excavation ? clampf(excavation->submerged_frac, 0.0f, 1.0f) : 0.0f;
    const float eff_dig_load = clampf(
        maxf((excavation && excavation->suppress_cutting_edge_drag) ? 0.0f : tool_dig_load, ex_cut_load),
        0.0f, 1.0f);

    // Apply generalized excavation resistance (lever-arm drag, vertical bite/refusal, lateral wall, yaw damp)
    if (excavation) {
        const Vec3 base_com = compute_effective_com_local(spec, payload_mass_kg);
        const Vec3 com_w = basis.mul(base_com);
        const Vec3d com_world{io_pos.x + com_w.x, io_pos.y + com_w.y, io_pos.z + com_w.z};
        Vec3 r_ex{};
        if (excavation->has_drag_lever
            && isfinite_f(excavation->drag_lever_world.x)
            && isfinite_f(excavation->drag_lever_world.y)
            && isfinite_f(excavation->drag_lever_world.z)) {
            const Vec3 cand{
                static_cast<float>(static_cast<double>(excavation->drag_lever_world.x) - com_world.x),
                static_cast<float>(static_cast<double>(excavation->drag_lever_world.y) - com_world.y),
                static_cast<float>(static_cast<double>(excavation->drag_lever_world.z) - com_world.z),
            };
            if (length_sq(cand) <= 64.0f) r_ex = cand;
        }
        const Vec3 tool_vel = io_vel + cross(io_ang_vel, r_ex);
        if (excavation->drag_force_n > 1.0f && isfinite_f(excavation->drag_force_n)) {
            const float vf_ex = (absf(v_fwd) > 0.02f) ? v_fwd : dot(tool_vel, fwd);
            if (absf(vf_ex) > 0.02f) {
                const float max_drag = mass * absf(vf_ex) / maxf(dt * 2.0f, 0.01f);
                const float drag_mag = minf(excavation->drag_force_n, max_drag);
                const Vec3 f_drag = fwd * (-((vf_ex > 0.0f) ? 1.0f : -1.0f) * drag_mag);
                total_force += f_drag;
                total_torque += cross(r_ex, f_drag);
            }
        }
        if (absf(excavation->vertical_reaction_n) > 1.0f && isfinite_f(excavation->vertical_reaction_n)) {
            const float max_vert = mass * 9.81f * 0.75f;
            const float fv = clampf(excavation->vertical_reaction_n, -max_vert, max_vert);
            const Vec3 f_vert{0.0f, fv, 0.0f};
            total_force += f_vert;
            total_torque += cross(r_ex, f_vert);
        }
        if (excavation->lateral_wall_resist_n_per_mps > 1.0f && isfinite_f(excavation->lateral_wall_resist_n_per_mps)) {
            const float v_lat_t = dot(tool_vel, right);
            if (absf(v_lat_t) > 1e-4f) {
                const float max_lat = (0.65f * mass * absf(v_lat_t)) / dt;
                const float f_lat_mag = clampf(-v_lat_t * excavation->lateral_wall_resist_n_per_mps, -max_lat, max_lat);
                const Vec3 f_lat = right * f_lat_mag;
                total_force += f_lat;
                total_torque += cross(r_ex, f_lat);
            }
        }
        if (excavation->yaw_wall_damp_nm_per_rad > 1.0f && isfinite_f(excavation->yaw_wall_damp_nm_per_rad)) {
            const float yaw_w = dot(io_ang_vel, up);
            if (absf(yaw_w) > 1e-4f) {
                const float max_t = (0.65f * I_yaw * absf(yaw_w)) / dt;
                const float damp_t = minf(absf(yaw_w) * excavation->yaw_wall_damp_nm_per_rad, max_t);
                total_torque -= up * (((yaw_w > 0.0f) ? 1.0f : -1.0f) * damp_t);
            }
        }
    }

    float net_long_drive_n = 0.0f;
    if (grounded_probes > 0u) {
        // Power-limited hydrostatic / drivetrain rimpull curve:
        //   High low-speed pushing torque up to corner speed, smoothly tapered by P / v and top-speed governor.
        const float spd_in_dir = v_fwd * dir_sign;
        const float spd_ratio = (spd_in_dir > 0.0f)
            ? clampf(spd_in_dir / maxf(max_spd, 0.15f), 0.0f, 1.25f)
            : 0.0f;
        const float gov_curve = maxf(0.0f, 1.0f - 0.90f * spd_ratio * spd_ratio);
        float avail_force = spec.drive_force_n;
        if (spec.power_kw > 1.0f) {
            const float p_watts = spec.power_kw * 1000.0f;
            const float v_floor = (spec.power_v_floor_mps > 0.05f)
                ? spec.power_v_floor_mps
                : ((spec.locomotion_kind == DT_VF_LOCO_TRACKED) ? 0.65f : 1.45f);
            const float eff_v = maxf(absf(v_fwd), v_floor);
            avail_force = minf(avail_force, p_watts / eff_v);
        }
        const float dig_pen = excavation
            ? clampf(1.0f - 0.55f * eff_dig_load, 0.30f, 1.0f)
            : (1.0f - 0.42f * tool_dig_load);
        const float drive_n = dir_sign * thr * avail_force * traction_mult * gov_curve * dig_pen;
        total_force += fwd * drive_n;
        net_long_drive_n += drive_n;

        // Continuous braking, rolling resistance, and smooth low-speed slope-hold (zero 0.04 m/s deadzone gap!).
        // Kinetic stop force is impulse-clamped to (|v_fwd| * mass / dt) so braking never overshoots through 0.
        const float brake_n = (brk + hbrk) * spec.brake_force_n;
        const float eff_rolling = spec.rolling_drag * drag_mult;
        const float abs_vf = absf(v_fwd);
        if (abs_vf > 1e-5f) {
            const float sign_v = (v_fwd > 0.0f) ? 1.0f : -1.0f;
            const float raw_resist = brake_n + eff_rolling * mass * 0.65f + abs_vf * mass * 0.24f;
            const float max_stop_force = (abs_vf * mass) / dt;
            const float applied = minf(raw_resist, max_stop_force);
            total_force -= fwd * (sign_v * applied);
            net_long_drive_n -= sign_v * applied;
        }
        // Smooth Stribeck transition into static slope-hold across [0 .. 0.12 m/s] when off-throttle
        const float hold_blend = clampf(1.0f - abs_vf / 0.12f, 0.0f, 1.0f)
                               * clampf(1.0f - thr / 0.12f, 0.0f, 1.0f);
        if (hold_blend > 0.001f) {
            const float hold_cap = (brake_n + eff_rolling * mass * 0.85f) * hold_blend;
            const float net_fwd = dot(total_force, fwd);
            const float hold_f = clampf(net_fwd, -hold_cap, hold_cap);
            total_force -= fwd * hold_f;
            // Gentle creep arrest within remaining hold envelope
            if (abs_vf > 1e-5f) {
                const float creep_f = clampf(v_fwd * mass * 12.0f * hold_blend, -hold_cap, hold_cap);
                const float max_creep = (abs_vf * mass) / dt;
                const float applied_c = clampf(creep_f, -max_creep, max_creep);
                total_force -= fwd * applied_c;
            }
        }

        // Subtle, bounded pitch weight-transfer (squat on accel, mild dip on brake — capped so it NEVER flips!)
        const float pitch_transfer_arm = clampf((spec.com_local.y > 0.05f ? spec.com_local.y : 0.55f) * 0.16f, 0.06f, 0.12f);
        const float pitch_transfer_nm = clampf(-net_long_drive_n * pitch_transfer_arm, -mass * 1.0f, mass * 1.0f);
        total_torque += right * pitch_transfer_nm;

        // Lateral tyre/track grip prevents sliding sideways
        const float lat_damp = -v_lat * (spec.lateral_grip * traction_mult) * mass * (1.0f - 0.45f * hbrk);
        total_force += right * lat_damp;

        // Steering yaw dynamics using body-up angular velocity (remains sign-correct on steep slopes/rolls)
        const float body_yaw_rate = dot(io_ang_vel, up);
        if (spec.locomotion_kind == DT_VF_LOCO_TRACKED || spec.locomotion_kind == DT_VF_LOCO_SKIDSTEER_WHEEL) {
            const float load_turn_damp = excavation
                ? clampf(1.0f - 0.65f * ex_sub_frac - 0.30f * eff_dig_load, 0.22f, 1.0f)
                : (1.0f - 0.35f * tool_dig_load);
            const float target_yaw_rate = str * spec.pivot_turn_rate_rad * load_turn_damp
                                        * (0.50f + 0.50f * maxf(thr, absf(str)));
            const float yaw_err = target_yaw_rate - body_yaw_rate;
            const float sub_yaw_scale = clampf(1.0f - 0.78f * ex_sub_frac, 0.15f, 1.0f);
            const float yaw_gain = ((spec.locomotion_kind == DT_VF_LOCO_TRACKED) ? 6.2f : 4.2f) * sub_yaw_scale;
            total_torque += up * (yaw_err * I_yaw * yaw_gain);
            const float half_track = maxf(0.45f, spec.track_width_m * 0.5f);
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
            total_torque += up * (yaw_err * I_yaw * 3.8f);
            out.wheel_speed_l = v_fwd;
            out.wheel_speed_r = v_fwd;
        }

        // Heavy-vehicle pitch/roll damping + slope-aligned stabilization around principal axes
        // Aligns to grounded support plane normal (clamped <= 35 deg) so stabilization never fights hills!
        const Vec3 ang_local = basis.mul_transpose(io_ang_vel);
        const Vec3 target_up = normalize_or(support_normal_w, {0.0f, 1.0f, 0.0f});
        const Vec3 upright_axis_w = cross(up, target_up);
        const Vec3 upright_local = basis.mul_transpose(upright_axis_w);
        const Vec3 stab_local{
            upright_local.x * (I_pitch * 5.4f) - ang_local.x * (I_pitch * 5.2f),
            -ang_local.y * (I_yaw * 1.6f),
            upright_local.z * (I_roll * 5.8f) - ang_local.z * (I_roll * 5.0f),
        };
        total_torque += basis.mul(stab_local);
    } else {
        // Airborne angular damping + preserve steering angle and unloaded wheel coast/throttle spin
        const Vec3 ang_local = basis.mul_transpose(io_ang_vel);
        const float air_pr_rate = (spec.airborne_ang_damp_rate > 0.0f) ? spec.airborne_ang_damp_rate : 0.45f;
        const float air_yaw_rate = (spec.airborne_ang_damp_rate > 0.0f)
            ? (spec.airborne_ang_damp_rate * (0.35f / 0.45f))
            : 0.35f;
        total_torque -= basis.mul({
            ang_local.x * I_pitch * air_pr_rate,
            ang_local.y * I_yaw * air_yaw_rate,
            ang_local.z * I_roll * air_pr_rate,
        });
        out.steer_rad = (spec.locomotion_kind == DT_VF_LOCO_WHEELED) ? (str * spec.max_steer_rad) : (str * 0.45f);
        const float free_spin = (thr > 0.05f) ? (dir_sign * thr * max_spd * 0.55f) : (v_fwd * 0.85f);
        out.wheel_speed_l = free_spin;
        out.wheel_speed_r = free_spin;
    }

    // Integrate linear & body-principal-axis angular velocities
    io_vel += total_force * (inv_mass * dt);
    const Vec3 torque_local = basis.mul_transpose(total_torque);
    const Vec3 alpha_local{
        torque_local.x / maxf(I_pitch, 100.0f),
        torque_local.y / maxf(I_yaw, 100.0f),
        torque_local.z / maxf(I_roll, 100.0f),
    };
    io_ang_vel += basis.mul(alpha_local) * dt;

    // Clamp extreme velocities for numerical stability
    const float max_fall = spec.safety.effective_max_fall_speed();
    const float max_spd_cap = maxf(65.0f, max_fall * 1.4f);
    if (io_vel.y < -max_fall) io_vel.y = -max_fall;
    const float spd = length(io_vel);
    if (spd > max_spd_cap) io_vel = io_vel * (max_spd_cap / spd);
    const float max_w = spec.safety.effective_max_ang_vel();
    const float aspd = length(io_ang_vel);
    if (aspd > max_w) io_ang_vel = io_ang_vel * (max_w / aspd);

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
    out.effective_load = clampf(slope_load + eff_dig_load * 0.85f + pivot_load, 0.0f, 1.0f);
    if (grounded_probes > 0u) {
        // Rolling/pivot ground-contact factor [0..1]; speed-dependent pitch & gain curve is handled per ContactKind in engine-sounds.
        const float wheel_contact_spd = 0.5f * (absf(out.wheel_speed_l) + absf(out.wheel_speed_r));
        const float contact_spd = maxf(absf(v_fwd) + absf(v_lat) * 1.6f, wheel_contact_spd);
        const float ref_spd = clampf(spec.max_speed_mps * 0.25f, 0.6f, 3.0f);
        out.gravel_scrub = clampf(contact_spd / ref_spd, 0.0f, 1.0f);

        // True lateral slip / drift / hard-brake skid (distinct from straight-line rolling gravel!)
        const float lat_slip = clampf((absf(v_lat) - 0.85f) / 4.2f, 0.0f, 1.0f);
        const float steer_hard = clampf((absf(str) - 0.55f) / 0.45f, 0.0f, 1.0f);
        const float drift_slip = clampf((absf(v_fwd) - 4.0f) / 12.0f, 0.0f, 1.0f) * maxf(hbrk * 0.95f, steer_hard * 0.65f);
        const float brake_slip = clampf((absf(v_fwd) - 3.5f) / 10.0f, 0.0f, 1.0f)
            * clampf((maxf(brk, hbrk) - 0.45f) / 0.55f, 0.0f, 1.0f) * 0.80f;
        out.lateral_skid = clampf(maxf(lat_slip, maxf(drift_slip, brake_slip)), 0.0f, 1.0f);
    } else {
        out.gravel_scrub = 0.0f;
        out.lateral_skid = 0.0f;
    }
    return out;
}

} // namespace dt_vf
