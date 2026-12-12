#pragma once
/* Dirt Town Vehicle Framework — Unified World Simulation & Lifecycle Runtime (vf_world.h)
 *
 * Pure freestanding C++20 runtime shared 1:1 between vehicle_framework.dll and
 * host-side ASan+UBSan 16-player / vanilla-roundtrip / physics / audio tests.
 *
 * Stack-frame rule (-mno-stack-arg-probe): all blueprint and vehicle initializations write
 * directly into persistent member storage (zero large stack temporaries).
 */

#include "dt_engine_sounds_api.h"
#include "dt_vehicle_framework_api.h"
#include "vf_animation.h"
#include "vf_arrangement.h"
#include "vf_audio_bridge.h"
#include "vf_blueprints.h"
#include "vf_catalog_spawn.h"
#include "vf_chain_hooks.h"
#include "vf_collision.h"
#include "vf_grain_tools.h"
#include "vf_locomotion.h"
#include "vf_math.h"
#include "vf_multiplayer.h"
#include "vf_paint.h"
#include "vf_persistence.h"
#include "vf_skidsteer_controls.h"
#include "vf_trencher.h"
#include "vf_vehicle_physics.h"
#include <stdint.h>

namespace dt_vf {

enum VfSfxEventBits : uint32_t {
    kSfxEvtNone          = 0u,
    kSfxEvtBucketSlam    = 1u << 0,
    kSfxEvtBucketClonk   = 1u << 1,
    kSfxEvtQaLock        = 1u << 2,
    kSfxEvtDoorOpen      = 1u << 3,
    kSfxEvtDoorClose     = 1u << 4,
    kSfxEvtLapBarLatch   = 1u << 5,
    kSfxEvtWiperSweep    = 1u << 6,
    kSfxEvtHorn          = 1u << 7,
    kSfxEvtTyreDeflate   = 1u << 8,
    kSfxEvtSuspCompress  = 1u << 9,
    kSfxEvtSuspBottomOut = 1u << 10,
    kSfxEvtSuspRebound   = 1u << 11,
    kSfxEvtTurboBov      = 1u << 12,
    kSfxEvtHandbrake     = 1u << 13,
    kSfxEvtGearShift      = 1u << 14,
    kSfxEvtChassisImpact  = 1u << 15,
    kSfxEvtChainClutch    = 1u << 16,
    kSfxEvtBoomGroundThud = 1u << 17,
};

struct VehicleInstance {
    bool active;
    uint32_t instance_uid;
    uint32_t blueprint_idx;
    VehicleAuthority auth;

    // Spatial & physics state
    Vec3d pos;
    Quat rot;
    Vec3 vel;
    Vec3 ang_vel;
    float yaw;

    // Live customizable runtime config
    UndercarriageSpec undercarriage;
    ArrangementPose pose;
    AnimationState anim;
    PaintState paint;
    WinchAndChainState chain;
    DriveControls controls;

    // Synced remote telemetry (consumed when !local_auth for wheels, tracks, steering, audio, dead-reckoning)
    float net_steer_rad;
    float net_wheel_speed_l;
    float net_wheel_speed_r;
    float last_ground_y;
    uint8_t net_gear;
    uint8_t net_flags;
    uint8_t was_grounded;
    uint8_t jolt_shapes_dirty;

    // Runtime telemetry & handles
    uint32_t audio_voice_handle;
    uint32_t jolt_solid_body_id;
    uint32_t jolt_walk_body_id;
    void* jolt_world_ptr;
    float current_rpm;
    float current_speed_mps;
    bool cab_camera;
    bool engine_flooded;
    bool engine_running;             /* True iff ground engine is running (local: seat occupied && !flooded; remote: net_flags & 1) */
    uint8_t prev_engine_running;     /* Previous running state for clean DT_ENG_SHOT_START / DT_ENG_SHOT_STOP edge triggers */
    uint8_t adopted_from_disconnect; /* 1 = quota-exempt orphan adopted by Host on peer disconnect */
    uint16_t config_seq;             /* Monotonic config sequence for 0xF3 ordering */
    uint8_t light_mode;              /* 0=Off, 1=WorkLights, 2=WorkLights+Beacon */
    uint8_t hyd_relief_active;       /* 1 when operator stalls boom/bucket against end-stop */
    uint8_t prev_rev_gear;
    uint8_t prev_low_range;
    uint8_t prev_buggy_vgear;
    VehicleOperatorState op;
    TrencherState trencher;
    float last_wheel_comp[8];
    float prev_wheel_comp[8];
    float render_wheel_comp[8];
    float prev_ground_y;
    float render_ground_y;
    float render_seat_heave_m;
    float last_jolt_actuators[kMaxActuators];
    float jolt_rebuild_accum_s;
    float mp_send_accum_s;
    float gear_shift_sfx_cooldown_s;
    float dig_fallback_accum_s;
    float prev_net_actuators[kMaxActuators];
    float last_actuator_vel[kMaxActuators];     /* Live actuator angular rates (rad/s) for grain tool vel */
    float last_eff_actuator_cmd[kMaxActuators]; /* Effective normalized cmd incl. Boom Float & Auto-Level */
    float remote_hyd_rate[2];                   /* Remote MP actuator slew rates (boom, bucket) for spatial SFX */
    float remote_conv_shift_cmd;                /* Remote MP TX240 conveyor shift command for spatial SFX */
    float bucket_load_m3;                       /* Live excavated dirt volume carried in bucket */
    float bucket_load_kg;                       /* Live GPU grain payload mass (kg) carried in bucket */
    uint32_t bucket_mat_id;                     /* Material index of excavated dirt */
    uint32_t grain_tool_start;                  /* First DtGrainTool index emitted for this vehicle */
    uint32_t grain_tool_end;                    /* One-past-last DtGrainTool index */
    uint32_t bucket_grain_start;                /* First bucket-shell DtGrainTool index */
    uint32_t bucket_grain_end;                  /* One-past-last bucket-shell DtGrainTool index */
    Vec3 grain_drag_force_world;                /* Smoothed bounded GPU grain dig resistance (N) */
    float cut_rem_m3[kGroundMaterialSlots];     /* Fractional carved soil volume per material for 3D grain spawn */
    uint32_t grain_spawn_rng;                   /* Deterministic LCG seed for subtle cavity grain spread */
    Vec3 staged_chain_force_world;              /* Accumulated external chain impulse (N*s) across substeps */
    Vec3 staged_chain_torque_world;             /* Accumulated external chain angular impulse (N*m*s) */
    float impact_sfx_cooldown_s;
    float last_tool_dig_load;
    float last_gravel_scrub;
    float last_lateral_skid;
    float last_boost_norm;
    // Smoothed hydrostatic / drivetrain input states (matches stock stroke_s / rise_s heavy feel!)
    float smooth_throttle;
    float smooth_drive_signed;                  /* Continuous [-1..+1] forward/reverse drive ramp */
    float smooth_brake;
    float smooth_steer;
    uint32_t sfx_oneshot_mask;                  /* Rising-edge SFX events consumed by vf_sfx_mixer */
    uint32_t mp_pending_sfx_mask;               /* Rising-edge SFX events queued until next 0xF4 MP send */
    uint32_t prev_sfx_oneshot_mask;             /* Edge detector so uncleared bits are never re-broadcast */

    // Fixed-step render interpolation state (lockstepped to Dirt Town's live World::step + render_interp_alpha!)
    Vec3d prev_pos;
    Quat prev_rot;
    Vec3d render_pos;
    Quat render_rot;
    float render_yaw;
    float prev_seat_heave_m;
    uint8_t has_render_pose;
    uint8_t last_has_cutting_edge;
    float last_bucket_world_pitch_rad;
    float last_tool_contact_pen_m;
    Vec3 last_tool_contact_world;
    Vec3 last_edge_world[kToolEdgeSampleCount];
    float last_edge_pen_m[kToolEdgeSampleCount];
    LocomotionStepOut last_loco;

    // Parked-vehicle physics sleep & Jolt transform dirty-tracking (saves ~50 terrain queries + 16 raycasts/tick/vehicle)
    float sleep_timer_s;
    uint8_t is_sleeping;
    uint8_t sleep_terrain_probe_div;
    uint8_t has_jolt_sync_pose;
    Vec3d last_jolt_sync_pos;
    Quat last_jolt_sync_rot;

    // Vehicle Framework 2.0: true Jolt Dynamic Rigid-Body state & Ackermann/high-Hz spline interpolation
    uint8_t jolt_dynamic_active;      /* 1 = driven by true Jolt Dynamic Body (Layer 1) + Wheel/Track impulses */
    uint8_t jolt_teleport_dirty;      /* 1 = push authoritative pos/rot + zero vel into Jolt on next pre-step */
    uint8_t jolt_boom_cutting_mode;   /* 1 = submerging cutting tool (TX240 boom / S70 bucket cutting edge) omitted from Jolt terrain OBBs */
    uint8_t jolt_pad_0;
    float jolt_pre_vel_y;             /* Pre-Jolt vertical velocity for exact post-Jolt seat suspension accel */
    float render_interp_alpha;        /* Live engine render_interp_alpha [0..1] for smooth spline belt rendering */
    float last_wheel_steer_l_rad;     /* Ackermann left front wheel angle (rad) */
    float last_wheel_steer_r_rad;     /* Ackermann right front wheel angle (rad) */
    Vec3 jolt_com_local;              /* CoM offset currently baked into Jolt OffsetCenterOfMassShape */
    float last_sum_jn;
    float last_first_hit_y;
    uint32_t last_first_hit_bid;
    uint32_t last_grounded_count;

    // Per-vehicle tree interaction feedback (populated pre-tick by vf_trees.h bridge)
    float tree_contact_load;
    float tree_drag_force_n;
    Vec3 tree_drag_lever_world;
    uint8_t has_tree_drag_lever;
    uint8_t tree_sawing_active;
    uint8_t tree_touching_chassis;
    uint8_t tree_pad_0;

    // External plugin replicated & persisted auxiliary state (e.g., QH-400 fuel_pct & doors/lights/wipers/crashed)
    float ext_saved_fuel_pct;
    uint8_t ext_saved_flags;
    uint8_t ext_state_valid;
    uint8_t ext_pad_0[2];

    void push_sfx_event(uint32_t bits) {
        sfx_oneshot_mask |= bits;
        mp_pending_sfx_mask |= bits;
    }

    void latch_sfx_edges() {
        const uint32_t rising = sfx_oneshot_mask & ~prev_sfx_oneshot_mask;
        mp_pending_sfx_mask |= rising;
        prev_sfx_oneshot_mask = sfx_oneshot_mask;
    }

    void wake() {
        is_sleeping = 0u;
        sleep_timer_s = 0.0f;
        sleep_terrain_probe_div = 0u;
    }

    /* True iff the driver seat (seat 0) is occupied by any player (local or remote). */
    bool is_seat_occupied() const {
        return auth.driver_slot >= 0;
    }

    /* Desired engine running state for ground vehicles:
     *   - local_auth: driver seat occupied AND not flooded
     *   - remote proxy: replicated kVfStateFlagRunning (net_flags bit 0) AND not flooded */
    bool compute_engine_running(bool local_auth) const {
        if (engine_flooded) return false;
        return local_auth ? is_seat_occupied() : ((net_flags & kVfStateFlagRunning) != 0u);
    }

    void snap_render_pose() {
        prev_pos = pos;
        prev_rot = rot;
        render_pos = pos;
        render_rot = rot;
        render_yaw = yaw;
        op.prev_seat_heave_m = op.seat_heave_m;
        prev_seat_heave_m = op.seat_heave_m;
        render_seat_heave_m = op.seat_heave_m;
        trencher.prev_cab_elev_m = trencher.cab_elev_m;
        trencher.render_cab_elev_m = trencher.cab_elev_m;
        trencher.prev_chain_dist_m = trencher.chain_dist_m;
        trencher.prev_conveyor_dist_m = trencher.conveyor_dist_m;
        anim.snapshot_prev_track();
        render_interp_alpha = 1.0f;
        prev_ground_y = last_ground_y;
        render_ground_y = last_ground_y;
        for (int w = 0; w < 8; ++w) {
            prev_wheel_comp[w] = last_wheel_comp[w];
            render_wheel_comp[w] = last_wheel_comp[w];
        }
        has_render_pose = 1u;
    }

    Vec3d display_pos() const { return has_render_pose ? render_pos : pos; }
    Quat display_rot() const { return has_render_pose ? render_rot : rot; }
    float display_yaw() const { return has_render_pose ? render_yaw : yaw; }
    float display_seat_heave_m() const { return has_render_pose ? render_seat_heave_m : op.seat_heave_m; }
    float display_cab_elev_m() const { return has_render_pose ? trencher.render_cab_elev_m : trencher.cab_elev_m; }
    float display_wheel_comp(uint32_t idx) const {
        if (idx >= 8u) return 0.0f;
        return has_render_pose ? render_wheel_comp[idx] : last_wheel_comp[idx];
    }
    float display_ground_y() const { return has_render_pose ? render_ground_y : last_ground_y; }

    void clear_bucket_payload_state() {
        bucket_load_m3 = 0.0f;
        bucket_load_kg = 0.0f;
        grain_drag_force_world = {};
        for (float& remainder : cut_rem_m3) remainder = 0.0f;
    }

    void reset_empty() {
        __builtin_memset(this, 0, sizeof(*this));
        rot = quat_identity();
        prev_rot = quat_identity();
        render_rot = quat_identity();
        last_jolt_sync_rot = quat_identity();
        jolt_solid_body_id = 0xFFFFFFFFu;
        jolt_walk_body_id = 0xFFFFFFFFu;
        render_interp_alpha = 1.0f;
        auth.driver_slot = -1;
        light_mode = 1u;
        grain_spawn_rng = 0x9E3779B9u;
        ext_saved_fuel_pct = 86.0f;
        ext_saved_flags = 0u;
        ext_state_valid = 0u;
        op.reset_defaults();
        trencher.reset_defaults();
        for (uint32_t i = 0; i < kMaxSeatsPerVehicle; ++i) auth.seat_occupants[i] = -1;
    }
};

/* target_slot == -1 => broadcast to all peers except exclude_slot; >= 0 => unicast to target_slot. */
using SendNetPacketFn = void (*)(int32_t target_slot, int32_t exclude_slot, bool reliable,
                                 const uint8_t* data, size_t len, void* user_ctx);
using DestroyJoltBodyFn = void (*)(uint32_t solid_id, uint32_t walk_id, void* jolt_world_ptr, void* user_ctx);

struct WorldObstacleHit {
    bool hit = false;
    float dist_m = 0.0f;
    Vec3 hit_pos{};
    Vec3 hit_normal{};
};
using WorldObstacleProbeFn = bool (*)(const Vec3d& origin, const Vec3& dir, float max_dist,
                                      uint32_t ignore_body_a, uint32_t ignore_body_b,
                                      WorldObstacleHit& out_hit, void* user_ctx);
using TerrainDigFn = float (*)(double x, double z, float target_y, float radius_m,
                               uint32_t* out_mat_id, void* user_ctx);
using TerrainDepositFn = void (*)(double x, double z, float radius_m, uint32_t mat_id,
                                  float volume_m3, void* user_ctx);
using HostEconomyChargeFn = bool (*)(int32_t player_slot, double cost_credits, void* user_ctx);

struct VehicleFrameworkWorld {
    VehicleBlueprint blueprints[kMaxBlueprints]{};
    char blueprint_pack_dirs[kMaxBlueprints][260]{};
    uint32_t blueprint_count = 0u;

    AttachmentDef attachments[kMaxAttachments]{};
    uint32_t attachment_count = 0u;

    VehicleInstance vehicles[kMaxActiveVehicles]{};
    uint32_t next_uid_seq = 1u;
    uint32_t sim_tick = 0u;
    static constexpr double kFixedStepD = 1.0 / 120.0;
    static constexpr float kFixedStepS = 1.0f / 120.0f;
    double fixed_accum_s = 0.0;
    double avg_frame_dt_s = 1.0 / 60.0;
    float sim_time_s = 0.0f;
    float last_interp_alpha = 1.0f;
    bool grain_system_live = false;   /* True when native GPU GrainSystem callbacks drive 3D soil/pouring */
    float active_dig_max_cut_m = 0.026f; /* Scoped per-tool max vertical cut depth (m/tick) for live_terrain_dig_cb */

    // Per-player [0..15] owned unlock bitmaps (vehicles + purchasable/included attachments).
    // Combined max (16 + 16 = 32) fits identically inside VFSV v2 kMaxSavedBlueprints = 32!
    static_assert(kMaxBlueprints + kMaxAttachments <= kMaxSavedBlueprints,
                  "Vehicle blueprints + attachments must fit inside VFSV v2 owned capacity!");
    uint32_t player_owned_mask[kMaxPlayers16]{};
    uint32_t player_owned_attachments_mask[kMaxPlayers16]{};

    VehicleAudioBridge audio{};
    SendNetPacketFn net_send_fn = nullptr;
    void* net_send_ctx = nullptr;
    DestroyJoltBodyFn jolt_destroy_fn = nullptr;
    void* jolt_destroy_ctx = nullptr;
    WorldObstacleProbeFn obstacle_probe_fn = nullptr;
    void* obstacle_probe_ctx = nullptr;
    WorldSurfaceProbeFn surface_probe_fn = nullptr;
    void* surface_probe_ctx = nullptr;
    JoltDynamicImpulseSink jolt_impulse_sink{};
    TerrainDigFn terrain_dig_fn = nullptr;
    TerrainDigFn terrain_trench_dig_fn = nullptr;
    TerrainDepositFn terrain_deposit_fn = nullptr;
    void* terrain_edit_ctx = nullptr;
    GrainMatQueryFn terrain_mat_query_fn = nullptr;
    void* terrain_mat_query_ctx = nullptr;
    HostEconomyChargeFn host_economy_fn = nullptr;
    void* host_economy_ctx = nullptr;
    bool economy_dirty_for_save = false;
    int32_t local_player_slot = 0;

    bool set_blueprint_pack_dir(uint32_t bp_idx, const char* dir) {
        if (bp_idx >= kMaxBlueprints || !dir) return false;
        cstr_copy(blueprint_pack_dirs[bp_idx], sizeof(blueprint_pack_dirs[bp_idx]), dir);
        return true;
    }

    const char* get_blueprint_pack_dir(uint32_t bp_idx) const {
        if (bp_idx >= kMaxBlueprints) return "";
        return blueprint_pack_dirs[bp_idx];
    }

    static float vehicle_tyre_spring_scale(const VehicleInstance& v, const VehicleBlueprint& bp) {
        if (v.undercarriage.locomotion_kind == DT_VF_LOCO_TRACKED) return 1.0f;
        const uint8_t idx = (v.op.tyre_pressure_idx < 3u) ? v.op.tyre_pressure_idx : 0u;
        if (cstr_eq(bp.id, "dt_skidsteer_compact")) return kSkidSteerTyrePresets[idx].spring_scale;
        if (cstr_eq(bp.id, "dt_buggy_maverick")) return kBuggyTyrePresets[idx].spring_scale;
        return 1.0f;
    }

    static float vehicle_wheel_visual_scale(const VehicleInstance& v, const VehicleBlueprint& bp) {
        if (v.undercarriage.locomotion_kind == DT_VF_LOCO_TRACKED) return 1.0f;
        if (bp.custom_undercarriage.wheel_radius_m <= 0.10f) return 1.0f;
        return clampf(v.undercarriage.wheel_radius_m / bp.custom_undercarriage.wheel_radius_m, 0.65f, 1.75f);
    }

    static void apply_undercarriage_visuals(VehicleInstance& v, const VehicleBlueprint& bp) {
        const bool tracked = (v.undercarriage.locomotion_kind == DT_VF_LOCO_TRACKED);
        const bool is_skidsteer = cstr_eq(bp.id, "dt_skidsteer_compact");
        if (is_skidsteer) {
            // Group 4 (stock Bandvagn tracks) XOR Group 5 (custom rubber wheels) so sync_visibility stays consistent!
            v.pose.set_module_group_visible(bp.arrangement, 4u, tracked);
            v.pose.set_module_group_visible(bp.arrangement, 5u, !tracked);
        } else if (bp.meta.has_cap(kCapRoofLightbar)) {
            // Keep the 3D lightbar frame mounted on the roof; v.op.roof_lightbar_on gates LEDs & beam independently!
            v.pose.set_module_group_visible(bp.arrangement, 2u, true);
        }
    }

    static void apply_operator_bits_to_vehicle(VehicleInstance& v, const VehicleBlueprint& bp, uint16_t bits) {
        bool winch_flag = false;
        if (!unpack_operator_bits(bits, v.op, &winch_flag)) return;
        v.light_mode = v.op.light_mode;
        if (cstr_eq(bp.id, "dt_skidsteer_compact")) {
            v.undercarriage.tyre_pressure_bar = kSkidSteerTyrePresets[v.op.tyre_pressure_idx].bar;
        } else if (bp.meta.has_cap(kCapTyrePressure)) {
            v.undercarriage.tyre_pressure_bar = kBuggyTyrePresets[v.op.tyre_pressure_idx].bar;
        }
        if (bp.meta.has_cap(kCapRoofLightbar)) {
            v.pose.set_module_group_visible(bp.arrangement, 2u, true);
        }
        if (!winch_flag && v.chain.winch_attached) {
            v.chain.detach_winch();
        }
    }

    /* Merge trencher excavation feedback and live tree push/cutter feedback into one unified solver struct. */
    static ExcavationLoadFeedback build_excavation_feedback(const VehicleInstance& v, const VehicleBlueprint& bp) {
        ExcavationLoadFeedback ex{};
        const bool is_trencher = cstr_eq(bp.id, "dt_trencher_tx240");
        if (is_trencher) {
            ex = v.trencher.last_excavation;
            // Preserve compatibility with tests that poke scalar trencher drag/damp fields directly.
            if (ex.drag_force_n < v.trencher.dig_drag_n) ex.drag_force_n = v.trencher.dig_drag_n;
            if (ex.yaw_wall_damp_nm_per_rad < v.trencher.yaw_wall_damp_nm_per_rad) {
                ex.yaw_wall_damp_nm_per_rad = v.trencher.yaw_wall_damp_nm_per_rad;
            }
            if (ex.cut_load_norm < v.trencher.cut_load_norm) ex.cut_load_norm = v.trencher.cut_load_norm;
            ex.suppress_cutting_edge_drag = true;
        }
        if (v.tree_drag_force_n > 1.0f || v.tree_contact_load > 0.01f) {
            const float max_comb_drag = maxf(250.0f, v.undercarriage.mass_kg) * 9.81f * 0.40f;
            const float prev_drag = ex.drag_force_n;
            ex.drag_force_n = minf(ex.drag_force_n + maxf(0.0f, v.tree_drag_force_n), max_comb_drag);
            ex.cut_load_norm = clampf(maxf(ex.cut_load_norm, v.tree_contact_load), 0.0f, 1.0f);
            if (v.has_tree_drag_lever != 0u && (!ex.has_drag_lever || v.tree_drag_force_n > prev_drag)) {
                ex.drag_lever_world = v.tree_drag_lever_world;
                ex.has_drag_lever = true;
            }
        }
        return ex;
    }

    /* Deduplicated coilover compression / bottom-out / rebound detector for kCapSuspSfx vehicles. */
    static void detect_susp_impact_sfx(const float prev_comp[8], const float cur_comp[8],
                                       const Vec3& vel, float step_dt, uint8_t& out_mask) {
        if (step_dt <= 1e-5f) return;
        float max_comp_rate = 0.0f;
        float max_comp_val = 0.0f;
        bool any_rebound = false;
        for (int w = 0; w < 4; ++w) {
            const float rate = (cur_comp[w] - prev_comp[w]) / step_dt;
            if (rate > max_comp_rate) max_comp_rate = rate;
            if (cur_comp[w] > max_comp_val) max_comp_val = cur_comp[w];
            if (prev_comp[w] > 0.25f && cur_comp[w] <= 0.02f) any_rebound = true;
        }
        if (max_comp_val > 0.90f && max_comp_rate > 1.8f) out_mask |= 1u;
        else if (max_comp_rate > 2.4f) out_mask |= 2u;
        if (any_rebound && length(vel) > 5.0f) out_mask |= 4u;
    }

    /* Declarative hydraulic cab-elevation step driven by VehicleBlueprint::cab_lift. */
    static void step_vehicle_cab_lift(VehicleInstance& v, const VehicleBlueprint& bp, float step_dt) {
        if (!bp.meta.has_cap(kCapCabLift) || !bp.cab_lift.enabled || step_dt <= 1e-5f) return;
        const bool blocked = bp.cab_lift.require_interlock_clear && (v.op.hydraulics_interlocked != 0u);
        const float max_e = (bp.cab_lift.max_elev_m > 0.01f) ? bp.cab_lift.max_elev_m : tx240_cfg::kCabElevationMaxM;
        const float rate = (bp.cab_lift.rate_mps > 0.01f) ? bp.cab_lift.rate_mps : tx240_cfg::kCabElevationRateMps;
        const float tgt = (v.trencher.cab_elev_target != 0u) ? max_e : 0.0f;
        if (blocked) {
            v.trencher.cab_elev_vel_mps = 0.0f;
            return;
        }
        const float diff = tgt - v.trencher.cab_elev_m;
        const float max_step = rate * step_dt;
        if (absf(diff) <= max_step) {
            v.trencher.cab_elev_vel_mps = diff / step_dt;
            v.trencher.cab_elev_m = tgt;
        } else {
            const float dir = (diff > 0.0f) ? 1.0f : -1.0f;
            v.trencher.cab_elev_m = clampf(v.trencher.cab_elev_m + dir * max_step, 0.0f, max_e);
            v.trencher.cab_elev_vel_mps = dir * rate;
        }
    }

    static bool validate_blueprint(const VehicleBlueprint& bp) {
        if (!bp.valid || !bp.id[0]) return false;
        if (!bp.arrangement.validate()) return false;
        const uint32_t pcount = bp.arrangement.part_count;
        if (!bp.anim_rig.validate(pcount)) return false;
        if (!bp.collision.validate(pcount)) return false;
        if (!bp.hooks.validate(pcount)) return false;
        return true;
    }

    void reset_player_ownership_defaults() {
        for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
            player_owned_mask[p] = 0u;
            player_owned_attachments_mask[p] = 0u;
        }
        for (uint32_t i = 0; i < blueprint_count; ++i) {
            if (blueprints[i].valid && blueprints[i].starts_unlocked) {
                for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
                    player_owned_mask[p] |= (1u << i);
                }
            }
        }
        for (uint32_t a = 0; a < attachment_count; ++a) {
            if (attachments[a].valid && attachments[a].starts_unlocked) {
                for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
                    player_owned_attachments_mask[p] |= (1u << a);
                }
            }
        }
    }

    bool commit_inplace_blueprint(uint32_t idx) {
        if (idx >= kMaxBlueprints) return false;
        auto& bp = blueprints[idx];
        if (!validate_blueprint(bp)) {
            clear_blueprint(bp);
            return false;
        }
        bp.id_hash = fnv1a_str(bp.id);
        for (uint32_t a = 0; a < attachment_count; ++a) {
            if (attachments[a].valid && attachments[a].id_hash == bp.id_hash) {
                clear_blueprint(bp);
                return false;
            }
        }
        if (bp.idle_rpm <= 1.0f) bp.idle_rpm = 700.0f;
        if (bp.redline_rpm <= bp.idle_rpm + 100.0f) bp.redline_rpm = bp.idle_rpm + 6000.0f;
        if (idx >= blueprint_count) blueprint_count = idx + 1u;
        if (bp.starts_unlocked) {
            for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
                player_owned_mask[p] |= (1u << idx);
            }
        }
        return true;
    }

    void init_defaults() {
        blueprint_count = 0u;
        attachment_count = 0u;
        next_uid_seq = 1u;
        sim_tick = 0u;
        for (uint32_t i = 0; i < kMaxBlueprints; ++i) {
            clear_blueprint(blueprints[i]);
            blueprint_pack_dirs[i][0] = '\0';
        }
        for (uint32_t a = 0; a < kMaxAttachments; ++a) clear_attachment(attachments[a]);
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) vehicles[i].reset_empty();
        for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
            player_owned_mask[p] = 0u;
            player_owned_attachments_mask[p] = 0u;
        }

        // Populate built-in blueprints directly in blueprints[] (zero 10 KiB stack frames!)
        init_qh400_helicopter_blueprint(blueprints[0]);
        commit_inplace_blueprint(0u);
        init_skidsteer_blueprint(blueprints[1], false);
        commit_inplace_blueprint(1u);
        init_buggy_blueprint(blueprints[2], true);
        // Align Baja physical boost needle ceiling with bundled utv_turbo_i3 bank (15.5 psi) for 100% full sweep
        blueprints[2].powertrain_audio.max_boost_psi = 15.5f;
        commit_inplace_blueprint(2u);
        init_tx240_trencher_blueprint(blueprints[3]);
        commit_inplace_blueprint(3u);

        // Built-in S70 Quick-Attach tools: GP Bucket included standard; Pallet Forks purchasable in Shop -> Attachments!
        DtVfAttachmentRegistration s70_bkt{};
        s70_bkt.struct_size = sizeof(DtVfAttachmentRegistration);
        s70_bkt.attachment_id = "s70_gp_bucket";
        s70_bkt.display_name = "S70 General-Purpose Bucket";
        s70_bkt.carrier_blueprint_id = "dt_skidsteer_compact";
        s70_bkt.tagline = "Standard 1.62 m skid-steer digging and grading bucket.";
        s70_bkt.kind = DT_VF_ATT_BUCKET;
        s70_bkt.price_credits = 0u;
        s70_bkt.modular_group = 2u;
        s70_bkt.starts_unlocked = 1u;
        register_attachment(s70_bkt);

        DtVfAttachmentRegistration s70_frk{};
        s70_frk.struct_size = sizeof(DtVfAttachmentRegistration);
        s70_frk.attachment_id = "s70_pallet_forks";
        s70_frk.display_name = "S70 Heavy-Duty Pallet Forks";
        s70_frk.carrier_blueprint_id = "dt_skidsteer_compact";
        s70_frk.tagline = "Quick-Attach 48-inch forks for pallets, pipes, and site cargo.";
        s70_frk.kind = DT_VF_ATT_FORKS;
        s70_frk.price_credits = 3500u;
        s70_frk.modular_group = 3u;
        s70_frk.starts_unlocked = 0u;
        register_attachment(s70_frk);
    }

    int32_t find_blueprint_index(const char* id) const {
        if (!id || !id[0]) return -1;
        for (uint32_t i = 0; i < blueprint_count; ++i) {
            if (blueprints[i].valid && cstr_eq(blueprints[i].id, id)) return static_cast<int32_t>(i);
        }
        return -1;
    }

    int32_t find_blueprint_by_hash(uint32_t h) const {
        for (uint32_t i = 0; i < blueprint_count; ++i) {
            if (blueprints[i].valid && blueprints[i].id_hash == h) return static_cast<int32_t>(i);
        }
        return -1;
    }

    int32_t find_attachment_index(const char* id) const {
        if (!id || !id[0]) return -1;
        for (uint32_t a = 0; a < attachment_count; ++a) {
            if (attachments[a].valid && cstr_eq(attachments[a].id, id)) return static_cast<int32_t>(a);
        }
        return -1;
    }

    int32_t find_attachment_by_hash(uint32_t h) const {
        if (h == 0u) return -1;
        for (uint32_t a = 0; a < attachment_count; ++a) {
            if (attachments[a].valid && attachments[a].id_hash == h) return static_cast<int32_t>(a);
        }
        return -1;
    }

    /* Activate a pre-authored standalone vehicle pack blueprint and unlock its starts_unlocked defaults. */
    bool activate_vehicle_pack(const char* blueprint_id) {
        if (!blueprint_id || !blueprint_id[0]) return false;
        for (uint32_t i = 0; i < blueprint_count; ++i) {
            if (cstr_eq(blueprints[i].id, blueprint_id)) {
                blueprints[i].valid = 1u;
                if (blueprints[i].starts_unlocked) {
                    for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
                        player_owned_mask[p] |= (1u << i);
                    }
                }
                for (uint32_t a = 0; a < attachment_count; ++a) {
                    if (attachments[a].valid && attachments[a].starts_unlocked
                        && attachments[a].carrier_blueprint_hash == blueprints[i].id_hash) {
                        for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
                            player_owned_attachments_mask[p] |= (1u << a);
                        }
                    }
                }
                return true;
            }
        }
        return false;
    }

    /* Register a data-driven custom attachment (bucket, forks, blade, etc.) cleanly in-place. */
    bool register_attachment(const DtVfAttachmentRegistration& reg) {
        if (reg.struct_size < offsetof(DtVfAttachmentRegistration, pad)
            || !reg.attachment_id || !reg.attachment_id[0]
            || !reg.carrier_blueprint_id || !reg.carrier_blueprint_id[0]) {
            return false;
        }
        if (reg.modular_group > 7u) return false;
        const bool has_equip = DT_VF_ATT_HAS_FIELD(&reg, on_equip);
        const bool has_ud = DT_VF_ATT_HAS_FIELD(&reg, user_data);
        if (reg.modular_group == 0u && (!has_equip || reg.on_equip == nullptr)) return false;

        const uint32_t h = fnv1a_str(reg.attachment_id);
        // Ensure VFSV v2 ownership hash space stays strictly disjoint from vehicle blueprint IDs.
        for (uint32_t b = 0; b < blueprint_count; ++b) {
            if (blueprints[b].id_hash == h) return false;
        }

        const int32_t existing = find_attachment_index(reg.attachment_id);
        uint32_t idx = 0u;
        if (existing >= 0) {
            idx = static_cast<uint32_t>(existing);
        } else {
            if (attachment_count >= kMaxAttachments) return false;
            idx = attachment_count++;
            clear_attachment(attachments[idx]);
        }

        auto& att = attachments[idx];
        cstr_copy(att.id, sizeof(att.id), reg.attachment_id);
        att.id_hash = h;
        cstr_copy(att.display_name, sizeof(att.display_name),
                  (reg.display_name && reg.display_name[0]) ? reg.display_name : reg.attachment_id);
        cstr_copy(att.carrier_blueprint_id, sizeof(att.carrier_blueprint_id), reg.carrier_blueprint_id);
        att.carrier_blueprint_hash = fnv1a_str(att.carrier_blueprint_id);
        if (reg.tagline && reg.tagline[0]) {
            cstr_copy(att.tagline, sizeof(att.tagline), reg.tagline);
        } else {
            att.tagline[0] = '\0';
        }
        att.kind = reg.kind;
        att.price_credits = reg.price_credits;
        att.modular_group = reg.modular_group;
        att.starts_unlocked = reg.starts_unlocked ? 1u : 0u;
        att.valid = 1u;
        att.ext_equip = has_equip ? reg.on_equip : nullptr;
        att.ext_user_data = has_ud ? reg.user_data : nullptr;

        if (att.starts_unlocked) {
            for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
                player_owned_attachments_mask[p] |= (1u << idx);
            }
        }
        return true;
    }

    bool register_blueprint(const VehicleBlueprint& bp) {
        if (!validate_blueprint(bp) || blueprint_count >= kMaxBlueprints) return false;
        const int32_t existing = find_blueprint_index(bp.id);
        if (existing >= 0) {
            auto& dst = blueprints[existing];
            if (dst.is_external_plugin && bp.is_external_plugin) {
                dst.ext_sync = bp.ext_sync;
                dst.ext_paint = bp.ext_paint;
                dst.ext_spawn = bp.ext_spawn;
                dst.ext_despawn = bp.ext_despawn;
                dst.ext_seat = bp.ext_seat;
                dst.ext_user_data = bp.ext_user_data;
                return true;
            }
            return false;
        }
        const uint32_t idx = blueprint_count;
        blueprints[idx] = bp;
        return commit_inplace_blueprint(idx);
    }

    /* Register external vehicle plugin in-place (zero stack VehicleBlueprint copy!). */
    bool register_external(const DtVfExternalRegistration& reg) {
        if (!reg.blueprint_id || !reg.blueprint_id[0]) return false;
        const bool has_spawn = DT_VF_REG_HAS_FIELD(&reg, on_spawn);
        const bool has_despawn = DT_VF_REG_HAS_FIELD(&reg, on_despawn);
        const bool has_seat = DT_VF_REG_HAS_FIELD(&reg, on_seat_change);
        const int32_t existing = find_blueprint_index(reg.blueprint_id);
        if (existing >= 0) {
            auto& bp = blueprints[existing];
            bp.is_external_plugin = 1u;
            bp.category = reg.category;
            bp.price_credits = reg.price_credits;
            bp.starts_unlocked = reg.starts_unlocked ? 1u : 0u;
            bp.ext_sync = reg.on_sync;
            bp.ext_paint = reg.on_paint;
            bp.ext_user_data = reg.user_data;
            if (has_spawn) bp.ext_spawn = reg.on_spawn;
            if (has_despawn) bp.ext_despawn = reg.on_despawn;
            if (has_seat) bp.ext_seat = reg.on_seat_change;
            if (reg.display_name && reg.display_name[0]) cstr_copy(bp.display_name, sizeof(bp.display_name), reg.display_name);
            if (reg.engine_profile_id) cstr_copy(bp.engine_profile_id, sizeof(bp.engine_profile_id), reg.engine_profile_id);
            if (bp.starts_unlocked) {
                for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
                    player_owned_mask[p] |= (1u << static_cast<uint32_t>(existing));
                }
            }
            return true;
        }
        if (blueprint_count >= kMaxBlueprints) return false;
        const uint32_t idx = blueprint_count;
        auto& bp = blueprints[idx];
        clear_blueprint(bp);
        cstr_copy(bp.id, sizeof(bp.id), reg.blueprint_id);
        bp.id_hash = fnv1a_str(bp.id);
        for (uint32_t a = 0; a < attachment_count; ++a) {
            if (attachments[a].valid && attachments[a].id_hash == bp.id_hash) {
                clear_blueprint(bp);
                return false;
            }
        }
        cstr_copy(bp.display_name, sizeof(bp.display_name), reg.display_name ? reg.display_name : reg.blueprint_id);
        if (reg.engine_profile_id) cstr_copy(bp.engine_profile_id, sizeof(bp.engine_profile_id), reg.engine_profile_id);
        bp.category = reg.category;
        bp.price_credits = reg.price_credits;
        bp.idle_rpm = 750.0f;
        bp.redline_rpm = 6500.0f;
        bp.starts_unlocked = reg.starts_unlocked;
        bp.is_external_plugin = 1u;
        bp.valid = 1u;
        bp.undercarriage.locomotion_kind = DT_VF_LOCO_EXTERNAL;
        bp.undercarriage.source = DT_VF_UNDER_CUSTOM_MESH;
        bp.undercarriage.mass_kg = 1500.0f;
        bp.undercarriage.max_speed_mps = 35.0f;
        bp.custom_undercarriage = bp.undercarriage;
        bp.stock_undercarriage = bp.undercarriage;
        bp.arrangement.add_part("root", -1, PartRole::Chassis, {0, 0, 0});

        // Honor declared seat_count (1..4), paint_area_count (1..8), and hook_count (0..8)
        uint32_t sc = (reg.seat_count == 0u) ? 1u : reg.seat_count;
        if (sc > kMaxSeatsPerVehicle) sc = kMaxSeatsPerVehicle;
        for (uint32_t s = 0; s < sc; ++s) {
            const float xoff = (s & 1u) ? -0.40f : 0.40f;
            bp.arrangement.add_seat(s == 0u ? "driver" : "passenger", 0, {xoff, 1.0f, 0.0f},
                                    {xoff > 0 ? 1.6f : -1.6f, 0.0f, 0.0f}, s == 0u, true);
        }
        bp.collision.bounding_radius_m = 2.5f;
        bp.collision.add_box("hull", 0, {0, 1.0f, 0}, {1.0f, 0.8f, 1.8f});
        uint32_t pc = (reg.paint_area_count == 0u) ? 1u : reg.paint_area_count;
        if (pc > kMaxPaintAreas) pc = kMaxPaintAreas;
        for (uint32_t c = 0; c < pc; ++c) {
            bp.paint.add_area(c == 0u ? "primary" : "accent", 0.8f, 0.8f, 0.8f);
        }
        uint32_t hc = reg.hook_count;
        if (hc > kMaxHooksPerVehicle) hc = kMaxHooksPerVehicle;
        for (uint32_t h = 0; h < hc; ++h) {
            bp.hooks.add_hook("Hook", 0, DT_VF_HOOK_RECOVERY_EYE, {0.0f, 0.4f, 1.2f - 0.3f * static_cast<float>(h)}, {0, 0, 1});
        }
        bp.ext_sync = reg.on_sync;
        bp.ext_paint = reg.on_paint;
        if (has_spawn) bp.ext_spawn = reg.on_spawn;
        if (has_despawn) bp.ext_despawn = reg.on_despawn;
        if (has_seat) bp.ext_seat = reg.on_seat_change;
        bp.ext_user_data = reg.user_data;
        return commit_inplace_blueprint(idx);
    }

    bool blueprint_is_spawnable(uint32_t bp_idx) const {
        if (bp_idx >= blueprint_count || !blueprints[bp_idx].valid) return false;
        // Prevent ghost-spawning uninstalled external plugin vehicles when plugin DLL did not register
        if (blueprints[bp_idx].is_external_plugin && blueprints[bp_idx].ext_sync == nullptr) return false;
        return true;
    }

    bool player_owns_blueprint(int32_t player_slot, uint32_t bp_idx) const {
        if (!is_valid_player_slot(player_slot) || bp_idx >= blueprint_count) return false;
        return (player_owned_mask[player_slot] & (1u << bp_idx)) != 0u;
    }

    /* Clean Forward Station Trailer tab classification:
     *   - DISPATCH -> VEHICLES: all active/spawnable vehicles unlocked for player (normal Spawn Vehicle!)
     *   - SHOP -> MACHINES:     ONLY vehicles explicitly marked shop-locked (!starts_unlocked && price > 0)
     *   - DISPATCH -> ATTACHMENTS: owned attachments whose carrier vehicle is loaded/spawnable
     *   - SHOP -> ATTACHMENTS:     purchasable attachments (!starts_unlocked || price > 0) for loaded carriers */
    bool blueprint_shows_in_trailer_vehicles(int32_t player_slot, uint32_t bp_idx) const {
        return blueprint_is_spawnable(bp_idx) && player_owns_blueprint(player_slot, bp_idx);
    }

    bool blueprint_shows_in_shop_machines(uint32_t bp_idx) const {
        if (!blueprint_is_spawnable(bp_idx)) return false;
        const auto& bp = blueprints[bp_idx];
        return (bp.starts_unlocked == 0u) && (bp.price_credits > 0u);
    }

    bool attachment_carrier_is_spawnable(uint32_t att_idx) const {
        if (att_idx >= attachment_count || !attachments[att_idx].valid) return false;
        const int32_t bp_idx = find_blueprint_by_hash(attachments[att_idx].carrier_blueprint_hash);
        return bp_idx >= 0 && blueprint_is_spawnable(static_cast<uint32_t>(bp_idx));
    }

    bool player_owns_attachment(int32_t player_slot, uint32_t att_idx) const {
        if (!is_valid_player_slot(player_slot) || att_idx >= attachment_count) return false;
        return (player_owned_attachments_mask[player_slot] & (1u << att_idx)) != 0u;
    }

    bool attachment_shows_in_trailer_board(int32_t player_slot, uint32_t att_idx) const {
        return attachment_carrier_is_spawnable(att_idx) && player_owns_attachment(player_slot, att_idx);
    }

    bool attachment_shows_in_shop_attachments(uint32_t att_idx) const {
        if (!attachment_carrier_is_spawnable(att_idx)) return false;
        const auto& att = attachments[att_idx];
        return (att.starts_unlocked == 0u) || (att.price_credits > 0u);
    }

    EconomyResult buy_blueprint(int32_t player_slot, const char* blueprint_id, double& io_credits) {
        if (!is_valid_player_slot(player_slot)) return {PurchaseStatus::InvalidPlayer, 0u};
        const int32_t bp_idx = find_blueprint_index(blueprint_id);
        if (bp_idx < 0) return {PurchaseStatus::UnknownBlueprint, 0u};
        if (!isfinite_d(io_credits)) return {PurchaseStatus::InsufficientCredits, 0u};
        const bool owned = player_owns_blueprint(player_slot, static_cast<uint32_t>(bp_idx));
        EconomyResult res = try_purchase_blueprint(owned, blueprints[bp_idx].price_credits, io_credits);
        if (res.status == PurchaseStatus::Ok) {
            player_owned_mask[player_slot] |= (1u << static_cast<uint32_t>(bp_idx));
            economy_dirty_for_save = true;
        }
        return res;
    }

    /* MP-safe blueprint purchase: Host/SP processes immediately; non-host sends 0xF8 request to Host!
     * Returns true if unlocked immediately or request dispatched to Host. */
    EconomyResult request_buy_blueprint(int32_t player_slot, const char* blueprint_id, double& io_credits,
                                        bool* out_sent_to_host = nullptr) {
        if (out_sent_to_host) *out_sent_to_host = false;
        if (!is_valid_player_slot(player_slot)) return {PurchaseStatus::InvalidPlayer, 0u};
        const int32_t bp_idx = find_blueprint_index(blueprint_id);
        if (bp_idx < 0) return {PurchaseStatus::UnknownBlueprint, 0u};
        if (player_owns_blueprint(player_slot, static_cast<uint32_t>(bp_idx))) {
            return {PurchaseStatus::AlreadyOwned, 0u};
        }
        if (local_player_slot != 0 && net_send_fn) {
            VfEconomyReqPacket pkt{};
            pkt.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
            pkt.action = kVfEconBuyBlueprint;
            pkt.player_slot = player_slot;
            pkt.target_id = blueprints[bp_idx].id_hash;
            net_send_fn(0 /* Host */, local_player_slot, true,
                        reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
            if (out_sent_to_host) *out_sent_to_host = true;
            return {PurchaseStatus::Ok, blueprints[bp_idx].price_credits};
        }
        EconomyResult res = buy_blueprint(player_slot, blueprint_id, io_credits);
        if (res.status == PurchaseStatus::Ok && local_player_slot == 0 && net_send_fn && player_slot != 0) {
            VfEconomyReqPacket ack{};
            ack.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
            ack.action = kVfEconAckUnlock;
            ack.player_slot = player_slot;
            ack.target_id = blueprints[bp_idx].id_hash;
            net_send_fn(player_slot, 0, true, reinterpret_cast<const uint8_t*>(&ack), sizeof(ack), net_send_ctx);
        }
        return res;
    }

    EconomyResult buy_attachment(int32_t player_slot, const char* attachment_id, double& io_credits) {
        if (!is_valid_player_slot(player_slot)) return {PurchaseStatus::InvalidPlayer, 0u};
        const int32_t att_idx = find_attachment_index(attachment_id);
        if (att_idx < 0) return {PurchaseStatus::UnknownBlueprint, 0u};
        if (!isfinite_d(io_credits)) return {PurchaseStatus::InsufficientCredits, 0u};
        const bool owned = player_owns_attachment(player_slot, static_cast<uint32_t>(att_idx));
        EconomyResult res = try_purchase_blueprint(owned, attachments[att_idx].price_credits, io_credits);
        if (res.status == PurchaseStatus::Ok) {
            player_owned_attachments_mask[player_slot] |= (1u << static_cast<uint32_t>(att_idx));
            economy_dirty_for_save = true;
        }
        return res;
    }

    /* MP-safe attachment purchase: Host/SP processes immediately; non-host sends 0xF8 kVfEconBuyAttachment to Host! */
    EconomyResult request_buy_attachment(int32_t player_slot, const char* attachment_id, double& io_credits,
                                         bool* out_sent_to_host = nullptr) {
        if (out_sent_to_host) *out_sent_to_host = false;
        if (!is_valid_player_slot(player_slot)) return {PurchaseStatus::InvalidPlayer, 0u};
        const int32_t att_idx = find_attachment_index(attachment_id);
        if (att_idx < 0 || !attachment_carrier_is_spawnable(static_cast<uint32_t>(att_idx))) {
            return {PurchaseStatus::UnknownBlueprint, 0u};
        }
        if (player_owns_attachment(player_slot, static_cast<uint32_t>(att_idx))) {
            return {PurchaseStatus::AlreadyOwned, 0u};
        }
        if (local_player_slot != 0 && net_send_fn) {
            VfEconomyReqPacket pkt{};
            pkt.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
            pkt.action = kVfEconBuyAttachment;
            pkt.player_slot = player_slot;
            pkt.target_id = attachments[att_idx].id_hash;
            net_send_fn(0 /* Host */, local_player_slot, true,
                        reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
            if (out_sent_to_host) *out_sent_to_host = true;
            return {PurchaseStatus::Ok, attachments[att_idx].price_credits};
        }
        EconomyResult res = buy_attachment(player_slot, attachment_id, io_credits);
        if (res.status == PurchaseStatus::Ok && local_player_slot == 0 && net_send_fn && player_slot != 0) {
            VfEconomyReqPacket ack{};
            ack.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
            ack.action = kVfEconAckUnlock;
            ack.player_slot = player_slot;
            ack.target_id = attachments[att_idx].id_hash;
            net_send_fn(player_slot, 0, true, reinterpret_cast<const uint8_t*>(&ack), sizeof(ack), net_send_ctx);
        }
        return res;
    }

    /* External plugin (e.g. QH-400) persisted & MP-replicated auxiliary state accessors. */
    bool set_external_vehicle_state(uint32_t uid, float fuel_pct, uint8_t ext_flags) {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        v.ext_saved_fuel_pct = clampf(isfinite_f(fuel_pct) ? fuel_pct : 86.0f, 0.0f, 100.0f);
        v.ext_saved_flags = static_cast<uint8_t>(ext_flags & 0x0Fu);
        v.ext_state_valid = 1u;
        return true;
    }

    bool get_external_vehicle_state(uint32_t uid, float& out_fuel_pct, uint8_t& out_ext_flags) const {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        const auto& v = vehicles[slot];
        out_fuel_pct = v.ext_saved_fuel_pct;
        out_ext_flags = v.ext_saved_flags;
        return v.ext_state_valid != 0u;
    }

    static DtVfColorRgb paint_request_color(const VfEconomyReqPacket& pkt) {
        return {u8_to_float_color(pkt.rgb8[0]), u8_to_float_color(pkt.rgb8[1]), u8_to_float_color(pkt.rgb8[2])};
    }

    /* MP-safe paid paint request: Host/SP applies immediately; non-host sends 0xF8 request to Host! */
    bool request_buy_paint(uint32_t uid, uint32_t area_idx, DtVfColorRgb rgb, bool is_custom_color,
                           int32_t requester_slot, double& io_credits, bool* out_sent_to_host = nullptr) {
        if (out_sent_to_host) *out_sent_to_host = false;
        if (!is_valid_player_slot(requester_slot) || area_idx >= kMaxPaintAreas) return false;
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        if (requester_slot != 0 && requester_slot != vehicles[slot].auth.owner_slot) return false;
        if (local_player_slot != 0) {
            if (!net_send_fn) return false;
            VfEconomyReqPacket pkt{};
            pkt.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
            pkt.action = kVfEconBuyPaint;
            pkt.area_idx = static_cast<uint8_t>(area_idx);
            pkt.rgb8[0] = float_to_u8_color(rgb.r);
            pkt.rgb8[1] = float_to_u8_color(rgb.g);
            pkt.rgb8[2] = float_to_u8_color(rgb.b);
            if (!vehicles[slot].paint.quote_paint_cost(area_idx, paint_request_color(pkt), is_custom_color))
                return false;
            pkt.is_custom_color = is_custom_color ? 1u : 0u;
            pkt.player_slot = requester_slot;
            pkt.target_id = uid;
            net_send_fn(0 /* Host */, local_player_slot, true,
                        reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
            if (out_sent_to_host) *out_sent_to_host = true;
            return true;
        }
        const bool ok = purchase_vehicle_paint(uid, area_idx, rgb, is_custom_color, requester_slot, io_credits, true);
        if (ok) economy_dirty_for_save = true;
        return ok;
    }

    int32_t find_player_active_vehicle_for_blueprint(int32_t player_slot, uint32_t bp_idx) const {
        if (!is_valid_player_slot(player_slot) || bp_idx >= blueprint_count) return -1;
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            if (vehicles[i].active && vehicles[i].auth.owner_slot == player_slot
                && vehicles[i].blueprint_idx == bp_idx) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    uint32_t count_player_vehicles(int32_t player_slot) const {
        uint32_t n = 0u;
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            // Orphans adopted by Host on peer disconnect are exempt from Host's personal 2-vehicle quota.
            if (vehicles[i].active && vehicles[i].auth.owner_slot == player_slot
                && !vehicles[i].adopted_from_disconnect) {
                ++n;
            }
        }
        return n;
    }

    uint32_t count_active_vehicles() const {
        uint32_t n = 0u;
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            if (vehicles[i].active) ++n;
        }
        return n;
    }

    int32_t find_vehicle_slot_by_uid(uint32_t uid) const {
        if (uid == 0u) return -1;
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            if (vehicles[i].active && vehicles[i].instance_uid == uid) return static_cast<int32_t>(i);
        }
        return -1;
    }

    void destroy_vehicle_jolt_bodies(VehicleInstance& v) {
        if (jolt_destroy_fn && (v.jolt_solid_body_id != 0xFFFFFFFFu || v.jolt_walk_body_id != 0xFFFFFFFFu)) {
            jolt_destroy_fn(v.jolt_solid_body_id, v.jolt_walk_body_id, v.jolt_world_ptr, jolt_destroy_ctx);
        }
        v.jolt_solid_body_id = 0xFFFFFFFFu;
        v.jolt_walk_body_id = 0xFFFFFFFFu;
        v.jolt_world_ptr = nullptr;
    }

    void emit_spawn_packet(const VehicleInstance& v, bool is_spawn, int32_t target_slot = -1, int32_t exclude_slot = -2) {
        if (!net_send_fn || v.blueprint_idx >= blueprint_count) return;
        VfSpawnPacket pkt{};
        pkt.hdr = {kVfOpSpawnDespawn, kVfProtoVer, kVfProtoMagic};
        pkt.instance_uid = v.instance_uid;
        pkt.blueprint_hash = blueprints[v.blueprint_idx].id_hash;
        pkt.owner_slot = v.auth.owner_slot;
        pkt.is_spawn = is_spawn ? 1u : 0u;
        pkt.undercarriage_source = static_cast<uint8_t>(v.undercarriage.source);
        pkt.module_mask = v.pose.module_mask;
        pkt.paint_count = static_cast<uint8_t>(v.paint.area_count);
        pkt.stock_donor_id = (v.undercarriage.source == DT_VF_UNDER_STOCK_REUSE)
            ? stock_donor_id_from_name(v.undercarriage.stock_donor_class) : 0u;
        pkt.adopted_from_disconnect = v.adopted_from_disconnect ? 1u : 0u;
        pkt.config_seq = v.config_seq;
        pkt.pos[0] = v.pos.x; pkt.pos[1] = v.pos.y; pkt.pos[2] = v.pos.z;
        pkt.yaw = v.yaw;
        for (uint32_t i = 0; i < kMaxPaintAreas; ++i) {
            pkt.paint_rgb8[i][0] = float_to_u8_color(v.paint.colors[i].r);
            pkt.paint_rgb8[i][1] = float_to_u8_color(v.paint.colors[i].g);
            pkt.paint_rgb8[i][2] = float_to_u8_color(v.paint.colors[i].b);
        }
        const int32_t ex = (exclude_slot == -2) ? local_player_slot : exclude_slot;
        net_send_fn(target_slot, ex, true, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
    }

    void emit_ownership_packet(const VehicleInstance& v, int32_t target_slot = -1, int32_t exclude_slot = -2,
                               int32_t origin_slot = -1, uint8_t flags = 0u) {
        if (!net_send_fn) return;
        VfOwnershipPacket pkt{};
        pkt.hdr = {kVfOpOwnershipSeat, kVfProtoVer, kVfProtoMagic};
        pkt.instance_uid = v.instance_uid;
        pkt.epoch = v.auth.epoch;
        pkt.owner_slot = v.auth.owner_slot;
        pkt.origin_slot = static_cast<int8_t>(is_valid_player_slot(origin_slot) ? origin_slot : local_player_slot);
        pkt.flags = static_cast<uint8_t>(flags | ((local_player_slot == 0) ? kVfOwnFlagHostAuthoritative : 0u));
        for (uint32_t i = 0; i < kMaxSeatsPerVehicle; ++i) {
            pkt.seat_occupants[i] = static_cast<int8_t>(v.auth.seat_occupants[i]);
        }
        const int32_t ex = (exclude_slot == -2) ? local_player_slot : exclude_slot;
        net_send_fn(target_slot, ex, true, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
    }

    static uint8_t classify_sync_aux_kind(const VehicleBlueprint& bp) {
        if (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL) return kVfSyncAuxExternal;
        if (cstr_eq(bp.id, "dt_trencher_tx240") || bp.meta.has_cap(kCapDepthHold) || bp.meta.has_cap(kCapCabLift))
            return kVfSyncAuxTx240;
        if (cstr_eq(bp.id, "dt_skidsteer_compact") || bp.meta.has_cap(kCapExcavation))
            return kVfSyncAuxSkid;
        if (cstr_eq(bp.id, "dt_buggy_maverick") || bp.meta.has_cap(kCapAckermann)
            || bp.undercarriage.locomotion_kind == DT_VF_LOCO_WHEELED)
            return kVfSyncAuxBaja;
        return kVfSyncAuxNone;
    }

    static void reapply_vehicle_pose_immediate(VehicleInstance& v, const VehicleBlueprint& bp) {
        AnimInputSignals rest_sig{};
        rest_sig.live_wheel_radius_m = v.undercarriage.wheel_radius_m;
        rest_sig.steer_rad = v.net_steer_rad;
        if (bp.meta.has_cap(kCapAckermann)) {
            compute_ackermann_angles(v.net_steer_rad, v.undercarriage.wheelbase_m,
                                     v.undercarriage.track_width_m,
                                     v.last_wheel_steer_l_rad, v.last_wheel_steer_r_rad);
            rest_sig.steer_rad_l = v.last_wheel_steer_l_rad;
            rest_sig.steer_rad_r = v.last_wheel_steer_r_rad;
            rest_sig.has_ackermann = 1u;
        }
        for (int w = 0; w < 4; ++w) rest_sig.susp_comp[w] = v.display_wheel_comp(static_cast<uint32_t>(w));
        v.anim.step_and_apply(bp.anim_rig, bp.arrangement, rest_sig, 0.0f, v.pose);
        if (cstr_eq(bp.id, "dt_skidsteer_compact")) {
            apply_skidsteer_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.anim.actuator_val[1],
                                              v.op, v.pose, &v.render_seat_heave_m);
        } else if (cstr_eq(bp.id, "dt_buggy_maverick")) {
            float disp_comp[4] = {
                v.display_wheel_comp(0u), v.display_wheel_comp(1u),
                v.display_wheel_comp(2u), v.display_wheel_comp(3u),
            };
            apply_buggy_suspension_pose(bp.arrangement, disp_comp, v.pose, v.net_steer_rad, 0.0f, 0.0f,
                                        v.controls.reverse_gear, v.controls.low_range,
                                        vehicle_wheel_visual_scale(v, bp));
        } else if (cstr_eq(bp.id, "dt_trencher_tx240")) {
            v.trencher.crumber_angle_rad = compute_tx240_crumber_target_rad(
                v.anim.actuator_val[0], v.trencher.crumber_stowed);
            apply_tx240_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.op, v.pose,
                                          &v.render_seat_heave_m, v.display_cab_elev_m(),
                                          &v.trencher.crumber_angle_rad);
        }
        apply_undercarriage_visuals(v, bp);
    }

    void emit_state_packet(const VehicleInstance& v, float steer_rad, float wheel_l, float wheel_r,
                           int32_t target_slot = -1, int32_t exclude_slot = -2,
                           bool reliable = false, bool is_snapshot = false) {
        if (!net_send_fn || v.blueprint_idx >= blueprint_count) return;
        const auto& bp = blueprints[v.blueprint_idx];
        VfStateSyncPacket pkt{};
        pkt.hdr = {kVfOpStateSync, kVfProtoVer, kVfProtoMagic};
        pkt.instance_uid = v.instance_uid;
        pkt.epoch = v.auth.epoch;
        const int32_t controller = v.auth.active_controller();
        pkt.sim_tick = (controller == local_player_slot) ? sim_tick : v.auth.last_sync_tick;
        pkt.sender_slot = controller;
        pkt.pos[0] = v.pos.x; pkt.pos[1] = v.pos.y; pkt.pos[2] = v.pos.z;
        pkt.quat[0] = v.rot.x; pkt.quat[1] = v.rot.y; pkt.quat[2] = v.rot.z; pkt.quat[3] = v.rot.w;
        pkt.vel[0] = v.vel.x; pkt.vel[1] = v.vel.y; pkt.vel[2] = v.vel.z;
        pkt.rpm = v.current_rpm;
        pkt.throttle = v.controls.throttle;
        pkt.steer_rad = steer_rad;
        pkt.wheel_speed_l = wheel_l;
        pkt.wheel_speed_r = wheel_r;
        constexpr uint32_t kPktAct = static_cast<uint32_t>(sizeof(pkt.actuators) / sizeof(pkt.actuators[0]));
        for (uint32_t a = 0u; a < kPktAct && a < kMaxActuators; ++a) pkt.actuators[a] = v.anim.actuator_val[a];
        pkt.gear = v.controls.reverse_gear ? 3u : (v.controls.low_range ? 1u : 2u);
        const bool is_local_ctrl = (controller == local_player_slot);
        const bool is_ext = (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL);
        const bool running_flag = is_ext
            ? (!v.engine_flooded && (v.current_rpm > 50.0f || v.auth.driver_slot >= 0))
            : v.compute_engine_running(is_local_ctrl);
        pkt.flags = (v.cab_camera ? kVfStateFlagCabCam : 0u)
                  | (v.engine_flooded ? kVfStateFlagFlooded : 0u)
                  | (running_flag ? kVfStateFlagRunning : 0u)
                  | (is_snapshot ? kVfStateFlagSnapshot : 0u);
        pkt.op_packed_bits = pack_operator_bits(v.op, v.chain.winch_attached != 0u);

        const uint32_t sfx_bits = is_snapshot ? 0u : (v.mp_pending_sfx_mask | (v.sfx_oneshot_mask & ~v.prev_sfx_oneshot_mask));
        pkt.sfx_oneshot_mask = static_cast<uint16_t>(sfx_bits & 0xFFFFu);
        pkt.aux_flags = static_cast<uint8_t>((sfx_bits >> 16u) & kVfAuxFlagSfxHiMask);
        if (v.hyd_relief_active != 0u) pkt.aux_flags |= kVfAuxFlagHydRelief;
        if (v.was_grounded != 0u) pkt.aux_flags |= kVfAuxFlagGrounded;
        if (v.controls.brake > 0.2f || v.controls.handbrake > 0.5f) pkt.aux_flags |= kVfAuxFlagBraking;

        pkt.aux_kind = classify_sync_aux_kind(bp);
        switch (pkt.aux_kind) {
        case kVfSyncAuxBaja: {
            for (int w = 0; w < 4; ++w) pkt.aux.baja.wheel_comp_u8[w] = pack_unit_u8(v.last_wheel_comp[w]);
            if (v.chain.winch_attached && v.chain.winch_cable_len_m > 0.01f) {
                const Vec3 rel = v.chain.winch_target_world - v.pos;
                pkt.aux.baja.winch_target_rel_i16[0] = pack_scaled_i16(rel.x, 100.0f, -320.0f, 320.0f);
                pkt.aux.baja.winch_target_rel_i16[1] = pack_scaled_i16(rel.y, 100.0f, -320.0f, 320.0f);
                pkt.aux.baja.winch_target_rel_i16[2] = pack_scaled_i16(rel.z, 100.0f, -320.0f, 320.0f);
                pkt.aux.baja.winch_len_u16 = pack_scaled_u16(v.chain.winch_cable_len_m, 100.0f, 650.0f);
            }
            break;
        }
        case kVfSyncAuxSkid: {
            for (int w = 0; w < 4; ++w) pkt.aux.skid.wheel_comp_u8[w] = pack_unit_u8(v.last_wheel_comp[w]);
            const float cap_m3 = (bp.collision.cutting_edge.enabled && bp.collision.cutting_edge.bucket_capacity_m3 > 0.05f)
                ? bp.collision.cutting_edge.bucket_capacity_m3 : 0.38f;
            pkt.aux.skid.bucket_load_u8 = pack_unit_u8(v.bucket_load_m3 / cap_m3);
            pkt.aux.skid.steer_cmd_i8 = pack_signed_i8(v.controls.steer);
            pkt.aux.skid.boom_cmd_i8 = pack_signed_i8(v.controls.actuator_cmd[0]);
            pkt.aux.skid.bucket_cmd_i8 = pack_signed_i8(v.controls.actuator_cmd[1]);
            pkt.aux.skid.dig_load_u8 = pack_unit_u8(v.last_tool_dig_load);
            break;
        }
        case kVfSyncAuxTx240: {
            pkt.aux.tx240.conveyor_shift_i16 = pack_scaled_i16(v.anim.actuator_val[4], 1000.0f, -32.0f, 32.0f);
            pkt.aux.tx240.cab_elev_u8 = pack_unit_u8(v.trencher.cab_elev_m);
            pkt.aux.tx240.tx_flags_u8 = pack_tx240_flags_u8(
                v.trencher.crumber_stowed != 0u,
                v.trencher.depth_hold_enabled != 0u,
                v.trencher.chain_mode,
                v.trencher.conveyor_dir,
                v.trencher.sawing_rock != 0u,
                v.trencher.cab_elev_target != 0u);
            pkt.aux.tx240.cut_load_u8 = pack_unit_u8(v.trencher.cut_load_norm);
            pkt.aux.tx240.trench_depth_u8 = pack_unit_u8(v.trencher.live_trench_depth_m / 2.55f);
            pkt.aux.tx240.steer_cmd_i8 = pack_signed_i8(v.controls.steer);
            pkt.aux.tx240.boom_cmd_i8 = pack_signed_i8(v.controls.actuator_cmd[0]);
            pkt.aux.tx240.conv_shift_cmd_i8 = pack_signed_i8(v.controls.actuator_cmd[4]);
            break;
        }
        case kVfSyncAuxExternal: {
            pkt.aux.ext.ang_vel_i16[0] = pack_scaled_i16(v.ang_vel.x, 1000.0f, -32.7f, 32.7f);
            pkt.aux.ext.ang_vel_i16[1] = pack_scaled_i16(v.ang_vel.y, 1000.0f, -32.7f, 32.7f);
            pkt.aux.ext.ang_vel_i16[2] = pack_scaled_i16(v.ang_vel.z, 1000.0f, -32.7f, 32.7f);
            pkt.aux.ext.ext_fuel_u8 = pack_unit_u8(v.ext_saved_fuel_pct * 0.01f);
            pkt.aux.ext.ext_flags_u8 = static_cast<uint8_t>(
                (v.ext_saved_flags & 0x0Fu) | (v.ext_state_valid ? kVfExtFlagValid : 0u));
            break;
        }
        default:
            break;
        }

        const int32_t ex = (exclude_slot == -2) ? local_player_slot : exclude_slot;
        net_send_fn(target_slot, ex, reliable, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
    }

    /* Request complete active vehicle snapshot from Host (slot 0) on late join. */
    void request_full_sync_from_host() {
        if (!net_send_fn || local_player_slot == 0) return;
        VfSyncRequestPacket pkt{};
        pkt.hdr = {kVfOpSyncRequest, kVfProtoVer, kVfProtoMagic};
        pkt.requester_slot = local_player_slot;
        net_send_fn(0 /* Host */, local_player_slot, true, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
    }

    /* Unicast complete active world state (ownership unlocks + 0xF3 + 0xF5 + 0xF4 snapshot) to a late-joining peer. */
    void send_full_snapshot_to_peer(int32_t target_slot) {
        if (!net_send_fn || !is_valid_player_slot(target_slot) || target_slot == local_player_slot) return;
        for (uint32_t b = 0u; b < blueprint_count; ++b) {
            if (blueprints[b].valid && player_owns_blueprint(target_slot, b)) {
                VfEconomyReqPacket ack{};
                ack.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
                ack.action = kVfEconAckUnlock;
                ack.player_slot = target_slot;
                ack.target_id = blueprints[b].id_hash;
                net_send_fn(target_slot, local_player_slot, true,
                            reinterpret_cast<const uint8_t*>(&ack), sizeof(ack), net_send_ctx);
            }
        }
        for (uint32_t a = 0u; a < attachment_count; ++a) {
            if (attachments[a].valid && player_owns_attachment(target_slot, a)) {
                VfEconomyReqPacket ack{};
                ack.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
                ack.action = kVfEconAckUnlock;
                ack.player_slot = target_slot;
                ack.target_id = attachments[a].id_hash;
                net_send_fn(target_slot, local_player_slot, true,
                            reinterpret_cast<const uint8_t*>(&ack), sizeof(ack), net_send_ctx);
            }
        }
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            const auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            emit_spawn_packet(v, true, target_slot, local_player_slot);
            emit_ownership_packet(v, target_slot, local_player_slot, 0, kVfOwnFlagHostAuthoritative);
            emit_state_packet(v, v.net_steer_rad, v.net_wheel_speed_l, v.net_wheel_speed_r,
                              target_slot, local_player_slot, true, true);
        }
    }

    /* Spawn a vehicle for `owner_slot` (0..15) enforcing per-player quota (<= 2) & world cap (<= 32). */
    uint32_t spawn_vehicle(int32_t owner_slot, const char* blueprint_id, const Vec3d& pos, float yaw,
                           bool require_owned = false, bool broadcast_net = true,
                           uint32_t forced_uid = 0u, bool bypass_quota = false) {
        if (!is_valid_player_slot(owner_slot)) return 0u;
        if (!isfinite_d(pos.x) || !isfinite_d(pos.y) || !isfinite_d(pos.z) || !isfinite_f(yaw)) return 0u;
        const int32_t bp_idx = find_blueprint_index(blueprint_id);
        if (bp_idx < 0 || !blueprint_is_spawnable(static_cast<uint32_t>(bp_idx))) return 0u;
        if (require_owned && !player_owns_blueprint(owner_slot, static_cast<uint32_t>(bp_idx))) return 0u;
        if (forced_uid != 0u && find_vehicle_slot_by_uid(forced_uid) >= 0) return 0u;
        if (!bypass_quota && count_player_vehicles(owner_slot) >= kMaxVehiclesPerPlayer) return 0u;

        int32_t free_slot = -1;
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            if (!vehicles[i].active) { free_slot = static_cast<int32_t>(i); break; }
        }
        if (free_slot < 0) return 0u;

        const auto& bp = blueprints[bp_idx];
        auto& v = vehicles[free_slot];
        // Clean up any lingering Jolt body on reused slot BEFORE resetting memory!
        destroy_vehicle_jolt_bodies(v);
        v.reset_empty();
        v.active = true;

        if (forced_uid != 0u) {
            v.instance_uid = forced_uid;
            if (uid_creator_slot(forced_uid) == local_player_slot) {
                const uint32_t seq = forced_uid & 0x0FFFFFFFu;
                if (next_uid_seq <= seq) next_uid_seq = seq + 1u;
            }
        } else {
            uint32_t cand = 0u;
            do {
                cand = make_instance_uid(local_player_slot, next_uid_seq++);
                if ((next_uid_seq & 0x0FFFFFFFu) == 0u) next_uid_seq = 1u;
            } while (find_vehicle_slot_by_uid(cand) >= 0);
            v.instance_uid = cand;
        }

        v.blueprint_idx = static_cast<uint32_t>(bp_idx);
        v.auth.init(owner_slot);
        v.pos = pos;
        v.yaw = wrap_pi(yaw);
        v.rot = quat_from_euler_yxz(v.yaw, 0.0f, 0.0f);
        v.last_ground_y = static_cast<float>(pos.y);
        v.snap_render_pose();
        v.was_grounded = 1u;
        v.undercarriage = bp.undercarriage;
        v.pose.reset(bp.arrangement);
        v.anim.reset(bp.anim_rig);
        v.paint.reset_defaults(bp.paint);
        v.chain.reset();
        v.op.reset_defaults();
        v.trencher.reset_defaults();
        v.light_mode = v.op.light_mode;
        apply_undercarriage_visuals(v, bp);
        if (cstr_eq(bp.id, "dt_trencher_tx240")) {
            v.trencher.crumber_angle_rad = compute_tx240_crumber_target_rad(v.anim.actuator_val[0], v.trencher.crumber_stowed);
            apply_tx240_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.op, v.pose,
                                          &v.op.seat_heave_m, v.trencher.cab_elev_m, &v.trencher.crumber_angle_rad);
        }
        v.jolt_shapes_dirty = 1u;

        if (bp.ext_spawn) {
            const double p3[3] = {v.pos.x, v.pos.y, v.pos.z};
            bp.ext_spawn(v.instance_uid, p3, v.yaw, bp.ext_user_data);
        }

        if (bp.engine_profile_id[0] != '\0') {
            v.audio_voice_handle = audio.acquire(bp.engine_profile_id);
            if (v.audio_voice_handle != 0u) {
                // Unoccupied spawned/restored ground vehicles start cold and silent (matching vanilla Dirt Town).
                DtEngineVoiceInput cold_in{};
                cold_in.dt = 1.0f / 60.0f;
                cold_in.world_pos[0] = static_cast<float>(v.pos.x);
                cold_in.world_pos[1] = static_cast<float>(v.pos.y);
                cold_in.world_pos[2] = static_cast<float>(v.pos.z);
                cold_in.running_hint = 0u;
                cold_in.active = 1u;
                cold_in.contact_kind = infer_engine_contact_kind(v.undercarriage, bp.default_contact_kind);
                audio.update(v.audio_voice_handle, cold_in);
            }
        }
        v.engine_running = false;
        v.prev_engine_running = 0u;
        v.current_rpm = 0.0f;
        if (broadcast_net) emit_spawn_packet(v, true);
        return v.instance_uid;
    }

    /* Spawn cleanly beside a Forward Station / pad using terrain, water, and obstacle clearance checks. */
    uint32_t spawn_vehicle_at_safe_pad(int32_t owner_slot, const char* blueprint_id,
                                       const Vec3d& pad_origin, float preferred_yaw,
                                       TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx,
                                       bool require_owned = true) {
        const int32_t bp_idx = find_blueprint_index(blueprint_id);
        if (bp_idx < 0 || !blueprint_is_spawnable(static_cast<uint32_t>(bp_idx))) return 0u;
        SpawnClearanceCircle obs[kMaxActiveVehicles]{};
        uint32_t obs_n = 0u;
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            if (!vehicles[i].active) continue;
            obs[obs_n++] = {vehicles[i].pos.x, vehicles[i].pos.z,
                            maxf(1.5f, blueprints[vehicles[i].blueprint_idx].collision.bounding_radius_m)};
        }
        const SpawnCandidateResult spot = find_safe_spawn_pad(
            pad_origin, preferred_yaw, blueprints[bp_idx].collision.bounding_radius_m,
            terrain_fn, water_fn, world_ctx, obs, obs_n
        );
        if (!spot.found) return 0u;
        return spawn_vehicle(owner_slot, blueprint_id, spot.pos, spot.yaw, require_owned, true, 0u);
    }

    /* Safely relocate an existing unoccupied vehicle beside the Forward Station pad while preserving
     * its UID, paint colors, equipped attachment, undercarriage mode, and player quota. */
    bool respawn_vehicle_at_safe_pad(uint32_t uid, int32_t requester_slot,
                                     const Vec3d& pad_origin, float preferred_yaw,
                                     TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx,
                                     bool broadcast_net = true) {
        if (!is_valid_player_slot(requester_slot)) return false;
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        if (requester_slot != 0 && requester_slot != v.auth.owner_slot) return false;
        if (v.auth.has_occupants()) return false;
        const auto& bp = blueprints[v.blueprint_idx];

        SpawnClearanceCircle obs[kMaxActiveVehicles]{};
        uint32_t obs_n = 0u;
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            if (!vehicles[i].active || static_cast<int32_t>(i) == slot) continue;
            obs[obs_n++] = {vehicles[i].pos.x, vehicles[i].pos.z,
                            maxf(1.5f, blueprints[vehicles[i].blueprint_idx].collision.bounding_radius_m)};
        }
        const SpawnCandidateResult spot = find_safe_spawn_pad(
            pad_origin, preferred_yaw, bp.collision.bounding_radius_m,
            terrain_fn, water_fn, world_ctx, obs, obs_n
        );
        if (!spot.found) return false;

        v.pos = spot.pos;
        v.yaw = wrap_pi(spot.yaw);
        v.rot = quat_from_euler_yxz(v.yaw, 0.0f, 0.0f);
        v.last_ground_y = static_cast<float>(spot.pos.y);
        v.snap_render_pose();
        v.vel = {};
        v.ang_vel = {};
        v.was_grounded = 1u;
        v.jolt_shapes_dirty = 1u;
        v.jolt_teleport_dirty = 1u;
        v.wake();
        ++v.config_seq;

        if (bp.ext_spawn) {
            const double p3[3] = {v.pos.x, v.pos.y, v.pos.z};
            bp.ext_spawn(v.instance_uid, p3, v.yaw, bp.ext_user_data);
        }
        if (broadcast_net) {
            ++sim_tick; // Ensure reliable 0xF4 relocation packet strictly exceeds peers' last_sync_tick
            emit_spawn_packet(v, true);
            emit_state_packet(v, 0.0f, 0.0f, 0.0f, -1, -2, true, false);
            v.mp_pending_sfx_mask = 0u;
        }
        return true;
    }

    bool stow_vehicle(uint32_t uid, int32_t requester_slot) {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0 || vehicles[slot].auth.has_occupants()) return false;
        return despawn_vehicle(uid, requester_slot);
    }

    bool despawn_vehicle(uint32_t uid, int32_t requester_slot, bool broadcast_net = true) {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        if (!is_valid_player_slot(requester_slot)) return false;
        // Owner or Host (slot 0) may despawn
        if (requester_slot != 0 && requester_slot != v.auth.owner_slot) return false;
        if (broadcast_net) emit_spawn_packet(v, false);
        if (v.blueprint_idx < blueprint_count && blueprints[v.blueprint_idx].ext_despawn) {
            blueprints[v.blueprint_idx].ext_despawn(v.instance_uid, blueprints[v.blueprint_idx].ext_user_data);
        }
        audio.release(v.audio_voice_handle);
        v.audio_voice_handle = 0u;
        destroy_vehicle_jolt_bodies(v);
        v.active = false;
        v.auth.driver_slot = -1;
        for (uint32_t s = 0; s < kMaxSeatsPerVehicle; ++s) v.auth.seat_occupants[s] = -1;
        return true;
    }

    bool set_vehicle_paint(uint32_t uid, uint32_t area_idx, DtVfColorRgb rgb, int32_t requester_slot,
                           bool broadcast_net = true) {
        if (!is_valid_player_slot(requester_slot)) return false;
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        if (requester_slot != 0 && requester_slot != v.auth.owner_slot) return false;
        if (!v.paint.set_area_color(area_idx, rgb)) return false;

        const auto& bp = blueprints[v.blueprint_idx];
        if (bp.ext_paint) {
            bp.ext_paint(v.instance_uid, area_idx, v.paint.colors[area_idx], bp.ext_user_data);
        }
        if (broadcast_net && net_send_fn) {
            VfPaintPacket pkt{};
            pkt.hdr = {kVfOpPaintConfig, kVfProtoVer, kVfProtoMagic};
            pkt.instance_uid = v.instance_uid;
            pkt.requester_slot = requester_slot;
            pkt.area_idx = static_cast<uint8_t>(area_idx);
            pkt.r8 = float_to_u8_color(v.paint.colors[area_idx].r);
            pkt.g8 = float_to_u8_color(v.paint.colors[area_idx].g);
            pkt.b8 = float_to_u8_color(v.paint.colors[area_idx].b);
            net_send_fn(-1, local_player_slot, true, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
        }
        return true;
    }

    /* Paid multi-zone repaint enforcing Dirt Town 300/200 pricing and exact credit conservation. */
    bool purchase_vehicle_paint(uint32_t uid, uint32_t area_idx, DtVfColorRgb rgb, bool is_custom_color,
                                int32_t requester_slot, double& io_credits, bool broadcast_net = true) {
        if (!is_valid_player_slot(requester_slot)) return false;
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        if (requester_slot != 0 && requester_slot != v.auth.owner_slot) return false;
        if (!v.paint.purchase_area_color(area_idx, rgb, is_custom_color, io_credits)) return false;

        const auto& bp = blueprints[v.blueprint_idx];
        if (bp.ext_paint) {
            bp.ext_paint(v.instance_uid, area_idx, v.paint.colors[area_idx], bp.ext_user_data);
        }
        if (broadcast_net && net_send_fn) {
            VfPaintPacket pkt{};
            pkt.hdr = {kVfOpPaintConfig, kVfProtoVer, kVfProtoMagic};
            pkt.instance_uid = v.instance_uid;
            pkt.requester_slot = requester_slot;
            pkt.area_idx = static_cast<uint8_t>(area_idx);
            pkt.r8 = float_to_u8_color(v.paint.colors[area_idx].r);
            pkt.g8 = float_to_u8_color(v.paint.colors[area_idx].g);
            pkt.b8 = float_to_u8_color(v.paint.colors[area_idx].b);
            net_send_fn(-1, local_player_slot, true, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
        }
        return true;
    }

    /* Atomically swap a Quick-Attach modular group (e.g. Skidsteer Bucket group 2 XOR Pallet Forks group 3). */
    bool swap_attachment(uint32_t uid, uint8_t group_id, int32_t requester_slot, bool broadcast_net = true) {
        if (!is_valid_player_slot(requester_slot) || group_id == 0u || group_id > 7u) return false;
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        if (requester_slot != 0 && requester_slot != v.auth.owner_slot && requester_slot != v.auth.driver_slot)
            return false;
        const auto& bp = blueprints[v.blueprint_idx];
        if (!v.pose.swap_exclusive_group(bp.arrangement, group_id)) return false;
        v.pose.evaluate(bp.arrangement);
        // Clear phantom bucket payload & soil cutting remainders whenever bucket attachment is unequipped!
        const uint8_t req_bit = bp.collision.cutting_edge.required_module_bit;
        if (bp.collision.cutting_edge.enabled && req_bit != 0u && (v.pose.module_mask & req_bit) == 0u) {
            v.clear_bucket_payload_state();
        }
        v.jolt_shapes_dirty = 1u;
        v.sfx_oneshot_mask |= kSfxEvtQaLock;
        ++v.config_seq;
        if (broadcast_net) emit_spawn_packet(v, true);
        return true;
    }

    /* Equip a registered custom attachment onto a compatible spawned vehicle (enforcing ownership when requested). */
    bool equip_attachment(int32_t requester_slot, uint32_t vehicle_uid, const char* attachment_id,
                          bool require_owned = true, bool broadcast_net = true) {
        if (!is_valid_player_slot(requester_slot)) return false;
        const int32_t att_idx = find_attachment_index(attachment_id);
        if (att_idx < 0) return false;
        const int32_t vslot = find_vehicle_slot_by_uid(vehicle_uid);
        if (vslot < 0) return false;
        auto& v = vehicles[vslot];
        if (requester_slot != 0 && requester_slot != v.auth.owner_slot && requester_slot != v.auth.driver_slot)
            return false;
        const auto& att = attachments[att_idx];
        const auto& bp = blueprints[v.blueprint_idx];
        if (bp.id_hash != att.carrier_blueprint_hash) return false;
        if (require_owned) {
            const bool owned_by_req = player_owns_attachment(requester_slot, static_cast<uint32_t>(att_idx));
            const bool owned_by_owner = player_owns_attachment(v.auth.owner_slot, static_cast<uint32_t>(att_idx));
            if (!owned_by_req && !owned_by_owner) return false;
        }
        bool changed = false;
        if (att.ext_equip != nullptr) {
            if (att.ext_equip(v.instance_uid, att.id, att.modular_group, att.ext_user_data) == 0u)
                return false;
            changed = true;
        }
        if (att.modular_group >= 1u && att.modular_group <= 7u) {
            if (!swap_attachment(v.instance_uid, att.modular_group, requester_slot, broadcast_net))
                return false;
            changed = true;
        }
        return changed;
    }

    /* Cycle to the next owned attachment registered for this vehicle's blueprint (used by in-cab Q & settings).
     * Never equips unbought Shop attachments; falls back to raw group 2/3 toggle only if no catalog entries exist. */
    bool cycle_owned_attachment(uint32_t vehicle_uid, int32_t requester_slot, bool broadcast_net = true) {
        if (!is_valid_player_slot(requester_slot)) return false;
        const int32_t vslot = find_vehicle_slot_by_uid(vehicle_uid);
        if (vslot < 0) return false;
        const auto& v = vehicles[vslot];
        const auto& bp = blueprints[v.blueprint_idx];

        uint32_t catalog_total = 0u;
        uint32_t owned_list[kMaxAttachments]{};
        uint32_t owned_n = 0u;
        int32_t active_pos = -1;
        for (uint32_t a = 0; a < attachment_count; ++a) {
            const auto& att = attachments[a];
            if (!att.valid || att.carrier_blueprint_hash != bp.id_hash || att.modular_group == 0u) continue;
            ++catalog_total;
            const bool owned = player_owns_attachment(requester_slot, a)
                || player_owns_attachment(v.auth.owner_slot, a);
            if (!owned) continue;
            if ((v.pose.module_mask & static_cast<uint8_t>(1u << att.modular_group)) != 0u) {
                active_pos = static_cast<int32_t>(owned_n);
            }
            owned_list[owned_n++] = a;
        }
        if (catalog_total == 0u) {
            if (bp.arrangement.exclusive_mask_count == 0u) return false;
            const uint8_t next_grp = ((v.pose.module_mask & 0x04u) != 0u) ? 3u : 2u;
            return swap_attachment(vehicle_uid, next_grp, requester_slot, broadcast_net);
        }
        if (owned_n < 2u) return false;
        const uint32_t next_idx = owned_list[(active_pos >= 0) ? ((static_cast<uint32_t>(active_pos) + 1u) % owned_n) : 0u];
        return equip_attachment(requester_slot, vehicle_uid, attachments[next_idx].id, true, broadcast_net);
    }

    /* Switch a vehicle live between reusing Dirt Town stock tracks/wheels vs custom mod meshes (atomic). */
    bool set_undercarriage_mode(uint32_t uid, uint32_t source, const char* donor_or_custom_tag,
                                int32_t requester_slot = 0, bool broadcast_net = false) {
        if (!is_valid_player_slot(requester_slot)) return false;
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        if (requester_slot != 0 && requester_slot != v.auth.owner_slot) return false;
        const auto& bp = blueprints[v.blueprint_idx];

        UndercarriageSpec next_uc{};
        if (source == DT_VF_UNDER_STOCK_REUSE) {
            next_uc = bp.stock_undercarriage;
            if (donor_or_custom_tag && donor_or_custom_tag[0]) {
                if (!apply_stock_undercarriage_donor(next_uc, donor_or_custom_tag)) return false;
                if (cstr_eq(donor_or_custom_tag, bp.stock_undercarriage.stock_donor_class)) {
                    next_uc.wheel_radius_m = bp.stock_undercarriage.wheel_radius_m;
                }
            }
        } else if (source == DT_VF_UNDER_CUSTOM_MESH) {
            next_uc = bp.custom_undercarriage;
            next_uc.source = DT_VF_UNDER_CUSTOM_MESH;
            if (donor_or_custom_tag && donor_or_custom_tag[0]) {
                cstr_copy(next_uc.custom_mesh_tag, sizeof(next_uc.custom_mesh_tag), donor_or_custom_tag);
            }
        } else {
            return false;
        }
        v.undercarriage = next_uc;
        apply_undercarriage_visuals(v, bp);
        v.pose.evaluate(bp.arrangement);
        if (cstr_eq(bp.id, "dt_skidsteer_compact")) {
            apply_skidsteer_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.anim.actuator_val[1], v.op, v.pose);
        } else if (cstr_eq(bp.id, "dt_buggy_maverick")) {
            apply_buggy_suspension_pose(bp.arrangement, v.last_wheel_comp, v.pose, v.net_steer_rad, 0.0f, 0.0f,
                                        v.controls.reverse_gear, v.controls.low_range, vehicle_wheel_visual_scale(v, bp));
        } else if (cstr_eq(bp.id, "dt_trencher_tx240")) {
            apply_tx240_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.op, v.pose,
                                          &v.op.seat_heave_m, v.trencher.cab_elev_m, &v.trencher.crumber_angle_rad);
        }
        v.jolt_shapes_dirty = 1u;
        ++v.config_seq;
        if (broadcast_net) emit_spawn_packet(v, true);
        return true;
    }

    /* Toggle Baja Buggy roof LED lightbar beam & emissives while keeping the 3D frame mounted on the roof. */
    bool toggle_roof_lightbar(uint32_t uid, int32_t requester_slot = 0, bool broadcast_net = true) {
        if (!is_valid_player_slot(requester_slot)) return false;
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        if (requester_slot != 0 && requester_slot != v.auth.owner_slot && requester_slot != v.auth.driver_slot)
            return false;
        const auto& bp = blueprints[v.blueprint_idx];
        v.op.roof_lightbar_on = v.op.roof_lightbar_on ? 0u : 1u;
        if (bp.meta.has_cap(kCapRoofLightbar)) {
            v.pose.set_module_group_visible(bp.arrangement, 2u, true);
            v.pose.evaluate(bp.arrangement);
        }
        if (broadcast_net && net_send_fn) {
            if (v.auth.active_controller() == local_player_slot) {
                ++sim_tick;
            }
            emit_state_packet(v, v.last_loco.steer_rad, v.last_loco.wheel_speed_l, v.last_loco.wheel_speed_r,
                              -1, -2, true, false);
            v.mp_pending_sfx_mask = 0u;
        }
        return true;
    }

    /* Cycle pneumatic tyre-pressure preset (310/220/140 kPa on S70; 115/85/160 kPa on Baja Buggy). */
    bool cycle_tyre_pressure(uint32_t uid) {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        const auto& bp = blueprints[v.blueprint_idx];
        v.op.tyre_pressure_idx = static_cast<uint8_t>((v.op.tyre_pressure_idx + 1u) % 3u);
        if (cstr_eq(bp.id, "dt_skidsteer_compact")) {
            v.undercarriage.tyre_pressure_bar = kSkidSteerTyrePresets[v.op.tyre_pressure_idx].bar;
        } else {
            v.undercarriage.tyre_pressure_bar = kBuggyTyrePresets[v.op.tyre_pressure_idx].bar;
        }
        v.sfx_oneshot_mask |= kSfxEvtTyreDeflate;
        return true;
    }

    /* Select hydrostatic speed range (driven by bp.speed_ranges, up to 3 ranges). */
    bool set_speed_range(uint32_t uid, uint8_t range_idx) {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        const auto& bp = blueprints[v.blueprint_idx];
        const uint8_t max_ranges = (bp.speed_ranges.count > 0u && bp.speed_ranges.count <= 3u)
            ? bp.speed_ranges.count : 3u;
        if (range_idx >= max_ranges) return false;
        if (v.op.speed_range_idx != range_idx) {
            v.op.speed_range_idx = range_idx;
            if (v.gear_shift_sfx_cooldown_s <= 0.0f) {
                v.sfx_oneshot_mask |= kSfxEvtGearShift;
                v.gear_shift_sfx_cooldown_s = 0.15f;
            }
        }
        return true;
    }

    /* Update a ground vehicle's engine_running state and fire DT_ENG_SHOT_START / DT_ENG_SHOT_STOP once on edges. */
    void sync_vehicle_engine_running_edge(VehicleInstance& v, bool want_running) {
        v.engine_running = want_running;
        const uint8_t next_run = want_running ? 1u : 0u;
        if (next_run != v.prev_engine_running) {
            v.prev_engine_running = next_run;
            if (v.audio_voice_handle != 0u) {
                audio.trigger(v.audio_voice_handle,
                              want_running ? DT_ENG_SHOT_START : DT_ENG_SHOT_STOP,
                              0.85f);
            }
            // Promptly broadcast updated kVfStateFlagRunning on the next 0xF4 tick.
            v.mp_send_accum_s = 1.0f / 30.0f;
        }
    }

    /* Multi-seat boarding: seat 0 = driver/pilot, seats 1..3 = passengers. Returns seat index or -1. */
    int32_t enter_seat_ex(uint32_t uid, int32_t player_slot, int32_t preferred_seat = -1, bool broadcast_net = true) {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return -1;
        auto& v = vehicles[slot];
        const auto& bp = blueprints[v.blueprint_idx];
        const uint32_t seat_cap = (bp.arrangement.seat_count > 0u) ? bp.arrangement.seat_count : 1u;
        const int32_t prev_seat = v.auth.find_player_seat(player_slot);
        const bool driver_was_unoccupied = (v.auth.driver_slot < 0);
        const int32_t assigned = v.auth.try_enter_seat(player_slot, seat_cap, preferred_seat);
        if (assigned < 0) return -1;
        if (prev_seat >= 0 && prev_seat != assigned) {
            if (prev_seat == 0) v.controls = DriveControls{};
            if (bp.ext_seat) bp.ext_seat(v.instance_uid, static_cast<uint32_t>(prev_seat), -1, bp.ext_user_data);
        }
        if (bp.ext_seat && assigned != prev_seat) {
            bp.ext_seat(v.instance_uid, static_cast<uint32_t>(assigned), player_slot, bp.ext_user_data);
        }
        if (assigned == 0 && prev_seat != 0) {
            if (driver_was_unoccupied) {
                // Disarm any stale persisted lowering assists on boarding while preserving bucket auto_level.
                v.op.boom_float = 0u;
                v.op.grade_follow = 0u;
                v.controls.grade_follow_boom_cmd = 0.0f;
            }
            if (bp.meta.has_cap(kCapCabDoor)) {
                if (v.op.door_open_target != 0u) v.sfx_oneshot_mask |= kSfxEvtDoorClose;
                v.op.door_open_target = 0u;
            }
            if (bp.meta.has_cap(kCapBicsInterlock)) {
                if (v.op.lap_bar_up_target != 0u) v.sfx_oneshot_mask |= kSfxEvtLapBarLatch;
                v.op.lap_bar_up_target = 0u;
            }
            if (bp.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL) {
                const bool local_auth = (v.auth.active_controller() == local_player_slot);
                const bool want_run = v.compute_engine_running(local_auth);
                if (local_auth) {
                    if (want_run) v.net_flags |= kVfStateFlagRunning;
                    else v.net_flags &= static_cast<uint8_t>(~kVfStateFlagRunning);
                }
                sync_vehicle_engine_running_edge(v, want_run);
            }
        } else if (prev_seat == 0 && assigned != 0 && bp.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL) {
            v.net_flags &= static_cast<uint8_t>(~kVfStateFlagRunning);
            sync_vehicle_engine_running_edge(v, false);
        }
        if (broadcast_net && assigned != prev_seat) emit_ownership_packet(v);
        return assigned;
    }

    bool enter_seat(uint32_t uid, int32_t player_slot, bool broadcast_net = true) {
        return enter_seat_ex(uid, player_slot, 0, broadcast_net) == 0;
    }

    bool exit_seat(uint32_t uid, int32_t player_slot, bool broadcast_net = true) {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        const int32_t prev_seat = v.auth.find_player_seat(player_slot);
        if (!v.auth.try_exit_seat(player_slot)) return false;
        const auto& bp = blueprints[v.blueprint_idx];
        if (prev_seat == 0) {
            v.controls = DriveControls{};
            v.op.boom_float = 0u;
            v.op.grade_follow = 0u;
            if (bp.meta.has_cap(kCapCabDoor)) {
                v.op.door_open_target = 1u;
                v.sfx_oneshot_mask |= kSfxEvtDoorOpen;
            }
            if (bp.meta.has_cap(kCapBicsInterlock)) {
                v.op.lap_bar_up_target = 1u;
                v.sfx_oneshot_mask |= kSfxEvtLapBarLatch;
            }
            if (bp.meta.has_cap(kCapDepthHold)) {
                v.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Off);
                v.trencher.depth_hold_enabled = 0u;
            }
            if (bp.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL) {
                v.net_flags &= static_cast<uint8_t>(~kVfStateFlagRunning);
                sync_vehicle_engine_running_edge(v, false);
            }
        }
        if (bp.ext_seat && prev_seat >= 0) bp.ext_seat(v.instance_uid, static_cast<uint32_t>(prev_seat), -1, bp.ext_user_data);
        if (broadcast_net) emit_ownership_packet(v);
        return true;
    }

    /* Clean peer disconnect or full session reset (chained cleanly on ClearPlayerHoldPairs).
       Pass destroy_live_jolt=false whenever the owning World/PhysicsSystem may already be torn down
       (leaving a site to Main Menu, switching worlds, or GPU device teardown) so dead Physics pointers
       are never dereferenced. */
    void on_player_disconnected_or_reset(int32_t slot, bool destroy_live_jolt = true) {
        if (slot < 0) {
            fixed_accum_s = 0.0;
            avg_frame_dt_s = 1.0 / 60.0;
            sim_time_s = 0.0f;
            last_interp_alpha = 1.0f;
            active_dig_max_cut_m = 0.026f;
            for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
                if (vehicles[i].active) {
                    if (vehicles[i].blueprint_idx < blueprint_count && blueprints[vehicles[i].blueprint_idx].ext_despawn) {
                        blueprints[vehicles[i].blueprint_idx].ext_despawn(
                            vehicles[i].instance_uid, blueprints[vehicles[i].blueprint_idx].ext_user_data);
                    }
                    audio.release(vehicles[i].audio_voice_handle);
                    vehicles[i].audio_voice_handle = 0u;
                }
                if (destroy_live_jolt) {
                    destroy_vehicle_jolt_bodies(vehicles[i]);
                } else {
                    vehicles[i].jolt_solid_body_id = 0xFFFFFFFFu;
                    vehicles[i].jolt_walk_body_id = 0xFFFFFFFFu;
                    vehicles[i].jolt_world_ptr = nullptr;
                }
                vehicles[i].reset_empty();
            }
            reset_player_ownership_defaults();
            return;
        }
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active) continue;
            bool changed = false;
            bool orphan_adopted = false;
            const int32_t seat_idx = v.auth.find_player_seat(slot);
            if (seat_idx >= 0) {
                v.auth.try_exit_seat(slot);
                if (seat_idx == 0) {
                    v.controls = DriveControls{};
                    v.op.boom_float = 0u;
                    v.op.grade_follow = 0u;
                    if (v.blueprint_idx < blueprint_count
                        && blueprints[v.blueprint_idx].undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL) {
                        v.net_flags &= static_cast<uint8_t>(~kVfStateFlagRunning);
                        sync_vehicle_engine_running_edge(v, false);
                    }
                }
                if (v.blueprint_idx < blueprint_count && blueprints[v.blueprint_idx].ext_seat) {
                    blueprints[v.blueprint_idx].ext_seat(
                        v.instance_uid, static_cast<uint32_t>(seat_idx), -1,
                        blueprints[v.blueprint_idx].ext_user_data);
                }
                changed = true;
            }
            // If a non-host owner disconnected, Host adopts fallback authority as quota-exempt orphan
            // so Host can still spawn Host's own 2 vehicles and late-join / save reload never drops orphans.
            if (local_player_slot == 0 && slot != 0 && v.auth.owner_slot == slot) {
                v.adopted_from_disconnect = 1u;
                ++v.config_seq;
                v.auth.transfer_owner(0, v.auth.epoch);
                changed = true;
                orphan_adopted = true;
            }
            if (changed && local_player_slot == 0) {
                if (orphan_adopted) emit_spawn_packet(v, true);
                emit_ownership_packet(v, -1, -2, 0, kVfOwnFlagHostAuthoritative);
            }
        }
    }

    /* Handle incoming 0xF3..0xF7 wire packets with strict sender auth, NaN guards, and Host relay. */
    bool handle_net_packet(int32_t sender_slot, const uint8_t* data, size_t len) {
        if (!data || len < sizeof(VfPacketHeader)) return false;
        const uint8_t op = data[0];
        if (!is_vf_ext_opcode(op)) return false;
        if (!is_valid_player_slot(sender_slot)) return true;

        if (op == kVfOpSyncRequest && validate_vf_header(data, len, kVfOpSyncRequest, sizeof(VfSyncRequestPacket))) {
            if (local_player_slot == 0) {
                send_full_snapshot_to_peer(sender_slot);
            }
            return true;
        }

        if (op == kVfOpSpawnDespawn && validate_vf_header(data, len, kVfOpSpawnDespawn, sizeof(VfSpawnPacket))) {
            VfSpawnPacket pkt{};
            __builtin_memcpy(&pkt, data, sizeof(pkt));
            if (pkt.instance_uid == 0u || !is_valid_player_slot(pkt.owner_slot)) return true;
            if (!isfinite_d(pkt.pos[0]) || !isfinite_d(pkt.pos[1]) || !isfinite_d(pkt.pos[2]) || !isfinite_f(pkt.yaw))
                return true;
            if (absd(pkt.pos[0]) > 1e7 || absd(pkt.pos[1]) > 1e7 || absd(pkt.pos[2]) > 1e7) return true;

            if (pkt.is_spawn == 0u) {
                if (despawn_vehicle(pkt.instance_uid, sender_slot, false)) {
                    if (local_player_slot == 0 && sender_slot != 0 && net_send_fn) {
                        net_send_fn(-1, sender_slot, true, data, len, net_send_ctx);
                    }
                }
                return true;
            }

            const int32_t bp_idx = find_blueprint_by_hash(pkt.blueprint_hash);
            if (bp_idx < 0) return true;
            int32_t existing = find_vehicle_slot_by_uid(pkt.instance_uid);
            bool is_owner_or_host = true;
            if (existing < 0) {
                // New spawn: non-host peers may only spawn their own vehicles using their own UID namespace.
                if (sender_slot != 0 && (sender_slot != pkt.owner_slot || uid_creator_slot(pkt.instance_uid) != sender_slot))
                    return true;
                const bool adopt_bypass = (sender_slot == 0 && pkt.adopted_from_disconnect != 0u);
                Vec3d p{pkt.pos[0], pkt.pos[1], pkt.pos[2]};
                uint32_t uid = spawn_vehicle(
                    pkt.owner_slot, blueprints[bp_idx].id, p, pkt.yaw, false, false, pkt.instance_uid, adopt_bypass);
                existing = find_vehicle_slot_by_uid(uid);
                if (existing < 0) return true;
                vehicles[existing].adopted_from_disconnect = adopt_bypass ? 1u : 0u;
                vehicles[existing].config_seq = pkt.config_seq;
            } else {
                auto& v = vehicles[existing];
                if (v.blueprint_idx != static_cast<uint32_t>(bp_idx)) return true;
                is_owner_or_host = (sender_slot == 0 || sender_slot == v.auth.owner_slot);
                const bool is_driver = (sender_slot == v.auth.driver_slot);
                if (!is_owner_or_host && !is_driver) return true;
                // Reject stale out-of-order config updates (Host snapshot at same seq still allowed)
                if (sender_slot != 0 && pkt.config_seq < v.config_seq) return true;
                if (pkt.config_seq > v.config_seq) v.config_seq = pkt.config_seq;
            }

            auto& v = vehicles[existing];
            const auto& bp = blueprints[v.blueprint_idx];
            const uint8_t prev_mask = v.pose.module_mask;
            const uint32_t prev_uc_src = v.undercarriage.source;
            const uint8_t prev_donor_id = stock_donor_id_from_name(v.undercarriage.stock_donor_class);

            if (is_owner_or_host) {
                if (sender_slot == 0) v.adopted_from_disconnect = pkt.adopted_from_disconnect ? 1u : 0u;
                const uint32_t src = (pkt.undercarriage_source <= DT_VF_UNDER_CUSTOM_MESH)
                    ? pkt.undercarriage_source : DT_VF_UNDER_STOCK_REUSE;
                if (src == DT_VF_UNDER_STOCK_REUSE) {
                    v.undercarriage = bp.stock_undercarriage;
                    const char* donor = stock_donor_name_from_id(pkt.stock_donor_id);
                    if (donor[0]) {
                        apply_stock_undercarriage_donor(v.undercarriage, donor);
                        if (cstr_eq(donor, bp.stock_undercarriage.stock_donor_class)) {
                            v.undercarriage.wheel_radius_m = bp.stock_undercarriage.wheel_radius_m;
                        }
                    }
                } else {
                    v.undercarriage = bp.custom_undercarriage;
                }
                v.pose.apply_module_mask(bp.arrangement, pkt.module_mask);
                for (uint32_t i = 0; i < pkt.paint_count && i < kMaxPaintAreas; ++i) {
                    const DtVfColorRgb rgb{
                        u8_to_float_color(pkt.paint_rgb8[i][0]),
                        u8_to_float_color(pkt.paint_rgb8[i][1]),
                        u8_to_float_color(pkt.paint_rgb8[i][2]),
                    };
                    if (v.paint.set_area_color(i, rgb) && bp.ext_paint) {
                        bp.ext_paint(v.instance_uid, i, v.paint.colors[i], bp.ext_user_data);
                    }
                }
            } else {
                // Non-owner driver update (Quick-Attach swap_attachment): ONLY module_mask may change!
                v.pose.apply_module_mask(bp.arrangement, pkt.module_mask);
            }
            apply_undercarriage_visuals(v, bp);
            v.pose.evaluate(bp.arrangement);
            if (bp.collision.cutting_edge.enabled && bp.collision.cutting_edge.required_module_bit != 0u
                && (v.pose.module_mask & bp.collision.cutting_edge.required_module_bit) == 0u) {
                v.clear_bucket_payload_state();
            }
            if (v.pose.module_mask != prev_mask || v.undercarriage.source != prev_uc_src
                || stock_donor_id_from_name(v.undercarriage.stock_donor_class) != prev_donor_id) {
                v.jolt_shapes_dirty = 1u;
            }
            // Host relays validated non-host spawn/config/attachment packets to all other peers
            if (local_player_slot == 0 && sender_slot != 0 && net_send_fn) {
                emit_spawn_packet(v, true, -1, sender_slot);
            }
            return true;
        }

        if (op == kVfOpStateSync && validate_vf_header(data, len, kVfOpStateSync, sizeof(VfStateSyncPacket))) {
            VfStateSyncPacket pkt{};
            __builtin_memcpy(&pkt, data, sizeof(pkt));
            if (!isfinite_d(pkt.pos[0]) || !isfinite_d(pkt.pos[1]) || !isfinite_d(pkt.pos[2])) return true;
            if (absd(pkt.pos[0]) > 1e7 || absd(pkt.pos[1]) > 1e7 || absd(pkt.pos[2]) > 1e7) return true;
            if (!isfinite_f(pkt.quat[0]) || !isfinite_f(pkt.quat[1]) || !isfinite_f(pkt.quat[2]) || !isfinite_f(pkt.quat[3])) return true;
            if (!isfinite_f(pkt.vel[0]) || !isfinite_f(pkt.vel[1]) || !isfinite_f(pkt.vel[2])) return true;
            if (!isfinite_f(pkt.rpm) || !isfinite_f(pkt.throttle) || !isfinite_f(pkt.steer_rad)
                || !isfinite_f(pkt.wheel_speed_l) || !isfinite_f(pkt.wheel_speed_r)) return true;
            for (int a = 0; a < 4; ++a) {
                if (!isfinite_f(pkt.actuators[a])) return true;
            }
            const int32_t slot = find_vehicle_slot_by_uid(pkt.instance_uid);
            if (slot < 0) return true;
            auto& v = vehicles[slot];
            const bool is_snapshot = (pkt.flags & kVfStateFlagSnapshot) != 0u;
            // On Host receiving from non-host peer, never trust pkt.sender_slot (prevent controller spoofing).
            const int32_t claimed_sender = (local_player_slot == 0 && sender_slot != 0) ? sender_slot : pkt.sender_slot;
            if (!v.auth.accept_remote_state(sender_slot, claimed_sender, pkt.epoch, pkt.sim_tick, is_snapshot))
                return true;

            const auto& bp = blueprints[v.blueprint_idx];
            const Vec3d next_pos{pkt.pos[0], pkt.pos[1], pkt.pos[2]};
            const bool snap_now = is_snapshot || !v.has_render_pose || length_sq(next_pos - v.render_pos) > 16.0f;
            v.pos = next_pos;
            v.rot = quat_normalize({pkt.quat[0], pkt.quat[1], pkt.quat[2], pkt.quat[3]});
            const Vec3 fwd = quat_to_mat3(v.rot).forward();
            v.yaw = atan2f_fast(fwd.x, fwd.z);
            v.vel = {
                clampf(pkt.vel[0], -65.0f, 65.0f),
                clampf(pkt.vel[1], -65.0f, 65.0f),
                clampf(pkt.vel[2], -65.0f, 65.0f),
            };
            v.current_rpm = clampf(pkt.rpm, 0.0f, 15000.0f);
            v.current_speed_mps = length(v.vel);
            v.controls.throttle = clampf(pkt.throttle, 0.0f, 1.0f);
            v.net_steer_rad = clampf(pkt.steer_rad, -1.2f, 1.2f);
            v.net_wheel_speed_l = clampf(pkt.wheel_speed_l, -65.0f, 65.0f);
            v.net_wheel_speed_r = clampf(pkt.wheel_speed_r, -65.0f, 65.0f);
            v.net_gear = (pkt.gear <= 3u) ? pkt.gear : 2u;
            v.controls.reverse_gear = (v.net_gear == 3u) ? 1u : 0u;
            v.controls.low_range = (v.net_gear == 1u) ? 1u : 0u;
            v.net_flags = static_cast<uint8_t>(pkt.flags & ~kVfStateFlagSnapshot);
            // NEVER overwrite local player's cab_camera flag from a remote player's state packet!
            if (v.auth.find_player_seat(local_player_slot) < 0) {
                v.cab_camera = false;
            }
            v.engine_flooded = (pkt.flags & kVfStateFlagFlooded) != 0u;
            if (bp.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL) {
                const bool rem_run = v.compute_engine_running(false);
                if (is_snapshot) {
                    v.engine_running = rem_run;
                    v.prev_engine_running = rem_run ? 1u : 0u;
                } else {
                    sync_vehicle_engine_running_edge(v, rem_run);
                }
            }
            constexpr uint32_t kPktAct = static_cast<uint32_t>(sizeof(pkt.actuators) / sizeof(pkt.actuators[0]));
            for (uint32_t a = 0u; a < kMaxActuators; ++a) {
                if (a < kPktAct && a < bp.anim_rig.actuator_count) {
                    v.anim.actuator_val[a] = clampf(
                        pkt.actuators[a], bp.anim_rig.actuators[a].min_val, bp.anim_rig.actuators[a].max_val);
                } else if (a >= bp.anim_rig.actuator_count) {
                    v.anim.actuator_val[a] = 0.0f;
                }
            }
            if ((pkt.op_packed_bits & kVfOpPackedValid) != 0u) {
                apply_operator_bits_to_vehicle(v, bp, pkt.op_packed_bits);
            }

            v.hyd_relief_active = ((pkt.aux_flags & kVfAuxFlagHydRelief) != 0u) ? 1u : 0u;
            v.was_grounded = ((pkt.aux_flags & kVfAuxFlagGrounded) != 0u) ? 1u : 0u;
            v.controls.brake = ((pkt.aux_flags & kVfAuxFlagBraking) != 0u) ? 1.0f : 0.0f;
            if (!is_snapshot) {
                const uint32_t rem_sfx = static_cast<uint32_t>(pkt.sfx_oneshot_mask)
                    | (static_cast<uint32_t>(pkt.aux_flags & kVfAuxFlagSfxHiMask) << 16u);
                v.sfx_oneshot_mask |= rem_sfx;
            }

            const uint8_t expected_aux = classify_sync_aux_kind(bp);
            if (pkt.aux_kind == expected_aux) {
                switch (pkt.aux_kind) {
                case kVfSyncAuxBaja: {
                    for (int w = 0; w < 4; ++w) {
                        v.last_wheel_comp[w] = unpack_unit_u8(pkt.aux.baja.wheel_comp_u8[w]);
                    }
                    if (bp.meta.has_cap(kCapAckermann)) {
                        compute_ackermann_angles(v.net_steer_rad, v.undercarriage.wheelbase_m,
                                                 v.undercarriage.track_width_m,
                                                 v.last_wheel_steer_l_rad, v.last_wheel_steer_r_rad);
                    }
                    const bool winch_bit = ((pkt.op_packed_bits & kVfOpPackedValid) != 0u)
                                        && (((pkt.op_packed_bits >> 12u) & 1u) != 0u);
                    const float rem_wlen = static_cast<float>(pkt.aux.baja.winch_len_u16) * 0.01f;
                    if (winch_bit && rem_wlen > 0.05f) {
                        const int32_t wh = bp.hooks.find_winch_hook();
                        if (wh >= 0) {
                            v.chain.winch_attached = true;
                            v.chain.winch_hook_idx = static_cast<uint32_t>(wh);
                            v.chain.winch_target_world = {
                                v.pos.x + static_cast<double>(pkt.aux.baja.winch_target_rel_i16[0]) * 0.01,
                                v.pos.y + static_cast<double>(pkt.aux.baja.winch_target_rel_i16[1]) * 0.01,
                                v.pos.z + static_cast<double>(pkt.aux.baja.winch_target_rel_i16[2]) * 0.01,
                            };
                            const float max_l = bp.hooks.hooks[wh].winch_max_len_m;
                            v.chain.winch_cable_len_m = clampf(rem_wlen, 0.25f, (max_l > 0.5f) ? max_l : 50.0f);
                        }
                    } else if (!winch_bit || rem_wlen <= 0.01f) {
                        v.chain.detach_winch();
                    }
                    break;
                }
                case kVfSyncAuxSkid: {
                    for (int w = 0; w < 4; ++w) {
                        v.last_wheel_comp[w] = unpack_unit_u8(pkt.aux.skid.wheel_comp_u8[w]);
                    }
                    const float cap_m3 = (bp.collision.cutting_edge.enabled && bp.collision.cutting_edge.bucket_capacity_m3 > 0.05f)
                        ? bp.collision.cutting_edge.bucket_capacity_m3 : 0.38f;
                    const float soil_rho = (bp.collision.cutting_edge.soil_density_kg_m3 > 100.0f)
                        ? bp.collision.cutting_edge.soil_density_kg_m3 : 1650.0f;
                    v.bucket_load_m3 = unpack_unit_u8(pkt.aux.skid.bucket_load_u8) * cap_m3;
                    v.bucket_load_kg = v.bucket_load_m3 * soil_rho;
                    v.controls.steer = unpack_signed_i8(pkt.aux.skid.steer_cmd_i8);
                    v.controls.actuator_cmd[0] = unpack_signed_i8(pkt.aux.skid.boom_cmd_i8);
                    v.controls.actuator_cmd[1] = unpack_signed_i8(pkt.aux.skid.bucket_cmd_i8);
                    v.last_tool_dig_load = unpack_unit_u8(pkt.aux.skid.dig_load_u8);
                    break;
                }
                case kVfSyncAuxTx240: {
                    if (bp.anim_rig.actuator_count > 4u) {
                        const float shft_m = static_cast<float>(pkt.aux.tx240.conveyor_shift_i16) * 0.001f;
                        v.anim.actuator_val[4] = clampf(
                            shft_m, bp.anim_rig.actuators[4].min_val, bp.anim_rig.actuators[4].max_val);
                    }
                    if (bp.anim_rig.actuator_count > 5u) {
                        const float lk = v.op.lap_bar_up_target ? 1.0f : 0.0f;
                        v.anim.actuator_val[5] = clampf(
                            lk, bp.anim_rig.actuators[5].min_val, bp.anim_rig.actuators[5].max_val);
                    }
                    const float max_e = (bp.cab_lift.max_elev_m > 0.01f) ? bp.cab_lift.max_elev_m : tx240_cfg::kCabElevationMaxM;
                    const float prev_cab_e = v.trencher.cab_elev_m;
                    const float next_cab_e = clampf(unpack_unit_u8(pkt.aux.tx240.cab_elev_u8), 0.0f, max_e);
                    v.trencher.cab_elev_m = next_cab_e;
                    v.trencher.cab_elev_vel_mps = is_snapshot
                        ? 0.0f : clampf((next_cab_e - prev_cab_e) * 30.0f, -1.5f, 1.5f);
                    unpack_tx240_flags_u8(
                        pkt.aux.tx240.tx_flags_u8,
                        v.trencher.crumber_stowed,
                        v.trencher.depth_hold_enabled,
                        v.trencher.chain_mode,
                        v.trencher.conveyor_dir,
                        v.trencher.sawing_rock,
                        v.trencher.cab_elev_target);
                    v.trencher.cut_load_norm = unpack_unit_u8(pkt.aux.tx240.cut_load_u8);
                    v.trencher.live_trench_depth_m = unpack_unit_u8(pkt.aux.tx240.trench_depth_u8) * 2.55f;
                    v.last_tool_dig_load = v.trencher.cut_load_norm;
                    v.controls.steer = unpack_signed_i8(pkt.aux.tx240.steer_cmd_i8);
                    v.controls.actuator_cmd[0] = unpack_signed_i8(pkt.aux.tx240.boom_cmd_i8);
                    v.controls.actuator_cmd[4] = unpack_signed_i8(pkt.aux.tx240.conv_shift_cmd_i8);
                    v.remote_conv_shift_cmd = v.controls.actuator_cmd[4];
                    v.trencher.chain_speed_mps = v.anim.actuator_val[1] * tx240_cfg::kChainCutSpeedMps;
                    v.trencher.conveyor_speed_mps = v.anim.actuator_val[3] * tx240_cfg::kConveyorSpeedMps;
                    break;
                }
                case kVfSyncAuxExternal: {
                    v.ang_vel = {
                        static_cast<float>(pkt.aux.ext.ang_vel_i16[0]) * 0.001f,
                        static_cast<float>(pkt.aux.ext.ang_vel_i16[1]) * 0.001f,
                        static_cast<float>(pkt.aux.ext.ang_vel_i16[2]) * 0.001f,
                    };
                    if ((pkt.aux.ext.ext_flags_u8 & kVfExtFlagValid) != 0u) {
                        v.ext_saved_fuel_pct = unpack_unit_u8(pkt.aux.ext.ext_fuel_u8) * 100.0f;
                        v.ext_saved_flags = static_cast<uint8_t>(pkt.aux.ext.ext_flags_u8 & 0x0Fu);
                        v.ext_state_valid = 1u;
                    }
                    break;
                }
                default:
                    break;
                }
            } else if (cstr_eq(bp.id, "dt_trencher_tx240")) {
                v.trencher.chain_speed_mps = v.anim.actuator_val[1] * tx240_cfg::kChainCutSpeedMps;
                v.trencher.conveyor_speed_mps = v.anim.actuator_val[3] * tx240_cfg::kConveyorSpeedMps;
                v.trencher.chain_mode = (v.anim.actuator_val[1] > 0.15f)
                    ? static_cast<uint8_t>(TrencherChainMode::Cut)
                    : ((v.anim.actuator_val[1] < -0.10f)
                        ? static_cast<uint8_t>(TrencherChainMode::Reverse)
                        : static_cast<uint8_t>(TrencherChainMode::Off));
                v.trencher.conveyor_dir = (v.anim.actuator_val[3] > 0.15f) ? 1
                    : ((v.anim.actuator_val[3] < -0.15f) ? -1 : 0);
            }

            if (snap_now) {
                v.snap_render_pose();
                if (is_snapshot && bp.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL) {
                    reapply_vehicle_pose_immediate(v, bp);
                }
            }

            if (local_player_slot == 0 && sender_slot != 0 && net_send_fn) {
                pkt.sender_slot = sender_slot;
                pkt.flags = static_cast<uint8_t>(pkt.flags & ~kVfStateFlagSnapshot);
                net_send_fn(-1, sender_slot, false, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), net_send_ctx);
            }
            return true;
        }

        if (op == kVfOpOwnershipSeat && validate_vf_header(data, len, kVfOpOwnershipSeat, sizeof(VfOwnershipPacket))) {
            VfOwnershipPacket pkt{};
            __builtin_memcpy(&pkt, data, sizeof(pkt));
            const int32_t slot = find_vehicle_slot_by_uid(pkt.instance_uid);
            if (slot < 0) return true;
            auto& v = vehicles[slot];
            const auto& bp = blueprints[v.blueprint_idx];
            const uint32_t seat_cap = (bp.arrangement.seat_count > 0u) ? bp.arrangement.seat_count : 1u;
            int32_t prev_seats[kMaxSeatsPerVehicle];
            for (uint32_t s = 0; s < kMaxSeatsPerVehicle; ++s) prev_seats[s] = v.auth.seat_occupants[s];

            const OwnershipApplyResult res = v.auth.apply_remote_ownership_v3(
                sender_slot, pkt.origin_slot, pkt.flags, pkt.epoch, pkt.owner_slot,
                pkt.seat_occupants, seat_cap, local_player_slot == 0
            );
            if (res != OwnershipApplyResult::Rejected) {
                if (prev_seats[0] != v.auth.seat_occupants[0]) {
                    v.controls = DriveControls{};
                    if (bp.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL) {
                        const bool local_auth = (v.auth.active_controller() == local_player_slot);
                        if (local_auth) {
                            const bool want_run = v.compute_engine_running(true);
                            if (want_run) v.net_flags |= kVfStateFlagRunning;
                            else v.net_flags &= static_cast<uint8_t>(~kVfStateFlagRunning);
                            sync_vehicle_engine_running_edge(v, want_run);
                        } else if (v.auth.driver_slot < 0) {
                            // Remote driver just exited seat 0: immediately clear local running flag so
                            // spectators hear shutdown cleanly without waiting for an extra round-trip.
                            v.net_flags &= static_cast<uint8_t>(~kVfStateFlagRunning);
                            sync_vehicle_engine_running_edge(v, false);
                        }
                    }
                }
                if (bp.ext_seat) {
                    for (uint32_t s = 0; s < seat_cap; ++s) {
                        if (prev_seats[s] != v.auth.seat_occupants[s]) {
                            bp.ext_seat(v.instance_uid, s, v.auth.seat_occupants[s], bp.ext_user_data);
                        }
                    }
                }
                if (local_player_slot == 0 && sender_slot != 0 && net_send_fn) {
                    if (res == OwnershipApplyResult::HostNeedsCanonicalBroadcast) {
                        // Canonical conflict resolution / merge: broadcast bumped epoch to ALL peers (including sender)!
                        emit_ownership_packet(v, -1, -1, 0, kVfOwnFlagHostAuthoritative);
                    } else {
                        emit_ownership_packet(v, -1, sender_slot, sender_slot, kVfOwnFlagHostAuthoritative);
                    }
                }
            }
            return true;
        }

        if (op == kVfOpPaintConfig && validate_vf_header(data, len, kVfOpPaintConfig, sizeof(VfPaintPacket))) {
            VfPaintPacket pkt{};
            __builtin_memcpy(&pkt, data, sizeof(pkt));
            if (set_vehicle_paint(pkt.instance_uid, pkt.area_idx, {
                    u8_to_float_color(pkt.r8), u8_to_float_color(pkt.g8), u8_to_float_color(pkt.b8)
                }, sender_slot, false)) {
                if (local_player_slot == 0 && sender_slot != 0) {
                    // A peer's free Reset Stock takes the paint route, outside the paid shop.
                    economy_dirty_for_save = true;
                    if (net_send_fn) net_send_fn(-1, sender_slot, true, data, len, net_send_ctx);
                }
            }
            return true;
        }

        if (op == kVfOpEconomyReq && validate_vf_header(data, len, kVfOpEconomyReq, sizeof(VfEconomyReqPacket))) {
            VfEconomyReqPacket pkt{};
            __builtin_memcpy(&pkt, data, sizeof(pkt));
            if (pkt.action == kVfEconAckUnlock) {
                // Only Host (slot 0) may grant blueprint or attachment unlocks to clients.
                if (sender_slot == 0 && is_valid_player_slot(pkt.player_slot)) {
                    const int32_t bp_idx = find_blueprint_by_hash(pkt.target_id);
                    if (bp_idx >= 0) {
                        player_owned_mask[pkt.player_slot] |= (1u << static_cast<uint32_t>(bp_idx));
                    } else {
                        const int32_t att_idx = find_attachment_by_hash(pkt.target_id);
                        if (att_idx >= 0) {
                            player_owned_attachments_mask[pkt.player_slot] |= (1u << static_cast<uint32_t>(att_idx));
                        }
                    }
                }
                return true;
            }
            if (local_player_slot != 0) return true; // Only Host executes economy mutations!
            // Prevent player-slot spoofing: non-host requester must match transport sender_slot.
            const int32_t actor = (sender_slot != 0) ? sender_slot : pkt.player_slot;
            if (!is_valid_player_slot(actor)) return true;

            if (pkt.action == kVfEconBuyBlueprint) {
                const int32_t bp_idx = find_blueprint_by_hash(pkt.target_id);
                if (bp_idx < 0 || !blueprint_is_spawnable(static_cast<uint32_t>(bp_idx))) return true;
                if (!player_owns_blueprint(actor, static_cast<uint32_t>(bp_idx))) {
                    const double cost = static_cast<double>(blueprints[bp_idx].price_credits);
                    if (host_economy_fn && !host_economy_fn(actor, cost, host_economy_ctx)) {
                        return true; // Insufficient credits on Host!
                    }
                    player_owned_mask[actor] |= (1u << static_cast<uint32_t>(bp_idx));
                    economy_dirty_for_save = true;
                }
                if (net_send_fn && actor != 0) {
                    VfEconomyReqPacket ack{};
                    ack.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
                    ack.action = kVfEconAckUnlock;
                    ack.player_slot = actor;
                    ack.target_id = pkt.target_id;
                    net_send_fn(actor, 0, true, reinterpret_cast<const uint8_t*>(&ack), sizeof(ack), net_send_ctx);
                }
                return true;
            }

            if (pkt.action == kVfEconBuyAttachment) {
                const int32_t att_idx = find_attachment_by_hash(pkt.target_id);
                if (att_idx < 0 || !attachment_carrier_is_spawnable(static_cast<uint32_t>(att_idx))) return true;
                if (!player_owns_attachment(actor, static_cast<uint32_t>(att_idx))) {
                    const double cost = static_cast<double>(attachments[att_idx].price_credits);
                    if (host_economy_fn && !host_economy_fn(actor, cost, host_economy_ctx)) {
                        return true; // Insufficient credits on Host!
                    }
                    player_owned_attachments_mask[actor] |= (1u << static_cast<uint32_t>(att_idx));
                    economy_dirty_for_save = true;
                }
                if (net_send_fn && actor != 0) {
                    VfEconomyReqPacket ack{};
                    ack.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
                    ack.action = kVfEconAckUnlock;
                    ack.player_slot = actor;
                    ack.target_id = pkt.target_id;
                    net_send_fn(actor, 0, true, reinterpret_cast<const uint8_t*>(&ack), sizeof(ack), net_send_ctx);
                }
                return true;
            }

            if (pkt.action == kVfEconBuyPaint) {
                const int32_t slot = find_vehicle_slot_by_uid(pkt.target_id);
                if (slot < 0 || pkt.area_idx >= kMaxPaintAreas) return true;
                auto& v = vehicles[slot];
                if (actor != 0 && actor != v.auth.owner_slot) return true;
                // A queued purchase may be stale by the time it reaches the host.
                const auto rgb = paint_request_color(pkt);
                const auto cost = v.paint.quote_paint_cost(pkt.area_idx, rgb, pkt.is_custom_color != 0u);
                if (!cost || !host_economy_fn || !host_economy_fn(actor, cost, host_economy_ctx)) {
                    return true;
                }
                if (set_vehicle_paint(pkt.target_id, pkt.area_idx, rgb, 0 /* Host auth */, true)) {
                    economy_dirty_for_save = true;
                }
                return true;
            }
            return true;
        }
        return true;
    }

    /* Compute coupled bucket tilt [min, max] limits from blueprint world-pitch envelope and low-lift
     * front-tyre clearance guard (generalizes to all skid-steers and wheel loaders). */
    static void compute_coupled_bucket_tilt_limits(
        const VehicleBlueprint& bp, float lift_val, float& out_min_tilt, float& out_max_tilt
    ) {
        if (bp.anim_rig.actuator_count < 2u) {
            out_min_tilt = -0.79f;
            out_max_tilt = 1.65f;
            return;
        }
        out_min_tilt = bp.anim_rig.actuators[1].min_val;
        out_max_tilt = bp.anim_rig.actuators[1].max_val;
        const auto& ce = bp.collision.cutting_edge;
        if (!ce.enabled) return;

        // World pitch = bucket_tilt - lift_arms + pitch_zero_offset_rad in [world_pitch_min_rad, world_pitch_max_rad]
        const float min_wp = lift_val + ce.world_pitch_min_rad - ce.pitch_zero_offset_rad;
        const float max_wp = lift_val + ce.world_pitch_max_rad - ce.pitch_zero_offset_rad;
        out_min_tilt = maxf(out_min_tilt, min_wp);
        out_max_tilt = minf(out_max_tilt, max_wp);

        // Smooth C0-continuous low-lift front-tyre clearance cap (clears front tyres >= +15 mm for lift < 0.25 rad)
        if (ce.low_lift_dump_guard != 0u && lift_val < 0.25f) {
            const float max_tilt_low = 0.64f + maxf(0.0f, lift_val) * 1.32f
                                     + maxf(0.0f, lift_val - 0.14f) * 1.95f;
            out_max_tilt = minf(out_max_tilt, max_tilt_low);
        }
        if (out_min_tilt > out_max_tilt) out_min_tilt = out_max_tilt;
    }

    /* Derive per-substep effective controls, undercarriage speed-range cap, and bucket payload CoG shift. */
    static void build_ground_substep_params(
        const VehicleInstance& v, const VehicleBlueprint& bp, bool local_auth,
        DriveControls& eff_ctrl, UndercarriageSpec& eff_uc,
        float& out_payload_kg, Vec3& out_com_local
    ) {
        const bool is_trencher = cstr_eq(bp.id, "dt_trencher_tx240");
        eff_ctrl = v.controls;
        eff_uc = v.undercarriage;
        if (v.auth.driver_slot < 0
            && absf(eff_ctrl.throttle) < 0.01f
            && absf(eff_ctrl.signed_drive) < 0.01f
            && absf(eff_ctrl.steer) < 0.01f
            && v.chain.winch_attached == 0u
            && length_sq(v.staged_chain_force_world) < 100.0f
            && length_sq(v.vel) < 1.0f) {
            // Parked unoccupied vehicles automatically engage their parking brake on slopes
            // while still allowing free towing, winching, or collision push impulses when moved.
            eff_ctrl.brake = maxf(eff_ctrl.brake, 1.0f);
            eff_ctrl.handbrake = 1.0f;
        }
        if (local_auth) {
            if (bp.meta.has_cap(kCapCabDoor) && bp.anim_rig.actuator_count > 2u) {
                const float door_goal = (v.op.door_open_target != 0u)
                    ? bp.anim_rig.actuators[2].max_val
                    : bp.anim_rig.actuators[2].min_val;
                const float door_err = door_goal - v.anim.actuator_val[2];
                eff_ctrl.actuator_cmd[2] = (absf(door_err) > 0.02f) ? (door_err > 0.0f ? 1.0f : -1.0f) : 0.0f;
            }
            if (bp.meta.has_cap(kCapBicsInterlock) && bp.anim_rig.actuator_count > 5u) {
                const float lock_goal = (v.op.lap_bar_up_target != 0u) ? 1.0f : 0.0f;
                const float lock_err = lock_goal - v.anim.actuator_val[5];
                eff_ctrl.actuator_cmd[5] = (absf(lock_err) > 0.02f) ? (lock_err > 0.0f ? 1.0f : -1.0f) : 0.0f;
            }
            if (is_trencher) {
                const float chain_tgt = (v.op.hydraulics_interlocked != 0u) ? 0.0f : v.trencher.target_chain_norm();
                const float chain_err = chain_tgt - v.anim.actuator_val[1];
                eff_ctrl.actuator_cmd[1] = (absf(chain_err) > 0.015f) ? clampf(chain_err * 3.5f, -1.0f, 1.0f) : 0.0f;

                const float conv_tgt = (v.op.hydraulics_interlocked != 0u) ? 0.0f : v.trencher.target_conveyor_norm();
                const float conv_err = conv_tgt - v.anim.actuator_val[3];
                eff_ctrl.actuator_cmd[3] = (absf(conv_err) > 0.015f) ? clampf(conv_err * 3.5f, -1.0f, 1.0f) : 0.0f;
            }

            const bool interlocked = bp.meta.has_cap(kCapBicsInterlock) && (v.op.hydraulics_interlocked != 0u);
            if (interlocked) {
                eff_ctrl.throttle = 0.0f;
                eff_ctrl.signed_drive = 0.0f;
                eff_ctrl.steer = 0.0f;
                eff_ctrl.brake = 1.0f;
                eff_ctrl.actuator_cmd[0] = 0.0f;
                eff_ctrl.grade_follow_boom_cmd = 0.0f;
                if (!is_trencher) {
                    eff_ctrl.actuator_cmd[1] = 0.0f;
                    eff_ctrl.actuator_cmd[3] = 0.0f;
                }
                eff_ctrl.actuator_cmd[4] = 0.0f;
            } else {
                if (bp.meta.has_cap(kCapSpeedRanges) && bp.speed_ranges.count > 0u) {
                    float rscale = bp.speed_ranges.scale_for(v.op.speed_range_idx);
                    if (bp.meta.has_cap(kCapSmartCreep) && bp.speed_ranges.smart_creep_min_scale < 0.999f) {
                        const float cut_ld = is_trencher ? v.trencher.cut_load_norm : v.last_tool_dig_load;
                        const float load_start = clampf(bp.speed_ranges.smart_creep_load_start, 0.0f, 0.95f);
                        if (cut_ld > load_start) {
                            const float load_t = clampf((cut_ld - load_start) / maxf(0.05f, 1.0f - load_start), 0.0f, 1.0f);
                            rscale *= lerpf(1.0f, bp.speed_ranges.smart_creep_min_scale, load_t);
                        }
                    }
                    eff_uc.max_speed_mps *= rscale;
                    eff_uc.max_reverse_mps *= rscale;
                    eff_uc.pivot_turn_rate_rad *= clampf(rscale + bp.speed_ranges.pivot_range_bias,
                                                         bp.speed_ranges.pivot_range_min, 1.0f);
                    // Prevent double-scaling Range 0 Creep in step_ground_locomotion / step_dynamic_vehicle_impulses!
                    eff_ctrl.skip_low_range_speed_scale = 1u;
                }
                if (is_trencher) {
                    // Apply 0.13 s velvety hydraulic spool-valve ramp to boom & conveyor shift
                    eff_ctrl.actuator_cmd[0] = v.trencher.smooth_boom_cmd;
                    eff_ctrl.actuator_cmd[4] = v.trencher.smooth_conv_shift_cmd;

                    // Boom Depth Hold [N]: maintain target trench depth relative to live surface grade
                    if (bp.meta.has_cap(kCapDepthHold) && v.trencher.depth_hold_enabled != 0u
                        && absf(v.controls.actuator_cmd[0]) <= 0.12f) {
                        const float depth_err = v.trencher.depth_hold_target_m - v.trencher.live_trench_depth_m;
                        if (depth_err > 0.035f) {
                            eff_ctrl.actuator_cmd[0] = -clampf(depth_err * 2.2f, 0.08f, 0.55f);
                        } else if (depth_err < -0.035f) {
                            eff_ctrl.actuator_cmd[0] = clampf(-depth_err * 2.2f, 0.08f, 0.55f);
                        } else {
                            eff_ctrl.actuator_cmd[0] = 0.0f;
                        }
                    }
                    // Tactile soil-hardness plunge rate limit, refusal stop, and stopped-boom ground stop
                    if (eff_ctrl.actuator_cmd[0] < 0.0f) {
                        if (v.trencher.boom_refused != 0u || v.trencher.boom_ground_blocked != 0u) {
                            eff_ctrl.actuator_cmd[0] = 0.0f;
                        } else {
                            eff_ctrl.actuator_cmd[0] *= clampf(v.trencher.plunge_rate_scale, 0.0f, 1.35f);
                        }
                    }
                } else {
                    // Canonical boom priority (aligned with official Dirt Town crawler_dozer.luau):
                    //   1) BICS interlock already forced actuator_cmd[0] = 0 above.
                    //   2) Deliberate manual Raise (> +0.01) or Lower (< -0.05) ALWAYS wins (never replaced by -0.35 Float).
                    //   3) Seated & engine healthy: mutually exclusive Boom Float or Grade Follow, else hold manual.
                    //   4) Unoccupied or flooded: hold 0.0f (never drop boom unattended).
                    const float manual_boom = isfinite_f(v.controls.actuator_cmd[0])
                        ? clampf(v.controls.actuator_cmd[0], -1.0f, 1.0f) : 0.0f;
                    if (manual_boom > 0.01f || manual_boom < -0.05f) {
                        eff_ctrl.actuator_cmd[0] = manual_boom;
                    } else if (v.auth.driver_slot >= 0 && !v.engine_flooded) {
                        if (bp.meta.has_cap(kCapBoomFloat) && v.op.boom_float != 0u) {
                            // True ground-following Boom Float: lower gently until cutting edge kisses ground (pen >= 0.005 m)
                            // and smoothly yield upward over terrain rises instead of pushing below grade.
                            if (v.last_tool_contact_pen_m > 0.018f) {
                                eff_ctrl.actuator_cmd[0] = clampf((v.last_tool_contact_pen_m - 0.012f) * 8.0f, 0.08f, 0.75f);
                            } else if (v.last_tool_contact_pen_m >= 0.005f) {
                                eff_ctrl.actuator_cmd[0] = 0.0f;
                            } else {
                                eff_ctrl.actuator_cmd[0] = -0.35f;
                            }
                        } else if (bp.meta.has_cap(kCapAutoLevel) && v.op.grade_follow != 0u
                                   && isfinite_f(v.controls.grade_follow_boom_cmd)
                                   && absf(v.controls.grade_follow_boom_cmd) > 1e-4f) {
                            eff_ctrl.actuator_cmd[0] = clampf(v.controls.grade_follow_boom_cmd, -0.85f, 0.85f);
                        } else {
                            eff_ctrl.actuator_cmd[0] = manual_boom;
                        }
                    } else {
                        eff_ctrl.actuator_cmd[0] = 0.0f;
                    }
                }
            }
            eff_ctrl.throttle = v.smooth_throttle;
            eff_ctrl.signed_drive = v.smooth_drive_signed;
            eff_ctrl.use_signed_drive = 1u;
            eff_ctrl.brake = v.smooth_brake;
            eff_ctrl.steer = v.smooth_steer;
        }
        out_payload_kg = 0.0f;
        Vec3 payload_pos_local{};
        const auto& ce = bp.collision.cutting_edge;
        const bool tool_equipped = ce.enabled && ce.parent_part_idx >= 0
            && (ce.required_module_bit == 0u || ((v.pose.module_mask & ce.required_module_bit) != 0u));
        if (bp.meta.has_cap(kCapExcavation) && tool_equipped && (v.bucket_load_kg > 0.5f || v.bucket_load_m3 > 0.001f)) {
            const float raw_kg = (v.bucket_load_kg > 0.5f)
                ? v.bucket_load_kg
                : (v.bucket_load_m3 * ce.soil_density_kg_m3);
            out_payload_kg = clampf(raw_kg, 0.0f, 850.0f);
            const Vec3 mid_bkt = (ce.lip_center_local + ce.heel_center_local) * 0.5f;
            payload_pos_local = v.pose.point_in_vehicle_space(
                static_cast<uint32_t>(ce.parent_part_idx), mid_bkt);
        }
        out_com_local = compute_effective_com_local(eff_uc, out_payload_kg, payload_pos_local);
    }

    /* Advance all local ground vehicles by one fixed 120 Hz physics substep (zero frame-rate spring ringing,
     * fixed-step air-ride seat suspension, slope-aligned support, impulse-conserving chain/winch forces,
     * and single blended Baumgarte wall/V2V deflection). */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    void step_ground_fixed_substep(float h, uint32_t total_substeps,
                                   TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx,
                                   float frame_max_impact[kMaxActiveVehicles],
                                   uint8_t frame_susp_sfx[kMaxActiveVehicles],
                                   bool snapshot_prev = true) {
        const float inv_sub_span = (total_substeps > 0u) ? (1.0f / (static_cast<float>(total_substeps) * h)) : 0.0f;
        bool any_ground_awake = false;

        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL) continue;
            if (v.auth.active_controller() != local_player_slot) continue;
            // Live Jolt Dynamic rigid bodies are stepped 1:1 in step_dynamic_ground_tick() (zero Euler / 8-ray teleports!)
            if (v.jolt_dynamic_active != 0u) continue;

            const bool is_trencher = cstr_eq(bp.id, "dt_trencher_tx240");

            // Snapshot exact pose, ground height, and wheel compressions before this fixed step when non-lockstep!
            float sub_prev_wheel_comp[8];
            for (int w = 0; w < 8; ++w) sub_prev_wheel_comp[w] = v.last_wheel_comp[w];
            if (snapshot_prev) {
                v.prev_pos = v.pos;
                v.prev_rot = v.rot;
                v.prev_ground_y = v.last_ground_y;
                v.prev_seat_heave_m = v.op.seat_heave_m;
                v.trencher.prev_cab_elev_m = v.trencher.cab_elev_m;
                for (int w = 0; w < 8; ++w) v.prev_wheel_comp[w] = v.last_wheel_comp[w];
            }
            const float prev_vel_y = v.vel.y;

            const Mat3 basis = quat_to_mat3(v.rot);
            DriveControls eff_ctrl{};
            UndercarriageSpec eff_uc{};
            float payload_kg = 0.0f;
            Vec3 eff_com_local{};
            build_ground_substep_params(v, bp, true, eff_ctrl, eff_uc, payload_kg, eff_com_local);

            // Parked-vehicle sleep detection: wakes immediately on driver seating, any control/actuator
            // input, winch/chain/grain/tree force, trencher spin, velocity, or live terrain change under chassis!
            bool wants_awake = (v.auth.driver_slot >= 0)
                || (v.was_grounded == 0u)
                || (v.engine_flooded != 0u)
                || (v.chain.winch_attached != 0u)
                || (absf(eff_ctrl.throttle) > 0.005f)
                || (absf(eff_ctrl.steer) > 0.005f)
                || (absf(eff_ctrl.winch_reel) > 0.005f)
                || (absf(v.smooth_drive_signed) > 0.005f)
                || (absf(v.smooth_steer) > 0.005f)
                || (length_sq(v.vel) > 0.0009f)
                || (length_sq(v.ang_vel) > 0.0009f)
                || (length_sq(v.staged_chain_force_world) > 1e-4f)
                || (length_sq(v.staged_chain_torque_world) > 1e-4f)
                || (length_sq(v.chain.ext_force_world) > 1e-4f)
                || (length_sq(v.chain.ext_torque_world) > 1e-4f)
                || (length_sq(v.grain_drag_force_world) > 1.0f)
                || (v.tree_drag_force_n > 1.0f)
                || (v.tree_sawing_active != 0u);
            if (!wants_awake) {
                for (uint32_t a = 0u; a < kMaxActuators; ++a) {
                    if (absf(eff_ctrl.actuator_cmd[a]) > 0.005f) { wants_awake = true; break; }
                }
            }
            if (!wants_awake && bp.meta.has_cap(kCapCabLift) && bp.cab_lift.enabled) {
                const float max_e = (bp.cab_lift.max_elev_m > 0.01f) ? bp.cab_lift.max_elev_m : tx240_cfg::kCabElevationMaxM;
                const float cab_goal = (v.trencher.cab_elev_target != 0u) ? max_e : 0.0f;
                if (absf(cab_goal - v.trencher.cab_elev_m) > 1e-4f) wants_awake = true;
            }
            if (!wants_awake && is_trencher) {
                if (absf(v.trencher.chain_speed_mps) > 0.05f || absf(v.trencher.conveyor_speed_mps) > 0.05f
                    || absf(v.trencher.smooth_boom_cmd) > 0.005f
                    || absf(v.trencher.smooth_conv_shift_cmd) > 0.005f
                    || absf(v.trencher.crumber_vel_rad_s) > 0.01f) {
                    wants_awake = true;
                }
            }
            if (wants_awake) {
                v.wake();
            } else if (v.is_sleeping != 0u) {
                // Probe center terrain height at ~6 Hz (every 20 substeps) so digging under a parked vehicle wakes it!
                if (terrain_fn && (++v.sleep_terrain_probe_div >= 20u)) {
                    v.sleep_terrain_probe_div = 0u;
                    const float gy = terrain_fn(v.pos.x, v.pos.z, static_cast<float>(v.pos.y) + 1.0f, world_ctx);
                    if (isfinite_f(gy) && absf(gy - v.last_ground_y) > 0.015f) {
                        v.wake();
                    }
                }
                if (v.is_sleeping != 0u) {
                    v.vel = {};
                    v.ang_vel = {};
                    v.last_loco = LocomotionStepOut{};
                    v.net_steer_rad = 0.0f;
                    v.net_wheel_speed_l = 0.0f;
                    v.net_wheel_speed_r = 0.0f;
                    continue;
                }
            }
            any_ground_awake = true;

            const float tyre_k_scale = vehicle_tyre_spring_scale(v, bp);
            const float eff_total_mass = maxf(250.0f, eff_uc.mass_kg) + payload_kg;

            // Compute fresh single-substep winch pull + evenly distributed staged external chain force
            v.chain.ext_force_world = {};
            v.chain.ext_torque_world = {};
            v.chain.step_winch(bp.hooks, v.pose, v.pos, basis, v.vel, v.ang_vel, eff_ctrl.winch_reel, h);
            const Vec3 substep_chain_f = v.chain.ext_force_world + v.staged_chain_force_world * inv_sub_span;
            const Vec3 substep_chain_t = v.chain.ext_torque_world + v.staged_chain_torque_world * inv_sub_span;
            v.chain.ext_force_world = {};
            v.chain.ext_torque_world = {};

            const bool allow_submerge = is_trencher
                && (v.trencher.chain_mode == static_cast<uint8_t>(TrencherChainMode::Cut))
                && (v.trencher.chain_speed_mps > 0.15f);
            const CollisionContactResult col = evaluate_terrain_and_water(
                bp.collision, v.pose, v.pos, basis, v.vel, v.ang_vel, terrain_fn, water_fn, world_ctx,
                v.undercarriage.wheel_radius_m, tyre_k_scale, eff_com_local, eff_total_mass, allow_submerge
            );
            if (col.max_impact_speed_mps > frame_max_impact[i]) frame_max_impact[i] = col.max_impact_speed_mps;
            v.last_tool_dig_load = is_trencher ? maxf(col.tool_dig_load, v.trencher.cut_load_norm) : col.tool_dig_load;
            v.last_has_cutting_edge = col.has_cutting_edge;
            v.last_bucket_world_pitch_rad = col.bucket_world_pitch_rad;
            v.last_tool_contact_pen_m = col.tool_contact_pen_m;
            v.last_tool_contact_world = col.tool_contact_world;
            for (uint32_t k = 0u; k < kToolEdgeSampleCount; ++k) {
                v.last_edge_world[k] = col.edge_world[k];
                v.last_edge_pen_m[k] = col.edge_pen_m[k];
            }
            for (int w = 0; w < 8; ++w) v.last_wheel_comp[w] = col.wheel_comp[w];
            v.engine_flooded = col.engine_flooded;
            v.was_grounded = (col.grounded_probes > 0u) ? 1u : 0u;
            if (terrain_fn) {
                const float gy = terrain_fn(v.pos.x, v.pos.z, static_cast<float>(v.pos.y), world_ctx);
                if (isfinite_f(gy)) v.last_ground_y = gy;
            }

            // Detect coilover compression / bottom-out / rebound events cleanly at fixed 120 Hz
            if (bp.meta.has_cap(kCapSuspSfx)) {
                detect_susp_impact_sfx(sub_prev_wheel_comp, v.last_wheel_comp, v.vel, h, frame_susp_sfx[i]);
            }

            // Apply unified ExcavationLoadFeedback (trencher soil resistance + tree push/sawing drag)
            const ExcavationLoadFeedback combined_ex = build_excavation_feedback(v, bp);
            const bool has_ex = combined_ex.suppress_cutting_edge_drag
                || combined_ex.drag_force_n > 1.0f
                || combined_ex.yaw_wall_damp_nm_per_rad > 1.0f
                || combined_ex.lateral_wall_resist_n_per_mps > 1.0f
                || absf(combined_ex.vertical_reaction_n) > 1.0f
                || combined_ex.cut_load_norm > 0.005f;
            v.last_loco = step_ground_locomotion(
                eff_uc, eff_ctrl,
                col.force_world + v.grain_drag_force_world, col.torque_world,
                substep_chain_f, substep_chain_t,
                col.grounded_probes, col.tool_dig_load, col.engine_flooded, h,
                v.pos, v.rot, v.vel, v.ang_vel, tyre_k_scale, payload_kg,
                col.support_normal_world,
                has_ex ? &combined_ex : nullptr
            );

            // Step air-ride seat suspension + hydraulic cab lift INSIDE fixed 120 Hz substep!
            if (bp.meta.has_cap(kCapAirRideSeat)) {
                const float fixed_accel_y = (v.vel.y - prev_vel_y) / h;
                v.op.step_seat_suspension(fixed_accel_y, h);
            }
            step_vehicle_cab_lift(v, bp, h);

            // Accumulated blended 8-ray perimeter obstacle deflection (single smooth normal, zero corner jitter!)
            if (obstacle_probe_fn) {
                const Mat3 post_b = quat_to_mat3(v.rot);
                const float half_l = clampf(bp.collision.bounding_radius_m * 0.72f, 1.05f, 2.20f);
                const float half_w = clampf(v.undercarriage.track_width_m * 0.56f, 0.72f, 1.35f);
                const Vec3d ctr{
                    v.pos.x + post_b.up().x * 0.78,
                    v.pos.y + post_b.up().y * 0.78,
                    v.pos.z + post_b.up().z * 0.78,
                };
                const Vec3 probe_dirs[8] = {
                    post_b.forward(),
                    post_b.forward() * -1.0f,
                    post_b.right(),
                    post_b.right() * -1.0f,
                    normalize_or(post_b.forward() + post_b.right(), post_b.forward()),
                    normalize_or(post_b.forward() - post_b.right(), post_b.forward()),
                    normalize_or(post_b.forward() * -1.0f + post_b.right(), post_b.right()),
                    normalize_or(post_b.forward() * -1.0f - post_b.right(), post_b.right()),
                };
                const float diag = sqrtf_fast(half_l * half_l + half_w * half_w) * 0.85f;
                const float probe_lens[8] = {half_l, half_l, half_w, half_w, diag, diag, diag, diag};

                Vec3 nrm_accum{};
                Vec3 arm_accum{};
                float pen_weight_sum = 0.0f;
                float max_pen = 0.0f;
                uint32_t hit_count = 0u;

                for (int pi = 0; pi < 8; ++pi) {
                    WorldObstacleHit hit{};
                    if (!obstacle_probe_fn(ctr, probe_dirs[pi], probe_lens[pi],
                                           v.jolt_solid_body_id, v.jolt_walk_body_id,
                                           hit, obstacle_probe_ctx) || !hit.hit) {
                        continue;
                    }
                    const float pen = probe_lens[pi] - hit.dist_m;
                    if (pen <= 0.005f) continue;
                    Vec3 nrm = hit.hit_normal;
                    if (length_sq(nrm) < 0.05f) nrm = probe_dirs[pi] * -1.0f;
                    nrm.y = clampf(nrm.y, -0.15f, 0.35f);
                    nrm = normalize_or(nrm, probe_dirs[pi] * -1.0f);
                    if (dot(nrm, probe_dirs[pi]) > 0.0f) nrm = nrm * -1.0f;

                    nrm_accum += nrm * pen;
                    arm_accum += (probe_dirs[pi] * hit.dist_m) * pen;
                    pen_weight_sum += pen;
                    if (pen > max_pen) max_pen = pen;
                    ++hit_count;
                }

                if (hit_count > 0u && pen_weight_sum > 1e-5f) {
                    Vec3 avg_nrm = normalize_or(nrm_accum, {0.0f, 0.0f, 1.0f});
                    avg_nrm.y = clampf(avg_nrm.y, -0.15f, 0.35f);
                    avg_nrm = normalize_or(avg_nrm, {0.0f, 0.0f, 1.0f});

                    const float push = minf(max_pen * 0.22f, 0.018f);
                    v.pos.x += static_cast<double>(avg_nrm.x * push);
                    v.pos.z += static_cast<double>(avg_nrm.z * push);

                    const float vn = dot(v.vel, avg_nrm);
                    if (vn < 0.0f) {
                        v.vel -= avg_nrm * (vn * 1.05f);
                        const Vec3 avg_arm = arm_accum * (1.0f / pen_weight_sum);
                        const Vec3 imp = avg_nrm * (-vn * 0.35f);
                        v.ang_vel.y += clampf(cross(avg_arm, imp).y * 0.28f, -1.2f, 1.2f);
                        if (-vn > 1.35f && v.impact_sfx_cooldown_s <= 0.0f) {
                            v.sfx_oneshot_mask |= kSfxEvtChassisImpact;
                            v.impact_sfx_cooldown_s = 0.25f;
                        }
                    }
                }
            }
            v.net_steer_rad = v.last_loco.steer_rad;
            v.net_wheel_speed_l = v.last_loco.wheel_speed_l;
            v.net_wheel_speed_r = v.last_loco.wheel_speed_r;

            // Transition settled parked vehicles to sleep after 1.5 s continuous stillness
            if (!wants_awake && v.was_grounded != 0u && v.engine_flooded == 0u
                && length_sq(v.vel) <= 0.0009f && length_sq(v.ang_vel) <= 0.0009f) {
                v.sleep_timer_s += h;
                if (v.sleep_timer_s >= 1.5f) {
                    v.is_sleeping = 1u;
                    v.vel = {};
                    v.ang_vel = {};
                }
            } else {
                v.sleep_timer_s = 0.0f;
            }
        }

        // Pairwise framework vehicle-to-vehicle collision with smooth Baumgarte separation inside 120 Hz substeps.
        // Skip O(N^2) work completely when fewer than 2 vehicles exist or every local ground vehicle is asleep!
        uint32_t active_idx[kMaxActiveVehicles]{};
        uint32_t active_n = 0u;
        bool any_potential_mover = any_ground_awake;
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            if (!vehicles[i].active || vehicles[i].blueprint_idx >= blueprint_count) continue;
            active_idx[active_n++] = i;
            if (!any_potential_mover) {
                const auto& bp_i = blueprints[vehicles[i].blueprint_idx];
                if (bp_i.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL
                    || vehicles[i].auth.active_controller() != local_player_slot) {
                    if (length_sq(vehicles[i].vel) > 0.0009f) any_potential_mover = true;
                }
            }
        }
        if (active_n < 2u || !any_potential_mover) return;

        Aabb aabbs[kMaxActiveVehicles]{};
        for (uint32_t k = 0; k < active_n; ++k) {
            const uint32_t i = active_idx[k];
            const auto& bp = blueprints[vehicles[i].blueprint_idx];
            aabbs[i] = compute_vehicle_world_aabb(bp.collision, vehicles[i].pose, vehicles[i].pos, quat_to_mat3(vehicles[i].rot));
        }
        for (uint32_t ka = 0; ka < active_n; ++ka) {
            const uint32_t i = active_idx[ka];
            const auto& bp_a = blueprints[vehicles[i].blueprint_idx];
            const bool dyn_a = (bp_a.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL)
                            && (vehicles[i].auth.active_controller() == local_player_slot)
                            && (vehicles[i].jolt_dynamic_active == 0u);
            for (uint32_t kb = ka + 1u; kb < active_n; ++kb) {
                const uint32_t j = active_idx[kb];
                if (!aabb_overlaps(aabbs[i], aabbs[j])) continue;
                const auto& bp_b = blueprints[vehicles[j].blueprint_idx];
                const bool dyn_b = (bp_b.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL)
                                && (vehicles[j].auth.active_controller() == local_player_slot)
                                && (vehicles[j].jolt_dynamic_active == 0u);
                if (!dyn_a && !dyn_b) continue;
                if (dyn_a && dyn_b && vehicles[i].is_sleeping != 0u && vehicles[j].is_sleeping != 0u) continue;
                const Vec3d ca_ctr{vehicles[i].pos.x, vehicles[i].pos.y + 0.75, vehicles[i].pos.z};
                const Vec3d cb_ctr{vehicles[j].pos.x, vehicles[j].pos.y + 0.75, vehicles[j].pos.z};
                const float ma = dyn_a ? vehicles[i].undercarriage.mass_kg : 0.0f;
                const float mb = dyn_b ? vehicles[j].undercarriage.mass_kg : 0.0f;
                Vec3 va_tmp = vehicles[i].vel;
                Vec3 vb_tmp = vehicles[j].vel;
                Vec3d ca{}, cb{};
                if (resolve_vehicle_pair_collision(
                        ca_ctr, bp_a.collision.bounding_radius_m * 0.72f, ma, va_tmp, ca,
                        cb_ctr, bp_b.collision.bounding_radius_m * 0.72f, mb, vb_tmp, cb, 0.12f, 0.28f)) {
                    const float ov_x = minf(aabbs[i].max_pt.x, aabbs[j].max_pt.x) - maxf(aabbs[i].min_pt.x, aabbs[j].min_pt.x);
                    const float ov_y = minf(aabbs[i].max_pt.y, aabbs[j].max_pt.y) - maxf(aabbs[i].min_pt.y, aabbs[j].min_pt.y);
                    const float ov_z = minf(aabbs[i].max_pt.z, aabbs[j].max_pt.z) - maxf(aabbs[i].min_pt.z, aabbs[j].min_pt.z);
                    const float max_ov = minf(maxf(0.0f, minf(ov_x, minf(ov_y, ov_z))), 0.03f);
                    auto clamp_corr = [&](Vec3d& c, Vec3& vel_io, const VehicleInstance& vi) {
                        const float clen = sqrtf_fast(static_cast<float>(c.x * c.x + c.y * c.y + c.z * c.z));
                        if (clen > max_ov && clen > 1e-5f) {
                            const double s = static_cast<double>(max_ov / clen);
                            c.x *= s; c.y *= s; c.z *= s;
                        }
                        const bool near_ground = (vi.was_grounded != 0u)
                            || (static_cast<float>(vi.pos.y) <= vi.last_ground_y + 1.5f);
                        if (near_ground && c.y < 0.0) {
                            c.y = 0.0;
                            if (vel_io.y < 0.0f) vel_io.y = 0.0f;
                        }
                    };
                    if (dyn_a) {
                        clamp_corr(ca, va_tmp, vehicles[i]);
                        if (length(va_tmp - vehicles[i].vel) > 1.5f) vehicles[i].sfx_oneshot_mask |= kSfxEvtChassisImpact;
                        vehicles[i].pos = vehicles[i].pos + ca;
                        vehicles[i].vel = va_tmp;
                        vehicles[i].wake();
                    }
                    if (dyn_b) {
                        clamp_corr(cb, vb_tmp, vehicles[j]);
                        if (length(vb_tmp - vehicles[j].vel) > 1.5f) vehicles[j].sfx_oneshot_mask |= kSfxEvtChassisImpact;
                        vehicles[j].pos = vehicles[j].pos + cb;
                        vehicles[j].vel = vb_tmp;
                        vehicles[j].wake();
                    }
                }
            }
        }
    }

    /* Core simulation step body shared by both stock-lockstepped step_fixed_tick (called from
     * World::step at 60 Hz with 2x 120 Hz internal substeps and a single tick-start prev snapshot)
     * and legacy standalone step_all (used by offline unit tests). */
    /* Vehicle Framework 2.0: 60 Hz lockstep Jolt Dynamic Rigid-Body Wheel/Track/Implement impulse tick.
     * Runs ONCE per Dirt Town World::step right before Jolt Physics::step — zero position teleporting! */
    void step_dynamic_ground_tick(float dt,
                                  TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx,
                                  float frame_max_impact[kMaxActiveVehicles],
                                  uint8_t frame_susp_sfx[kMaxActiveVehicles]) {
        for (uint32_t i = 0u; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            if (v.jolt_dynamic_active == 0u || v.jolt_solid_body_id == 0xFFFFFFFFu) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL) continue;
            if (v.auth.active_controller() != local_player_slot) continue;

            const bool is_trencher = cstr_eq(bp.id, "dt_trencher_tx240");

            float prev_comp[8]{};
            for (int w = 0; w < 8; ++w) prev_comp[w] = v.last_wheel_comp[w];
            v.jolt_pre_vel_y = v.vel.y;

            const Mat3 basis = quat_to_mat3(v.rot);
            DriveControls eff_ctrl{};
            UndercarriageSpec eff_uc{};
            float payload_kg = 0.0f;
            Vec3 eff_com_local{};
            build_ground_substep_params(v, bp, true, eff_ctrl, eff_uc, payload_kg, eff_com_local);

            // Step powered winch pull (winch applies live force/torque directly onto the Jolt Dynamic Body)
            v.chain.ext_force_world = {};
            v.chain.ext_torque_world = {};
            v.chain.step_winch(bp.hooks, v.pose, v.pos, basis, v.vel, v.ang_vel, eff_ctrl.winch_reel, dt);
            const Vec3 winch_f = v.chain.ext_force_world;
            const Vec3 winch_t = v.chain.ext_torque_world;
            v.chain.ext_force_world = {};
            v.chain.ext_torque_world = {};

            const float tyre_k_scale = vehicle_tyre_spring_scale(v, bp);
            const bool allow_submerge = is_trencher
                && (v.trencher.chain_mode == static_cast<uint8_t>(TrencherChainMode::Cut))
                && (v.trencher.chain_speed_mps > 0.15f);
            const ExcavationLoadFeedback combined_ex = build_excavation_feedback(v, bp);

            const DynamicVehicleStepResult dres = step_dynamic_vehicle_impulses(
                v.jolt_solid_body_id, v.jolt_walk_body_id,
                bp.collision, v.pose, eff_uc, eff_ctrl,
                v.pos, v.rot, v.vel, v.ang_vel,
                eff_com_local, payload_kg, tyre_k_scale,
                v.grain_drag_force_world, winch_f, winch_t,
                combined_ex, allow_submerge, dt,
                surface_probe_fn, surface_probe_ctx,
                terrain_fn, water_fn, world_ctx,
                jolt_impulse_sink
            );

            if (dres.max_impact_speed_mps > frame_max_impact[i]) frame_max_impact[i] = dres.max_impact_speed_mps;
            v.last_tool_dig_load = is_trencher ? maxf(dres.tool_dig_load, v.trencher.cut_load_norm) : dres.tool_dig_load;
            v.last_has_cutting_edge = dres.has_cutting_edge;
            v.last_bucket_world_pitch_rad = dres.bucket_world_pitch_rad;
            v.last_tool_contact_pen_m = dres.tool_contact_pen_m;
            v.last_tool_contact_world = dres.tool_contact_world;
            for (uint32_t k = 0u; k < kToolEdgeSampleCount; ++k) {
                v.last_edge_world[k] = dres.edge_world[k];
                v.last_edge_pen_m[k] = dres.edge_pen_m[k];
            }
            for (int w = 0; w < 8; ++w) v.last_wheel_comp[w] = dres.wheel_comp[w];
            v.last_wheel_steer_l_rad = dres.wheel_steer_l_rad;
            v.last_wheel_steer_r_rad = dres.wheel_steer_r_rad;
            v.engine_flooded = dres.engine_flooded;
            v.was_grounded = (dres.grounded_stations > 0u) ? 1u : 0u;
            v.last_grounded_count = dres.grounded_stations;
            v.last_sum_jn = dres.sum_normal_impulse;
            v.last_first_hit_y = dres.first_hit_y;
            v.last_first_hit_bid = dres.first_hit_body_id;
            if (dres.has_center_ground_y) v.last_ground_y = dres.center_ground_y;
            v.last_loco = dres.loco;
            v.net_steer_rad = dres.loco.steer_rad;
            v.net_wheel_speed_l = dres.loco.wheel_speed_l;
            v.net_wheel_speed_r = dres.loco.wheel_speed_r;

            if (bp.meta.has_cap(kCapSuspSfx)) {
                detect_susp_impact_sfx(prev_comp, v.last_wheel_comp, v.vel, dt, frame_susp_sfx[i]);
            }
            step_vehicle_cab_lift(v, bp, dt);
        }
    }

    /* Post-Jolt readback for a live Dynamic Rigid-Body vehicle (called from hook_avatar_pose_prep
     * immediately after Dirt Town executes Jolt Physics::step). Applies PhysicsSafetyDef bounds! */
    DynamicBodySafetyResult apply_jolt_dynamic_post_step(
        uint32_t veh_slot, const Vec3d& jolt_pos, const Quat& jolt_rot,
        const Vec3& jolt_vel, const Vec3& jolt_ang_vel, float fixed_dt,
        TerrainHeightFn terrain_fn = nullptr, void* world_ctx = nullptr
    ) {
        DynamicBodySafetyResult sres{};
        if (veh_slot >= kMaxActiveVehicles) return sres;
        auto& v = vehicles[veh_slot];
        if (!v.active || v.blueprint_idx >= blueprint_count || v.jolt_dynamic_active == 0u) return sres;
        const auto& bp = blueprints[v.blueprint_idx];

        const bool pos_ok = isfinite_d(jolt_pos.x) && isfinite_d(jolt_pos.y) && isfinite_d(jolt_pos.z);
        Vec3d safe_pos = pos_ok ? jolt_pos : v.pos;
        Quat safe_rot = jolt_rot;
        Vec3 safe_vel = jolt_vel;
        Vec3 safe_ang = jolt_ang_vel;
        sres = clamp_dynamic_body_safety(bp.undercarriage.safety, safe_pos, safe_rot, safe_vel, safe_ang,
                                         terrain_fn, world_ctx);
        if (!pos_ok) {
            sres.non_finite_sanitized = true;
            sres.pos_rescued = true;
        }

        v.pos = safe_pos;
        v.rot = safe_rot;
        v.vel = safe_vel;
        v.ang_vel = safe_ang;
        const Vec3 fwd = quat_to_mat3(v.rot).forward();
        v.yaw = atan2f_fast(fwd.x, fwd.z);
        v.current_speed_mps = length(v.vel);

        // Update air-ride seat heave from genuine post-Jolt vertical acceleration
        if (fixed_dt > 1e-4f && bp.meta.has_cap(kCapAirRideSeat)) {
            const float ay = clampf((v.vel.y - v.jolt_pre_vel_y) / fixed_dt, -25.0f, 25.0f);
            v.op.step_seat_suspension(ay, fixed_dt);
        }
        return sres;
    }

    void step_world_internal(float dt, TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx,
                             bool lockstep_world_tick) {
        if (!isfinite_f(dt) || dt <= 0.0f) return;
        dt = clampf(dt, 1e-5f, 0.05f);
        ++sim_tick;
        sim_time_s = wrap_mod(sim_time_s + dt, 86400.0f);

        constexpr float kMpSendIntervalS = 1.0f / 30.0f;
        float frame_prev_dig[kMaxActiveVehicles]{};
        float frame_max_impact[kMaxActiveVehicles]{};
        uint8_t frame_susp_sfx[kMaxActiveVehicles]{};

        // Phase A: Tick-start snapshot, external plugins, cab mechanisms, input ramping, and remote dead-reckoning
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (!v.has_render_pose) v.snap_render_pose();

            const bool local_auth = (v.auth.active_controller() == local_player_slot);
            if (local_auth) {
                v.latch_sfx_edges();
            }
            if (lockstep_world_tick && local_auth) {
                // Capture exact tick-(T-1) pose ONCE per World::step tick so render_interp_alpha
                // matches Dirt Town's World::interpolate_for_render on vehicle + seated avatar 1:1!
                // Dynamic Jolt rigid bodies already snapshot prev_pos/prev_rot immediately before
                // post-Jolt readback in prepare_jolt_bodies_pre_step so [prev -> curr] spans [T-1 -> T].
                if (v.jolt_dynamic_active == 0u) {
                    v.prev_pos = v.pos;
                    v.prev_rot = v.rot;
                    v.prev_seat_heave_m = v.op.seat_heave_m;
                }
                v.trencher.prev_cab_elev_m = v.trencher.cab_elev_m;
                v.trencher.prev_chain_dist_m = v.trencher.chain_dist_m;
                v.trencher.prev_conveyor_dist_m = v.trencher.conveyor_dist_m;
                v.anim.snapshot_prev_track();
                v.prev_ground_y = v.last_ground_y;
                for (int w = 0; w < 8; ++w) v.prev_wheel_comp[w] = v.last_wheel_comp[w];
            }

            if (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL) {
                float ext_throttle = v.controls.throttle;
                float ext_load = 0.0f;
                if (!local_auth) {
                    v.pos.x += v.vel.x * dt;
                    v.pos.y += v.vel.y * dt;
                    v.pos.z += v.vel.z * dt;
                    v.vel = v.vel * clampf(1.0f - 0.35f * dt, 0.85f, 1.0f);
                }
                if (bp.ext_sync) {
                    const Mat3 sync_basis = quat_to_mat3(v.rot);
                    DtVfExternalSimState ext{};
                    ext.pos[0] = v.pos.x; ext.pos[1] = v.pos.y; ext.pos[2] = v.pos.z;
                    for (int m = 0; m < 9; ++m) ext.basis[m] = sync_basis.m[m];
                    ext.vel[0] = v.vel.x; ext.vel[1] = v.vel.y; ext.vel[2] = v.vel.z;
                    ext.ang_vel[0] = v.ang_vel.x; ext.ang_vel[1] = v.ang_vel.y; ext.ang_vel[2] = v.ang_vel.z;
                    ext.rpm = v.current_rpm;
                    ext.throttle = v.controls.throttle;
                    if (!local_auth && v.ext_state_valid != 0u) {
                        ext.external_load = 2.0f + static_cast<float>(v.ext_saved_flags & 0x0Fu);
                    }
                    ext.ext_force_in[0] = v.chain.ext_force_world.x;
                    ext.ext_force_in[1] = v.chain.ext_force_world.y;
                    ext.ext_force_in[2] = v.chain.ext_force_world.z;
                    ext.ext_torque_in[0] = v.chain.ext_torque_world.x;
                    ext.ext_torque_in[1] = v.chain.ext_torque_world.y;
                    ext.ext_torque_in[2] = v.chain.ext_torque_world.z;
                    ext.occupied = (v.auth.driver_slot >= 0) ? 1u : 0u;
                    ext.spawned = 1u;
                    ext.cab_camera = v.cab_camera ? 1u : 0u;
                    ext.is_remote_proxy = local_auth ? 0u : 1u;
                    bp.ext_sync(v.instance_uid, &ext, bp.ext_user_data);
                    if (local_auth && ext.spawned != 0u) {
                        if (isfinite_d(ext.pos[0]) && isfinite_d(ext.pos[1]) && isfinite_d(ext.pos[2])) {
                            v.pos = {ext.pos[0], ext.pos[1], ext.pos[2]};
                        }
                        bool basis_ok = true;
                        for (int m = 0; m < 9; ++m) {
                            if (!isfinite_f(ext.basis[m])) { basis_ok = false; break; }
                        }
                        if (basis_ok) {
                            Mat3 mb{};
                            for (int m = 0; m < 9; ++m) mb.m[m] = ext.basis[m];
                            v.rot = mat3_to_quat(mb);
                            const Vec3 efwd = quat_to_mat3(v.rot).forward();
                            v.yaw = atan2f_fast(efwd.x, efwd.z);
                        }
                        if (isfinite_f(ext.vel[0]) && isfinite_f(ext.vel[1]) && isfinite_f(ext.vel[2])) {
                            v.vel = {
                                clampf(ext.vel[0], -120.0f, 120.0f),
                                clampf(ext.vel[1], -120.0f, 120.0f),
                                clampf(ext.vel[2], -120.0f, 120.0f),
                            };
                        }
                        if (isfinite_f(ext.ang_vel[0]) && isfinite_f(ext.ang_vel[1]) && isfinite_f(ext.ang_vel[2])) {
                            v.ang_vel = {ext.ang_vel[0], ext.ang_vel[1], ext.ang_vel[2]};
                        }
                        if (isfinite_f(ext.rpm)) {
                            v.current_rpm = clampf(ext.rpm, 0.0f, 15000.0f);
                        }
                        v.current_speed_mps = length(v.vel);
                        v.cab_camera = (ext.cab_camera != 0u);
                        ext_throttle = clampf(ext.throttle, 0.0f, 1.0f);
                        if (isfinite_f(ext.external_load) && ext.external_load >= 2.0f) {
                            const uint32_t ef = static_cast<uint32_t>(ext.external_load - 2.0f + 0.5f);
                            v.ext_saved_flags = static_cast<uint8_t>(ef & 0x0Fu);
                            v.ext_state_valid = 1u;
                            ext_load = 0.0f;
                        } else {
                            ext_load = clampf(ext.external_load, 0.0f, 1.0f);
                        }
                    }
                }
                if (local_auth && terrain_fn) {
                    const float gy = terrain_fn(v.pos.x, v.pos.z, static_cast<float>(v.pos.y), world_ctx);
                    if (isfinite_f(gy)) {
                        v.last_ground_y = gy;
                        v.was_grounded = (static_cast<float>(v.pos.y) - v.last_ground_y < 0.75f) ? 1u : 0u;
                    }
                }
                v.snap_render_pose();
                AnimInputSignals easig{};
                const float rpm_span = maxf(100.0f, bp.redline_rpm - bp.idle_rpm);
                easig.engine_rpm_norm = clampf((v.current_rpm - bp.idle_rpm) / rpm_span, 0.0f, 1.0f);
                easig.boost_norm = ext_load;
                easig.speed_norm = clampf(v.current_speed_mps / maxf(bp.undercarriage.max_speed_mps, 1.0f), 0.0f, 1.0f);
                easig.main_rotor_omega = (v.current_rpm * kTwoPi) / 60.0f;
                easig.tail_rotor_omega = easig.main_rotor_omega * 5.2f;
                easig.sling_pull_local = v.chain.sling_pull_local;
                v.anim.step_and_apply(bp.anim_rig, bp.arrangement, easig, dt, v.pose);
                v.controls.throttle = ext_throttle;
                v.chain.ext_force_world = {};
                v.chain.ext_torque_world = {};

                if (local_auth && net_send_fn) {
                    v.latch_sfx_edges();
                    v.mp_send_accum_s += dt;
                    if (v.mp_send_accum_s >= kMpSendIntervalS) {
                        v.mp_send_accum_s = wrap_mod(v.mp_send_accum_s, kMpSendIntervalS);
                        emit_state_packet(v, 0.0f, 0.0f, 0.0f);
                        v.mp_pending_sfx_mask = 0u;
                    }
                }
                continue;
            }

            const bool is_trencher = cstr_eq(bp.id, "dt_trencher_tx240");
            v.light_mode = v.op.light_mode;
            if (v.impact_sfx_cooldown_s > 0.0f) v.impact_sfx_cooldown_s = maxf(0.0f, v.impact_sfx_cooldown_s - dt);
            if (v.gear_shift_sfx_cooldown_s > 0.0f) v.gear_shift_sfx_cooldown_s = maxf(0.0f, v.gear_shift_sfx_cooldown_s - dt);
            frame_prev_dig[i] = v.last_tool_dig_load;

            // Phase A: Canonical manual boom disarm (aligned with Dirt Town crawler_dozer.luau).
            // Any deliberate Raise (> +0.01) or Lower (< -0.05) while seated & unlocked immediately
            // releases Boom Float and Grade Follow so releasing Raise holds height instead of dropping.
            if (local_auth && v.auth.driver_slot >= 0 && v.op.hydraulics_interlocked == 0u) {
                const float manual_boom = isfinite_f(v.controls.actuator_cmd[0]) ? v.controls.actuator_cmd[0] : 0.0f;
                if (manual_boom > 0.01f || manual_boom < -0.05f) {
                    v.op.boom_float = 0u;
                    v.op.grade_follow = 0u;
                    v.controls.grade_follow_boom_cmd = 0.0f;
                }
            }
            if (bp.meta.has_cap(kCapDepthHold) && local_auth && v.op.hydraulics_interlocked == 0u
                && v.trencher.depth_hold_enabled != 0u && absf(v.controls.actuator_cmd[0]) > 0.12f) {
                v.trencher.depth_hold_enabled = 0u;
            }

            if (bp.meta.has_cap(kCapAutoGearSfx) && local_auth) {
                bool shifted = false;
                if (v.controls.reverse_gear != v.prev_rev_gear || v.controls.low_range != v.prev_low_range) {
                    shifted = true;
                }
                v.prev_rev_gear = v.controls.reverse_gear;
                v.prev_low_range = v.controls.low_range;
                // Virtual gear thresholds from bp.powertrain_audio with +/-0.6 m/s hysteresis
                uint8_t cur_vgear = v.prev_buggy_vgear;
                const uint8_t vg_cnt = (bp.powertrain_audio.virtual_gear_count >= 2u
                                        && bp.powertrain_audio.virtual_gear_count <= 4u)
                    ? bp.powertrain_audio.virtual_gear_count : 4u;
                const float g1 = (bp.powertrain_audio.virtual_gear_speeds_mps[0] > 0.5f)
                    ? bp.powertrain_audio.virtual_gear_speeds_mps[0] : 6.5f;
                const float g2 = (bp.powertrain_audio.virtual_gear_speeds_mps[1] > g1)
                    ? bp.powertrain_audio.virtual_gear_speeds_mps[1] : 14.0f;
                const float g3 = (bp.powertrain_audio.virtual_gear_speeds_mps[2] > g2)
                    ? bp.powertrain_audio.virtual_gear_speeds_mps[2] : 22.0f;
                if (v.controls.reverse_gear != 0u) {
                    cur_vgear = 0u;
                } else {
                    const float spd = v.current_speed_mps;
                    if (cur_vgear == 0u) {
                        cur_vgear = (spd < g1) ? 1u : ((spd < g2) ? 2u : ((spd < g3) ? 3u : vg_cnt));
                    } else if (cur_vgear == 1u && spd > g1 + 0.6f) cur_vgear = 2u;
                    else if (cur_vgear == 2u) {
                        if (spd < g1 - 0.6f) cur_vgear = 1u;
                        else if (vg_cnt >= 3u && spd > g2 + 0.6f) cur_vgear = 3u;
                    } else if (cur_vgear == 3u) {
                        if (spd < g2 - 0.6f) cur_vgear = 2u;
                        else if (vg_cnt >= 4u && spd > g3 + 0.6f) cur_vgear = 4u;
                    } else if (cur_vgear == 4u && spd < g3 - 0.6f) cur_vgear = 3u;
                }
                if (cur_vgear != v.prev_buggy_vgear && v.controls.throttle > 0.12f
                    && cur_vgear > 0u && v.prev_buggy_vgear > 0u) {
                    shifted = true;
                }
                v.prev_buggy_vgear = cur_vgear;
                if (shifted && v.gear_shift_sfx_cooldown_s <= 0.0f) {
                    v.sfx_oneshot_mask |= kSfxEvtGearShift;
                    v.gear_shift_sfx_cooldown_s = 0.22f;
                }
            }

            if (bp.meta.has_cap(kCapWiper) || bp.meta.has_cap(kCapCabDoor) || bp.meta.has_cap(kCapBicsInterlock)) {
                const float drive_signed = v.controls.reverse_gear ? -v.controls.throttle : v.controls.throttle;
                const float right_roll_cmd = is_trencher ? -v.controls.actuator_cmd[4] : v.controls.actuator_cmd[1];
                if (v.op.step_cab_mechanisms(drive_signed, v.controls.steer,
                                             v.controls.actuator_cmd[0], right_roll_cmd,
                                             maxf(v.controls.brake, v.controls.handbrake), dt)) {
                    if (local_auth) v.sfx_oneshot_mask |= kSfxEvtWiperSweep;
                }
            }

            if (local_auth) {
                const bool hyd_locked = bp.meta.has_cap(kCapBicsInterlock) && (v.op.hydraulics_interlocked != 0u);
                const float d_tgt = hyd_locked
                    ? 0.0f
                    : (v.controls.reverse_gear ? -v.controls.throttle : v.controls.throttle);
                const float b_tgt = hyd_locked ? 1.0f : v.controls.brake;
                const float s_tgt = hyd_locked ? 0.0f : v.controls.steer;
                auto ramp_axis = [&](float cur, float tgt, float rise_s) -> float {
                    if (rise_s <= 0.01f) return tgt;
                    return exp_smooth(cur, tgt, (1.0f / rise_s) * 2.4f, dt);
                };
                v.smooth_drive_signed = ramp_axis(v.smooth_drive_signed, clampf(d_tgt, -1.0f, 1.0f), v.undercarriage.throttle_rise_s);
                v.smooth_throttle     = absf(v.smooth_drive_signed);
                v.smooth_brake        = ramp_axis(v.smooth_brake,    b_tgt, v.undercarriage.brake_rise_s);
                v.smooth_steer        = ramp_axis(v.smooth_steer,    s_tgt, v.undercarriage.steer_rise_s);

                if (is_trencher) {
                    const float raw_boom = hyd_locked ? 0.0f : clampf(v.controls.actuator_cmd[0], -1.0f, 1.0f);
                    const float raw_shft = hyd_locked ? 0.0f : clampf(v.controls.actuator_cmd[4], -1.0f, 1.0f);
                    v.trencher.smooth_boom_cmd       = ramp_axis(v.trencher.smooth_boom_cmd, raw_boom, tx240_cfg::kHydSpoolRampS);
                    v.trencher.smooth_conv_shift_cmd = ramp_axis(v.trencher.smooth_conv_shift_cmd, raw_shft, tx240_cfg::kHydSpoolRampS);
                    if (absf(raw_boom) < 1e-4f && absf(v.trencher.smooth_boom_cmd) < 0.004f) v.trencher.smooth_boom_cmd = 0.0f;
                    if (absf(raw_shft) < 1e-4f && absf(v.trencher.smooth_conv_shift_cmd) < 0.004f) v.trencher.smooth_conv_shift_cmd = 0.0f;
                }

                // Accumulate caller-supplied external chain force/torque as impulse (N*s) so 0-substep frames
                // never drop chain pull and multi-substep frames never double-apply it!
                v.staged_chain_force_world += v.chain.ext_force_world * dt;
                v.staged_chain_torque_world += v.chain.ext_torque_world * dt;
                const float max_imp_f = maxf(250.0f, v.undercarriage.mass_kg) * 9.81f * 4.0f * 0.10f;
                const float imp_f_len = length(v.staged_chain_force_world);
                if (imp_f_len > max_imp_f && imp_f_len > 1e-4f) {
                    v.staged_chain_force_world = v.staged_chain_force_world * (max_imp_f / imp_f_len);
                }
                v.chain.ext_force_world = {};
                v.chain.ext_torque_world = {};
            } else {
                // Smooth velocity dead-reckoning for remote MP proxies (render catch-up runs in update_render_poses when lockstep)
                v.pos.x += v.vel.x * dt;
                v.pos.y += v.vel.y * dt;
                v.pos.z += v.vel.z * dt;
                v.vel = v.vel * clampf(1.0f - 0.5f * dt, 0.85f, 1.0f);
                if (!lockstep_world_tick) {
                    if (length_sq(v.pos - v.render_pos) > 12.25f) {
                        v.snap_render_pose();
                    } else {
                        const float rk = 1.0f - expf_fast(-16.0f * dt);
                        v.render_pos = lerp_vec3d(v.render_pos, v.pos, rk);
                        v.render_rot = quat_slerp(v.render_rot, v.rot, rk);
                        const Vec3 rfwd = quat_to_mat3(v.render_rot).forward();
                        v.render_yaw = atan2f_fast(rfwd.x, rfwd.z);
                        v.render_ground_y = lerpf(v.render_ground_y, v.last_ground_y, rk);
                        v.render_seat_heave_m = lerpf(v.render_seat_heave_m, v.op.seat_heave_m, rk);
                        v.trencher.render_cab_elev_m = lerpf(v.trencher.render_cab_elev_m, v.trencher.cab_elev_m, rk);
                        for (int w = 0; w < 8; ++w) v.render_wheel_comp[w] = lerpf(v.render_wheel_comp[w], v.last_wheel_comp[w], rk);
                    }
                }
                v.last_loco = LocomotionStepOut{};
                v.last_loco.steer_rad = v.net_steer_rad;
                v.last_loco.wheel_speed_l = v.net_wheel_speed_l;
                v.last_loco.wheel_speed_r = v.net_wheel_speed_r;
                v.last_loco.effective_load = v.controls.throttle * 0.55f;
                const float r_spd = maxf(length(v.vel), 0.5f * (absf(v.last_loco.wheel_speed_l) + absf(v.last_loco.wheel_speed_r)));
                const float r_ref = clampf(v.undercarriage.max_speed_mps * 0.25f, 0.6f, 3.0f);
                v.last_loco.gravel_scrub = (v.was_grounded != 0u) ? clampf(r_spd / r_ref, 0.0f, 1.0f) : 0.0f;
                const float r_lat = absf(dot(v.vel, quat_to_mat3(v.rot).right()));
                v.last_loco.lateral_skid = (v.was_grounded != 0u) ? clampf((r_lat - 0.85f) / 4.2f, 0.0f, 1.0f) : 0.0f;
                for (int ha = 0; ha < 2; ++ha) {
                    const float inst_rate = (v.anim.actuator_val[ha] - v.prev_net_actuators[ha]) / dt;
                    v.prev_net_actuators[ha] = v.anim.actuator_val[ha];
                    v.last_actuator_vel[ha] = clampf(inst_rate, -2.5f, 2.5f);
                    if (absf(inst_rate) > 0.02f) {
                        v.remote_hyd_rate[ha] = clampf(inst_rate, -2.5f, 2.5f);
                    } else {
                        v.remote_hyd_rate[ha] = exp_smooth(v.remote_hyd_rate[ha], 0.0f, 9.0f, dt);
                    }
                }
                if (is_trencher) {
                    v.trencher.cab_elev_vel_mps = exp_smooth(v.trencher.cab_elev_vel_mps, 0.0f, 8.0f, dt);
                    v.prev_net_actuators[4] = v.anim.actuator_val[4];
                }
                v.chain.ext_force_world = {};
                v.chain.ext_torque_world = {};
            }
        }

        // Phase B: Fixed-timestep ground physics:
        //   - True Jolt Dynamic rigid-body vehicles step 1:1 with Dirt Town's 60 Hz Jolt Physics::step
        //   - Offline/CPU fallback vehicles run 2x 120 Hz substeps cleanly without touching Jolt dynamic vehicles
        uint32_t substeps = 0u;
        if (lockstep_world_tick) {
            step_dynamic_ground_tick(dt, terrain_fn, water_fn, world_ctx, frame_max_impact, frame_susp_sfx);
            substeps = 2u;
            const float half_dt = dt * 0.5f;
            for (uint32_t s = 0u; s < 2u; ++s) {
                step_ground_fixed_substep(half_dt, 2u, terrain_fn, water_fn, world_ctx,
                                          frame_max_impact, frame_susp_sfx, false);
            }
        } else {
            const double d_dt = static_cast<double>(dt);
            const bool steady_cadence = absd(d_dt - avg_frame_dt_s) < (avg_frame_dt_s * 0.10);
            avg_frame_dt_s += (d_dt - avg_frame_dt_s) * 0.10;
            fixed_accum_s += d_dt;
            if (fixed_accum_s > kFixedStepD * 6.0) fixed_accum_s = kFixedStepD * 6.0;
            if (steady_cadence) {
                const int nearest_n = static_cast<int>(fixed_accum_s / kFixedStepD + 0.5);
                if (nearest_n >= 1 && nearest_n <= 4) {
                    const double target = static_cast<double>(nearest_n) * kFixedStepD;
                    if (absd(fixed_accum_s - target) < 0.00018) {
                        fixed_accum_s = target;
                    }
                }
            }
            {
                double sim_rem = fixed_accum_s;
                while (sim_rem >= kFixedStepD && substeps < 6u) {
                    sim_rem -= kFixedStepD;
                    ++substeps;
                }
            }
            for (uint32_t s = 0u; s < substeps; ++s) {
                fixed_accum_s -= kFixedStepD;
                step_ground_fixed_substep(kFixedStepS, substeps, terrain_fn, water_fn, world_ctx,
                                          frame_max_impact, frame_susp_sfx, true);
            }
            if (fixed_accum_s < 0.0) fixed_accum_s = 0.0;
            last_interp_alpha = clampf(static_cast<float>(fixed_accum_s / kFixedStepD), 0.0f, 1.0f);
        }
        if (substeps > 0u) {
            for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
                if (vehicles[i].active) {
                    vehicles[i].staged_chain_force_world = {};
                    vehicles[i].staged_chain_torque_world = {};
                }
            }
        }

        // Phase C: Render-alpha pose interpolation, animations, audio, decoupled Jolt dirty check & 30 Hz MP broadcast
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL) continue;

            const bool local_auth = (v.auth.active_controller() == local_player_slot);
            const bool is_skidsteer = cstr_eq(bp.id, "dt_skidsteer_compact");
            const bool is_buggy = cstr_eq(bp.id, "dt_buggy_maverick");
            const bool is_trencher = cstr_eq(bp.id, "dt_trencher_tx240");

            DriveControls eff_ctrl{};
            UndercarriageSpec eff_uc{};
            float payload_kg = 0.0f;
            Vec3 eff_com_local{};
            build_ground_substep_params(v, bp, local_auth, eff_ctrl, eff_uc, payload_kg, eff_com_local);
            const Mat3 basis = quat_to_mat3(v.rot);

            if (local_auth) {
                if (!lockstep_world_tick) {
                    // Exact fixed-step alpha interpolation for pose, seat heave, wheel compression & ground shadow!
                    v.render_pos = lerp_vec3d(v.prev_pos, v.pos, last_interp_alpha);
                    v.render_rot = quat_slerp(v.prev_rot, v.rot, last_interp_alpha);
                    const Vec3 rfwd = quat_to_mat3(v.render_rot).forward();
                    v.render_yaw = atan2f_fast(rfwd.x, rfwd.z);
                    v.render_seat_heave_m = lerpf(v.prev_seat_heave_m, v.op.seat_heave_m, last_interp_alpha);
                    v.trencher.render_cab_elev_m = lerpf(v.trencher.prev_cab_elev_m, v.trencher.cab_elev_m, last_interp_alpha);
                    v.render_ground_y = lerpf(v.prev_ground_y, v.last_ground_y, last_interp_alpha);
                    for (int w = 0; w < 8; ++w) {
                        v.render_wheel_comp[w] = lerpf(v.prev_wheel_comp[w], v.last_wheel_comp[w], last_interp_alpha);
                    }
                }

                if (frame_max_impact[i] > 2.6f && v.impact_sfx_cooldown_s <= 0.0f) {
                    v.sfx_oneshot_mask |= kSfxEvtChassisImpact;
                    v.impact_sfx_cooldown_s = 0.28f;
                }
                if (is_skidsteer && v.last_tool_dig_load > 0.35f && frame_prev_dig[i] <= 0.05f
                    && (eff_ctrl.actuator_cmd[0] < -0.1f || v.vel.y < -0.8f)) {
                    v.sfx_oneshot_mask |= kSfxEvtBucketSlam;
                }
                if (bp.meta.has_cap(kCapSuspSfx)) {
                    if ((frame_susp_sfx[i] & 1u) != 0u) v.sfx_oneshot_mask |= kSfxEvtSuspBottomOut;
                    else if ((frame_susp_sfx[i] & 2u) != 0u) v.sfx_oneshot_mask |= kSfxEvtSuspCompress;
                    if ((frame_susp_sfx[i] & 4u) != 0u) v.sfx_oneshot_mask |= kSfxEvtSuspRebound;
                }
            }

            // Legacy non-GrainSystem heightfield dig/deposit fallback (used ONLY in unit tests or when native
            // GPU GrainSystem is inactive; completely bypassed in live game so real 3D grains govern pouring!).
            if (!grain_system_live && is_skidsteer && local_auth && ((v.pose.module_mask & 0x04u) != 0u)) {
                v.dig_fallback_accum_s += dt;
                if (v.dig_fallback_accum_s >= 0.05f) {
                    v.dig_fallback_accum_s = wrap_mod(v.dig_fallback_accum_s, 0.05f);
                    const Vec3 veh_fwd_w = basis.forward();
                    const float v_fwd_now = dot(v.vel, veh_fwd_w);
                    const float cap_m3 = (bp.collision.cutting_edge.enabled && bp.collision.cutting_edge.bucket_capacity_m3 > 0.05f)
                        ? bp.collision.cutting_edge.bucket_capacity_m3
                        : 0.38f;
                    const CuttingEdgeTerrainSample cs = sample_cutting_edge_terrain(
                        bp, v.pose, v.pos, basis, terrain_fn, world_ctx
                    );
                    const float bkt_pitch = cs.valid ? cs.bkt_pitch
                        : (v.last_has_cutting_edge ? v.last_bucket_world_pitch_rad
                                                   : (v.anim.actuator_val[1] - v.anim.actuator_val[0]));
                    const float bkt_pitch_rel = cs.valid ? cs.bkt_pitch_rel : bkt_pitch;
                    const bool edge_leads_heel = !cs.valid || (cs.lip_pen >= cs.heel_pen - 0.025f);

                    float v_rigid_lip_fwd = v_fwd_now;
                    float v_lip_up = v.vel.y;
                    if (bp.collision.cutting_edge.enabled && bp.collision.cutting_edge.parent_part_idx >= 0) {
                        Vec3 lip_vp{}, lip_v_rel_v{}, lip_w_rel_v{};
                        compute_part_kinematics_in_vehicle(
                            bp.arrangement, bp.anim_rig, v.pose, v.last_actuator_vel,
                            v.last_loco.wheel_speed_l, v.last_loco.wheel_speed_r, v.undercarriage.wheel_radius_m,
                            bp.collision.cutting_edge.parent_part_idx, bp.collision.cutting_edge.lip_center_local,
                            lip_vp, lip_v_rel_v, lip_w_rel_v
                        );
                        const Vec3 com_w = basis.mul(eff_com_local);
                        const Vec3 lip_r_w = basis.mul(lip_vp);
                        const Vec3 lip_rigid_vel_w = v.vel + cross(v.ang_vel, lip_r_w - com_w);
                        const Vec3 lip_vel_w = lip_rigid_vel_w + basis.mul(lip_v_rel_v);
                        const Vec3 bkt_fwd = cs.valid ? cs.bucket_fwd_w : veh_fwd_w;
                        const Vec3 bkt_fwd_h = normalize_or(
                            {bkt_fwd.x, 0.0f, bkt_fwd.z},
                            normalize_or({veh_fwd_w.x, 0.0f, veh_fwd_w.z}, {0.0f, 0.0f, 1.0f})
                        );
                        v_rigid_lip_fwd = dot(lip_rigid_vel_w, bkt_fwd_h);
                        v_lip_up = lip_vel_w.y;
                    }

                    bool mat_diggable = true;
                    if (terrain_mat_query_fn && cs.valid) {
                        uint32_t q_mat = v.bucket_mat_id;
                        float q_pa = -1.0f;
                        if (terrain_mat_query_fn(cs.lip_w.x, cs.lip_w.z, &q_mat, &q_pa, terrain_mat_query_ctx)) {
                            mat_diggable = (soil_cut_rate_scale(q_mat, nullptr, 0u, q_pa) > 0.0f);
                        }
                    }

                    const bool edge_engaged = (v.last_tool_contact_pen_m > 0.008f);
                    const bool digging_angle = (bkt_pitch_rel >= -0.06f && bkt_pitch_rel <= 0.55f)
                        && (bkt_pitch >= -0.35f && bkt_pitch <= 0.70f);
                    const bool active_scoop = edge_engaged && mat_diggable && digging_angle && edge_leads_heel
                        && (v_fwd_now > 0.10f) && (v_rigid_lip_fwd > 0.08f) && (v_lip_up < 0.22f);
                    const bool active_backdrag = edge_engaged && mat_diggable && !active_scoop
                        && (bkt_pitch_rel >= 0.12f && bkt_pitch_rel <= 1.05f)
                        && (v_fwd_now < -0.10f) && (v_rigid_lip_fwd < -0.08f) && (v_lip_up < 0.22f);

                    const float room_m3 = maxf(0.0f, cap_m3 - v.bucket_load_m3);
                    if (active_scoop && terrain_dig_fn && room_m3 > 0.002f) {
                        if (v.last_has_cutting_edge) {
                            float total_carved = 0.0f;
                            uint32_t carved_mat = v.bucket_mat_id;
                            for (uint32_t k = 0u; k < kToolEdgeSampleCount; ++k) {
                                if (v.last_edge_pen_m[k] <= 0.006f) continue;
                                const Vec3& ep = v.last_edge_world[k];
                                const float carved_k = terrain_dig_fn(
                                    static_cast<double>(ep.x),
                                    static_cast<double>(ep.z),
                                    ep.y, 0.28f, &carved_mat, terrain_edit_ctx);
                                if (carved_k > 1e-5f) {
                                    v.bucket_mat_id = carved_mat;
                                    total_carved += carved_k;
                                }
                            }
                            if (total_carved > 1e-4f) {
                                const float new_load = v.bucket_load_m3 + total_carved;
                                if (new_load > cap_m3 && terrain_deposit_fn) {
                                    const float spill = minf(new_load - cap_m3, 0.015f);
                                    v.bucket_load_m3 = cap_m3;
                                    const Vec3 vf = basis.forward();
                                    const Vec3& ep = v.last_edge_world[2];
                                    terrain_deposit_fn(
                                        static_cast<double>(ep.x) + vf.x * 0.45,
                                        static_cast<double>(ep.z) + vf.z * 0.45,
                                        0.72f, v.bucket_mat_id, spill, terrain_edit_ctx);
                                } else {
                                    v.bucket_load_m3 = minf(cap_m3, new_load);
                                }
                            }
                        } else {
                            uint32_t carved_mat = v.bucket_mat_id;
                            const float carved_m3 = terrain_dig_fn(
                                static_cast<double>(v.last_tool_contact_world.x),
                                static_cast<double>(v.last_tool_contact_world.z),
                                v.last_tool_contact_world.y, 0.35f, &carved_mat, terrain_edit_ctx);
                            if (carved_m3 > 1e-4f) {
                                v.bucket_mat_id = carved_mat;
                                v.bucket_load_m3 = minf(cap_m3, v.bucket_load_m3 + carved_m3);
                            }
                        }
                    } else if (active_backdrag && v.last_has_cutting_edge && terrain_dig_fn) {
                        uint32_t carved_mat = v.bucket_mat_id;
                        float total_shaved = 0.0f;
                        for (uint32_t k = 0u; k < kToolEdgeSampleCount; ++k) {
                            if (v.last_edge_pen_m[k] <= 0.008f) continue;
                            const Vec3& ep = v.last_edge_world[k];
                            const float shaved = terrain_dig_fn(
                                static_cast<double>(ep.x),
                                static_cast<double>(ep.z),
                                ep.y + 0.012f, 0.26f, &carved_mat, terrain_edit_ctx);
                            if (shaved > 1e-4f) {
                                v.bucket_mat_id = carved_mat;
                                total_shaved += shaved;
                            }
                        }
                        if (total_shaved > 1e-4f && terrain_deposit_fn) {
                            const Vec3 vf = basis.forward();
                            const Vec3& ep = v.last_edge_world[2];
                            terrain_deposit_fn(
                                static_cast<double>(ep.x) + vf.x * 0.35,
                                static_cast<double>(ep.z) + vf.z * 0.35,
                                0.68f, carved_mat, total_shaved * 0.85f, terrain_edit_ctx);
                        }
                    }

                    if (!active_scoop && v.bucket_load_m3 > 0.003f && bkt_pitch > 0.44f && terrain_deposit_fn) {
                        const float dump_rate = clampf((bkt_pitch - 0.44f) / 0.65f, 0.18f, 1.0f);
                        const float pour = minf(v.bucket_load_m3, 0.016f * dump_rate);
                        if (v.last_has_cutting_edge) {
                            const float each = pour * 0.5f;
                            const Vec3& epL = v.last_edge_world[1];
                            const Vec3& epR = v.last_edge_world[3];
                            terrain_deposit_fn(static_cast<double>(epL.x), static_cast<double>(epL.z),
                                               0.68f, v.bucket_mat_id, each, terrain_edit_ctx);
                            terrain_deposit_fn(static_cast<double>(epR.x), static_cast<double>(epR.z),
                                               0.68f, v.bucket_mat_id, each, terrain_edit_ctx);
                        } else {
                            const Vec3 lip_v = (bp.arrangement.part_count > 7u)
                                ? v.pose.point_in_vehicle_space(7u, {0.0f, -0.39f, 0.93f})
                                : Vec3{0.0f, 0.26f, 1.85f};
                            const Vec3 lip_w = basis.mul(lip_v);
                            terrain_deposit_fn(v.pos.x + lip_w.x, v.pos.z + lip_w.z, 0.72f,
                                               v.bucket_mat_id, pour, terrain_edit_ctx);
                        }
                        v.bucket_load_m3 = maxf(0.0f, v.bucket_load_m3 - pour);
                    }
                }
            } else if (!grain_system_live && is_trencher && local_auth) {
                const float prev_max_cut = active_dig_max_cut_m;
                const bool active_material_rows = terrain_trench_dig_fn != nullptr;
                active_dig_max_cut_m = 0.036f;
                const TrencherStepResult tres = step_tx240_trenching(
                    bp, v.pose, v.pos, v.rot, v.vel, v.op.hydraulics_interlocked != 0u, dt,
                    terrain_fn, world_ctx, active_material_rows ? terrain_trench_dig_fn : terrain_dig_fn, terrain_edit_ctx,
                    nullptr, nullptr, terrain_deposit_fn, terrain_edit_ctx,
                    active_material_rows ? terrain_mat_query_fn : nullptr, terrain_mat_query_ctx,
                    v.trencher, &active_dig_max_cut_m, active_material_rows
                );
                active_dig_max_cut_m = prev_max_cut;
                v.last_tool_dig_load = maxf(v.last_tool_dig_load, v.trencher.cut_load_norm);
                if (tres.boom_ground_thud) v.sfx_oneshot_mask |= kSfxEvtBoomGroundThud;
            }

            const auto& loco = v.last_loco;
            v.last_gravel_scrub = loco.gravel_scrub;
            v.last_lateral_skid = loco.lateral_skid;
            v.current_speed_mps = length(v.vel);
            const Vec3 fwd = basis.forward();
            v.yaw = atan2f_fast(fwd.x, fwd.z);

            if (is_trencher) {
                const float bog = (v.trencher.chain_mode == static_cast<uint8_t>(TrencherChainMode::Cut))
                    ? clampf(v.trencher.chain_bog_factor, 0.40f, 1.0f)
                    : 1.0f;
                v.trencher.chain_speed_mps = v.anim.actuator_val[1] * tx240_cfg::kChainCutSpeedMps * bog;
                v.trencher.conveyor_speed_mps = v.anim.actuator_val[3] * tx240_cfg::kConveyorSpeedMps;
                const float chn_len = (bp.anim_rig.spline_loop_count > 2u && bp.anim_rig.spline_loops[2].path.total_length > 0.1f)
                    ? bp.anim_rig.spline_loops[2].path.total_length : 10.9f;
                const float cnv_len = (bp.anim_rig.spline_loop_count > 3u && bp.anim_rig.spline_loops[3].path.total_length > 0.1f)
                    ? bp.anim_rig.spline_loops[3].path.total_length : 8.9f;
                v.trencher.chain_dist_m = wrap_mod(v.trencher.chain_dist_m + v.trencher.chain_speed_mps * dt, chn_len);
                v.trencher.conveyor_dist_m = wrap_mod(v.trencher.conveyor_dist_m + v.trencher.conveyor_speed_mps * dt, cnv_len);
                v.trencher.step_crumber(v.anim.actuator_val[0], v.op.hydraulics_interlocked != 0u, dt);
            }

            AnimInputSignals asig{};
            asig.wheel_speed_l = loco.wheel_speed_l;
            asig.wheel_speed_r = loco.wheel_speed_r;
            asig.steer_rad = loco.steer_rad;
            if (bp.meta.has_cap(kCapAckermann)) {
                if (!local_auth || v.jolt_dynamic_active == 0u) {
                    compute_ackermann_angles(loco.steer_rad, v.undercarriage.wheelbase_m,
                                             v.undercarriage.track_width_m,
                                             v.last_wheel_steer_l_rad, v.last_wheel_steer_r_rad);
                }
                asig.steer_rad_l = v.last_wheel_steer_l_rad;
                asig.steer_rad_r = v.last_wheel_steer_r_rad;
                asig.has_ackermann = 1u;
            }
            asig.live_wheel_radius_m = v.undercarriage.wheel_radius_m;
            asig.chain_speed_mps = is_trencher ? v.trencher.chain_speed_mps : 0.0f;
            asig.conveyor_speed_mps = is_trencher ? v.trencher.conveyor_speed_mps : 0.0f;
            for (int w = 0; w < 4; ++w) asig.susp_comp[w] = v.display_wheel_comp(static_cast<uint32_t>(w));
            for (uint32_t a = 0; a < kMaxActuators; ++a) {
                asig.actuator_cmd[a] = local_auth ? eff_ctrl.actuator_cmd[a] : 0.0f;
            }
            // Compute Auto-Level tilt rate BEFORE step_and_apply so hydraulic_load_out & tilt SFX respond naturally!
            if (bp.meta.has_cap(kCapAutoLevel) && bp.collision.cutting_edge.enabled
                && local_auth && v.op.auto_level != 0u
                && bp.anim_rig.actuator_count >= 2u
                && absf(asig.actuator_cmd[1]) < 0.05f
                && absf(asig.actuator_cmd[0]) > 0.02f) {
                const auto& a_boom = bp.anim_rig.actuators[0];
                const auto& a_tilt = bp.anim_rig.actuators[1];
                const bool boom_can_move = (asig.actuator_cmd[0] > 0.0f)
                    ? (v.anim.actuator_val[0] < a_boom.max_val - 0.002f)
                    : (v.anim.actuator_val[0] > a_boom.min_val + 0.002f);
                if (boom_can_move) {
                    const float boom_rate = asig.actuator_cmd[0] * a_boom.max_rate_per_s;
                    const float auto_cmd = clampf(boom_rate / maxf(0.05f, a_tilt.max_rate_per_s), -1.0f, 1.0f);
                    float c_min = a_tilt.min_val, c_max = a_tilt.max_val;
                    compute_coupled_bucket_tilt_limits(bp, v.anim.actuator_val[0], c_min, c_max);
                    const bool tilt_can_move = (auto_cmd > 0.0f)
                        ? (v.anim.actuator_val[1] < c_max - 0.002f)
                        : (v.anim.actuator_val[1] > c_min + 0.002f);
                    if (tilt_can_move) {
                        asig.actuator_cmd[1] = auto_cmd;
                    }
                }
            }
            for (uint32_t a = 0; a < kMaxActuators; ++a) v.last_eff_actuator_cmd[a] = asig.actuator_cmd[a];
            asig.speed_norm = clampf(v.current_speed_mps / maxf(v.undercarriage.max_speed_mps, 1.0f), 0.0f, 1.0f);
            asig.sling_pull_local = v.chain.sling_pull_local;

            const float prev_boost = v.last_boost_norm;
            const auto& pta = bp.powertrain_audio;
            const float eff_idle_rpm = (pta.idle_rpm > 100.0f) ? pta.idle_rpm : bp.idle_rpm;
            const float eff_redline_rpm = (pta.redline_rpm > eff_idle_rpm + 100.0f) ? pta.redline_rpm : bp.redline_rpm;
            const float rpm_span = maxf(100.0f, eff_redline_rpm - eff_idle_rpm);
            const float trench_load = is_trencher ? v.trencher.cut_load_norm : 0.0f;
            const float tree_load = clampf(v.tree_contact_load, 0.0f, 1.0f);
            const float tool_load = maxf(trench_load, tree_load);
            float aux_hyd_load = 0.0f;
            if (bp.meta.has_cap(kCapCabLift) && bp.cab_lift.enabled && absf(v.trencher.cab_elev_vel_mps) > 0.02f) {
                aux_hyd_load = maxf(aux_hyd_load, maxf(bp.cab_lift.hyd_load_weight, 0.42f));
            }
            if (is_trencher && absf(v.trencher.crumber_vel_rad_s) > 0.05f) {
                aux_hyd_load = maxf(aux_hyd_load, 0.25f);
            }
            const float eff_hyd_load = maxf(v.anim.hydraulic_load_out, aux_hyd_load);
            const float combined_load = clampf(maxf(maxf(loco.effective_load, eff_hyd_load), tool_load), 0.0f, 1.0f);
            const float steer_thr = absf(eff_ctrl.steer) * clampf(pta.steer_throttle_weight, 0.0f, 1.0f);
            const float hyd_thr = eff_hyd_load * clampf(pta.hyd_throttle_weight, 0.0f, 1.0f);
            const float tool_thr = tool_load * clampf(pta.tool_throttle_weight, 0.0f, 1.0f);
            const float eff_audio_thr = clampf(maxf(maxf(eff_ctrl.throttle, steer_thr), maxf(hyd_thr, tool_thr)), 0.0f, 1.0f);

            const bool want_engine_running = v.compute_engine_running(local_auth);
            if (local_auth) {
                if (want_engine_running) v.net_flags |= kVfStateFlagRunning;
                else v.net_flags &= static_cast<uint8_t>(~kVfStateFlagRunning);
            }
            sync_vehicle_engine_running_edge(v, want_engine_running);

            if (v.audio_voice_handle != 0u) {
                DtEngineVoiceInput ein{};
                ein.dt = dt;
                ein.throttle = want_engine_running ? eff_audio_thr : 0.0f;
                ein.brake = local_auth ? eff_ctrl.brake : 0.0f;
                ein.external_load = want_engine_running ? combined_load : 0.0f;
                const float contact_spd = (v.was_grounded != 0u)
                    ? maxf(v.current_speed_mps, 0.5f * (absf(loco.wheel_speed_l) + absf(loco.wheel_speed_r)))
                    : v.current_speed_mps;
                // Steel/rubber tracked machines report binary grounded-movement contact (preventing double attenuation
                // inside engine-sounds track-clatter curves); wheeled vehicles pass continuous gravel_scrub.
                if (v.undercarriage.locomotion_kind == DT_VF_LOCO_TRACKED) {
                    ein.surface_gravel = (v.was_grounded != 0u && contact_spd > 0.04f) ? 1.0f : 0.0f;
                } else {
                    ein.surface_gravel = loco.gravel_scrub;
                }
                ein.world_pos[0] = static_cast<float>(v.pos.x);
                ein.world_pos[1] = static_cast<float>(v.pos.y);
                ein.world_pos[2] = static_cast<float>(v.pos.z);
                ein.override_rpm = (!local_auth && want_engine_running && v.current_rpm > 1.0f) ? v.current_rpm : 0.0f;
                ein.override_speed_mps = contact_spd;
                if (local_auth) {
                    const bool is_neutral =
                        (bp.meta.has_cap(kCapBicsInterlock) && v.op.hydraulics_interlocked != 0u)
                        || (eff_ctrl.handbrake > 0.5f)
                        || (eff_ctrl.throttle < 0.05f && v.current_speed_mps < 0.15f
                            && absf(eff_ctrl.steer) < 0.05f && eff_ctrl.reverse_gear == 0u);
                    if (is_neutral) {
                        ein.gear_mode = 0u;
                    } else if (eff_ctrl.reverse_gear != 0u) {
                        ein.gear_mode = 3u;
                    } else if (bp.meta.has_cap(kCapSpeedRanges) && bp.speed_ranges.count > 0u) {
                        ein.gear_mode = (v.op.speed_range_idx == 0u) ? 1u : 2u;
                    } else {
                        ein.gear_mode = (eff_ctrl.low_range != 0u) ? 1u : 2u;
                    }
                } else {
                    ein.gear_mode = static_cast<uint32_t>(v.net_gear <= 3u ? v.net_gear : 2u);
                }
                const bool local_player_seated = (v.auth.find_player_seat(local_player_slot) >= 0);
                ein.cab_camera = (local_player_seated && v.cab_camera) ? 1u : 0u;
                ein.running_hint = want_engine_running ? 1u : 0u;
                ein.active = 1u;
                ein.contact_kind = infer_engine_contact_kind(v.undercarriage, bp.default_contact_kind);
                audio.update(v.audio_voice_handle, ein);

                DtEngineVoiceTelemetry etel{};
                if (audio.read_telemetry(v.audio_voice_handle, etel)) {
                    if (local_auth || !want_engine_running || v.current_rpm <= 1.0f) v.current_rpm = etel.rpm;
                    asig.engine_rpm_norm = clampf((v.current_rpm - eff_idle_rpm) / rpm_span, 0.0f, 1.0f);
                    float max_boost = (pta.max_boost_psi > 1.0f) ? pta.max_boost_psi : 15.5f;
                    if (is_buggy && max_boost > 15.5f) max_boost = 15.5f;
                    asig.boost_norm = clampf(etel.boost_psi / max_boost, 0.0f, 1.0f);
                }
            } else {
                if (local_auth) {
                    float target_rpm = 0.0f;
                    if (want_engine_running) {
                        if (bp.meta.has_cap(kCapSmartCreep) && pta.engage_rpm > eff_idle_rpm + 50.0f) {
                            const float w_s = eff_audio_thr * eff_audio_thr * (3.0f - 2.0f * eff_audio_thr);
                            const float work_base = lerpf(eff_idle_rpm, pta.engage_rpm, w_s);
                            const float load_surge = pta.load_rpm_surge * combined_load
                                * clampf(eff_audio_thr * 1.5f + combined_load * 0.5f, 0.0f, 1.0f);
                            target_rpm = clampf(work_base + load_surge, eff_idle_rpm, eff_redline_rpm);
                        } else {
                            target_rpm = lerpf(eff_idle_rpm, eff_redline_rpm * 0.92f,
                                               clampf(maxf(eff_audio_thr * 0.75f + asig.speed_norm * 0.35f,
                                                           eff_hyd_load * 0.55f), 0.0f, 1.0f));
                        }
                    }
                    v.current_rpm = exp_smooth(v.current_rpm, target_rpm, want_engine_running ? 6.0f : 3.6f, dt);
                    if (!want_engine_running && v.current_rpm < 1.0f) v.current_rpm = 0.0f;
                } else if (!want_engine_running) {
                    v.current_rpm = exp_smooth(v.current_rpm, 0.0f, 3.6f, dt);
                    if (v.current_rpm < 1.0f) v.current_rpm = 0.0f;
                }
                asig.engine_rpm_norm = clampf((v.current_rpm - eff_idle_rpm) / rpm_span, 0.0f, 1.0f);
                asig.boost_norm = want_engine_running
                    ? clampf(maxf(eff_audio_thr, tool_load) * asig.engine_rpm_norm, 0.0f, 1.0f)
                    : 0.0f;
            }
            v.last_boost_norm = asig.boost_norm;
            if (pta.has_bov && local_auth && v.audio_voice_handle == 0u
                && prev_boost > 0.35f && v.controls.throttle < 0.08f && asig.boost_norm < prev_boost - 0.04f) {
                v.sfx_oneshot_mask |= kSfxEvtTurboBov;
            }

            float act_before[kMaxActuators]{};
            for (uint32_t a = 0u; a < kMaxActuators; ++a) act_before[a] = v.anim.actuator_val[a];
            v.anim.step_and_apply(bp.anim_rig, bp.arrangement, asig, dt, v.pose);

            v.hyd_relief_active = 0u;
            if (bp.collision.cutting_edge.enabled && bp.anim_rig.actuator_count >= 2u) {
                // Enforce coupled world-pitch & low-lift front-tyre clearance limits on bucket_tilt
                float c_min = bp.anim_rig.actuators[1].min_val;
                float c_max = bp.anim_rig.actuators[1].max_val;
                compute_coupled_bucket_tilt_limits(bp, v.anim.actuator_val[0], c_min, c_max);
                const float clamped_tilt = clampf(v.anim.actuator_val[1], c_min, c_max);
                if (absf(clamped_tilt - v.anim.actuator_val[1]) > 1e-6f) {
                    v.anim.actuator_val[1] = clamped_tilt;
                    for (uint32_t ci = 0u; ci < bp.anim_rig.channel_count && ci < kMaxAnimChannels; ++ci) {
                        const auto& ch = bp.anim_rig.channels[ci];
                        if (ch.kind == AnimKind::HingeActuator && ch.signal == AnimSignal::Actuator1
                            && ch.part_idx < bp.arrangement.part_count) {
                            const float ang = clampf(ch.offset + clamped_tilt * ch.scale, ch.min_clamp, ch.max_clamp);
                            v.pose.local_delta[ch.part_idx].rot = quat_from_axis_angle(ch.axis, ang);
                        }
                    }
                    v.pose.evaluate(bp.arrangement);
                }

                if (is_skidsteer && local_auth) {
                    const float lift_after = v.anim.actuator_val[0];
                    const bool boom_at_hi = (lift_after >= bp.anim_rig.actuators[0].max_val - 0.004f) && (eff_ctrl.actuator_cmd[0] > 0.1f);
                    const bool boom_at_lo = (lift_after <= bp.anim_rig.actuators[0].min_val + 0.004f) && (eff_ctrl.actuator_cmd[0] < -0.1f);
                    const bool tilt_at_hi = (v.anim.actuator_val[1] >= c_max - 0.004f) && (eff_ctrl.actuator_cmd[1] > 0.1f);
                    const bool tilt_at_lo = (v.anim.actuator_val[1] <= c_min + 0.004f) && (eff_ctrl.actuator_cmd[1] < -0.1f);
                    if (boom_at_hi || boom_at_lo || tilt_at_hi || tilt_at_lo) {
                        v.hyd_relief_active = 1u;
                        const bool just_hit_boom = (absf(act_before[0] - lift_after) > 1e-4f) && (boom_at_hi || boom_at_lo);
                        const bool just_hit_tilt = (absf(act_before[1] - v.anim.actuator_val[1]) > 1e-4f) && (tilt_at_hi || tilt_at_lo);
                        if (just_hit_boom || just_hit_tilt) v.sfx_oneshot_mask |= kSfxEvtBucketClonk;
                    }
                }
            } else if (is_trencher && local_auth && bp.anim_rig.actuator_count >= 5u) {
                const float bp_after = v.anim.actuator_val[0];
                const float cs_after = v.anim.actuator_val[4];
                const bool boom_hi = (bp_after >= bp.anim_rig.actuators[0].max_val - 0.004f) && (eff_ctrl.actuator_cmd[0] > 0.1f);
                const bool boom_lo = (bp_after <= bp.anim_rig.actuators[0].min_val + 0.004f) && (eff_ctrl.actuator_cmd[0] < -0.1f);
                const bool shft_hi = (cs_after >= bp.anim_rig.actuators[4].max_val - 0.004f) && (eff_ctrl.actuator_cmd[4] > 0.1f);
                const bool shft_lo = (cs_after <= bp.anim_rig.actuators[4].min_val + 0.004f) && (eff_ctrl.actuator_cmd[4] < -0.1f);
                const bool boom_refuse_relief = (v.trencher.boom_refused != 0u)
                    && (v.controls.actuator_cmd[0] < -0.05f || v.trencher.smooth_boom_cmd < -0.05f);
                if (boom_hi || boom_lo || shft_hi || shft_lo || boom_refuse_relief) {
                    v.hyd_relief_active = 1u;
                }
            }

            if (local_auth) {
                for (uint32_t a = 0u; a < kMaxActuators; ++a) {
                    v.last_actuator_vel[a] = (v.anim.actuator_val[a] - act_before[a]) / dt;
                }
            }

            if (is_skidsteer) {
                v.op.prev_lift_rad = v.anim.actuator_val[0];
                const float tick_heave = lockstep_world_tick ? v.op.seat_heave_m : v.display_seat_heave_m();
                apply_skidsteer_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.anim.actuator_val[1],
                                                  v.op, v.pose, &tick_heave);
                apply_undercarriage_visuals(v, bp);
            } else if (is_buggy) {
                float disp_comp[4] = {
                    v.display_wheel_comp(0u), v.display_wheel_comp(1u),
                    v.display_wheel_comp(2u), v.display_wheel_comp(3u),
                };
                apply_buggy_suspension_pose(
                    bp.arrangement, disp_comp, v.pose,
                    loco.steer_rad, asig.speed_norm,
                    local_auth ? eff_ctrl.signed_drive : eff_ctrl.throttle,
                    local_auth ? eff_ctrl.reverse_gear : (v.net_gear == 3u ? 1u : 0u),
                    local_auth ? eff_ctrl.low_range : (v.net_gear == 1u ? 1u : 0u),
                    vehicle_wheel_visual_scale(v, bp));
                apply_undercarriage_visuals(v, bp);
            } else if (is_trencher) {
                const float boom_sfx_c = local_auth
                    ? v.last_eff_actuator_cmd[0]
                    : clampf(v.remote_hyd_rate[0] * 2.4f, -1.0f, 1.0f);
                const float shft_sfx_c = local_auth ? v.last_eff_actuator_cmd[4] : v.remote_conv_shift_cmd;
                v.trencher.step_audio_envelopes(boom_sfx_c, shft_sfx_c,
                                                v.op.hydraulics_interlocked != 0u,
                                                v.hyd_relief_active != 0u, dt);
                const float tick_heave = lockstep_world_tick ? v.op.seat_heave_m : v.display_seat_heave_m();
                const float tick_cab_elev = lockstep_world_tick ? v.trencher.cab_elev_m : v.display_cab_elev_m();
                apply_tx240_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.op, v.pose,
                                              &tick_heave, tick_cab_elev, &v.trencher.crumber_angle_rad);
                apply_undercarriage_visuals(v, bp);
            }

            // Decoupled Jolt compound shape dirty check: 0.08 s / 0.04 rad for cutting-edge loaders/buckets
            // (keeps solid underside & concrete contact crisp during active boom/tilt slewing), 0.20 s / 0.08 rad
            // otherwise (wheel-compression triggers removed completely!).
            {
                v.jolt_rebuild_accum_s += dt;
                const float rebuild_cadence_s = bp.collision.cutting_edge.enabled ? 0.08f : 0.20f;
                const float rebuild_thresh = bp.collision.cutting_edge.enabled ? 0.04f : 0.08f;
                if (v.jolt_rebuild_accum_s >= rebuild_cadence_s) {
                    bool moved = false;
                    const uint32_t jolt_act_lim = is_trencher ? 5u : 3u;
                    for (uint32_t a = 0u; a < bp.anim_rig.actuator_count && a < jolt_act_lim; ++a) {
                        if (is_trencher && (a == 1u || a == 3u)) continue; // Spin speeds don't move Jolt OBBs
                        if (absf(v.anim.actuator_val[a] - v.last_jolt_actuators[a]) > rebuild_thresh) {
                            moved = true;
                            break;
                        }
                    }
                    if (!moved && bp.meta.has_cap(kCapCabLift) && bp.cab_lift.enabled
                        && absf(v.trencher.cab_elev_m - v.trencher.last_jolt_cab_elev_m) > 0.08f) {
                        moved = true;
                    }
                    if (moved) {
                        v.jolt_shapes_dirty = 1u;
                        v.jolt_rebuild_accum_s = 0.0f;
                        for (uint32_t a = 0u; a < kMaxActuators; ++a) v.last_jolt_actuators[a] = v.anim.actuator_val[a];
                        if (bp.meta.has_cap(kCapCabLift) && bp.cab_lift.enabled) {
                            v.trencher.last_jolt_cab_elev_m = v.trencher.cab_elev_m;
                        }
                    }
                }
                // Guarded Jolt cutting-mode toggle:
                //  - TX240 rock trencher: enter ONLY in forward Cut mode with boom buried; hold until boom clears trench.
                //  - Cutting-edge buckets (e.g. S70): enter ONLY at a valid digging/backdrag angle with active drive,
                //    cutting lip near/entering diggable soil ahead of heel, and no elevated static Jolt slab above terrain.
                //    All 6 GrainSystem DtGrainTool bucket shell panels remain 100% active throughout so carved grains stay inside!
                if (is_trencher && v.jolt_dynamic_active != 0u) {
                    const bool cut_cmd = (v.trencher.chain_mode == static_cast<uint8_t>(TrencherChainMode::Cut))
                        && (v.op.hydraulics_interlocked == 0u);
                    const bool boom_clear = (v.trencher.live_trench_depth_m <= 0.02f) || (v.anim.actuator_val[0] > -0.10f);
                    uint8_t next_cut_mode = v.jolt_boom_cutting_mode;
                    if (v.jolt_boom_cutting_mode == 0u) {
                        if (cut_cmd && v.trencher.chain_speed_mps > 0.15f && v.anim.actuator_val[0] < -0.18f) {
                            next_cut_mode = 1u;
                        }
                    } else {
                        const bool still_cutting = cut_cmd && (v.trencher.chain_speed_mps > 0.15f)
                            && (v.anim.actuator_val[0] < -0.10f);
                        if (!still_cutting && boom_clear) {
                            next_cut_mode = 0u;
                        }
                    }
                    if (next_cut_mode != v.jolt_boom_cutting_mode) {
                        v.jolt_boom_cutting_mode = next_cut_mode;
                        v.jolt_shapes_dirty = 1u;
                    }
                } else if (bp.collision.cutting_edge.enabled && v.jolt_dynamic_active != 0u) {
                    const auto& ce = bp.collision.cutting_edge;
                    const bool ce_active = ce.parent_part_idx >= 0
                        && static_cast<uint32_t>(ce.parent_part_idx) < bp.arrangement.part_count
                        && v.pose.visible[ce.parent_part_idx] != 0u
                        && (ce.required_module_bit == 0u || ((v.pose.module_mask & ce.required_module_bit) != 0u));
                    uint8_t next_cut_mode = v.jolt_boom_cutting_mode;
                    if (!ce_active) {
                        next_cut_mode = 0u;
                    } else if (terrain_fn) {
                        const CuttingEdgeTerrainSample cs = sample_cutting_edge_terrain(
                            bp, v.pose, v.pos, basis, terrain_fn, world_ctx
                        );
                        if (cs.valid) {
                            const float v_veh_fwd = dot(v.vel, basis.forward());
                            const bool fwd_dig = (cs.bkt_pitch_rel >= -0.06f && cs.bkt_pitch_rel <= 0.55f)
                                && (cs.bkt_pitch >= -0.35f && cs.bkt_pitch <= 0.70f)
                                && (v_veh_fwd > 0.05f || eff_ctrl.signed_drive > 0.05f);
                            const bool rev_drag = (cs.bkt_pitch_rel >= 0.12f && cs.bkt_pitch_rel <= 1.05f)
                                && (v_veh_fwd < -0.05f || eff_ctrl.signed_drive < -0.05f);
                            const float lip_above = static_cast<float>(cs.lip_w.y) - cs.gy_lip;
                            const bool near_terrain = (lip_above < 0.14f);
                            const bool edge_leads = (cs.lip_pen >= cs.heel_pen - 0.04f);

                            bool mat_diggable = true;
                            if (terrain_mat_query_fn) {
                                uint32_t mat_id = v.bucket_mat_id;
                                float cut_pa = -1.0f;
                                if (terrain_mat_query_fn(cs.lip_w.x, cs.lip_w.z, &mat_id, &cut_pa, terrain_mat_query_ctx)) {
                                    mat_diggable = (soil_cut_rate_scale(mat_id, nullptr, 0u, cut_pa) > 0.0f);
                                }
                            }

                            bool elevated_static_surface = false;
                            if (surface_probe_fn && near_terrain && (mat_diggable || v.jolt_boom_cutting_mode != 0u)) {
                                const double top_y = ((cs.lip_w.y > static_cast<double>(cs.gy_lip))
                                    ? cs.lip_w.y : static_cast<double>(cs.gy_lip)) + 0.30;
                                const float max_d = clampf(
                                    static_cast<float>(top_y - static_cast<double>(cs.gy_lip)) + 0.15f,
                                    0.25f, 1.25f
                                );
                                SurfaceContactHit shit{};
                                if (surface_probe_fn({cs.lip_w.x, top_y, cs.lip_w.z}, {0.0f, -1.0f, 0.0f}, max_d,
                                                     v.jolt_solid_body_id, v.jolt_walk_body_id,
                                                     shit, surface_probe_ctx)
                                    && shit.hit && isfinite_f(shit.hit_pos.y)
                                    && shit.hit_pos.y > cs.gy_lip + 0.03f) {
                                    elevated_static_surface = true;
                                }
                            }

                            const bool want_cut = (fwd_dig || rev_drag)
                                && near_terrain && edge_leads && mat_diggable && !elevated_static_surface;
                            const bool clear_of_ground = (static_cast<float>(cs.lip_w.y) > cs.gy_lip + 0.03f)
                                && (static_cast<float>(cs.heel_w.y) > cs.gy_heel + 0.03f);
                            const bool not_deeply_buried = (cs.lip_pen < 0.05f) && (cs.heel_pen < 0.05f);

                            if (v.jolt_boom_cutting_mode == 0u) {
                                if (want_cut) next_cut_mode = 1u;
                            } else if (!want_cut) {
                                if (clear_of_ground || ((!mat_diggable || elevated_static_surface) && not_deeply_buried)) {
                                    next_cut_mode = 0u;
                                }
                            }
                        } else {
                            next_cut_mode = 0u;
                        }
                    }
                    if (next_cut_mode != v.jolt_boom_cutting_mode) {
                        v.jolt_boom_cutting_mode = next_cut_mode;
                        v.jolt_shapes_dirty = 1u;
                    }
                }
            }

            if (local_auth) {
                v.latch_sfx_edges();
            }
            if (local_auth && net_send_fn) {
                v.mp_send_accum_s += dt;
                if (v.mp_send_accum_s >= kMpSendIntervalS) {
                    v.mp_send_accum_s = wrap_mod(v.mp_send_accum_s, kMpSendIntervalS);
                    emit_state_packet(v, loco.steer_rad, loco.wheel_speed_l, loco.wheel_speed_r);
                    v.mp_pending_sfx_mask = 0u;
                }
            }
        }
    }

    /* Stock-lockstepped fixed simulation tick (called ONCE per Dirt Town World::step at fixed_dt = 1/60 s).
     * Snapshots prev_* once at tick start and runs 2x 120 Hz substeps so (prev -> curr) spans the exact
     * World::step interval interpolated by Dirt Town's live render_interp_alpha! */
    void step_fixed_tick(float fixed_dt, TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx) {
        step_world_internal(fixed_dt, terrain_fn, water_fn, world_ctx, true);
    }

    /* Render-frame pure interpolation (called ONCE per render frame from hook_update_camera / hook_scene_post
     * with live *g_render_interp_alpha). Zero physics stepping; matches Dirt Town's World::interpolate_for_render 1:1. */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    void update_render_poses(float engine_alpha, float frame_dt) {
        const float a = clampf(engine_alpha, 0.0f, 1.0f);
        const float rdt = clampf(frame_dt, 0.0f, 0.05f);
        last_interp_alpha = a;
        for (uint32_t i = 0u; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL) continue;
            if (!v.has_render_pose) {
                v.snap_render_pose();
                continue;
            }
            const bool local_auth = (v.auth.active_controller() == local_player_slot);
            v.render_interp_alpha = local_auth ? a : 1.0f;
            if (local_auth) {
                // Mirror Dirt Town's 3.0 m/tick (d2 > 9.0) snap guard for teleports/recalls.
                if (a >= 1.0f || length_sq(v.pos - v.prev_pos) > 9.0f) {
                    v.render_pos = v.pos;
                    v.render_rot = v.rot;
                    v.render_yaw = v.yaw;
                    v.render_seat_heave_m = v.op.seat_heave_m;
                    v.trencher.render_cab_elev_m = v.trencher.cab_elev_m;
                    v.render_ground_y = v.last_ground_y;
                    for (int w = 0; w < 8; ++w) v.render_wheel_comp[w] = v.last_wheel_comp[w];
                } else {
                    v.render_pos = lerp_vec3d(v.prev_pos, v.pos, a);
                    v.render_rot = quat_slerp(v.prev_rot, v.rot, a);
                    const Vec3 rfwd = quat_to_mat3(v.render_rot).forward();
                    v.render_yaw = atan2f_fast(rfwd.x, rfwd.z);
                    v.render_seat_heave_m = lerpf(v.prev_seat_heave_m, v.op.seat_heave_m, a);
                    v.trencher.render_cab_elev_m = lerpf(v.trencher.prev_cab_elev_m, v.trencher.cab_elev_m, a);
                    v.render_ground_y = lerpf(v.prev_ground_y, v.last_ground_y, a);
                    for (int w = 0; w < 8; ++w) {
                        v.render_wheel_comp[w] = lerpf(v.prev_wheel_comp[w], v.last_wheel_comp[w], a);
                    }
                }
            } else {
                if (length_sq(v.pos - v.render_pos) > 12.25f) {
                    v.snap_render_pose();
                } else if (rdt > 0.0f) {
                    const float rk = 1.0f - expf_fast(-16.0f * rdt);
                    v.render_pos = lerp_vec3d(v.render_pos, v.pos, rk);
                    v.render_rot = quat_slerp(v.render_rot, v.rot, rk);
                    const Vec3 rfwd = quat_to_mat3(v.render_rot).forward();
                    v.render_yaw = atan2f_fast(rfwd.x, rfwd.z);
                    v.render_seat_heave_m = lerpf(v.render_seat_heave_m, v.op.seat_heave_m, rk);
                    v.trencher.render_cab_elev_m = lerpf(v.trencher.render_cab_elev_m, v.trencher.cab_elev_m, rk);
                    v.render_ground_y = lerpf(v.render_ground_y, v.last_ground_y, rk);
                    for (int w = 0; w < 8; ++w) {
                        v.render_wheel_comp[w] = lerpf(v.render_wheel_comp[w], v.last_wheel_comp[w], rk);
                    }
                }
            }
            // Re-apply suspension & articulation kinematics at full render refresh (>120 Hz)
            // using render-interpolated seat heave, cab elevation & wheel compression!
            const bool is_skidsteer = cstr_eq(bp.id, "dt_skidsteer_compact");
            const bool is_buggy = cstr_eq(bp.id, "dt_buggy_maverick");
            const bool is_trencher = cstr_eq(bp.id, "dt_trencher_tx240");
            if (is_buggy) {
                for (uint32_t ci = 0u; ci < bp.anim_rig.channel_count && ci < kMaxAnimChannels; ++ci) {
                    const auto& ch = bp.anim_rig.channels[ci];
                    if (ch.part_idx >= bp.arrangement.part_count) continue;
                    int w_idx = -1;
                    if (ch.signal == AnimSignal::SuspCompressionFL) w_idx = 0;
                    else if (ch.signal == AnimSignal::SuspCompressionFR) w_idx = 1;
                    else if (ch.signal == AnimSignal::SuspCompressionRL) w_idx = 2;
                    else if (ch.signal == AnimSignal::SuspCompressionRR) w_idx = 3;
                    if (w_idx < 0) continue;
                    const float val = clampf(ch.offset + v.render_wheel_comp[w_idx] * ch.scale, ch.min_clamp, ch.max_clamp);
                    if (ch.kind == AnimKind::Suspension) {
                        v.pose.local_delta[ch.part_idx].pos = ch.axis * val;
                    } else if (ch.kind == AnimKind::HingeActuator) {
                        v.pose.local_delta[ch.part_idx].rot = quat_from_axis_angle(ch.axis, val);
                    }
                }
                const float speed_norm = clampf(v.current_speed_mps / maxf(v.undercarriage.max_speed_mps, 1.0f), 0.0f, 1.0f);
                const float disp_drive = local_auth ? v.smooth_drive_signed : v.controls.throttle;
                const uint8_t rev_g = local_auth ? v.controls.reverse_gear : (v.net_gear == 3u ? 1u : 0u);
                const uint8_t low_g = local_auth ? v.controls.low_range : (v.net_gear == 1u ? 1u : 0u);
                apply_buggy_suspension_pose(
                    bp.arrangement, v.render_wheel_comp, v.pose,
                    v.last_loco.steer_rad, speed_norm, disp_drive, rev_g, low_g,
                    vehicle_wheel_visual_scale(v, bp));
            } else if (is_skidsteer) {
                apply_skidsteer_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.anim.actuator_val[1],
                                                  v.op, v.pose, &v.render_seat_heave_m);
            } else if (is_trencher) {
                apply_tx240_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.op, v.pose,
                                              &v.render_seat_heave_m, v.trencher.render_cab_elev_m,
                                              &v.trencher.crumber_angle_rad);
            }
        }
    }

    /* Standalone step wrapper (used by offline unit tests that step at a fixed frame dt without World::step). */
    void step_all(float dt, TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx) {
        step_world_internal(dt, terrain_fn, water_fn, world_ctx, false);
    }

    // ========================================================================
    // Native GPU Grain System Integration (vf_grain_tools.h bridge)
    // ========================================================================

    /* Count total DtGrainTool slots required by all active non-external VF vehicles. */
    uint32_t count_all_grain_tools() const {
        uint32_t total = 0u;
        for (uint32_t i = 0u; i < kMaxActiveVehicles; ++i) {
            const auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.is_external_plugin) continue;
            total += count_vehicle_grain_tools_core(bp, v.pose);
        }
        return total;
    }

    /* Emit watertight DtGrainTool descriptors for ALL active VF vehicles into Dirt Town's GrainSystem array.
     * Marks grain_system_live = true so legacy teleport depositCircle dumping is suppressed.
     * Returns new total tool count (start_count + emitted). */
    uint32_t emit_all_grain_tools(DtGrainTool* out_tools, uint8_t* out_flags,
                                  uint32_t start_count, uint32_t max_tools) {
        grain_system_live = true;
        uint32_t count = start_count;
        for (uint32_t i = 0u; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) {
                v.grain_tool_start = v.grain_tool_end = 0u;
                v.bucket_grain_start = v.bucket_grain_end = 0u;
                continue;
            }
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.is_external_plugin) {
                v.grain_tool_start = v.grain_tool_end = 0u;
                v.bucket_grain_start = v.bucket_grain_end = 0u;
                continue;
            }
            DriveControls eff_ctrl{};
            UndercarriageSpec eff_uc{};
            float payload_kg = 0.0f;
            Vec3 eff_com{};
            build_ground_substep_params(v, bp, v.auth.active_controller() == local_player_slot,
                                        eff_ctrl, eff_uc, payload_kg, eff_com);
            VehicleGrainState gs{};
            gs.bucket_load_kg = v.bucket_load_kg;
            gs.grain_drag_force_world = v.grain_drag_force_world;
            gs.spawn_rng = v.grain_spawn_rng;
            emit_vehicle_grain_tools_core(
                bp, v.pose, v.pos, v.rot, v.vel, v.ang_vel, eff_com,
                v.last_actuator_vel, v.last_loco.wheel_speed_l, v.last_loco.wheel_speed_r,
                v.undercarriage.wheel_radius_m, gs, out_tools, out_flags, count, max_tools
            );
            v.grain_tool_start = gs.grain_tool_start;
            v.grain_tool_end = gs.grain_tool_end;
            v.bucket_grain_start = gs.bucket_grain_start;
            v.bucket_grain_end = gs.bucket_grain_end;
        }
        return count;
    }

    /* Consume GPU grain tool reaction forces back from Dirt Town's solver for all active VF vehicles. */
    void consume_all_grain_forces(const DtGrainToolForce* forces, uint32_t force_count, float dt) {
        for (uint32_t i = 0u; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.is_external_plugin) continue;

            VehicleGrainState gs{};
            gs.grain_tool_start = v.grain_tool_start;
            gs.grain_tool_end = v.grain_tool_end;
            gs.bucket_grain_start = v.bucket_grain_start;
            gs.bucket_grain_end = v.bucket_grain_end;
            gs.bucket_load_kg = v.bucket_load_kg;
            gs.grain_drag_force_world = v.grain_drag_force_world;
            gs.spawn_rng = v.grain_spawn_rng;
            consume_vehicle_grain_forces_core(
                bp, v.pose, v.undercarriage.mass_kg, forces, force_count, dt, gs, v.bucket_load_m3
            );
            v.bucket_load_kg = gs.bucket_load_kg;
            v.grain_drag_force_world = gs.grain_drag_force_world;
        }
    }

    /* Fixed 60 Hz 7-point soil cutting -> 3D physical grain spawning for all locally controlled VF vehicles.
     * Call inside GrainSystem::setTools hook right before GrainSystem::tick consumes pending_spawns! */
    uint32_t step_all_soil_cutting_grains(
        TerrainHeightFn terrain_fn, void* terrain_ctx,
        GrainSpawnFn spawn_fn, void* spawn_ctx,
        const float* mat_cut_pa_override = nullptr, uint32_t override_count = 0u,
        GrainMatQueryFn mat_query_fn = nullptr, void* mat_query_ctx = nullptr
    ) {
        grain_system_live = true;
        if (!terrain_fn || !terrain_dig_fn || !spawn_fn) return 0u;
        GrainMatQueryFn eff_mat_q = mat_query_fn ? mat_query_fn : terrain_mat_query_fn;
        void* eff_mat_ctx = mat_query_fn ? mat_query_ctx : terrain_mat_query_ctx;
        uint32_t total_spawned = 0u;
        for (uint32_t i = 0u; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.is_external_plugin) continue;
            if (v.auth.active_controller() != local_player_slot) continue;

            if (cstr_eq(bp.id, "dt_trencher_tx240")) {
                const float prev_max_cut = active_dig_max_cut_m;
                const bool active_material_rows = terrain_trench_dig_fn != nullptr;
                active_dig_max_cut_m = 0.036f;
                const TrencherStepResult tres = step_tx240_trenching(
                    bp, v.pose, v.pos, v.rot, v.vel, v.op.hydraulics_interlocked != 0u, 1.0f / 60.0f,
                    terrain_fn, terrain_ctx, active_material_rows ? terrain_trench_dig_fn : terrain_dig_fn, terrain_edit_ctx,
                    spawn_fn, spawn_ctx, terrain_deposit_fn, terrain_edit_ctx,
                    eff_mat_q, eff_mat_ctx, v.trencher, &active_dig_max_cut_m, active_material_rows
                );
                active_dig_max_cut_m = prev_max_cut;
                v.last_tool_dig_load = maxf(v.last_tool_dig_load, v.trencher.cut_load_norm);
                if (tres.boom_ground_thud) v.sfx_oneshot_mask |= kSfxEvtBoomGroundThud;
                total_spawned += tres.grains_spawned;
                continue;
            }

            DriveControls eff_ctrl{};
            UndercarriageSpec eff_uc{};
            float payload_kg = 0.0f;
            Vec3 eff_com{};
            build_ground_substep_params(v, bp, true, eff_ctrl, eff_uc, payload_kg, eff_com);

            VehicleGrainState gs{};
            gs.bucket_load_kg = v.bucket_load_kg;
            gs.grain_drag_force_world = v.grain_drag_force_world;
            for (uint32_t m = 0u; m < kGroundMaterialSlots; ++m) gs.cut_rem_m3[m] = v.cut_rem_m3[m];
            gs.spawn_rng = (v.grain_spawn_rng != 0u) ? v.grain_spawn_rng : 0x9E3779B9u;

            total_spawned += step_vehicle_soil_cutting_grains_core(
                bp, v.pose, v.pos, v.rot, v.vel, v.ang_vel, eff_com,
                v.last_actuator_vel, v.last_loco.wheel_speed_l, v.last_loco.wheel_speed_r,
                v.undercarriage.wheel_radius_m,
                terrain_fn, terrain_ctx, terrain_dig_fn, terrain_edit_ctx,
                spawn_fn, spawn_ctx, gs, v.bucket_load_m3, v.bucket_mat_id,
                mat_cut_pa_override, override_count, eff_mat_q, eff_mat_ctx
            );

            for (uint32_t m = 0u; m < kGroundMaterialSlots; ++m) v.cut_rem_m3[m] = gs.cut_rem_m3[m];
            v.grain_spawn_rng = gs.spawn_rng;
        }
        return total_spawned;
    }

    /* Export vanilla-isolated sidecar snapshot (zero touch to vanilla DIGSAVEG / owned.toml / paint.toml). */
    void export_save_snapshot(uint32_t site_hash, VfSaveSnapshot& out) const {
        out.clear(site_hash);
        const uint32_t max_owned = kMaxSavedBlueprints * kMaxPlayers16;
        for (uint32_t p = 0; p < kMaxPlayers16; ++p) {
            for (uint32_t b = 0; b < blueprint_count; ++b) {
                if (blueprints[b].valid && player_owns_blueprint(static_cast<int32_t>(p), b) && out.owned_count < max_owned) {
                    auto& ow = out.owned[out.owned_count++];
                    ow = VfSavedOwnedBlueprint{}; // Zero pad[3] for deterministic CRC32!
                    ow.blueprint_hash = blueprints[b].id_hash;
                    ow.owner_slot = static_cast<int32_t>(p);
                    ow.unlocked = 1u;
                }
            }
            for (uint32_t a = 0; a < attachment_count; ++a) {
                if (attachments[a].valid && player_owns_attachment(static_cast<int32_t>(p), a) && out.owned_count < max_owned) {
                    auto& ow = out.owned[out.owned_count++];
                    ow = VfSavedOwnedBlueprint{}; // Zero pad[3] for deterministic CRC32!
                    ow.blueprint_hash = attachments[a].id_hash;
                    ow.owner_slot = static_cast<int32_t>(p);
                    ow.unlocked = 1u;
                }
            }
        }
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            const auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count || out.vehicle_count >= kMaxActiveVehicles) continue;
            auto& rec = out.vehicles[out.vehicle_count++];
            rec = VfSavedVehicleRecord{};
            rec.instance_uid = v.instance_uid;
            rec.blueprint_hash = blueprints[v.blueprint_idx].id_hash;
            rec.owner_slot = v.auth.owner_slot;
            rec.undercarriage_source = static_cast<uint8_t>(v.undercarriage.source);
            rec.locomotion_kind = static_cast<uint8_t>(v.undercarriage.locomotion_kind);
            rec.module_mask = v.pose.module_mask;
            rec.paint_count = static_cast<uint8_t>(v.paint.area_count);
            rec.was_grounded = v.was_grounded ? 1u : 0u;
            rec.adopted_from_disconnect = v.adopted_from_disconnect ? 1u : 0u;
            rec.op_packed_bits = pack_operator_bits(v.op, v.chain.winch_attached != 0u);
            cstr_copy(rec.stock_donor_class, sizeof(rec.stock_donor_class), v.undercarriage.stock_donor_class);
            cstr_copy(rec.custom_mesh_tag, sizeof(rec.custom_mesh_tag), v.undercarriage.custom_mesh_tag);
            rec.pos[0] = v.pos.x; rec.pos[1] = v.pos.y; rec.pos[2] = v.pos.z;
            rec.saved_ground_y = v.last_ground_y;
            rec.quat[0] = v.rot.x; rec.quat[1] = v.rot.y; rec.quat[2] = v.rot.z; rec.quat[3] = v.rot.w;
            constexpr uint32_t kRecAct = static_cast<uint32_t>(sizeof(rec.actuators) / sizeof(rec.actuators[0]));
            for (uint32_t a = 0u; a < kRecAct && a < kMaxActuators; ++a) rec.actuators[a] = v.anim.actuator_val[a];
            for (uint32_t c = 0; c < kMaxPaintAreas; ++c) {
                rec.paint_rgb8[c][0] = float_to_u8_color(v.paint.colors[c].r);
                rec.paint_rgb8[c][1] = float_to_u8_color(v.paint.colors[c].g);
                rec.paint_rgb8[c][2] = float_to_u8_color(v.paint.colors[c].b);
            }
            // VFSV v3 extended per-vehicle state (all 6 actuators + TX240 / Baja / S70 / QH-400)
            const auto& bp = blueprints[v.blueprint_idx];
            rec.v3_flags = kVfSaveV3FlagValid;
            if (cstr_eq(bp.id, "dt_trencher_tx240") || bp.meta.has_cap(kCapDepthHold) || bp.meta.has_cap(kCapCabLift)) {
                rec.v3_flags |= kVfSaveV3FlagHasTrencher;
                rec.tx_chain_mode = (v.trencher.chain_mode <= 2u) ? v.trencher.chain_mode : 0u;
                rec.tx_conveyor_dir = (v.trencher.conveyor_dir > 0) ? 1 : ((v.trencher.conveyor_dir < 0) ? -1 : 0);
                rec.tx_flags = (v.trencher.cab_elev_target ? kVfSaveTxFlagCabElevTarget : 0u)
                             | (v.trencher.crumber_stowed ? kVfSaveTxFlagCrumberStowed : 0u)
                             | (v.trencher.depth_hold_enabled ? kVfSaveTxFlagDepthHold : 0u);
                rec.tx_cab_elev_m = clampf(v.trencher.cab_elev_m, 0.0f, 2.5f);
                rec.tx_depth_hold_target_m = clampf(v.trencher.depth_hold_target_m, 0.0f, 10.0f);
            }
            if (v.chain.winch_attached && v.chain.winch_cable_len_m > 0.01f) {
                rec.v3_flags |= kVfSaveV3FlagHasWinch;
                rec.winch_target_world[0] = v.chain.winch_target_world.x;
                rec.winch_target_world[1] = v.chain.winch_target_world.y;
                rec.winch_target_world[2] = v.chain.winch_target_world.z;
                rec.winch_cable_len_m = clampf(v.chain.winch_cable_len_m, 0.0f, 200.0f);
                rec.winch_hook_idx = static_cast<uint8_t>(
                    (v.chain.winch_hook_idx < kMaxHooksPerVehicle) ? v.chain.winch_hook_idx : 0u);
            }
            if (bp.meta.has_cap(kCapExcavation) || v.bucket_load_m3 > 0.0f || v.bucket_load_kg > 0.0f) {
                rec.v3_flags |= kVfSaveV3FlagHasBucket;
                rec.bucket_load_m3 = clampf(v.bucket_load_m3, 0.0f, 20.0f);
                rec.bucket_load_kg = clampf(v.bucket_load_kg, 0.0f, 100000.0f);
                rec.bucket_mat_id = (v.bucket_mat_id < 64u) ? v.bucket_mat_id : 0u;
            }
            if (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL || v.ext_state_valid != 0u) {
                rec.v3_flags |= kVfSaveV3FlagHasExtState;
                rec.ext_fuel_pct = clampf(v.ext_saved_fuel_pct, 0.0f, 100.0f);
                rec.ext_flags = static_cast<uint8_t>(v.ext_saved_flags & 0x0Fu);
            }
        }
    }

    /* Reload sidecar snapshot with post-vanilla terrain resettling (unknown blueprints skipped cleanly!). */
    uint32_t import_save_snapshot(const VfSaveSnapshot& snap, TerrainHeightFn terrain_fn, void* world_ctx) {
        on_player_disconnected_or_reset(-1); // Also resets player_owned_mask to starts_unlocked defaults!
        for (uint32_t i = 0; i < snap.owned_count && i < kMaxSavedBlueprints * kMaxPlayers16; ++i) {
            const auto& ow = snap.owned[i];
            if (!is_valid_player_slot(ow.owner_slot) || !ow.unlocked) continue;
            const int32_t bp_idx = find_blueprint_by_hash(ow.blueprint_hash);
            if (bp_idx >= 0) {
                player_owned_mask[ow.owner_slot] |= (1u << static_cast<uint32_t>(bp_idx));
                continue;
            }
            const int32_t att_idx = find_attachment_by_hash(ow.blueprint_hash);
            if (att_idx >= 0) {
                player_owned_attachments_mask[ow.owner_slot] |= (1u << static_cast<uint32_t>(att_idx));
            }
        }
        uint32_t restored = 0u;
        for (uint32_t i = 0; i < snap.vehicle_count && i < kMaxActiveVehicles; ++i) {
            const auto& rec = snap.vehicles[i];
            const int32_t bp_idx = find_blueprint_by_hash(rec.blueprint_hash);
            if (bp_idx < 0 || !blueprint_is_spawnable(static_cast<uint32_t>(bp_idx))) continue;
            double y = rec.pos[1];
            float live_gy = rec.saved_ground_y;
            uint8_t restored_grounded = rec.was_grounded;
            if (terrain_fn) {
                const float qy = terrain_fn(rec.pos[0], rec.pos[2], static_cast<float>(y), world_ctx);
                if (isfinite_f(qy)) {
                    live_gy = qy;
                    const double settled_y = resettle_altitude_after_vanilla(
                        y, rec.saved_ground_y, live_gy, rec.was_grounded != 0u, 0.15f);
                    if (settled_y > y + 0.01) restored_grounded = 1u;
                    y = settled_y;
                }
            }
            const Quat restored_rot = quat_normalize({rec.quat[0], rec.quat[1], rec.quat[2], rec.quat[3]});
            const Vec3 rfwd = quat_to_mat3(restored_rot).forward();
            const float restored_yaw = atan2f_fast(rfwd.x, rfwd.z);

            const Vec3d p{rec.pos[0], y, rec.pos[2]};
            const bool bypass_q = (rec.adopted_from_disconnect != 0u);
            const uint32_t uid = spawn_vehicle(
                rec.owner_slot, blueprints[bp_idx].id, p, restored_yaw, false, false, rec.instance_uid, bypass_q);
            const int32_t slot = find_vehicle_slot_by_uid(uid);
            if (slot < 0) continue;

            auto& v = vehicles[slot];
            const auto& bp = blueprints[v.blueprint_idx];
            v.rot = restored_rot;
            v.yaw = restored_yaw;
            v.last_ground_y = live_gy;
            v.snap_render_pose();
            v.was_grounded = restored_grounded;
            v.adopted_from_disconnect = rec.adopted_from_disconnect ? 1u : 0u;

            if (rec.undercarriage_source == DT_VF_UNDER_STOCK_REUSE) {
                if (rec.stock_donor_class[0]) {
                    if (!set_undercarriage_mode(uid, DT_VF_UNDER_STOCK_REUSE, rec.stock_donor_class, 0, false)) {
                        set_undercarriage_mode(uid, DT_VF_UNDER_STOCK_REUSE, "", 0, false);
                    }
                } else {
                    set_undercarriage_mode(uid, DT_VF_UNDER_STOCK_REUSE, "", 0, false);
                }
            } else {
                set_undercarriage_mode(uid, DT_VF_UNDER_CUSTOM_MESH, rec.custom_mesh_tag, 0, false);
                if (!bp.is_external_plugin && rec.locomotion_kind < DT_VF_LOCO_EXTERNAL) {
                    v.undercarriage.locomotion_kind = rec.locomotion_kind;
                }
            }
            v.pose.apply_module_mask(bp.arrangement, rec.module_mask);
            constexpr uint32_t kRecAct = static_cast<uint32_t>(sizeof(rec.actuators) / sizeof(rec.actuators[0]));
            const bool is_v3_rec = (rec.v3_flags & kVfSaveV3FlagValid) != 0u;
            const uint32_t valid_rec_acts = is_v3_rec ? ((kMaxActuators < kRecAct) ? kMaxActuators : kRecAct) : 4u;
            for (uint32_t a = 0u; a < kMaxActuators; ++a) {
                if (a < valid_rec_acts && a < kRecAct && a < bp.anim_rig.actuator_count) {
                    v.anim.actuator_val[a] = clampf(
                        rec.actuators[a], bp.anim_rig.actuators[a].min_val, bp.anim_rig.actuators[a].max_val);
                } else if (a < bp.anim_rig.actuator_count) {
                    v.anim.actuator_val[a] = bp.anim_rig.actuators[a].default_val;
                } else {
                    v.anim.actuator_val[a] = 0.0f;
                }
            }
            // Restore persisted operator states (or legacy door_open_target from actuator_val[2])!
            if ((rec.op_packed_bits & kVfOpPackedValid) != 0u) {
                apply_operator_bits_to_vehicle(v, bp, rec.op_packed_bits);
            } else if (bp.meta.has_cap(kCapCabDoor)) {
                v.op.door_open_target = (v.anim.actuator_val[2] > 0.35f) ? 1u : 0u;
            }
            if (bp.meta.has_cap(kCapBicsInterlock)) {
                v.op.lap_bar_rad = (v.op.lap_bar_up_target != 0u) ? (66.0f * kDegToRad) : 0.0f;
                v.op.hydraulics_interlocked = (v.op.lap_bar_up_target != 0u) ? 1u : 0u;
            }
            // Restore VFSV v3 extended per-vehicle fields (TX240, Baja winch, S70 bucket, QH-400 external)
            if ((rec.v3_flags & kVfSaveV3FlagHasTrencher) != 0u) {
                const float max_e = (bp.cab_lift.max_elev_m > 0.01f) ? bp.cab_lift.max_elev_m : tx240_cfg::kCabElevationMaxM;
                v.trencher.cab_elev_m = clampf(rec.tx_cab_elev_m, 0.0f, max_e);
                v.trencher.cab_elev_target = ((rec.tx_flags & kVfSaveTxFlagCabElevTarget) != 0u) ? 1u : 0u;
                v.trencher.crumber_stowed = ((rec.tx_flags & kVfSaveTxFlagCrumberStowed) != 0u) ? 1u : 0u;
                v.trencher.depth_hold_enabled = ((rec.tx_flags & kVfSaveTxFlagDepthHold) != 0u) ? 1u : 0u;
                v.trencher.depth_hold_target_m = clampf(rec.tx_depth_hold_target_m, 0.0f, tx240_cfg::kBoomLengthM);
                v.trencher.chain_mode = (rec.tx_chain_mode <= 2u) ? rec.tx_chain_mode : 0u;
                v.trencher.conveyor_dir = (rec.tx_conveyor_dir > 0) ? 1 : ((rec.tx_conveyor_dir < 0) ? -1 : 0);
                v.trencher.chain_speed_mps = v.anim.actuator_val[1] * tx240_cfg::kChainCutSpeedMps;
                v.trencher.conveyor_speed_mps = v.anim.actuator_val[3] * tx240_cfg::kConveyorSpeedMps;
            }
            if ((rec.v3_flags & kVfSaveV3FlagHasWinch) != 0u && rec.winch_cable_len_m > 0.05f) {
                int32_t wh = (rec.winch_hook_idx < bp.hooks.hook_count && bp.hooks.hooks[rec.winch_hook_idx].winch_max_len_m > 0.1f)
                    ? static_cast<int32_t>(rec.winch_hook_idx) : bp.hooks.find_winch_hook();
                if (wh >= 0) {
                    const float max_l = bp.hooks.hooks[wh].winch_max_len_m;
                    v.chain.winch_attached = true;
                    v.chain.winch_hook_idx = static_cast<uint32_t>(wh);
                    v.chain.winch_target_world = {
                        rec.winch_target_world[0], rec.winch_target_world[1], rec.winch_target_world[2],
                    };
                    v.chain.winch_cable_len_m = clampf(rec.winch_cable_len_m, 0.25f, (max_l > 0.5f) ? max_l : 50.0f);
                }
            }
            if ((rec.v3_flags & kVfSaveV3FlagHasBucket) != 0u) {
                const uint8_t req_bit = bp.collision.cutting_edge.required_module_bit;
                const bool bucket_ok = !bp.collision.cutting_edge.enabled
                    || (req_bit == 0u) || ((v.pose.module_mask & req_bit) != 0u);
                if (bucket_ok) {
                    const float cap_m3 = (bp.collision.cutting_edge.enabled && bp.collision.cutting_edge.bucket_capacity_m3 > 0.05f)
                        ? bp.collision.cutting_edge.bucket_capacity_m3 : 0.38f;
                    v.bucket_load_m3 = clampf(rec.bucket_load_m3, 0.0f, cap_m3);
                    v.bucket_load_kg = clampf(rec.bucket_load_kg, 0.0f, 5000.0f);
                    v.bucket_mat_id = (rec.bucket_mat_id < 64u) ? rec.bucket_mat_id : 0u;
                } else {
                    v.clear_bucket_payload_state();
                }
            }
            if ((rec.v3_flags & kVfSaveV3FlagHasExtState) != 0u) {
                v.ext_saved_fuel_pct = clampf(rec.ext_fuel_pct, 0.0f, 100.0f);
                v.ext_saved_flags = static_cast<uint8_t>(rec.ext_flags & 0x0Fu);
                v.ext_state_valid = 1u;
            }
            v.snap_render_pose();
            // Re-evaluate articulated rig & specialized kinematics immediately so Jolt shapes, coaxial rods & hooks match!
            reapply_vehicle_pose_immediate(v, bp);
            for (uint32_t a = 0u; a < kMaxActuators; ++a) {
                v.last_jolt_actuators[a] = v.anim.actuator_val[a];
                v.prev_net_actuators[a] = v.anim.actuator_val[a];
            }
            v.trencher.last_jolt_cab_elev_m = v.trencher.cab_elev_m;
            v.jolt_shapes_dirty = 1u;

            for (uint32_t c = 0; c < rec.paint_count && c < kMaxPaintAreas; ++c) {
                const DtVfColorRgb rgb{
                    u8_to_float_color(rec.paint_rgb8[c][0]),
                    u8_to_float_color(rec.paint_rgb8[c][1]),
                    u8_to_float_color(rec.paint_rgb8[c][2]),
                };
                if (v.paint.set_area_color(c, rgb) && bp.ext_paint) {
                    bp.ext_paint(v.instance_uid, c, v.paint.colors[c], bp.ext_user_data);
                }
            }
            ++restored;
        }
        return restored;
    }
};

/* Convenience single-vehicle free wrappers matching vf_grain_tools.h API directly on VehicleInstance. */
inline uint32_t emit_vehicle_grain_tools(
    VehicleInstance& v, const VehicleBlueprint& bp,
    DtGrainTool* out_tools, uint8_t* out_flags, uint32_t& io_count, uint32_t max_tools
) {
    DriveControls eff_ctrl{};
    UndercarriageSpec eff_uc{};
    float payload_kg = 0.0f;
    Vec3 eff_com{};
    VehicleFrameworkWorld::build_ground_substep_params(v, bp, true, eff_ctrl, eff_uc, payload_kg, eff_com);
    VehicleGrainState gs{};
    gs.bucket_load_kg = v.bucket_load_kg;
    gs.grain_drag_force_world = v.grain_drag_force_world;
    gs.spawn_rng = v.grain_spawn_rng;
    const uint32_t n = emit_vehicle_grain_tools_core(
        bp, v.pose, v.pos, v.rot, v.vel, v.ang_vel, eff_com,
        v.last_actuator_vel, v.last_loco.wheel_speed_l, v.last_loco.wheel_speed_r,
        v.undercarriage.wheel_radius_m, gs, out_tools, out_flags, io_count, max_tools
    );
    v.grain_tool_start = gs.grain_tool_start;
    v.grain_tool_end = gs.grain_tool_end;
    v.bucket_grain_start = gs.bucket_grain_start;
    v.bucket_grain_end = gs.bucket_grain_end;
    return n;
}

inline void consume_vehicle_grain_forces(
    VehicleInstance& v, const VehicleBlueprint& bp,
    const DtGrainToolForce* forces, uint32_t force_count, float dt
) {
    VehicleGrainState gs{};
    gs.grain_tool_start = v.grain_tool_start;
    gs.grain_tool_end = v.grain_tool_end;
    gs.bucket_grain_start = v.bucket_grain_start;
    gs.bucket_grain_end = v.bucket_grain_end;
    gs.bucket_load_kg = v.bucket_load_kg;
    gs.grain_drag_force_world = v.grain_drag_force_world;
    gs.spawn_rng = v.grain_spawn_rng;
    consume_vehicle_grain_forces_core(
        bp, v.pose, v.undercarriage.mass_kg, forces, force_count, dt, gs, v.bucket_load_m3
    );
    v.bucket_load_kg = gs.bucket_load_kg;
    v.grain_drag_force_world = gs.grain_drag_force_world;
}

inline uint32_t step_vehicle_soil_cutting_grains(
    VehicleInstance& v, const VehicleBlueprint& bp,
    TerrainHeightFn terrain_fn, void* terrain_ctx,
    TerrainDigFn dig_fn, void* dig_ctx,
    GrainSpawnFn spawn_fn, void* spawn_ctx,
    const float* mat_cut_pa_override = nullptr, uint32_t override_count = 0u,
    GrainMatQueryFn mat_query_fn = nullptr, void* mat_query_ctx = nullptr
) {
    DriveControls eff_ctrl{};
    UndercarriageSpec eff_uc{};
    float payload_kg = 0.0f;
    Vec3 eff_com{};
    VehicleFrameworkWorld::build_ground_substep_params(v, bp, true, eff_ctrl, eff_uc, payload_kg, eff_com);
    VehicleGrainState gs{};
    gs.bucket_load_kg = v.bucket_load_kg;
    gs.grain_drag_force_world = v.grain_drag_force_world;
    for (uint32_t m = 0u; m < kGroundMaterialSlots; ++m) gs.cut_rem_m3[m] = v.cut_rem_m3[m];
    gs.spawn_rng = (v.grain_spawn_rng != 0u) ? v.grain_spawn_rng : 0x9E3779B9u;
    const uint32_t n = step_vehicle_soil_cutting_grains_core(
        bp, v.pose, v.pos, v.rot, v.vel, v.ang_vel, eff_com,
        v.last_actuator_vel, v.last_loco.wheel_speed_l, v.last_loco.wheel_speed_r,
        v.undercarriage.wheel_radius_m,
        terrain_fn, terrain_ctx, dig_fn, dig_ctx,
        spawn_fn, spawn_ctx, gs, v.bucket_load_m3, v.bucket_mat_id,
        mat_cut_pa_override, override_count, mat_query_fn, mat_query_ctx
    );
    for (uint32_t m = 0u; m < kGroundMaterialSlots; ++m) v.cut_rem_m3[m] = gs.cut_rem_m3[m];
    v.grain_spawn_rng = gs.spawn_rng;
    return n;
}

} // namespace dt_vf
