#pragma once
/* Dirt Town Vehicle Framework — STRATA TX240 Tracked Rock Trencher Module (vf_trencher.h)
 *
 * Pure freestanding Win64-safe C++20 module (zero CRT/STL, small stack frames) implementing:
 *   1. Canonical metric 47-part DAG blueprint `init_tx240_trencher_blueprint()`
 *      (+X left, +Y up with grousers grounded at Y = 0.000 m, +Z forward nose / -Z trailing boom)
 *      with elevated 0 deg horizontal boom cradle, symmetric twin coaxial lift cylinders,
 *      articulated crumber shoe arm, elevated extended shiftable cross-conveyor, and +0.72 m
 *      hydraulically elevating pressurized ROPS cab synced to verified Drive_Dozer ergonomics.
 *   2. Four closed SplineLoopDef belts:
 *        - Left & Right steel crawler tracks (54 shoes/side, YZ plane / X spin)
 *        - Rock cutter chain (72 carbide-tooth flights in boom-local YZ plane)
 *        - Elevated reversible spoil cross-conveyor (34 rubber cleats in conveyor-local XY plane)
 *   3. Analytic twin coaxial boom lift-cylinder solver (`solve_tx240_hydraulics`) — zero pull-out across -62..+16 deg
 *   4. Articulated linkage, crumber auto-deploy, elevating cab, & cab control poser (`apply_tx240_articulation_pose`)
 *   5. Fixed 60 Hz 7-sample rock-chain terrain excavation using active terrain material rows
 *      + 0.18 s cross-conveyor transit buffer + ballistic rooster-tail 3D GrainSystem spoil arc
 *      + bounded tactile dig drag & gentle trench-wall yaw guidance (`step_tx240_trenching`)
 */

#include "vf_animation.h"
#include "vf_arrangement.h"
#include "vf_blueprints.h"
#include "vf_collision.h"
#include "vf_grain_tools.h"
#include "vf_math.h"
#include "vf_skidsteer_controls.h"
#include "vf_terrain_materials.h"
#include <stdint.h>

namespace dt_vf {

// ============================================================================
// Single Source of Truth — TX240 Coordinate Constants (Canonical Dirt Town Frame)
// (+X = Left, +Y = Up with grouser tips at 0.000 m, +Z = Forward engine nose)
// Synced to verified Drive_Dozer ergonomics & tx240_trencher_spec.toml.
// ============================================================================
namespace tx240_cfg {

// Overall mass & tracked drivetrain dimensions
constexpr float kOperatingMassKg      = 24000.0f;
constexpr Vec3  kComLocal             = {0.0f, 0.80f, 0.20f};
constexpr float kTrackHalfSpanX       = 1.060f;  /* 2.12 m track centerline spacing; 2.62 m outer width */
constexpr float kTrackSprocketZ       = -1.480f; /* Rear drive sprocket center Z */
constexpr float kTrackIdlerZ          =  1.480f; /* Front spoked idler center Z (2.96 m wheelbase) */
constexpr float kTrackHubY            =  0.632f; /* Sprocket & idler hub height */
constexpr float kTrackPitchRadius     =  0.528f; /* Bottom run y = 0.104 m (grouser tips at Y = 0.000 m), top y = 1.160 m */
constexpr float kRoadRollerY          =  0.305f;
constexpr float kRoadRollerRadius     =  0.155f;
constexpr float kRoadRollerZ[5]       = {-0.800f, -0.400f, 0.000f, 0.400f, 0.800f};
constexpr float kTrackProbeZ[5]       = { 1.440f,  0.720f, 0.000f, -0.720f, -1.440f}; /* Full idler-to-sprocket ground footprint */
constexpr float kRetRollerY           =  0.995f;
constexpr float kRetRollerRadius      =  0.115f;
constexpr float kRetRollerZ[2]        = {-0.720f, 0.720f};
constexpr uint32_t kTrackShoeCount    =  54u;

// Trailing rock cutter boom & carbide chain (v2 elevated cradle, 0 deg horizontal baked rest pose)
constexpr Vec3  kBoomPivot            = { 0.000f,  1.920f, -2.380f}; /* Elevated rear gearbox boom cradle */
constexpr Vec3  kBoomTipIdlerLocal    = { 0.000f,  0.000f, -4.150f}; /* Boom nose idler center in boom-local 0 deg rest space */
constexpr float kBoomLengthM          =  4.150f;                     /* |kBoomTipIdlerLocal| = 4.150 m */
constexpr float kChainPitchRadius     =  0.415f;                     /* Headshaft & tip idler chain pitch radius */
constexpr float kBoomRestPitchRad     =  0.0f;                       /* 0 deg horizontal baked rest angle in tx240_trencher.qh4m */
constexpr float kBoomPitchMinRad      = -62.0f * kDegToRad;          /* -1.0821 rad deep trenching (~2.15 m depth) */
constexpr float kBoomPitchMaxRad      =  16.0f * kDegToRad;          /* +0.2793 rad raised transport clearance */
constexpr float kBoomPitchDefaultRad  =   4.0f * kDegToRad;          /* +0.0698 rad default road/transport pitch (+1.8 m clear!) */
constexpr uint32_t kChainFlightCount  =  72u;
constexpr float kChainCutSpeedMps     =  4.80f;                      /* Forward rock-cutting chain speed (m/s) */
constexpr float kChainRevSpeedMps     = -1.50f;                      /* Reverse unclog chain speed (m/s) */
constexpr float kTrenchWidthM         =  0.64f;                      /* Bold 3-cell pipeline trench width (m) */
constexpr float kHydSpoolRampS        =  0.13f;                      /* Velvety hydraulic spool-valve command ramp (s) */

// Symmetric twin coaxial overhead boom lift cylinders (X = +/-0.560 m flanking rear gearbox cradle)
constexpr Vec3  kLiftCylBarrelPivotL  = { 0.560f,  2.720f, -2.180f}; /* Left rear gantry mast pin (p27) */
constexpr Vec3  kLiftCylRodInBoomL    = { 0.560f,  0.260f, -1.620f}; /* Left boom lug pin in boom-local 0 deg rest space (p28) */
constexpr Vec3  kLiftCylBarrelPivotR  = {-0.560f,  2.720f, -2.180f}; /* Right rear gantry mast pin (p44) */
constexpr Vec3  kLiftCylRodInBoomR    = {-0.560f,  0.260f, -1.620f}; /* Right boom lug pin in boom-local 0 deg rest space (p45) */
constexpr Vec3  kLiftCylBarrelPivot   = kLiftCylBarrelPivotL;        /* Alias for YZ-symmetric solver */
constexpr Vec3  kLiftCylRodInBoom     = kLiftCylRodInBoomL;
constexpr float kLiftCylBarrelLenM    =  1.440f;                     /* Barrel housing length (m) */
constexpr float kLiftCylRodLenM       =  1.380f;                     /* Chrome rod length (m); min overlap +399 mm at -62 deg */

// Articulated curved trench-cleaning crumber shoe arm (p46, child of boom_assembly p23)
constexpr Vec3  kCrumberPivotInBoom   = { 0.000f,  0.520f, -2.150f}; /* Upper boom spine pivot */
constexpr float kCrumberDeployRad     = -42.0f * kDegToRad;          /* Deployed scraping angle into trench floor */
constexpr float kCrumberAutoStartRad  = -18.0f * kDegToRad;          /* Boom pitch below which crumber begins auto-deploy */
constexpr float kCrumberAutoFullRad   = -46.0f * kDegToRad;          /* Boom pitch at which crumber reaches full -42 deg deploy */

// Elevated extended reversible rear cross-conveyor (4.10 m drum span, +/-0.55 m shift, clears tracks by +45 cm)
constexpr Vec3  kConveyorPivot        = { 0.000f,  1.620f, -1.600f};
constexpr Vec3  kConveyorDrumLInConv  = { 2.050f,  0.340f,  0.000f};
constexpr Vec3  kConveyorDrumRInConv  = {-2.050f,  0.340f,  0.000f};
constexpr float kConveyorHalfSpanX    =  2.050f;                     /* 4.10 m drum span (~4.31 m overall conveyor width) */
constexpr float kConveyorDrumRadius   =  0.106f;                     /* Cleat spline center radius (belt surface 0.088 m) */
constexpr float kConveyorShiftLimitM  =  0.550f;                     /* Actuator4 lateral shift [-0.55 .. +0.55 m] */
constexpr float kConveyorSpeedMps     =  3.20f;                      /* Belt surface speed (m/s) */
constexpr uint32_t kConveyorCleatCnt  =  34u;

// Left-mounted hydraulically elevating ROPS cab (verified Drive_Dozer ergonomics; +0.72 m lift on T)
constexpr Vec3  kCabPivot             = { 0.550f,  1.766f, -0.490f};
constexpr float kCabElevationMaxM     =  0.720f;                     /* Max hydraulic cab lift height (m) */
constexpr float kCabElevationRateMps  =  0.450f;                     /* ~1.6 s smooth full lift/lower stroke */
constexpr Vec3  kCabDoorPivotInCab    = { 0.653f, 0.550f,  0.760f};
constexpr float kCabDoorMaxRad        =  72.0f * kDegToRad;
constexpr Vec3  kWiperPivotInCab      = { 0.250f, 0.380f,  0.850f};
constexpr Vec3  kSeatPivotInCab       = { 0.000f, 0.400f, -0.150f};
constexpr Vec3  kSeatHipsInSeat       = { 0.000f, 0.100f,  0.000f}; /* hips_veh = [+0.550, 2.266, -0.640] */
constexpr Vec3  kJoystickLInCab       = { 0.280f, 0.545f,  0.130f}; /* 0.56 m dual-ISO armrest spacing */
constexpr Vec3  kJoystickRInCab       = {-0.280f, 0.545f,  0.130f};
constexpr Vec3  kJoystickLGripLocal   = {-0.006f, 0.125f,  0.020f};
constexpr Vec3  kJoystickRGripLocal   = { 0.006f, 0.125f,  0.020f};
constexpr Vec3  kSafetyLockInCab      = { 0.390f, 0.460f, -0.050f};
constexpr float kSafetyLockMaxRad     =  60.0f * kDegToRad;
constexpr Vec3  kPedalLInCab          = { 0.155f, 0.025f,  0.360f}; /* Angled -22 deg toward operator feet */
constexpr Vec3  kPedalRInCab          = {-0.155f, 0.025f,  0.360f};
constexpr Vec3  kPedalPadLocal        = { 0.000f, 0.065f,  0.055f};
constexpr Vec3  kBeaconPivotInCab     = { 0.000f, 1.670f, -0.580f};
constexpr Vec3  kCabEyeInCab          = { 0.003f, 1.065f, -0.122f}; /* Drive_Dozer Head + sit_eye sightline */
constexpr Vec3  kSafeExitOffsetVeh    = { 2.250f, 0.050f, -0.300f}; /* Vehicle-space dismount outside left track, landing & open door */
constexpr float kCabMaxLookYawRad     = 145.0f * kDegToRad;

// Rear-left quarter Trench Work camera (frames spinning rock chain, trench cut & spoil discharge)
constexpr Vec3  kTrenchWorkCamPos     = { 2.450f, 2.850f, -4.600f};
constexpr float kTrenchWorkYawOffRad  =  0.860f; /* +49.3 deg clockwise from +Z -> looks across boom/conveyor */
constexpr float kTrenchWorkPitchRad   = -0.320f; /* -18.3 deg downward onto trench cut */

// Accessory parts
constexpr Vec3  kCoolingFanPos        = { 0.000f, 1.892f,  2.215f};
constexpr Vec3  kExhaustFlapPos       = {-0.750f, 3.012f,  1.830f};

// Hydrostatic speed range scales (0=Creep 0.90 m/s, 1=Work 1.75 m/s [default], 2=Travel 2.85 m/s)
constexpr float kSpeedRangeScale[3]   = {0.316f, 0.614f, 1.000f};

// 47-part DAG indices (strictly topological 0 <= parent < idx; v2 twin lift cylinders & crumber arm)
enum PartIdx : uint32_t {
    kPartChassis          = 0u,
    kPartCoolingFan       = 1u,
    kPartExhaustFlap      = 2u,
    kPartTrackSprocketL   = 3u,
    kPartTrackSprocketR   = 4u,
    kPartTrackIdlerL      = 5u,
    kPartTrackIdlerR      = 6u,
    kPartRoadRollerL0     = 7u,
    kPartRoadRollerR0     = 12u,
    kPartRetRollerL0      = 17u,
    kPartRetRollerR0      = 19u,
    kPartTrackShoeTplL    = 21u,
    kPartTrackShoeTplR    = 22u,
    kPartBoomAssembly     = 23u,
    kPartBoomHeadSprocket = 24u,
    kPartBoomTipIdler     = 25u,
    kPartChainFlightTpl   = 26u,
    kPartLiftCylBarrelL   = 27u,
    kPartLiftCylRodL      = 28u,
    kPartLiftCylBarrel    = 27u,
    kPartLiftCylRod       = 28u,
    kPartConveyorFrame    = 29u,
    kPartConveyorDrumL    = 30u,
    kPartConveyorDrumR    = 31u,
    kPartConveyorCleatTpl = 32u,
    kPartRopsCab          = 33u,
    kPartCabDoor          = 34u,
    kPartWiperFront       = 35u,
    kPartCabSeat          = 36u,
    kPartJoystickL        = 37u,
    kPartJoystickR        = 38u,
    kPartSafetyLockBar    = 39u,
    kPartPedalL           = 40u,
    kPartPedalR           = 41u,
    kPartWarningBeacon    = 42u,
    kPartGroundShadow     = 43u,
    kPartLiftCylBarrelR   = 44u,
    kPartLiftCylRodR      = 45u,
    kPartCrumberArm       = 46u,
    kPartCount            = 47u,
};

} // namespace tx240_cfg

/* Compute target crumber arm pitch (0 deg transport tucked -> -42 deg deployed as boom drops below -18 deg). */
inline float compute_tx240_crumber_target_rad(float boom_pitch_rad, uint8_t crumber_stowed) {
    if (crumber_stowed != 0u || !isfinite_f(boom_pitch_rad)) return 0.0f;
    const float span = tx240_cfg::kCrumberAutoStartRad - tx240_cfg::kCrumberAutoFullRad;
    const float t = clampf((tx240_cfg::kCrumberAutoStartRad - boom_pitch_rad) / maxf(span, 0.05f), 0.0f, 1.0f);
    const float s = t * t * (3.0f - 2.0f * t);
    return s * tx240_cfg::kCrumberDeployRad;
}

/* Exponential attack/release envelope helper for smooth TX240 spatial SFX transitions. */
inline float step_tx240_sfx_envelope(float cur, float target, float dt,
                                     float attack_s = 0.14f, float release_s = 0.50f) {
    if (!isfinite_f(dt) || dt <= 0.0f) return clampf(cur, 0.0f, 1.0f);
    const float safe_tgt = clampf(isfinite_f(target) ? target : 0.0f, 0.0f, 1.0f);
    const float tau = (safe_tgt > cur) ? maxf(attack_s, 0.01f) : maxf(release_s, 0.01f);
    const float next = exp_smooth(cur, safe_tgt, 1.0f / tau, clampf(dt, 1e-4f, 0.05f));
    return (safe_tgt <= 0.001f && next < 0.004f) ? 0.0f : clampf(next, 0.0f, 1.0f);
}

enum class TrencherChainMode : uint8_t {
    Off     = 0u,
    Cut     = 1u,
    Reverse = 2u,
};

enum class TrencherConveyorDir : int8_t {
    Right = -1, /* Discharges spoil toward -X (right side, opposite left cab) */
    Off   =  0,
    Left  =  1, /* Discharges spoil toward +X (left side) */
};

/* Per-vehicle runtime trencher state (lives inside VehicleInstance; zero-init safe for .bss). */
struct TrencherState {
    uint8_t chain_mode;
    int8_t conveyor_dir;
    uint8_t depth_hold_enabled;
    uint8_t prev_boom_in_ground;
    uint8_t sawing_rock;
    uint8_t cab_elev_target;      /* 0 = lowered, 1 = elevated +0.72 m (toggled by T) */
    uint8_t crumber_stowed;       /* 0 = auto-deploy below -18 deg, 1 = folded up (toggled by B) */
    uint8_t next_spoil_mat;

    float chain_speed_mps;
    float chain_dist_m;
    float prev_chain_dist_m;
    float conveyor_speed_mps;
    float conveyor_dist_m;
    float prev_conveyor_dist_m;
    float depth_hold_target_m;
    float live_trench_depth_m;
    float cut_load_norm;
    float spoil_transit_m3;
    float spoil_discharge_rem_m3;
    float spoil_transit_by_mat_m3[kGroundMaterialSlots];
    float spoil_discharge_by_mat_m3[kGroundMaterialSlots];
    uint32_t spoil_mat_id;
    float spoil_rate_m3_s;
    float dig_drag_n;
    float yaw_wall_damp_nm_per_rad;
    uint32_t spawn_rng;

    // v2 Elevating cab (+0.72 m), articulated crumber shoe, smooth hydraulic spool valves & SFX envelopes
    float cab_elev_m;
    float prev_cab_elev_m;
    float render_cab_elev_m;
    float last_jolt_cab_elev_m;
    float cab_elev_vel_mps;
    float crumber_angle_rad;
    float crumber_vel_rad_s;
    float smooth_boom_cmd;
    float smooth_conv_shift_cmd;
    float sfx_env_chain_dig;
    float sfx_env_conveyor;
    float sfx_env_hyd_up;
    float sfx_env_hyd_dn;

    // Tactile excavation & plunge resistance state (shared between step_tx240_trenching & vf_world)
    ExcavationLoadFeedback last_excavation;
    float plunge_rate_scale;
    float chain_bog_factor;
    uint8_t boom_refused;
    uint8_t boom_ground_blocked;
    uint8_t pad_ex[2];

    void reset_defaults() {
        chain_mode = static_cast<uint8_t>(TrencherChainMode::Off);
        conveyor_dir = static_cast<int8_t>(TrencherConveyorDir::Right);
        depth_hold_enabled = 0u;
        prev_boom_in_ground = 0u;
        sawing_rock = 0u;
        cab_elev_target = 0u;
        crumber_stowed = 0u;
        next_spoil_mat = 0u;
        chain_speed_mps = 0.0f;
        chain_dist_m = 0.0f;
        prev_chain_dist_m = 0.0f;
        conveyor_speed_mps = 0.0f;
        conveyor_dist_m = 0.0f;
        prev_conveyor_dist_m = 0.0f;
        depth_hold_target_m = 0.85f;
        live_trench_depth_m = 0.0f;
        cut_load_norm = 0.0f;
        spoil_transit_m3 = 0.0f;
        spoil_discharge_rem_m3 = 0.0f;
        for (uint32_t mat = 0; mat < kGroundMaterialSlots; ++mat) {
            spoil_transit_by_mat_m3[mat] = 0.0f;
            spoil_discharge_by_mat_m3[mat] = 0.0f;
        }
        spoil_mat_id = 0u;
        spoil_rate_m3_s = 0.0f;
        dig_drag_n = 0.0f;
        yaw_wall_damp_nm_per_rad = 0.0f;
        spawn_rng = 0x54583234u;
        cab_elev_m = 0.0f;
        prev_cab_elev_m = 0.0f;
        render_cab_elev_m = 0.0f;
        last_jolt_cab_elev_m = 0.0f;
        cab_elev_vel_mps = 0.0f;
        crumber_angle_rad = 0.0f;
        crumber_vel_rad_s = 0.0f;
        smooth_boom_cmd = 0.0f;
        smooth_conv_shift_cmd = 0.0f;
        sfx_env_chain_dig = 0.0f;
        sfx_env_conveyor = 0.0f;
        sfx_env_hyd_up = 0.0f;
        sfx_env_hyd_dn = 0.0f;
        last_excavation = ExcavationLoadFeedback{};
        plunge_rate_scale = 1.0f;
        chain_bog_factor = 1.0f;
        boom_refused = 0u;
        boom_ground_blocked = 0u;
        pad_ex[0] = 0u;
        pad_ex[1] = 0u;
    }

    /* Advance telescoping +0.72 m cab-lift mast smoothly at 0.45 m/s (~1.6 s stroke). */
    void step_cab_lift(bool hydraulics_interlocked, float dt) {
        if (!isfinite_f(dt) || dt <= 0.0f) return;
        dt = clampf(dt, 1e-5f, 0.05f);
        if (hydraulics_interlocked) {
            cab_elev_vel_mps = 0.0f;
            return;
        }
        const float goal_m = (cab_elev_target != 0u) ? tx240_cfg::kCabElevationMaxM : 0.0f;
        const float diff = goal_m - cab_elev_m;
        const float max_step = tx240_cfg::kCabElevationRateMps * dt;
        if (absf(diff) <= max_step) {
            cab_elev_vel_mps = (absf(diff) > 1e-5f) ? (diff / dt) : 0.0f;
            cab_elev_m = goal_m;
        } else {
            const float dir = (diff > 0.0f) ? 1.0f : -1.0f;
            cab_elev_vel_mps = dir * tx240_cfg::kCabElevationRateMps;
            cab_elev_m = clampf(cab_elev_m + cab_elev_vel_mps * dt, 0.0f, tx240_cfg::kCabElevationMaxM);
        }
    }

    /* Smoothly swing articulated crumber arm (0 deg stowed <-> -42 deg deployed below -18 deg boom pitch). */
    void step_crumber(float boom_pitch_rad, bool hydraulics_interlocked, float dt) {
        if (!isfinite_f(dt) || dt <= 0.0f) return;
        dt = clampf(dt, 1e-5f, 0.05f);
        if (hydraulics_interlocked) {
            crumber_vel_rad_s = 0.0f;
            return;
        }
        const float goal_rad = compute_tx240_crumber_target_rad(boom_pitch_rad, crumber_stowed);
        const float diff = goal_rad - crumber_angle_rad;
        constexpr float kCrumberRateRadS = 1.15f;
        const float max_step = kCrumberRateRadS * dt;
        if (absf(diff) <= max_step) {
            crumber_vel_rad_s = (absf(diff) > 1e-4f) ? (diff / dt) : 0.0f;
            crumber_angle_rad = goal_rad;
        } else {
            const float dir = (diff > 0.0f) ? 1.0f : -1.0f;
            crumber_vel_rad_s = dir * kCrumberRateRadS;
            crumber_angle_rad = clampf(crumber_angle_rad + crumber_vel_rad_s * dt,
                                       tx240_cfg::kCrumberDeployRad, 0.0f);
        }
    }

    /* Update smooth exponential gain envelopes (0.14 s attack / 0.50 s release) for spatial loop SFX. */
    void step_audio_envelopes(float boom_cmd, float conv_shift_cmd,
                              bool hyd_locked, bool hyd_relief, float dt) {
        if (!isfinite_f(dt) || dt <= 0.0f) return;
        dt = clampf(dt, 1e-4f, 0.05f);
        const float chain_norm = clampf(absf(chain_speed_mps) / tx240_cfg::kChainCutSpeedMps, 0.0f, 1.0f);
        const float dig_norm   = clampf(cut_load_norm, 0.0f, 1.0f);
        const float dig_tgt    = (chain_norm > 0.08f && dig_norm > 0.12f && live_trench_depth_m > 0.02f)
            ? dig_norm : 0.0f;

        const float conv_norm  = clampf(absf(conveyor_speed_mps) / tx240_cfg::kConveyorSpeedMps, 0.0f, 1.0f);
        const float conv_tgt   = (conv_norm > 0.10f)
            ? (conv_norm * (0.65f + 0.35f * (spoil_transit_m3 > 0.004f ? 1.0f : 0.0f))) : 0.0f;

        float hyd_up_tgt = 0.0f;
        float hyd_dn_tgt = 0.0f;
        if (!hyd_locked && !hyd_relief) {
            if (boom_cmd > 0.06f)        hyd_up_tgt = maxf(hyd_up_tgt, absf(boom_cmd));
            else if (boom_cmd < -0.06f)  hyd_dn_tgt = maxf(hyd_dn_tgt, absf(boom_cmd));
            if (cab_elev_vel_mps > 0.02f)        hyd_up_tgt = maxf(hyd_up_tgt, 0.78f);
            else if (cab_elev_vel_mps < -0.02f)  hyd_dn_tgt = maxf(hyd_dn_tgt, 0.72f);
            if (crumber_vel_rad_s > 0.05f)       hyd_up_tgt = maxf(hyd_up_tgt, 0.55f);
            else if (crumber_vel_rad_s < -0.05f) hyd_dn_tgt = maxf(hyd_dn_tgt, 0.50f);
            if (absf(conv_shift_cmd) > 0.08f)    hyd_up_tgt = maxf(hyd_up_tgt, absf(conv_shift_cmd) * 0.45f);
        }

        sfx_env_chain_dig = step_tx240_sfx_envelope(sfx_env_chain_dig, dig_tgt,    dt, 0.14f, 0.50f);
        sfx_env_conveyor  = step_tx240_sfx_envelope(sfx_env_conveyor,  conv_tgt,   dt, 0.14f, 0.50f);
        sfx_env_hyd_up    = step_tx240_sfx_envelope(sfx_env_hyd_up,    hyd_up_tgt, dt, 0.14f, 0.50f);
        sfx_env_hyd_dn    = step_tx240_sfx_envelope(sfx_env_hyd_dn,    hyd_dn_tgt, dt, 0.14f, 0.50f);
    }

    /* Cycle rock cutter chain mode: Off -> Cut -> Reverse -> Off (or direct Reverse when shift_rev). */
    void cycle_chain_mode(bool shift_rev = false) {
        if (shift_rev) {
            chain_mode = (chain_mode == static_cast<uint8_t>(TrencherChainMode::Reverse))
                ? static_cast<uint8_t>(TrencherChainMode::Off)
                : static_cast<uint8_t>(TrencherChainMode::Reverse);
            return;
        }
        chain_mode = static_cast<uint8_t>((chain_mode + 1u) % 3u);
    }

    /* Cycle cross-conveyor discharge direction: Right (-1) -> Left (+1) -> Off (0) -> Right (-1). */
    void cycle_conveyor_dir() {
        if (conveyor_dir < 0) conveyor_dir = 1;
        else if (conveyor_dir > 0) conveyor_dir = 0;
        else conveyor_dir = -1;
    }

    float target_chain_norm() const {
        if (chain_mode == static_cast<uint8_t>(TrencherChainMode::Cut)) return 1.0f;
        if (chain_mode == static_cast<uint8_t>(TrencherChainMode::Reverse)) return -0.40f;
        return 0.0f;
    }

    float target_conveyor_norm() const {
        if (conveyor_dir == 0) return 0.0f;
        const bool active = (chain_mode != static_cast<uint8_t>(TrencherChainMode::Off))
                         || (spoil_transit_m3 > 0.001f);
        return active ? static_cast<float>(conveyor_dir) : 0.0f;
    }
};

/* Analytic coaxial boom lift-cylinder pose result (symmetric for both Left & Right twin cylinders). */
struct Tx240HydraulicPose {
    float lift_barrel_rx_rad = 0.0f;
    float lift_rod_local_rx_rad = 0.0f;
    float lift_cyl_len_m = 1.898f;
    float rod_overlap_m = 0.922f; /* Positive => rod engaged inside barrel (zero pull-out!) */
};

/* Exact YZ-plane coaxial solver for TX240 twin boom lift cylinders across boom_pitch_rad in [-62..+16 deg].
 * Baked mesh rest pose is kBoomRestPitchRad (0 deg horizontal), so rx = boom_pitch_rad:
 * positive rx rotates trailing (-Z) boom around +X to RAISE the rear boom tip upward. */
inline Tx240HydraulicPose solve_tx240_hydraulics(float boom_pitch_rad) {
    Tx240HydraulicPose out{};
    const float clamped_pitch = clampf(isfinite_f(boom_pitch_rad) ? boom_pitch_rad : tx240_cfg::kBoomRestPitchRad,
                                       tx240_cfg::kBoomPitchMinRad, tx240_cfg::kBoomPitchMaxRad);
    const float rx = clamped_pitch - tx240_cfg::kBoomRestPitchRad;

    const Vec3 P = tx240_cfg::kBoomPivot;
    const Vec3 B = tx240_cfg::kLiftCylBarrelPivotL;
    const Vec3 r_loc = tx240_cfg::kLiftCylRodInBoomL;

    // Rest rod anchor in chassis space (at boom_pitch == kBoomRestPitchRad, rx == 0)
    const float r0_y = P.y + r_loc.y;
    const float r0_z = P.z + r_loc.z;
    const float ang0 = atan2f_fast(r0_z - B.z, r0_y - B.y);

    // Live rod anchor after Rx(rx) about boom pivot P:
    //   y' = y*cos(rx) - z*sin(rx),  z' = y*sin(rx) + z*cos(rx)
    const float c = cosf_fast(rx);
    const float s = sinf_fast(rx);
    const float r_y = P.y + (c * r_loc.y - s * r_loc.z);
    const float r_z = P.z + (s * r_loc.y + c * r_loc.z);

    const float dy = r_y - B.y;
    const float dz = r_z - B.z;
    const float ang = atan2f_fast(dz, dy);
    const float d_ang = wrap_pi(ang - ang0);

    out.lift_barrel_rx_rad = d_ang;
    out.lift_rod_local_rx_rad = wrap_pi(d_ang - rx);
    out.lift_cyl_len_m = sqrtf_fast(dy * dy + dz * dz);
    out.rod_overlap_m = (tx240_cfg::kLiftCylBarrelLenM + tx240_cfg::kLiftCylRodLenM) - out.lift_cyl_len_m;
    return out;
}

/* Build a clean 12-point closed stadium loop wrapping two circle centers (u_lo, v_lo) -> (u_hi, v_hi).
 * Winding places outward (+Y) normal strictly away from loop interior along the top/bottom runs & end arcs:
 *   Top run goes from (u_lo, v_lo) -> (u_hi, v_hi); Bottom run returns from (u_hi, v_hi) -> (u_lo, v_lo). */
inline void build_tilted_stadium_loop_12(float u_lo, float v_lo, float u_hi, float v_hi, float radius,
                                         float out_u[12], float out_v[12]) {
    const float du = u_hi - u_lo;
    const float dv = v_hi - v_lo;
    const float len = maxf(1e-4f, sqrtf_fast(du * du + dv * dv));
    const float tu = du / len;   // Unit axis from lo -> hi (+u when horizontal)
    const float tv = dv / len;
    const float nu = -tv;        // Outward top normal (+v when horizontal)
    const float nv =  tu;

    auto pt = [&](float cu, float cv, float ca, float sa, int idx) {
        out_u[idx] = cu + (ca * tu + sa * nu) * radius;
        out_v[idx] = cv + (ca * tv + sa * nv) * radius;
    };

    // Uniform 36 deg steps around both semicircles (clockwise: top -> nose -> bottom -> tail -> top)
    for (int k = 0; k < 6; ++k) {
        const float a = kHalfPi - (static_cast<float>(k) / 5.0f) * kPi;
        pt(u_hi, v_hi, cosf_fast(a), sinf_fast(a), k);
    }
    for (int k = 0; k < 6; ++k) {
        const float a = -kHalfPi - (static_cast<float>(k) / 5.0f) * kPi;
        pt(u_lo, v_lo, cosf_fast(a), sinf_fast(a), 6 + k);
    }
}

/* 4. STRATA TX240 Tracked Rock Trencher Blueprint (24,000 kg, 225 kW 6.8L turbo-diesel, 47-part DAG,
 *    4 SplineLoopDef belts, twin coaxial cylinders, crumber shoe, +0.72 m elevating cab, 10 CoG-balanced probes). */
inline void init_tx240_trencher_blueprint(VehicleBlueprint& bp) {
    clear_blueprint(bp);
    cstr_copy(bp.id, sizeof(bp.id), "dt_trencher_tx240");
    bp.id_hash = fnv1a_str(bp.id);
    cstr_copy(bp.display_name, sizeof(bp.display_name), "STRATA TX240 Tracked Rock Trencher");
    cstr_copy(bp.engine_profile_id, sizeof(bp.engine_profile_id), "dozer_diesel"); // Upgraded to tx240_diesel_i6 on pack load
    bp.category = DT_VF_CAT_EARTHMOVING;
    bp.price_credits = 0u;
    bp.idle_rpm = 820.0f;
    bp.redline_rpm = 2200.0f;
    bp.starts_unlocked = 1u;
    bp.is_external_plugin = 0u;
    bp.valid = 1u;
    bp.default_contact_kind = DT_ENG_CONTACT_STEEL_TRACKS;

    cstr_copy(bp.meta.short_title, sizeof(bp.meta.short_title), "STRATA TX240");
    cstr_copy(bp.meta.pack_slug, sizeof(bp.meta.pack_slug), "tx240-trencher");
    cstr_copy(bp.meta.audio_toml_rel, sizeof(bp.meta.audio_toml_rel), "assets/audio/tx240_audio.toml");
    bp.meta.cap_flags = kCapCabDoor | kCapBicsInterlock | kCapWiper | kCapAirRideSeat
        | kCapCabLift | kCapSpeedRanges | kCapDepthHold | kCapAutoLevel
        | kCapExcavation | kCapTreeFelling | kCapCabDisplays | kCapSmartCreep | kCapBeacon;

    bp.speed_ranges.count = 3u;
    bp.speed_ranges.default_idx = 1u;
    bp.speed_ranges.scales[0] = tx240_cfg::kSpeedRangeScale[0];
    bp.speed_ranges.scales[1] = tx240_cfg::kSpeedRangeScale[1];
    bp.speed_ranges.scales[2] = tx240_cfg::kSpeedRangeScale[2];
    bp.speed_ranges.smart_creep_min_scale = 0.32f;
    bp.speed_ranges.smart_creep_load_start = 0.25f;
    bp.speed_ranges.pivot_range_bias = 0.15f;
    bp.speed_ranges.pivot_range_min = 0.45f;

    bp.cab_lift.enabled = true;
    bp.cab_lift.cab_part_idx = static_cast<uint8_t>(tx240_cfg::kPartRopsCab);
    bp.cab_lift.max_elev_m = tx240_cfg::kCabElevationMaxM;
    bp.cab_lift.rate_mps = tx240_cfg::kCabElevationRateMps;
    bp.cab_lift.hyd_load_weight = 0.25f;
    bp.cab_lift.require_interlock_clear = true;

    bp.powertrain_audio.idle_rpm = 820.0f;
    bp.powertrain_audio.engage_rpm = 1520.0f;
    bp.powertrain_audio.redline_rpm = 2200.0f;
    bp.powertrain_audio.load_rpm_surge = 580.0f;
    bp.powertrain_audio.max_boost_psi = 24.0f;
    bp.powertrain_audio.steer_throttle_weight = 0.55f;
    bp.powertrain_audio.hyd_throttle_weight = 0.65f;
    bp.powertrain_audio.tool_throttle_weight = 0.90f;

    auto fill_uc = [](UndercarriageSpec& u) {
        u.locomotion_kind = DT_VF_LOCO_TRACKED;
        u.source = DT_VF_UNDER_CUSTOM_MESH;
        cstr_copy(u.custom_mesh_tag, sizeof(u.custom_mesh_tag), "tx240_steel_grouser_tracks");
        u.mass_kg = tx240_cfg::kOperatingMassKg;
        u.max_speed_mps = 2.85f;         /* 10.3 km/h travel (Creep 3.2 / Work 6.3 / Travel 10.3 km/h) */
        u.max_reverse_mps = 2.45f;       /* 8.8 km/h reverse */
        u.drive_force_n = 380000.0f;     /* Unstoppable 1.61x weight hydrostatic crawler rimpull */
        u.brake_force_n = 280000.0f;     /* Crisp vanilla-Dozer hydrostatic braking & 30 deg slope hold */
        u.max_steer_rad = 0.0f;
        u.pivot_turn_rate_rad = 0.68f;   /* Authentic heavy 24t hydrostatic crawler pivot speed */
        u.wheel_radius_m = tx240_cfg::kTrackPitchRadius;
        u.wheel_width_m = 0.50f;
        u.track_width_m = tx240_cfg::kTrackHalfSpanX * 2.0f;
        u.wheelbase_m = tx240_cfg::kTrackIdlerZ - tx240_cfg::kTrackSprocketZ;
        u.lateral_grip = 12.5f;
        u.rolling_drag = 0.72f;          /* Realistic steel crawler rolling drag so 225 kW reaches full Travel speed cleanly */
        u.tyre_pressure_bar = 0.0f;
        u.com_local = tx240_cfg::kComLocal;
        u.inertia_radius_m = {2.15f, 2.05f, 1.35f}; /* Heavy 24t pitch/yaw/roll inertia */
        u.power_kw = 225.0f;             /* 300 hp 6.8L hydrostatic turbo-diesel */
        u.throttle_rise_s = 0.40f;       /* Heavy hydrostatic pump swashplate ramp */
        u.steer_rise_s = 0.22f;
        u.brake_rise_s = 0.11f;          /* Snappy vanilla-Dozer hydrostatic stopping */
        u.drive_servo_gain = 0.36f;
        u.brake_servo_gain = 0.38f;
        u.yaw_assist_gain = 0.22f;
        u.grounded_pr_damp_rate = 2.4f;
        u.airborne_ang_damp_rate = 0.45f;
        u.track_pad_half_width_m = 0.26f;
        u.power_v_floor_mps = 0.65f;
    };
    fill_uc(bp.custom_undercarriage);
    bp.stock_undercarriage = bp.custom_undercarriage;
    apply_stock_undercarriage_donor(bp.stock_undercarriage, "dozer");
    bp.stock_undercarriage.wheel_radius_m = tx240_cfg::kTrackPitchRadius;
    bp.stock_undercarriage.pivot_turn_rate_rad = 0.68f;
    bp.undercarriage = bp.custom_undercarriage;

    bp.arrangement.mesh_asset.format = MeshPackFormat::Qh4mV2;
    cstr_copy(bp.arrangement.mesh_asset.asset_path, sizeof(bp.arrangement.mesh_asset.asset_path), "assets/tx240_trencher.qh4m");

    // Exact 47-part v2 DAG (p0..p46: preserves p0..p43 indices, appends twin right cylinder p44/p45 & crumber p46)
    using namespace tx240_cfg;
    const int32_t p_root = bp.arrangement.add_part("chassis", -1, PartRole::Chassis, {0.0f, 0.0f, 0.0f}, quat_identity(), 0u, 0u, 1u, kMatFlagPaintable);
    const int32_t p_fan  = bp.arrangement.add_part("cooling_fan", p_root, PartRole::Custom, kCoolingFanPos, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    const int32_t p_exh  = bp.arrangement.add_part("exhaust_flap", p_root, PartRole::Exhaust, kExhaustFlapPos, quat_identity(), 4u, 0u, 1u, kMatFlagNone);

    const int32_t p_spr_l = bp.arrangement.add_part("track_sprocket_l", p_root, PartRole::TrackRoller, { kTrackHalfSpanX, kTrackHubY, kTrackSprocketZ}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);
    const int32_t p_spr_r = bp.arrangement.add_part("track_sprocket_r", p_root, PartRole::TrackRoller, {-kTrackHalfSpanX, kTrackHubY, kTrackSprocketZ}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);
    const int32_t p_idl_l = bp.arrangement.add_part("track_idler_l", p_root, PartRole::TrackRoller, { kTrackHalfSpanX, kTrackHubY, kTrackIdlerZ}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);
    const int32_t p_idl_r = bp.arrangement.add_part("track_idler_r", p_root, PartRole::TrackRoller, {-kTrackHalfSpanX, kTrackHubY, kTrackIdlerZ}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);

    static constexpr const char* kRlNames[5] = {"road_roller_l0", "road_roller_l1", "road_roller_l2", "road_roller_l3", "road_roller_l4"};
    static constexpr const char* kRrNames[5] = {"road_roller_r0", "road_roller_r1", "road_roller_r2", "road_roller_r3", "road_roller_r4"};
    int32_t p_rl[5]{}, p_rr[5]{};
    for (int i = 0; i < 5; ++i) {
        p_rl[i] = bp.arrangement.add_part(kRlNames[i], p_root, PartRole::TrackRoller, { kTrackHalfSpanX, kRoadRollerY, kRoadRollerZ[i]}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);
    }
    for (int i = 0; i < 5; ++i) {
        p_rr[i] = bp.arrangement.add_part(kRrNames[i], p_root, PartRole::TrackRoller, {-kTrackHalfSpanX, kRoadRollerY, kRoadRollerZ[i]}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);
    }
    const int32_t p_ret_l0 = bp.arrangement.add_part("ret_roller_l0", p_root, PartRole::TrackRoller, { kTrackHalfSpanX, kRetRollerY, kRetRollerZ[0]}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);
    const int32_t p_ret_l1 = bp.arrangement.add_part("ret_roller_l1", p_root, PartRole::TrackRoller, { kTrackHalfSpanX, kRetRollerY, kRetRollerZ[1]}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);
    const int32_t p_ret_r0 = bp.arrangement.add_part("ret_roller_r0", p_root, PartRole::TrackRoller, {-kTrackHalfSpanX, kRetRollerY, kRetRollerZ[0]}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);
    const int32_t p_ret_r1 = bp.arrangement.add_part("ret_roller_r1", p_root, PartRole::TrackRoller, {-kTrackHalfSpanX, kRetRollerY, kRetRollerZ[1]}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);

    const int32_t p_shoe_l = bp.arrangement.add_part("track_shoe_tpl_l", p_root, PartRole::TrackShoe, { kTrackHalfSpanX, 0.0f, 0.0f}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);
    const int32_t p_shoe_r = bp.arrangement.add_part("track_shoe_tpl_r", p_root, PartRole::TrackShoe, {-kTrackHalfSpanX, 0.0f, 0.0f}, quat_identity(), 2u, 0u, 1u, kMatFlagTrackSteel);

    const int32_t p_boom   = bp.arrangement.add_part("boom_assembly", p_root, PartRole::Boom, kBoomPivot, quat_identity(), 0u, 0u, 1u, kMatFlagPaintable);
    const int32_t p_bhead  = bp.arrangement.add_part("boom_head_sprocket", p_boom, PartRole::Custom, {0.0f, 0.0f, 0.0f}, quat_identity(), 3u, 0u, 1u, kMatFlagTrackSteel);
    const int32_t p_btip   = bp.arrangement.add_part("boom_tip_idler", p_boom, PartRole::Custom, kBoomTipIdlerLocal, quat_identity(), 3u, 0u, 1u, kMatFlagTrackSteel);
    const int32_t p_cflt   = bp.arrangement.add_part("chain_flight_tpl", p_boom, PartRole::Custom, {0.0f, 0.0f, 0.0f}, quat_identity(), 3u, 0u, 1u, kMatFlagTrackSteel);
    bp.arrangement.add_part("lift_cyl_barrel_l", p_root, PartRole::Custom, kLiftCylBarrelPivotL, quat_identity(), 0u,    0u, 1u, kMatFlagPaintable);
    bp.arrangement.add_part("lift_cyl_rod_l",    p_boom, PartRole::Custom, kLiftCylRodInBoomL,   quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);

    const int32_t p_conv   = bp.arrangement.add_part("conveyor_frame", p_root, PartRole::Custom, kConveyorPivot, quat_identity(), 1u, 0u, 1u, kMatFlagPaintable);
    const int32_t p_cdrm_l = bp.arrangement.add_part("conveyor_drum_l", p_conv, PartRole::Custom, kConveyorDrumLInConv, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    const int32_t p_cdrm_r = bp.arrangement.add_part("conveyor_drum_r", p_conv, PartRole::Custom, kConveyorDrumRInConv, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    const int32_t p_cclt   = bp.arrangement.add_part("conveyor_cleat_tpl", p_conv, PartRole::Custom, {0.0f, 0.0f, 0.0f}, quat_identity(), 4u, 0u, 1u, kMatFlagRubber);

    const int32_t p_cab    = bp.arrangement.add_part("rops_cab", p_root, PartRole::Cabin, kCabPivot, quat_identity(), 1u, 0u, 1u, kMatFlagPaintable | kMatFlagGlass);
    const int32_t p_door   = bp.arrangement.add_part("cab_door", p_cab, PartRole::Door, kCabDoorPivotInCab, quat_identity(), 1u, 1u, 1u, kMatFlagPaintable | kMatFlagGlass);
    bp.arrangement.add_part("wiper_front",     p_cab, PartRole::Custom, kWiperPivotInCab, quat_identity(), 4u,    0u, 1u, kMatFlagNone);
    const int32_t p_seat   = bp.arrangement.add_part("cab_seat", p_cab, PartRole::Custom, kSeatPivotInCab, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("joystick_l",      p_cab, PartRole::Custom, kJoystickLInCab, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("joystick_r",      p_cab, PartRole::Custom, kJoystickRInCab, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("safety_lock_bar", p_cab, PartRole::Custom, kSafetyLockInCab, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("pedal_l",         p_cab, PartRole::Custom, kPedalLInCab, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("pedal_r",         p_cab, PartRole::Custom, kPedalRInCab, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("warning_beacon",  p_cab, PartRole::Light,  kBeaconPivotInCab, quat_identity(), 0xFFu, 0u, 1u, kMatFlagEmissiveBeacon);
    bp.arrangement.add_part("ground_shadow",   p_root, PartRole::Custom, {0.0f, 0.0f, 0.0f}, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("lift_cyl_barrel_r", p_root, PartRole::Custom, kLiftCylBarrelPivotR, quat_identity(), 0u,    0u, 1u, kMatFlagPaintable);
    bp.arrangement.add_part("lift_cyl_rod_r",    p_boom, PartRole::Custom, kLiftCylRodInBoomR,   quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("crumber_arm",       p_boom, PartRole::Custom, kCrumberPivotInBoom,  quat_identity(), 0u, 0u, 1u, kMatFlagPaintable);
    bp.arrangement.default_module_mask = 0x02u; // Cab door (group 1) installed by default

    // Operator seat (Drive_Dozer, head-only hide in 1st-person cab so hands/arms on live joysticks stay visible!)
    bp.arrangement.add_seat("operator", p_seat, kSeatHipsInSeat, kSafeExitOffsetVeh, true, false, true);
    {
        auto& ik = bp.arrangement.seats[0].ik;
        ik.configured = true;
        cstr_copy(ik.anim_clip, sizeof(ik.anim_clip), "Drive_Dozer");
        ik.left_hand_part = static_cast<uint8_t>(kPartJoystickL);
        ik.right_hand_part = static_cast<uint8_t>(kPartJoystickR);
        ik.left_foot_part = static_cast<uint8_t>(kPartPedalL);
        ik.right_foot_part = static_cast<uint8_t>(kPartPedalR);
        ik.left_hand_offset = kJoystickLGripLocal;
        ik.right_hand_offset = kJoystickRGripLocal;
        ik.left_foot_offset = kPedalPadLocal;
        ik.right_foot_offset = kPedalPadLocal;
        // Leave grip_back_l/r zero so vf_seat_pose.h derives dynamic shoulder-to-grip forearm vectors as joysticks pitch & roll!
        ik.grip_back_l = {0.0f, 0.0f, 0.0f};
        ik.grip_back_r = {0.0f, 0.0f, 0.0f};
        ik.elbow_pole_l = { 0.6515f, -0.5513f, -0.5212f};
        ik.elbow_pole_r = {-0.6515f, -0.5513f, -0.5212f};
        ik.grip_radius_m = 0.020f;
    }

    // 3 Cameras: Chase (11.4 m / 4.6 m / 68 deg), 1st-Person Cab (80 deg FOV, rides up +0.72 m!), Rear-Left Trench Work
    bp.arrangement.add_camera("chase",       p_root, {0.0f, 4.60f, 0.00f}, 68.0f, 11.4f, 4.6f, false);
    bp.arrangement.add_camera("cab",         p_cab,  kCabEyeInCab,         80.0f, 0.0f,  0.0f, true,  kCabMaxLookYawRad, 0.0f, true,  false);
    bp.arrangement.add_camera("trench_work", p_root, kTrenchWorkCamPos,    65.0f, 0.0f,  0.0f, false, kCabMaxLookYawRad, kTrenchWorkYawOffRad, false, false);
    bp.camera_default_pitch_rad[2] = kTrenchWorkPitchRad;

    // 4 Closed SplineLoopDef Belts (Tracks L/R, Rock Cutter Chain, Elevated Spoil Cross-Conveyor)
    float trk_u[12]{}, trk_v[12]{};
    build_tilted_stadium_loop_12(kTrackSprocketZ, kTrackHubY, kTrackIdlerZ, kTrackHubY, kTrackPitchRadius, trk_u, trk_v);
    bp.anim_rig.track_path.point_count = 12u;
    for (int i = 0; i < 12; ++i) {
        bp.anim_rig.track_path.z[i] = trk_u[i];
        bp.anim_rig.track_path.y[i] = trk_v[i];
    }
    bp.anim_rig.track_path.finalize();
    bp.anim_rig.add_spline_loop(static_cast<uint32_t>(p_root), static_cast<uint32_t>(p_shoe_l),
                                kTrackShoeCount, SplineLoopAxisMode::YZ_PitchX, SplineLoopPhaseSignal::TrackDistL,
                                 kTrackHalfSpanX, trk_u, trk_v, 12u);
    bp.anim_rig.add_spline_loop(static_cast<uint32_t>(p_root), static_cast<uint32_t>(p_shoe_r),
                                kTrackShoeCount, SplineLoopAxisMode::YZ_PitchX, SplineLoopPhaseSignal::TrackDistR,
                                -kTrackHalfSpanX, trk_u, trk_v, 12u);

    float chn_u[12]{}, chn_v[12]{};
    build_tilted_stadium_loop_12(kBoomTipIdlerLocal.z, kBoomTipIdlerLocal.y, 0.0f, 0.0f, kChainPitchRadius, chn_u, chn_v);
    bp.anim_rig.add_spline_loop(static_cast<uint32_t>(p_boom), static_cast<uint32_t>(p_cflt),
                                kChainFlightCount, SplineLoopAxisMode::YZ_PitchX, SplineLoopPhaseSignal::ChainDist,
                                0.0f, chn_u, chn_v, 12u);

    // Exact clockwise 10-point raised S-curve spoil cross-conveyor loop (XY_RollZ; top run travels -X -> +X with outward +Y cleats!)
    static constexpr float kConvU[10] = {
        -2.050f, -0.680f,  0.680f,  2.050f,  2.156f,
         2.050f,  0.680f, -0.680f, -2.050f, -2.156f,
    };
    static constexpr float kConvV[10] = {
         0.435f,  0.105f,  0.105f,  0.435f,  0.340f,
         0.245f, -0.095f, -0.095f,  0.245f,  0.340f,
    };
    bp.anim_rig.add_spline_loop(static_cast<uint32_t>(p_conv), static_cast<uint32_t>(p_cclt),
                                kConveyorCleatCnt, SplineLoopAxisMode::XY_RollZ, SplineLoopPhaseSignal::ConveyorDist,
                                0.0f, kConvU, kConvV, 10u);

    // 6 Actuators (0..3 replicated via 0xF4 & VFSV v2; 4..5 local/op-packed)
    bp.anim_rig.add_actuator("boom_pitch",     kBoomPitchMinRad,      kBoomPitchMaxRad,     kBoomPitchDefaultRad, 0.56f, 0.85f);
    bp.anim_rig.add_actuator("chain_drive",   -0.40f,                 1.00f,                0.00f,                2.20f, 0.95f);
    bp.anim_rig.add_actuator("cab_door",       0.00f,                 kCabDoorMaxRad,       0.00f,                1.60f, 0.05f);
    bp.anim_rig.add_actuator("conveyor_drive",-1.00f,                 1.00f,                0.00f,                2.50f, 0.45f);
    bp.anim_rig.add_actuator("conveyor_shift",-kConveyorShiftLimitM,  kConveyorShiftLimitM, 0.00f,                0.55f, 0.30f);
    bp.anim_rig.add_actuator("safety_lock",    0.00f,                 1.00f,                0.00f,                2.50f, 0.04f);

    // Procedural & hydraulic animation channels (27 <= 48)
    const float inv_spr_r = 1.0f / kTrackPitchRadius;
    const float inv_rlr_r = 1.0f / kRoadRollerRadius;
    const float inv_ret_r = 1.0f / kRetRollerRadius;
    const float inv_chn_r = 1.0f / kChainPitchRadius;
    const float inv_cnv_r = 1.0f / kConveyorDrumRadius;

    bp.anim_rig.add_channel(static_cast<uint32_t>(p_fan), AnimKind::Spin, AnimSignal::EngineRpmNorm, {0.0f, 0.0f, 1.0f}, 22.0f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_exh), AnimKind::GaugeNeedle, AnimSignal::EngineRpmNorm, {1.0f, 0.0f, 0.0f}, 0.45f, 0.06f, 0.0f, 0.65f);

    bp.anim_rig.add_channel(static_cast<uint32_t>(p_spr_l), AnimKind::TrackRoller, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, inv_spr_r, 0.0f, -100.0f, 100.0f, -1);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_spr_r), AnimKind::TrackRoller, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, inv_spr_r, 0.0f, -100.0f, 100.0f,  1);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_idl_l), AnimKind::TrackRoller, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, inv_spr_r, 0.0f, -100.0f, 100.0f, -1);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_idl_r), AnimKind::TrackRoller, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, inv_spr_r, 0.0f, -100.0f, 100.0f,  1);
    for (int i = 0; i < 5; ++i) {
        bp.anim_rig.add_channel(static_cast<uint32_t>(p_rl[i]), AnimKind::TrackRoller, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, inv_rlr_r, 0.0f, -100.0f, 100.0f, -1);
        bp.anim_rig.add_channel(static_cast<uint32_t>(p_rr[i]), AnimKind::TrackRoller, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, inv_rlr_r, 0.0f, -100.0f, 100.0f,  1);
    }
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_ret_l0), AnimKind::TrackRoller, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, inv_ret_r, 0.0f, -100.0f, 100.0f, -1);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_ret_l1), AnimKind::TrackRoller, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, inv_ret_r, 0.0f, -100.0f, 100.0f, -1);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_ret_r0), AnimKind::TrackRoller, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, inv_ret_r, 0.0f, -100.0f, 100.0f,  1);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_ret_r1), AnimKind::TrackRoller, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, inv_ret_r, 0.0f, -100.0f, 100.0f,  1);

    // Boom pitches around +X relative to baked 0 deg horizontal rest mesh (+16 deg transport .. -62 deg deep trench)
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_boom), AnimKind::HingeActuator, AnimSignal::Actuator0, {1.0f, 0.0f, 0.0f},
                            1.0f, -kBoomRestPitchRad, kBoomPitchMinRad - kBoomRestPitchRad, kBoomPitchMaxRad - kBoomRestPitchRad);
    // Cab door extends rearward (-Z) from hinge: rotating around -Y swings the free edge outward toward vehicle left (+X)
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_door), AnimKind::HingeActuator, AnimSignal::Actuator2, {0.0f, -1.0f, 0.0f}, 1.0f, 0.0f, 0.0f, kCabDoorMaxRad);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_conv), AnimKind::Suspension,    AnimSignal::Actuator4, {1.0f, 0.0f, 0.0f}, 1.0f, 0.0f, -kConveyorShiftLimitM, kConveyorShiftLimitM);
    // Rock chain headshaft & tip idler spin around X; negative scale matches bottom-run spoil pull toward +Z
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_bhead), AnimKind::Spin, AnimSignal::ChainSpeed, {1.0f, 0.0f, 0.0f}, -inv_chn_r);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_btip),  AnimKind::Spin, AnimSignal::ChainSpeed, {1.0f, 0.0f, 0.0f}, -inv_chn_r);
    // Conveyor drums spin around Z matching top-belt discharge direction (+speed -> Left +X)
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_cdrm_l), AnimKind::Spin, AnimSignal::ConveyorSpeed, {0.0f, 0.0f, 1.0f}, -inv_cnv_r);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_cdrm_r), AnimKind::Spin, AnimSignal::ConveyorSpeed, {0.0f, 0.0f, 1.0f}, -inv_cnv_r);

    // Solid Jolt Compound (10 shapes) + Walkable Decks (7) + Boarding Trigger (1) = 18 <= 24 shapes
    bp.collision.bounding_radius_m = 5.60f;
    bp.collision.min_hull_bottom_y = 0.22f;
    // 2-tier stadium-matched track hull:
    //   - Lower core track_l/r (Y in [0.240, 1.120], Z in [-1.440, +1.440]) stays inside outer probes & climber feelers
    //   - Upper full-length track_upper_l/r (Y in [0.450, 1.150], Z in [-1.980, +1.980]) solidly blocks >= 45 cm barriers
    bp.collision.add_box("track_l",        p_root, { kTrackHalfSpanX, 0.680f,  0.000f}, {0.315f, 0.440f, 1.440f});
    bp.collision.add_box("track_r",        p_root, {-kTrackHalfSpanX, 0.680f,  0.000f}, {0.315f, 0.440f, 1.440f});
    bp.collision.add_box("track_upper_l",  p_root, { kTrackHalfSpanX, 0.800f,  0.000f}, {0.315f, 0.350f, 1.980f});
    bp.collision.add_box("track_upper_r",  p_root, {-kTrackHalfSpanX, 0.800f,  0.000f}, {0.315f, 0.350f, 1.980f});
    bp.collision.add_box("chassis_frame",  p_root, { 0.000f,          1.240f,  0.060f}, {0.740f, 0.360f, 2.240f});
    bp.collision.add_box("engine_hood",    p_root, { 0.000f,          1.960f,  1.340f}, {1.020f, 0.380f, 0.960f});
    bp.collision.add_box("hydraulic_tank", p_root, {-0.620f,          1.842f, -0.510f}, {0.430f, 0.270f, 0.830f});
    bp.collision.add_box("rops_cab_hull",  p_cab,  { 0.000f,          0.825f,  0.000f}, {0.655f, 0.825f, 0.825f});
    bp.collision.add_box("boom_structure", p_boom, { 0.000f,          0.000f, -2.075f}, {0.320f, 0.460f, 2.280f}, quat_identity(), true, kGrainToolObbBody);
    bp.collision.add_box("conveyor_carriage", p_conv, {0.000f,        0.170f,  0.000f}, {2.100f, 0.240f, 0.340f}, quat_identity(), false, kGrainToolObbBody);

    // Walkable Decks (ObjectLayer 8): 3 staggered left boarding steps + fenders + cab landing + starboard service walkway
    bp.collision.add_walkable_deck("left_step_1",               p_root, { 1.480f, 0.280f,  0.250f}, {0.190f, 0.020f, 0.230f});
    bp.collision.add_walkable_deck("left_step_2",               p_root, { 1.480f, 0.580f,  0.250f}, {0.190f, 0.020f, 0.230f});
    bp.collision.add_walkable_deck("left_step_3",               p_root, { 1.480f, 0.880f,  0.250f}, {0.190f, 0.020f, 0.230f});
    bp.collision.add_walkable_deck("left_track_fender",         p_root, { 1.180f, 1.240f,  0.150f}, {0.300f, 0.030f, 1.550f});
    bp.collision.add_walkable_deck("right_track_fender",        p_root, {-1.180f, 1.240f,  0.150f}, {0.300f, 0.030f, 1.550f});
    bp.collision.add_walkable_deck("cab_door_landing",          p_root, { 1.390f, 1.540f, -0.100f}, {0.200f, 0.030f, 0.420f});
    bp.collision.add_walkable_deck("starboard_service_walkway", p_root, {-1.220f, 1.550f, -0.350f}, {0.200f, 0.030f, 1.050f});

    // Boarding trigger volume around left cab ladder & door
    bp.collision.add_trigger("board_zone", p_root, {0.850f, 1.600f, -0.250f}, {1.850f, 1.600f, 2.250f});

    // 10 Ground Suspension Probes (5x2 spanning full idler-to-sprocket footprint +/-1.440 m, front-to-rear):
    // CoG-balanced linear weights (sum(k_i * z_i) / sum(k_i) ~= +0.200 m == com_local.z => 0.00 deg static pitch!),
    // total sum(k_i) = 3,924,000 N/m => exact 0.060 m static sag at rest_len = 0.160 m, probe_y = 0.628 m -> Y = 0.000 m flush!
    constexpr float kProbeY = kTrackPitchRadius + 0.100f;
    constexpr float kRestL  = 0.160f;
    static constexpr float kProbeZ[5] = {
        kTrackProbeZ[0], kTrackProbeZ[1], kTrackProbeZ[2], kTrackProbeZ[3], kTrackProbeZ[4]
    };
    static constexpr float kProbeK[5] = {501641.0f, 447021.0f, 392400.0f, 337779.0f, 283159.0f};
    static constexpr float kProbeC[5] = { 70618.0f,  62929.0f,  55240.0f,  47551.0f,  39862.0f};
    for (int i = 0; i < 5; ++i) {
        bp.collision.add_probe({ kTrackHalfSpanX, kProbeY, kProbeZ[i]}, kRestL, kProbeK[i], kProbeC[i], kTrackPitchRadius, static_cast<int8_t>(i * 2));
        bp.collision.add_probe({-kTrackHalfSpanX, kProbeY, kProbeZ[i]}, kRestL, kProbeK[i], kProbeC[i], kTrackPitchRadius, static_cast<int8_t>(i * 2 + 1));
    }
    // Engine flood box around upper air intake / engine bay (Y ~ 2.25 m)
    bp.collision.flood_box = {{0.000f, 2.250f, 1.200f}, {0.850f, 0.280f, 0.720f}, true};

    // 4 Recovery / Tow Hooks (labels <= 15 chars, synced with tx240_trencher_spec.toml)
    bp.hooks.add_hook("Nose Tow Left",  p_root, DT_VF_HOOK_RECOVERY_EYE,    { 0.610f, 1.192f,  2.530f}, {0, 0,  1}, 240000.0f);
    bp.hooks.add_hook("Nose Tow Right", p_root, DT_VF_HOOK_RECOVERY_EYE,    {-0.610f, 1.192f,  2.530f}, {0, 0,  1}, 240000.0f);
    bp.hooks.add_hook("Rear Tie Left",  p_root, DT_VF_HOOK_LASHING_TIEDOWN, { 0.780f, 1.220f, -2.180f}, {0, 0, -1}, 180000.0f);
    bp.hooks.add_hook("Rear Tie Right", p_root, DT_VF_HOOK_LASHING_TIEDOWN, {-0.780f, 1.220f, -2.180f}, {0, 0, -1}, 180000.0f);

    // 5 Paint Areas (0..4) synced with tx240_trencher_spec.toml
    bp.paint.add_area("chassis_boom",  0.88f, 0.64f, 0.10f);
    bp.paint.add_area("cab_conveyor",  0.16f, 0.18f, 0.19f);
    bp.paint.add_area("undercarriage", 0.14f, 0.15f, 0.16f);
    bp.paint.add_area("cutter_chain",  0.24f, 0.25f, 0.27f);
    bp.paint.add_area("hardware_trim", 0.11f, 0.12f, 0.13f);

    // Declarative dual cab display panels (mounted in rops_cab local space)
    bp.cab_display.parent_part_idx = static_cast<uint8_t>(kPartRopsCab);
    bp.cab_display.redline_rpm = 2200.0f;
    bp.cab_display.has_right_digital = true;
    bp.cab_display.has_left_analog = true;
    bp.cab_display.right_origin = {-0.135381f, 0.585837f,  0.599088f};
    bp.cab_display.right_right  = {-0.962374f, 0.000000f, -0.271729f};
    bp.cab_display.right_up     = {-0.127649f, 0.882791f,  0.452090f};
    bp.cab_display.right_fwd    = { 0.239880f, 0.469765f, -0.849575f};
    bp.cab_display.left_origin  = { 0.465000f, 0.940000f,  0.615000f};
    bp.cab_display.left_right   = {-0.939693f, 0.000000f,  0.342020f};
    bp.cab_display.left_up      = { 0.105690f, 0.951057f,  0.290381f};
    bp.cab_display.left_fwd     = {-0.325280f, 0.309017f, -0.893701f};

    // Tree pushing (Channel 1: 24t crawler) & powered rock-chain tree felling / log bucking (Channel 2)
    bp.tree_interaction.can_push_trees = true;
    bp.tree_interaction.min_push_mass_kg = 4000.0f;
    bp.tree_interaction.push_wake_margin_m = 0.55f;
    bp.tree_interaction.push_assist_force_n = 28000.0f;
    bp.tree_interaction.push_tear_rate_per_s = 0.38f;
    bp.tree_interaction.push_drag_weight_frac = 0.16f;
    bp.tree_interaction.cutter.enabled = true;
    bp.tree_interaction.cutter.parent_part_idx = static_cast<uint8_t>(kPartBoomAssembly);
    bp.tree_interaction.cutter.start_local = {0.0f, -0.35f, -0.55f};
    bp.tree_interaction.cutter.end_local   = {0.0f, -0.35f, -4.15f};
    bp.tree_interaction.cutter.cut_radius_m = 0.45f;
    bp.tree_interaction.cutter.cut_power_m2_per_s = 0.09f;
    bp.tree_interaction.cutter.max_drag_weight_frac = 0.14f;
    bp.tree_interaction.cutter.can_buck_logs = true;
    bp.tree_interaction.cutter.requires_powered_tool = true;

    // Declarative lighting bank (15 emitters <= 16; beacon anchored on rops_cab for exact 1x sweep)
    const uint8_t kWorkFlags = kLightEmitWorldLight | kLightEmitBeamCone | kLightEmitLensGlow;
    const uint8_t kTailFlags = kLightEmitWorldLight | kLightEmitLensGlow;
    const uint8_t kBeacFlags = kLightEmitWorldLight | kLightEmitLensGlow | kLightEmitRotatingSweep | kLightEmitDirectionalFlare;
    const uint8_t root_p     = static_cast<uint8_t>(p_root);
    const uint8_t cab_p      = static_cast<uint8_t>(kPartRopsCab);
    // 2 Nose headlights
    bp.lights.add_emitter(root_p, VfLightCircuit::Headlight, kWorkFlags,
                          { 0.860f, 1.840f, 2.430f}, {0.0f, -0.18f, 1.0f}, {0.95f, 0.98f, 1.0f},
                          5.4f, 0.50f, 30.0f, 18.0f, 38.0f, 0.16f, 9.5f, 0.09f, 1.75f);
    bp.lights.add_emitter(root_p, VfLightCircuit::Headlight, kWorkFlags,
                          {-0.860f, 1.840f, 2.430f}, {0.0f, -0.18f, 1.0f}, {0.95f, 0.98f, 1.0f},
                          5.4f, 0.50f, 30.0f, 18.0f, 38.0f, 0.16f, 9.5f, 0.09f, 1.75f);
    // 2 Rear gantry boom/trench floods
    bp.lights.add_emitter(root_p, VfLightCircuit::WorklightRear, kWorkFlags,
                          { 0.720f, 2.520f, -2.322f}, {0.0f, -0.58f, -0.82f}, {0.95f, 0.98f, 1.0f},
                          4.8f, 0.45f, 24.0f, 30.0f, 58.0f, 0.15f, 7.5f, 0.08f, 1.85f);
    bp.lights.add_emitter(root_p, VfLightCircuit::WorklightRear, kWorkFlags,
                          {-0.720f, 2.520f, -2.322f}, {0.0f, -0.58f, -0.82f}, {0.95f, 0.98f, 1.0f},
                          4.8f, 0.45f, 24.0f, 30.0f, 58.0f, 0.15f, 7.5f, 0.08f, 1.85f);
    // 2 Cab front brow floods
    bp.lights.add_emitter(cab_p, VfLightCircuit::Headlight, kWorkFlags,
                          { 0.480f, 1.524f, 0.914f}, {0.0f, -0.26f, 1.0f}, {0.95f, 0.98f, 1.0f},
                          4.8f, 0.45f, 28.0f, 24.0f, 48.0f, 0.14f, 8.5f, 0.08f, 1.65f);
    bp.lights.add_emitter(cab_p, VfLightCircuit::Headlight, kWorkFlags,
                          {-0.480f, 1.524f, 0.914f}, {0.0f, -0.26f, 1.0f}, {0.95f, 0.98f, 1.0f},
                          4.8f, 0.45f, 28.0f, 24.0f, 48.0f, 0.14f, 8.5f, 0.08f, 1.65f);
    // 2 Cab rear brow floods
    bp.lights.add_emitter(cab_p, VfLightCircuit::WorklightRear, kWorkFlags,
                          { 0.480f, 1.524f, -0.914f}, {0.0f, -0.50f, -0.86f}, {0.95f, 0.98f, 1.0f},
                          4.2f, 0.40f, 22.0f, 28.0f, 55.0f, 0.14f, 7.0f, 0.08f, 1.70f);
    bp.lights.add_emitter(cab_p, VfLightCircuit::WorklightRear, kWorkFlags,
                          {-0.480f, 1.524f, -0.914f}, {0.0f, -0.50f, -0.86f}, {0.95f, 0.98f, 1.0f},
                          4.2f, 0.40f, 22.0f, 28.0f, 55.0f, 0.14f, 7.0f, 0.08f, 1.70f);
    // 1 Rotating amber beacon on rops_cab (above warning_beacon rest_pos for 1x sweep)
    bp.lights.add_emitter(cab_p, VfLightCircuit::RotatingBeacon, kBeacFlags,
                          kBeaconPivotInCab + Vec3{0.0f, 0.08f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.56f, 0.08f},
                          5.0f, 2.00f, 16.0f, 16.0f, 46.0f, 0.25f, 0.0f, 0.0f, 0.0f, 18.0f);
    // 2 Rear red tail lights + 2 rear brake lights
    bp.lights.add_emitter(root_p, VfLightCircuit::Taillight, kTailFlags,
                          { 0.850f, 1.750f, -2.280f}, {0.0f, -0.15f, -1.0f}, {1.0f, 0.08f, 0.04f},
                          1.3f, 0.25f, 8.0f, 35.0f, 72.0f, 0.12f);
    bp.lights.add_emitter(root_p, VfLightCircuit::Taillight, kTailFlags,
                          {-0.850f, 1.750f, -2.280f}, {0.0f, -0.15f, -1.0f}, {1.0f, 0.08f, 0.04f},
                          1.3f, 0.25f, 8.0f, 35.0f, 72.0f, 0.12f);
    bp.lights.add_emitter(root_p, VfLightCircuit::BrakeLight, kTailFlags,
                          { 0.850f, 1.750f, -2.280f}, {0.0f, -0.15f, -1.0f}, {1.0f, 0.06f, 0.03f},
                          3.0f, 1.15f, 11.0f, 35.0f, 75.0f, 0.16f);
    bp.lights.add_emitter(root_p, VfLightCircuit::BrakeLight, kTailFlags,
                          {-0.850f, 1.750f, -2.280f}, {0.0f, -0.15f, -1.0f}, {1.0f, 0.06f, 0.03f},
                          3.0f, 1.15f, 11.0f, 35.0f, 75.0f, 0.16f);
    // 1 Reverse flood
    bp.lights.add_emitter(root_p, VfLightCircuit::ReverseLight, kTailFlags,
                          { 0.000f, 1.820f, -2.300f}, {0.0f, -0.25f, -1.0f}, {0.95f, 0.98f, 1.0f},
                          3.2f, 0.50f, 14.0f, 25.0f, 58.0f, 0.14f);
    // 1 Cab dome
    bp.lights.add_emitter(cab_p, VfLightCircuit::CabDome, kLightEmitNone,
                          { 0.000f, 1.384f,  0.040f}, {0.0f, -1.0f,  0.0f}, {1.0f, 0.92f, 0.78f},
                          1.0f, 0.55f, 2.4f, 180.0f, 180.0f);
}

/* Apply TX240 twin coaxial lift cylinders, articulated crumber shoe, +0.72 m elevating ROPS cab,
 * cab controls, air-ride seat heave, wiper, safety lock bar, and gated amber beacon on top of
 * ArrangementPose after AnimationState::step_and_apply(). */
inline void apply_tx240_articulation_pose(
    const ArrangementDef& def,
    float boom_pitch_rad,
    const VehicleOperatorState& op,
    ArrangementPose& pose,
    const float* seat_heave_override_m = nullptr,
    float cab_elev_m = 0.0f,
    const float* crumber_angle_override_rad = nullptr
) {
    using namespace tx240_cfg;
    if (def.part_count < kPartCount) return;

    const Tx240HydraulicPose hyd = solve_tx240_hydraulics(boom_pitch_rad);
    const Vec3 ax_x{1.0f, 0.0f, 0.0f};
    const Vec3 ax_y{0.0f, 1.0f, 0.0f};
    const Vec3 ax_z{0.0f, 0.0f, 1.0f};

    // Symmetric twin coaxial lift cylinders (Left p27/p28 & Right p44/p45)
    const Quat q_barrel = quat_from_axis_angle(ax_x, hyd.lift_barrel_rx_rad);
    const Quat q_rod    = quat_from_axis_angle(ax_x, hyd.lift_rod_local_rx_rad);
    pose.local_delta[kPartLiftCylBarrelL].rot = q_barrel;
    pose.local_delta[kPartLiftCylRodL].rot    = q_rod;
    pose.local_delta[kPartLiftCylBarrelR].rot = q_barrel;
    pose.local_delta[kPartLiftCylRodR].rot    = q_rod;

    // Articulated trench-cleaning crumber shoe (p46, child of boom_assembly)
    const float crumber_rx = crumber_angle_override_rad
        ? clampf(*crumber_angle_override_rad, kCrumberDeployRad, 0.0f)
        : compute_tx240_crumber_target_rad(boom_pitch_rad, 0u);
    pose.local_delta[kPartCrumberArm].rot = quat_from_axis_angle(ax_x, crumber_rx);

    // Hydraulically elevating pressurized ROPS cab (+0.00..+0.72 m) applied BEFORE evaluate() so
    // door, wiper, seat, joysticks, pedals, beacon, live SDF displays, seated avatar & cab cam ride together!
    const float safe_cab_elev = clampf(isfinite_f(cab_elev_m) ? cab_elev_m : 0.0f, 0.0f, kCabElevationMaxM);
    pose.local_delta[kPartRopsCab].pos = {0.0f, safe_cab_elev, 0.0f};

    const float heave_y = seat_heave_override_m ? *seat_heave_override_m : op.seat_heave_m;
    pose.local_delta[kPartWiperFront].rot    = quat_from_axis_angle(ax_z, op.wiper_angle_rad);
    pose.local_delta[kPartCabSeat].pos       = {0.0f, heave_y, 0.0f};
    pose.local_delta[kPartJoystickL].rot     = quat_mul(quat_from_axis_angle(ax_x, op.joy_l_pitch), quat_from_axis_angle(ax_z, op.joy_l_roll));
    pose.local_delta[kPartJoystickR].rot     = quat_mul(quat_from_axis_angle(ax_x, op.joy_r_pitch), quat_from_axis_angle(ax_z, op.joy_r_roll));
    pose.local_delta[kPartSafetyLockBar].rot = quat_from_axis_angle(ax_x, -clampf(op.lap_bar_rad, 0.0f, kSafetyLockMaxRad));
    pose.local_delta[kPartPedalL].rot        = quat_from_axis_angle(ax_x, op.pedal_l_rad);
    pose.local_delta[kPartPedalR].rot        = quat_from_axis_angle(ax_x, op.pedal_r_rad);
    pose.local_delta[kPartWarningBeacon].rot = quat_from_axis_angle(ax_y, op.beacon_phase_rad);

    pose.evaluate(def);
}

inline float tx240_cut_pressure_pa(uint32_t mat_id, float explicit_cut_pa, bool active_material_rows) {
    if (active_material_rows || (explicit_cut_pa > 0.0f && isfinite_f(explicit_cut_pa))) return explicit_cut_pa;
    return (mat_id < 18u) ? default_soil_cut_pa(mat_id) : 120000.0f;
}

/* The offline catalog convention is:
 *   - Refused (0.0f): asphalt (3), concrete (8), or explicit non-rock hard slab override >= 8.0 MPa
 *   - Carbide Rock-Saw (0.35f, *out_is_rock = true): ice (4), rock (6), quartz (13)
 *   - Full Soil/Earth Trenching (0.80..1.35f): sand (0), gravel (1), clay (2), snow (5), roadmix (7),
 *     duff/grass (9), topsoil (10), moraine (11), dirt (12), quartz_gravel (14), rusty_ore (15),
 *     blue_ore_2 (16), rusty_ore_2 (17), plus custom 5-bit IDs up to 31u.
 * Live IDs are site-local. The terrain bridge supplies a normalized cut pressure instead. */
inline float tx240_rock_chain_cut_rate(uint32_t mat_id, float explicit_cut_pa = -1.0f,
                                      bool* out_is_rock = nullptr, bool active_material_rows = false) {
    if (out_is_rock) *out_is_rock = false;
    if (mat_id >= kGroundMaterialSlots) return 0.0f;
    if (explicit_cut_pa >= kProtectedTerrainCutPa && isfinite_f(explicit_cut_pa)) return 0.0f;
    if (active_material_rows) {
        if (!isfinite_f(explicit_cut_pa) || explicit_cut_pa < 0.0f) return 0.0f;
    } else {
        if (mat_id == 3u || mat_id == 8u) return 0.0f;
        if (mat_id == 4u || mat_id == 6u || mat_id == 13u) {
            if (out_is_rock) *out_is_rock = true;
            return 0.35f;
        }
    }
    const float cut_pa = tx240_cut_pressure_pa(mat_id, explicit_cut_pa, active_material_rows);
    if (cut_pa >= kMaxDiggableSoilCutPa) {
        if (out_is_rock) *out_is_rock = true;
        return 0.35f;
    }
    const float t = clampf((cut_pa - 45000.0f) / 355000.0f, 0.0f, 1.0f);
    return lerpf(1.35f, 0.80f, t);
}

/* Strictly monotonic dimensionless soil/rock cutting hardness [0.28..0.95] from material cut Pa & rock flag.
 * Guarantees harder ground (sand < topsoil < clay < gravel < roadmix < rock) produces strictly higher load,
 * higher drag, slower plunge rate, and stronger chain bogging. */
inline float tx240_material_hardness(uint32_t mat_id, float explicit_cut_pa, bool is_rock,
                                     bool active_material_rows) {
    if (is_rock) return 0.95f;
    const float eff_pa = tx240_cut_pressure_pa(mat_id, explicit_cut_pa, active_material_rows);
    const float h_soil = clampf((eff_pa - 35000.0f) / 365000.0f, 0.0f, 1.0f);
    return clampf(0.28f + 0.57f * sqrtf_fast(h_soil), 0.28f, 0.85f);
}

/* Calibrated plunge rate multiplier relative to 0.036 m/tick base:
 * sand ~1.15x, topsoil ~1.00x, clay ~0.70x, hard gravel ~0.425x, carbide rock-saw 0.35x, refusal 0.0x. */
inline float tx240_material_plunge_scale(uint32_t mat_id, float explicit_cut_pa, float cut_rate, bool is_rock,
                                        bool active_material_rows) {
    if (cut_rate <= 0.0f) return 0.0f;
    if (is_rock) return 0.35f;
    const float eff_pa = tx240_cut_pressure_pa(mat_id, explicit_cut_pa, active_material_rows);
    return clampf(0.26f + 0.89f * (50000.0f / maxf(eff_pa, 45000.0f)), 0.42f, 1.18f);
}

struct TrencherStepResult {
    float carved_m3 = 0.0f;
    uint32_t grains_spawned = 0u;
    float fallback_deposited_m3 = 0.0f;
    bool boom_ground_thud = false;
    ExcavationLoadFeedback excavation{};
    float dig_drag_n = 0.0f;
    float yaw_wall_damp_nm = 0.0f;
    float cut_load_norm = 0.0f;
    bool active_digging = false;
    float live_trench_depth_m = 0.0f;
    float plunge_rate_scale = 1.0f;
    float max_cut_m_out = 0.036f;
    float chain_bog_factor = 1.0f;
    bool boom_refused = false;
    bool boom_ground_blocked = false;
};

using TrencherDepositFn = void (*)(double x, double z, float radius_m, uint32_t mat_id,
                                   float volume_m3, void* user_ctx);

/* Fixed 60 Hz 7-sample rock-chain excavation + reversible cross-conveyor spoil discharge!
 * Safe when called either from GrainSystem::setTools (live 3D grains + deposit fallback on saturation)
 * or offline unit tests / non-grain fallback (deposit_fn only). */
inline TrencherStepResult step_tx240_trenching(
    const VehicleBlueprint& bp,
    const ArrangementPose& pose,
    const Vec3d& veh_pos,
    const Quat& veh_rot,
    const Vec3& veh_vel,
    bool hydraulics_interlocked,
    float dt,
    TerrainHeightFn terrain_fn, void* terrain_ctx,
    GrainTerrainDigFn dig_fn, void* dig_ctx,
    GrainSpawnFn spawn_fn, void* spawn_ctx,
    TrencherDepositFn deposit_fn, void* deposit_ctx,
    GrainMatQueryFn mat_query_fn, void* mat_query_ctx,
    TrencherState& io_tr,
    float* io_active_max_cut_m = nullptr,
    bool active_material_rows = false
) {
    TrencherStepResult res{};
    if (!isfinite_f(dt) || dt <= 0.0f || bp.arrangement.part_count < tx240_cfg::kPartCount) return res;
    dt = clampf(dt, 1e-4f, 0.05f);

    const Mat3 basis = quat_to_mat3(veh_rot);
    constexpr uint32_t kSamples = 7u;
    constexpr float kTMin = 0.15f;
    constexpr float kTMax = 1.00f;
    constexpr float kCutSampleRad = 0.30f; // Crisp 3-cell wide flat-bottomed trench (~0.64 m on 0.25 m grid)
    constexpr float kBasePlungeCutM = 0.036f;
    constexpr float kMaxTransitM3 = 0.85f;
    constexpr float kMaxDischargeM3 = 0.65f;

    // Outward downward normal perpendicular to the tilted boom centerline in boom-local YZ plane
    const Vec3 boom_dir = normalize_or(tx240_cfg::kBoomTipIdlerLocal, {0.0f, 0.0f, -1.0f});
    const Vec3 boom_down{0.0f, boom_dir.z, -boom_dir.y}; // Points -Y when boom_dir = (0, 0, -1)

    // 1. Sample 7 points along active underside of boom_assembly (even when chain is off, to track live trench depth)
    float max_pen = 0.0f;
    uint32_t rock_samples = 0u;
    bool any_refused = false;
    float total_carved = 0.0f;
    uint32_t engaged_samples = 0u;
    uint32_t cuttable_samples = 0u;
    float sum_hardness = 0.0f;
    float sum_plunge_scale = 0.0f;
    float lever_weight_sum = 0.0f;
    Vec3 lever_acc{};
    uint32_t refusal_samples = 0u;
    Vec3 refusal_lever_acc{};
    float max_sample_cut_m = kBasePlungeCutM;

    const bool can_cut = !hydraulics_interlocked
        && (io_tr.chain_speed_mps > 0.15f)
        && (terrain_fn != nullptr);
    const float chain_norm = clampf(io_tr.chain_speed_mps / tx240_cfg::kChainCutSpeedMps, 0.0f, 1.0f);

    if (terrain_fn) {
        // Fast-path when chain is OFF and trencher is idle/transporting: probe boom tip (lowest point)
        // first; if tip is well above ground (>= 0.35 m clearance) skip the remaining 6 terrain queries!
        bool skip_full_scan = false;
        if (!can_cut && io_tr.live_trench_depth_m <= 0.001f && io_tr.prev_boom_in_ground == 0u) {
            const Vec3 tip_boom = tx240_cfg::kBoomTipIdlerLocal + boom_down * tx240_cfg::kChainPitchRadius;
            const Vec3 tip_vp = pose.point_in_vehicle_space(tx240_cfg::kPartBoomAssembly, tip_boom);
            const Vec3 tip_rw = basis.mul(tip_vp);
            const double twx = veh_pos.x + static_cast<double>(tip_rw.x);
            const double twy = veh_pos.y + static_cast<double>(tip_rw.y);
            const double twz = veh_pos.z + static_cast<double>(tip_rw.z);
            const float tip_gy = terrain_fn(twx, twz, static_cast<float>(twy) + 1.5f, terrain_ctx);
            const Vec3 root_vp = pose.point_in_vehicle_space(tx240_cfg::kPartBoomAssembly, boom_down * tx240_cfg::kChainPitchRadius);
            const Vec3 root_rw = basis.mul(root_vp);
            const double rwy = veh_pos.y + static_cast<double>(root_rw.y);
            if (isfinite_f(tip_gy) && static_cast<float>(twy) > tip_gy + 0.35f && rwy >= twy - 0.10) {
                skip_full_scan = true;
            }
        }
        for (uint32_t k = 0u; !skip_full_scan && k < kSamples; ++k) {
            const float frac = static_cast<float>(k) / static_cast<float>(kSamples - 1u);
            const float t = lerpf(kTMin, kTMax, frac);
            const Vec3 pt_boom = tx240_cfg::kBoomTipIdlerLocal * t + boom_down * tx240_cfg::kChainPitchRadius;
            const Vec3 vp = pose.point_in_vehicle_space(tx240_cfg::kPartBoomAssembly, pt_boom);
            const Vec3 rw = basis.mul(vp);
            const double wx = veh_pos.x + static_cast<double>(rw.x);
            const double wy = veh_pos.y + static_cast<double>(rw.y);
            const double wz = veh_pos.z + static_cast<double>(rw.z);

            const float gy = terrain_fn(wx, wz, static_cast<float>(wy) + 1.5f, terrain_ctx);
            if (!isfinite_f(gy)) continue;
            const float pen = gy - static_cast<float>(wy);
            if (pen > max_pen) max_pen = pen;
            if (pen <= 0.008f) continue;

            ++engaged_samples;
            const Vec3 pt_w{static_cast<float>(wx), static_cast<float>(wy), static_cast<float>(wz)};
            lever_acc += pt_w * pen;
            lever_weight_sum += pen;

            uint32_t q_mat = io_tr.spoil_mat_id;
            float q_pa = -1.0f;
            bool is_rock = false;
            const bool have_mat = (mat_query_fn != nullptr) && mat_query_fn(wx, wz, &q_mat, &q_pa, mat_query_ctx);
            const float cut_rate = have_mat ? tx240_rock_chain_cut_rate(q_mat, q_pa, &is_rock, active_material_rows)
                : (active_material_rows ? 0.0f : 1.0f);

            if (!can_cut) {
                // Stopped chain still tracks soil hardness for lateral wall resistance if buried
                if (cut_rate > 0.0f) {
                    sum_hardness += tx240_material_hardness(q_mat, q_pa, is_rock, active_material_rows);
                    ++cuttable_samples;
                }
                continue;
            }

            if (cut_rate <= 0.0f) {
                // Refuse protected or unverified live material before carving.
                any_refused = true;
                refusal_lever_acc += pt_w;
                ++refusal_samples;
                continue;
            }

            if (is_rock) ++rock_samples;
            const float sample_hard = tx240_material_hardness(q_mat, q_pa, is_rock, active_material_rows);
            const float sample_plunge = tx240_material_plunge_scale(q_mat, q_pa, cut_rate, is_rock, active_material_rows);
            sum_hardness += sample_hard;
            sum_plunge_scale += sample_plunge;
            ++cuttable_samples;

            const float sample_max_cut = kBasePlungeCutM * sample_plunge;
            if (sample_max_cut > max_sample_cut_m) max_sample_cut_m = sample_max_cut;
            if (!dig_fn) continue;

            // Single hardness/rock scaling via sample_max_cut (no double *0.35 attenuation on rock!)
            const float cut_depth = clampf(pen * chain_norm * 0.45f, 0.0f, sample_max_cut);
            if (cut_depth <= 0.0015f) continue;

            if (io_active_max_cut_m) *io_active_max_cut_m = sample_max_cut;
            uint32_t carved_mat = q_mat;
            const float dv = dig_fn(wx, wz, gy - cut_depth, kCutSampleRad, &carved_mat, dig_ctx);
            if (!isfinite_f(dv) || dv <= 1e-6f) continue;

            bool post_rock = false;
            const float post_cut_pa = (carved_mat == q_mat) ? q_pa : -1.0f;
            const float post_rate = tx240_rock_chain_cut_rate(carved_mat, post_cut_pa, &post_rock, active_material_rows);
            if (post_rate <= 0.0f) {
                if (active_material_rows) {
                    --cuttable_samples;
                    sum_hardness -= sample_hard;
                    sum_plunge_scale -= sample_plunge;
                    if (is_rock) --rock_samples;
                }
                any_refused = true;
                refusal_lever_acc += pt_w;
                ++refusal_samples;
                continue;
            }
            if (post_rock && !is_rock) ++rock_samples;

            io_tr.spoil_mat_id = carved_mat;
            total_carved += dv;
            const float accepted = minf(dv * kSoilSwellFactor, maxf(0.0f, kMaxTransitM3 - io_tr.spoil_transit_m3));
            io_tr.spoil_transit_by_mat_m3[carved_mat] += accepted;
            io_tr.spoil_transit_m3 += accepted;
        }
    }

    io_tr.live_trench_depth_m = maxf(0.0f, max_pen);
    const uint8_t now_in_ground = (max_pen > 0.025f) ? 1u : 0u;
    if (now_in_ground != 0u && io_tr.prev_boom_in_ground == 0u) {
        res.boom_ground_thud = true;
    }
    io_tr.prev_boom_in_ground = now_in_ground;
    const bool any_rock = rock_samples != 0u;
    io_tr.sawing_rock = any_rock ? 1u : 0u;
    res.carved_m3 = total_carved;
    res.active_digging = (total_carved > 1e-6f);
    res.live_trench_depth_m = io_tr.live_trench_depth_m;

    // 2. Reversible Cross-Conveyor Transit Buffer (0.18 s lag) -> Upward-Outward Rooster-Tail 3D Spoil Arc
    const bool conv_running = !hydraulics_interlocked && (absf(io_tr.conveyor_speed_mps) > 0.20f);
    const float transit_rate = conv_running ? (1.0f / 0.18f) : (total_carved > 1e-6f ? 1.5f : 0.0f);
    if (io_tr.spoil_transit_m3 > 1e-6f && transit_rate > 0.0f) {
        const float requested = io_tr.spoil_transit_m3 * minf(1.0f, transit_rate * dt) + 0.004f * dt;
        const float room = maxf(0.0f, kMaxDischargeM3 - io_tr.spoil_discharge_rem_m3);
        const float fraction = minf(1.0f, minf(requested, room) / io_tr.spoil_transit_m3);
        io_tr.spoil_transit_m3 = 0.0f;
        io_tr.spoil_discharge_rem_m3 = 0.0f;
        for (uint32_t mat = 0; mat < kGroundMaterialSlots; ++mat) {
            float& transit = io_tr.spoil_transit_by_mat_m3[mat];
            float& ready = io_tr.spoil_discharge_by_mat_m3[mat];
            const float volume = transit * fraction;
            transit -= volume;
            ready += volume;
            io_tr.spoil_transit_m3 += transit;
            io_tr.spoil_discharge_rem_m3 += ready;
        }
    }

    if (io_tr.spoil_discharge_rem_m3 >= kGrainVolumeM3) {
        // Compute elevated shiftable conveyor chute tip (Y ~ 2.05 m, X ~ +/-2.15 m) & rooster-tail launch vector
        Vec3 chute_local{};
        Vec3 eject_dir_local{};
        if (io_tr.conveyor_dir > 0) {
            // Left (+X) elevated rooster-tail discharge
            chute_local     = {tx240_cfg::kConveyorDrumLInConv.x + 0.10f, tx240_cfg::kConveyorDrumLInConv.y + 0.09f, 0.0f};
            eject_dir_local = { 1.0f, 0.24f, 0.0f};
        } else if (io_tr.conveyor_dir < 0) {
            // Right (-X) elevated rooster-tail discharge
            chute_local     = {tx240_cfg::kConveyorDrumRInConv.x - 0.10f, tx240_cfg::kConveyorDrumRInConv.y + 0.09f, 0.0f};
            eject_dir_local = {-1.0f, 0.24f, 0.0f};
        } else {
            // Dual-side overflow next to headshaft when conveyor is paused
            const float side = ((io_tr.spawn_rng & 1u) != 0u) ? 1.0f : -1.0f;
            chute_local     = {side * 0.72f, 0.48f, 0.10f};
            eject_dir_local = {side * 0.85f, -0.35f, 0.0f};
        }
        const Vec3 chute_v = pose.point_in_vehicle_space(tx240_cfg::kPartConveyorFrame, chute_local);
        const Vec3 chute_rw = basis.mul(chute_v);
        const Vec3 chute_w{
            static_cast<float>(veh_pos.x + static_cast<double>(chute_rw.x)),
            static_cast<float>(veh_pos.y + static_cast<double>(chute_rw.y)),
            static_cast<float>(veh_pos.z + static_cast<double>(chute_rw.z)),
        };
        const Vec3 eject_dir_w = normalize_or(basis.mul(eject_dir_local), {1.0f, 0.24f, 0.0f});
        const float eject_speed = conv_running ? 3.10f : 0.85f;

        auto next_unit = [&]() -> float {
            io_tr.spawn_rng = io_tr.spawn_rng * 1664525u + 1013904223u;
            return static_cast<float>((io_tr.spawn_rng >> 8u) & 0xFFFFu) * (1.0f / 65535.0f);
        };

        const uint32_t first_mat = io_tr.next_spoil_mat;
        io_tr.next_spoil_mat = static_cast<uint8_t>((first_mat + 1u) % kGroundMaterialSlots);
        bool grain_saturated = false;
        if (spawn_fn) {
            constexpr uint32_t kMaxSpawnsPerTick = 96u;
            const float chute_gy = terrain_fn
                ? terrain_fn(static_cast<double>(chute_w.x), static_cast<double>(chute_w.z), chute_w.y + 1.0f, terrain_ctx)
                : (chute_w.y - 1.0f);
            auto spawn_grain = [&](uint32_t mat) {
                const float jx = (next_unit() * 2.0f - 1.0f) * 0.07f;
                const float jy = (next_unit() * 2.0f - 1.0f) * 0.05f;
                const float jz = (next_unit() * 2.0f - 1.0f) * 0.08f;
                Vec3 sp{chute_w.x + jx, chute_w.y + jy, chute_w.z + jz};
                if (isfinite_f(chute_gy) && sp.y < chute_gy + 0.08f) sp.y = chute_gy + 0.08f;
                const float spd_jit = eject_speed * lerpf(0.86f, 1.16f, next_unit());
                const Vec3 spread{
                    (next_unit() * 2.0f - 1.0f) * 0.18f,
                    (next_unit() * 2.0f - 1.0f) * 0.14f,
                    (next_unit() * 2.0f - 1.0f) * 0.24f,
                };
                const Vec3 sv = veh_vel + eject_dir_w * spd_jit + spread;
                const float sp_a[3] = {sp.x, sp.y, sp.z};
                const float sv_a[3] = {sv.x, sv.y, sv.z};
                return spawn_fn(spawn_ctx, sp_a, sv_a, mat);
            };
            for (uint32_t scan = 0; scan < kGroundMaterialSlots && !grain_saturated
                 && res.grains_spawned < kMaxSpawnsPerTick; ++scan) {
                const uint32_t mat = (first_mat + scan) % kGroundMaterialSlots;
                float& ready = io_tr.spoil_discharge_by_mat_m3[mat];
                while (ready >= kGrainVolumeM3 && res.grains_spawned < kMaxSpawnsPerTick) {
                    if (!spawn_grain(mat)) {
                        grain_saturated = true;
                        break;
                    }
                    ready -= kGrainVolumeM3;
                    ++res.grains_spawned;
                }
            }
            io_tr.spoil_discharge_rem_m3 = 0.0f;
            for (float ready : io_tr.spoil_discharge_by_mat_m3) io_tr.spoil_discharge_rem_m3 += ready;
        }
        // Seamless heightfield windrow fallback when GrainSystem is absent or grain budget saturated
        constexpr float kMinDepositM3 = 0.003f;
        if ((!spawn_fn || grain_saturated) && deposit_fn && io_tr.spoil_discharge_rem_m3 >= kMinDepositM3) {
            const float drop_dist = conv_running ? 1.55f : 0.40f;
            const double bx = static_cast<double>(chute_w.x + eject_dir_w.x * drop_dist);
            const double bz = static_cast<double>(chute_w.z + eject_dir_w.z * drop_dist);
            float budget = 0.045f;
            for (uint32_t scan = 0; scan < kGroundMaterialSlots && budget >= kMinDepositM3; ++scan) {
                const uint32_t mat = (first_mat + scan) % kGroundMaterialSlots;
                float& ready = io_tr.spoil_discharge_by_mat_m3[mat];
                const float dep = minf(ready, budget);
                if (dep < kMinDepositM3) continue;
                deposit_fn(bx, bz, 0.65f, mat, dep, deposit_ctx);
                ready -= dep;
                budget -= dep;
                res.fallback_deposited_m3 += dep;
            }
            io_tr.spoil_discharge_rem_m3 = 0.0f;
            for (float ready : io_tr.spoil_discharge_by_mat_m3) io_tr.spoil_discharge_rem_m3 += ready;
        }
    }

    // 3. Tactile Hardness-Driven Dig Resistance, Plunge Modulation, Concrete Refusal & Trench-Wall Guidance
    const float inst_rate = total_carved / dt;
    io_tr.spoil_rate_m3_s = exp_smooth(io_tr.spoil_rate_m3_s, inst_rate, 8.0f, dt);

    const float veh_weight_n = tx240_cfg::kOperatingMassKg * 9.81f;
    const float sub_frac = clampf(io_tr.live_trench_depth_m / 2.20f, 0.0f, 1.0f);
    const float drive_speed = sqrtf_fast(veh_vel.x * veh_vel.x + veh_vel.z * veh_vel.z);
    const float engagement_frac = clampf(
        (static_cast<float>(engaged_samples) / static_cast<float>(kSamples)) * 0.55f + sub_frac * 0.45f,
        0.0f, 1.0f);
    const float avg_hardness = (cuttable_samples > 0u)
        ? clampf(sum_hardness / static_cast<float>(cuttable_samples), 0.28f, 0.95f)
        : (any_refused ? 1.0f : 0.48f);
    const float avg_plunge_scale = (cuttable_samples > 0u)
        ? clampf(sum_plunge_scale / static_cast<float>(cuttable_samples), 0.35f, 1.18f)
        : 1.0f;

    ExcavationLoadFeedback ex{};
    ex.submerged_frac = sub_frac;
    ex.suppress_cutting_edge_drag = true;

    const bool has_lever = (lever_weight_sum > 1e-5f);
    const Vec3 tooth_lever_w = has_lever ? (lever_acc * (1.0f / lever_weight_sum)) : Vec3{};

    if (!can_cut && engaged_samples > 0u) {
        // Stopped rock chain contacting ground -> physically blocks further boom lowering!
        res.boom_ground_blocked = true;
        res.plunge_rate_scale = 0.0f;
        res.max_cut_m_out = 0.0f;
        io_tr.cut_load_norm = exp_smooth(io_tr.cut_load_norm, 0.0f, 10.0f, dt);
        res.chain_bog_factor = 1.0f;
        if (has_lever) {
            ex.drag_lever_world = tooth_lever_w;
            ex.has_drag_lever = true;
            ex.vertical_reaction_n = clampf(max_pen * 35000.0f, 0.0f, 32000.0f);
        }
        if (sub_frac > 0.02f) {
            ex.drag_force_n = clampf(sub_frac * avg_hardness * veh_weight_n * 0.16f, 0.0f, veh_weight_n * 0.22f);
            ex.lateral_wall_resist_n_per_mps = sub_frac * lerpf(12000.0f, 42000.0f, avg_hardness);
            ex.yaw_wall_damp_nm_per_rad = sub_frac * lerpf(45000.0f, 160000.0f, avg_hardness);
        }
    } else if (can_cut && any_refused && cuttable_samples == 0u) {
        // Concrete / asphalt (>= 8 MPa) refusal: hydraulic stall + upward boom pushback!
        res.boom_refused = true;
        res.plunge_rate_scale = 0.0f;
        res.max_cut_m_out = 0.0f;
        io_tr.cut_load_norm = 1.0f;
        res.chain_bog_factor = lerpf(1.0f, 0.56f, io_tr.cut_load_norm);
        ex.cut_load_norm = 1.0f;
        ex.drag_force_n = veh_weight_n * 0.30f;
        ex.vertical_reaction_n = 42000.0f;
        if (refusal_samples > 0u) {
            ex.drag_lever_world = refusal_lever_acc * (1.0f / static_cast<float>(refusal_samples));
            ex.has_drag_lever = true;
        } else if (has_lever) {
            ex.drag_lever_world = tooth_lever_w;
            ex.has_drag_lever = true;
        }
        ex.lateral_wall_resist_n_per_mps = maxf(0.25f, sub_frac) * 42000.0f;
        ex.yaw_wall_damp_nm_per_rad = maxf(0.25f, sub_frac) * 160000.0f;
    } else if (can_cut && engaged_samples > 0u) {
        // Active cutting: load strictly increases with material hardness x engagement x advance speed!
        const float depth_engage = 0.48f + 0.52f * engagement_frac;
        const float advance_factor = 0.62f + 0.38f * clampf(drive_speed / 1.25f, 0.0f, 1.0f);
        float target_load = clampf(0.14f * chain_norm + avg_hardness * depth_engage * advance_factor * 0.95f, 0.0f, 1.0f);
        if (any_rock) {
            target_load = maxf(target_load, clampf(0.84f + 0.12f * engagement_frac, 0.84f, 0.96f));
        }
        io_tr.cut_load_norm = exp_smooth(io_tr.cut_load_norm, target_load, 10.0f, dt);

        res.plunge_rate_scale = avg_plunge_scale;
        res.max_cut_m_out = kBasePlungeCutM * avg_plunge_scale;
        res.chain_bog_factor = lerpf(1.0f, 0.56f, io_tr.cut_load_norm);

        ex.cut_load_norm = io_tr.cut_load_norm;
        // Tactile dig drag up to 0.32x machine weight (~75 kN on 24t TX240) applied at submerged tooth centroid
        const float drag_depth_w = 0.35f + 0.65f * sub_frac;
        ex.drag_force_n = clampf(io_tr.cut_load_norm * drag_depth_w * veh_weight_n * 0.32f, 0.0f, veh_weight_n * 0.32f);
        if (has_lever) {
            ex.drag_lever_world = tooth_lever_w;
            ex.has_drag_lever = true;
        }
        ex.lateral_wall_resist_n_per_mps = sub_frac * lerpf(12000.0f, 42000.0f, avg_hardness);
        ex.yaw_wall_damp_nm_per_rad = sub_frac * lerpf(45000.0f, 160000.0f, avg_hardness);
        if (any_rock) {
            ex.vertical_reaction_n = 6500.0f * sub_frac;
        }
    } else {
        // Boom clear of ground (idle or spinning chain in air)
        const float air_load = (!hydraulics_interlocked && absf(io_tr.chain_speed_mps) > 0.15f)
            ? (0.14f * clampf(absf(io_tr.chain_speed_mps) / tx240_cfg::kChainCutSpeedMps, 0.0f, 1.0f))
            : 0.0f;
        io_tr.cut_load_norm = exp_smooth(io_tr.cut_load_norm, air_load, 10.0f, dt);
        res.plunge_rate_scale = 1.0f;
        res.max_cut_m_out = kBasePlungeCutM;
        res.chain_bog_factor = lerpf(1.0f, 0.56f, io_tr.cut_load_norm);
        ex.cut_load_norm = io_tr.cut_load_norm;
    }

    io_tr.dig_drag_n = ex.drag_force_n;
    io_tr.yaw_wall_damp_nm_per_rad = ex.yaw_wall_damp_nm_per_rad;
    io_tr.last_excavation = ex;
    io_tr.plunge_rate_scale = res.plunge_rate_scale;
    io_tr.chain_bog_factor = res.chain_bog_factor;
    io_tr.boom_refused = res.boom_refused ? 1u : 0u;
    io_tr.boom_ground_blocked = res.boom_ground_blocked ? 1u : 0u;

    res.excavation = ex;
    res.dig_drag_n = io_tr.dig_drag_n;
    res.yaw_wall_damp_nm = io_tr.yaw_wall_damp_nm_per_rad;
    res.cut_load_norm = io_tr.cut_load_norm;
    return res;
}

} // namespace dt_vf
