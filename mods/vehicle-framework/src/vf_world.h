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
#include "vf_locomotion.h"
#include "vf_math.h"
#include "vf_multiplayer.h"
#include "vf_paint.h"
#include "vf_persistence.h"
#include "vf_skidsteer_controls.h"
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
    kSfxEvtGearShift     = 1u << 14,
    kSfxEvtChassisImpact = 1u << 15,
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
    uint8_t adopted_from_disconnect; /* 1 = quota-exempt orphan adopted by Host on peer disconnect */
    uint16_t config_seq;             /* Monotonic config sequence for 0xF3 ordering */
    uint8_t light_mode;              /* 0=Off, 1=WorkLights, 2=WorkLights+Beacon */
    uint8_t hyd_relief_active;       /* 1 when operator stalls boom/bucket against end-stop */
    uint8_t prev_rev_gear;
    uint8_t prev_low_range;
    uint8_t prev_buggy_vgear;
    VehicleOperatorState op;
    float last_wheel_comp[4];
    float prev_wheel_comp[4];
    float last_jolt_actuators[kMaxActuators];
    float last_jolt_wheel_comp[4];
    uint32_t last_jolt_rebuild_tick;
    float prev_net_actuators[kMaxActuators];
    float remote_hyd_rate[2];        /* Remote MP actuator slew rates (boom, bucket) for spatial SFX */
    float bucket_load_m3;            /* Live excavated dirt volume carried in S70 bucket */
    uint32_t bucket_mat_id;          /* Material index of excavated dirt for dumping */
    float impact_sfx_cooldown_s;
    float last_tool_dig_load;
    float last_gravel_scrub;
    float last_lateral_skid;
    float last_boost_norm;
    // Smoothed hydrostatic / drivetrain input states (matches stock stroke_s / rise_s heavy feel!)
    float smooth_throttle;
    float smooth_brake;
    float smooth_steer;
    uint32_t sfx_oneshot_mask;       /* Rising-edge SFX events consumed by vf_sfx_mixer */

    // Fixed-step render interpolation state (matches vanilla Dirt Town render_alpha smoothing!)
    Vec3d prev_pos;
    Quat prev_rot;
    Vec3d render_pos;
    Quat render_rot;
    float render_yaw;
    uint8_t has_render_pose;
    uint8_t last_has_cutting_edge;
    float last_bucket_world_pitch_rad;
    float last_tool_contact_pen_m;
    Vec3 last_tool_contact_world;
    Vec3 last_edge_world[kToolEdgeSampleCount];
    float last_edge_pen_m[kToolEdgeSampleCount];
    LocomotionStepOut last_loco;

    void snap_render_pose() {
        prev_pos = pos;
        prev_rot = rot;
        render_pos = pos;
        render_rot = rot;
        render_yaw = yaw;
        has_render_pose = 1u;
    }

    Vec3d display_pos() const { return has_render_pose ? render_pos : pos; }
    Quat display_rot() const { return has_render_pose ? render_rot : rot; }
    float display_yaw() const { return has_render_pose ? render_yaw : yaw; }

    void reset_empty() {
        __builtin_memset(this, 0, sizeof(*this));
        rot = quat_identity();
        prev_rot = quat_identity();
        render_rot = quat_identity();
        jolt_solid_body_id = 0xFFFFFFFFu;
        jolt_walk_body_id = 0xFFFFFFFFu;
        auth.driver_slot = -1;
        light_mode = 1u;
        op.reset_defaults();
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
    static constexpr float kFixedStepS = 1.0f / 120.0f;
    float fixed_accum_s = 0.0f;
    float last_interp_alpha = 1.0f;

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
    TerrainDigFn terrain_dig_fn = nullptr;
    TerrainDepositFn terrain_deposit_fn = nullptr;
    void* terrain_edit_ctx = nullptr;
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
        const bool is_buggy = cstr_eq(bp.id, "dt_buggy_maverick");
        if (is_skidsteer) {
            // Group 4 (stock Bandvagn tracks) XOR Group 5 (custom rubber wheels) so sync_visibility stays consistent!
            v.pose.set_module_group_visible(bp.arrangement, 4u, tracked);
            v.pose.set_module_group_visible(bp.arrangement, 5u, !tracked);
        } else if (is_buggy) {
            v.pose.set_module_group_visible(bp.arrangement, 2u, v.op.roof_lightbar_on != 0u);
        }
    }

    static void apply_operator_bits_to_vehicle(VehicleInstance& v, const VehicleBlueprint& bp, uint16_t bits) {
        bool winch_flag = false;
        if (!unpack_operator_bits(bits, v.op, &winch_flag)) return;
        v.light_mode = v.op.light_mode;
        if (cstr_eq(bp.id, "dt_skidsteer_compact")) {
            v.undercarriage.tyre_pressure_bar = kSkidSteerTyrePresets[v.op.tyre_pressure_idx].bar;
        } else if (cstr_eq(bp.id, "dt_buggy_maverick")) {
            v.undercarriage.tyre_pressure_bar = kBuggyTyrePresets[v.op.tyre_pressure_idx].bar;
            v.pose.set_module_group_visible(bp.arrangement, 2u, v.op.roof_lightbar_on != 0u);
        }
        if (v.auth.active_controller() != 0 || !winch_flag) {
            // Remote proxy flag reflects whether winch is attached (authoritative target stays on owner/driver)
            if (!winch_flag && v.chain.winch_attached && v.auth.active_controller() != v.auth.owner_slot) {
                v.chain.detach_winch();
            }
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
        commit_inplace_blueprint(2u);

        // Built-in S70 Quick-Attach tools: GP Bucket included standard; Pallet Forks purchasable in Shop -> Attachments!
        DtVfAttachmentRegistration s70_bkt{};
        s70_bkt.struct_size = sizeof(DtVfAttachmentRegistration);
        s70_bkt.attachment_id = "s70_gp_bucket";
        s70_bkt.display_name = "S70 General-Purpose Bucket";
        s70_bkt.carrier_blueprint_id = "dt_skidsteer_compact";
        s70_bkt.tagline = "Standard 1.88 m skid-steer digging and grading bucket.";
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

    /* MP-safe paid paint request: Host/SP applies immediately; non-host sends 0xF8 request to Host! */
    bool request_buy_paint(uint32_t uid, uint32_t area_idx, DtVfColorRgb rgb, bool is_custom_color,
                           int32_t requester_slot, double& io_credits, bool* out_sent_to_host = nullptr) {
        if (out_sent_to_host) *out_sent_to_host = false;
        if (!is_valid_player_slot(requester_slot) || area_idx >= kMaxPaintAreas) return false;
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        if (requester_slot != 0 && requester_slot != vehicles[slot].auth.owner_slot) return false;
        if (local_player_slot != 0 && net_send_fn) {
            VfEconomyReqPacket pkt{};
            pkt.hdr = {kVfOpEconomyReq, kVfProtoVer, kVfProtoMagic};
            pkt.action = kVfEconBuyPaint;
            pkt.area_idx = static_cast<uint8_t>(area_idx);
            pkt.rgb8[0] = float_to_u8_color(rgb.r);
            pkt.rgb8[1] = float_to_u8_color(rgb.g);
            pkt.rgb8[2] = float_to_u8_color(rgb.b);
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

    void emit_state_packet(const VehicleInstance& v, float steer_rad, float wheel_l, float wheel_r,
                           int32_t target_slot = -1, int32_t exclude_slot = -2,
                           bool reliable = false, bool is_snapshot = false) {
        if (!net_send_fn) return;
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
        for (uint32_t a = 0; a < kMaxActuators; ++a) pkt.actuators[a] = v.anim.actuator_val[a];
        pkt.gear = v.controls.reverse_gear ? 3u : (v.controls.low_range ? 1u : 2u);
        pkt.flags = (v.cab_camera ? kVfStateFlagCabCam : 0u)
                  | (v.engine_flooded ? kVfStateFlagFlooded : kVfStateFlagRunning)
                  | (is_snapshot ? kVfStateFlagSnapshot : 0u);
        pkt.op_packed_bits = pack_operator_bits(v.op, v.chain.winch_attached != 0u);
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
        v.snap_render_pose();
        v.last_ground_y = static_cast<float>(pos.y);
        v.was_grounded = 1u;
        v.undercarriage = bp.undercarriage;
        v.pose.reset(bp.arrangement);
        v.anim.reset(bp.anim_rig);
        v.paint.reset_defaults(bp.paint);
        v.chain.reset();
        v.op.reset_defaults();
        v.light_mode = v.op.light_mode;
        apply_undercarriage_visuals(v, bp);
        v.jolt_shapes_dirty = 1u;

        if (bp.ext_spawn) {
            const double p3[3] = {v.pos.x, v.pos.y, v.pos.z};
            bp.ext_spawn(v.instance_uid, p3, v.yaw, bp.ext_user_data);
        }

        if (bp.engine_profile_id[0] != '\0') {
            v.audio_voice_handle = audio.acquire(bp.engine_profile_id);
            if (v.audio_voice_handle != 0u) {
                audio.trigger(v.audio_voice_handle, DT_ENG_SHOT_START, 0.85f);
            }
        }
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
        for (uint32_t s = 0; s < kMaxSeatsPerVehicle; ++s) {
            if (v.auth.seat_occupants[s] >= 0) return false; // Never yank an occupied vehicle!
        }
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
        v.snap_render_pose();
        v.vel = {};
        v.ang_vel = {};
        v.last_ground_y = static_cast<float>(spot.pos.y);
        v.was_grounded = 1u;
        v.jolt_shapes_dirty = 1u;
        ++v.config_seq;

        if (bp.ext_spawn) {
            const double p3[3] = {v.pos.x, v.pos.y, v.pos.z};
            bp.ext_spawn(v.instance_uid, p3, v.yaw, bp.ext_user_data);
        }
        if (broadcast_net) {
            ++sim_tick; // Ensure reliable 0xF4 relocation packet strictly exceeds peers' last_sync_tick
            emit_spawn_packet(v, true);
            emit_state_packet(v, 0.0f, 0.0f, 0.0f, -1, -2, true, false);
        }
        return true;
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
        }
        v.jolt_shapes_dirty = 1u;
        ++v.config_seq;
        if (broadcast_net) emit_spawn_packet(v, true);
        return true;
    }

    /* Toggle Baja Buggy roof LED lightbar modular group (group 2) and sync over MP. */
    bool toggle_roof_lightbar(uint32_t uid, int32_t requester_slot = 0, bool broadcast_net = true) {
        if (!is_valid_player_slot(requester_slot)) return false;
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return false;
        auto& v = vehicles[slot];
        if (requester_slot != 0 && requester_slot != v.auth.owner_slot && requester_slot != v.auth.driver_slot)
            return false;
        const auto& bp = blueprints[v.blueprint_idx];
        v.op.roof_lightbar_on = v.op.roof_lightbar_on ? 0u : 1u;
        v.pose.set_module_group_visible(bp.arrangement, 2u, v.op.roof_lightbar_on != 0u);
        v.pose.evaluate(bp.arrangement);
        ++v.config_seq;
        if (broadcast_net) emit_spawn_packet(v, true);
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

    /* Select hydrostatic speed range (0=Creep 35%, 1=Work 68%, 2=Travel 100%). */
    bool set_speed_range(uint32_t uid, uint8_t range_idx) {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0 || range_idx >= 3u) return false;
        auto& v = vehicles[slot];
        if (v.op.speed_range_idx != range_idx) {
            v.op.speed_range_idx = range_idx;
            v.sfx_oneshot_mask |= kSfxEvtGearShift;
        }
        return true;
    }

    /* Multi-seat boarding: seat 0 = driver/pilot, seats 1..3 = passengers. Returns seat index or -1. */
    int32_t enter_seat_ex(uint32_t uid, int32_t player_slot, int32_t preferred_seat = -1, bool broadcast_net = true) {
        const int32_t slot = find_vehicle_slot_by_uid(uid);
        if (slot < 0) return -1;
        auto& v = vehicles[slot];
        const auto& bp = blueprints[v.blueprint_idx];
        const uint32_t seat_cap = (bp.arrangement.seat_count > 0u) ? bp.arrangement.seat_count : 1u;
        const int32_t prev_seat = v.auth.find_player_seat(player_slot);
        const int32_t assigned = v.auth.try_enter_seat(player_slot, seat_cap, preferred_seat);
        if (assigned < 0) return -1;
        if (prev_seat >= 0 && prev_seat != assigned) {
            if (prev_seat == 0) v.controls = DriveControls{};
            if (bp.ext_seat) bp.ext_seat(v.instance_uid, static_cast<uint32_t>(prev_seat), -1, bp.ext_user_data);
        }
        if (bp.ext_seat && assigned != prev_seat) {
            bp.ext_seat(v.instance_uid, static_cast<uint32_t>(assigned), player_slot, bp.ext_user_data);
        }
        if (assigned == 0 && prev_seat != 0 && cstr_eq(bp.id, "dt_skidsteer_compact")) {
            if (v.op.door_open_target != 0u) v.sfx_oneshot_mask |= kSfxEvtDoorClose;
            if (v.op.lap_bar_up_target != 0u) v.sfx_oneshot_mask |= kSfxEvtLapBarLatch;
            v.op.door_open_target = 0u;
            v.op.lap_bar_up_target = 0u;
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
            if (cstr_eq(bp.id, "dt_skidsteer_compact")) {
                v.op.door_open_target = 1u;
                v.op.lap_bar_up_target = 1u;
                v.sfx_oneshot_mask |= (kSfxEvtDoorOpen | kSfxEvtLapBarLatch);
            }
        }
        if (bp.ext_seat && prev_seat >= 0) bp.ext_seat(v.instance_uid, static_cast<uint32_t>(prev_seat), -1, bp.ext_user_data);
        if (broadcast_net) emit_ownership_packet(v);
        return true;
    }

    /* Clean peer disconnect or full session reset (chained cleanly on ClearPlayerHoldPairs). */
    void on_player_disconnected_or_reset(int32_t slot) {
        if (slot < 0) {
            fixed_accum_s = 0.0f;
            last_interp_alpha = 1.0f;
            for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
                if (vehicles[i].active) {
                    if (vehicles[i].blueprint_idx < blueprint_count && blueprints[vehicles[i].blueprint_idx].ext_despawn) {
                        blueprints[vehicles[i].blueprint_idx].ext_despawn(
                            vehicles[i].instance_uid, blueprints[vehicles[i].blueprint_idx].ext_user_data);
                    }
                    audio.release(vehicles[i].audio_voice_handle);
                    vehicles[i].audio_voice_handle = 0u;
                }
                destroy_vehicle_jolt_bodies(vehicles[i]);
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
                if (seat_idx == 0) v.controls = DriveControls{};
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
                    if (donor[0]) apply_stock_undercarriage_donor(v.undercarriage, donor);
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
            v.pos = {pkt.pos[0], pkt.pos[1], pkt.pos[2]};
            v.rot = quat_normalize({pkt.quat[0], pkt.quat[1], pkt.quat[2], pkt.quat[3]});
            const Vec3 fwd = quat_to_mat3(v.rot).forward();
            v.yaw = atan2f_fast(fwd.x, fwd.z);
            if (is_snapshot || !v.has_render_pose || length_sq(v.pos - v.render_pos) > 16.0f) {
                v.snap_render_pose();
            }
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
            v.net_flags = static_cast<uint8_t>(pkt.flags & ~kVfStateFlagSnapshot);
            // NEVER overwrite local player's cab_camera flag from a remote player's state packet!
            if (v.auth.find_player_seat(local_player_slot) < 0) {
                v.cab_camera = false;
            }
            v.engine_flooded = (pkt.flags & kVfStateFlagFlooded) != 0u;
            for (uint32_t a = 0; a < kMaxActuators; ++a) {
                if (a < bp.anim_rig.actuator_count) {
                    v.anim.actuator_val[a] = clampf(
                        pkt.actuators[a], bp.anim_rig.actuators[a].min_val, bp.anim_rig.actuators[a].max_val);
                } else {
                    v.anim.actuator_val[a] = 0.0f;
                }
            }
            if ((pkt.op_packed_bits & kVfOpPackedValid) != 0u) {
                apply_operator_bits_to_vehicle(v, bp, pkt.op_packed_bits);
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
                if (local_player_slot == 0 && sender_slot != 0 && net_send_fn) {
                    net_send_fn(-1, sender_slot, true, data, len, net_send_ctx);
                }
            }
            return true;
        }

        if (op == kVfOpEconomyReq && validate_vf_header(data, len, kVfOpEconomyReq, sizeof(VfEconomyReqPacket))) {
            VfEconomyReqPacket pkt{};
            __builtin_memcpy(&pkt, data, sizeof(pkt));
            if (pkt.action == kVfEconAckUnlock) {
                // Only Host (slot 0) may grant blueprint unlocks to clients.
                if (sender_slot == 0 && is_valid_player_slot(pkt.player_slot)) {
                    const int32_t bp_idx = find_blueprint_by_hash(pkt.target_id);
                    if (bp_idx >= 0) {
                        player_owned_mask[pkt.player_slot] |= (1u << static_cast<uint32_t>(bp_idx));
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

            if (pkt.action == kVfEconBuyPaint) {
                const int32_t slot = find_vehicle_slot_by_uid(pkt.target_id);
                if (slot < 0 || pkt.area_idx >= kMaxPaintAreas) return true;
                auto& v = vehicles[slot];
                if (actor != 0 && actor != v.auth.owner_slot) return true;
                const double cost = pkt.is_custom_color
                    ? static_cast<double>(kDefaultPaintColorPrice)
                    : static_cast<double>(kDefaultPaintPanelPrice);
                if (host_economy_fn && !host_economy_fn(actor, cost, host_economy_ctx)) {
                    return true;
                }
                const DtVfColorRgb rgb{
                    u8_to_float_color(pkt.rgb8[0]),
                    u8_to_float_color(pkt.rgb8[1]),
                    u8_to_float_color(pkt.rgb8[2]),
                };
                if (set_vehicle_paint(pkt.target_id, pkt.area_idx, rgb, 0 /* Host auth */, true)) {
                    economy_dirty_for_save = true;
                }
                return true;
            }
            return true;
        }
        return true;
    }

    /* Derive per-substep effective controls, undercarriage speed-range cap, and bucket payload CoG shift. */
    static void build_ground_substep_params(
        const VehicleInstance& v, const VehicleBlueprint& bp, bool local_auth,
        DriveControls& eff_ctrl, UndercarriageSpec& eff_uc,
        float& out_payload_kg, Vec3& out_com_local
    ) {
        const bool is_skidsteer = cstr_eq(bp.id, "dt_skidsteer_compact");
        eff_ctrl = v.controls;
        eff_uc = v.undercarriage;
        if (is_skidsteer && local_auth) {
            if (bp.anim_rig.actuator_count > 2u) {
                const float door_goal = (v.op.door_open_target != 0u)
                    ? bp.anim_rig.actuators[2].max_val
                    : bp.anim_rig.actuators[2].min_val;
                const float door_err = door_goal - v.anim.actuator_val[2];
                eff_ctrl.actuator_cmd[2] = (absf(door_err) > 0.02f) ? (door_err > 0.0f ? 1.0f : -1.0f) : 0.0f;
            }
            if (v.op.hydraulics_interlocked != 0u) {
                eff_ctrl.throttle = 0.0f;
                eff_ctrl.steer = 0.0f;
                eff_ctrl.brake = 1.0f;
                eff_ctrl.actuator_cmd[0] = 0.0f;
                eff_ctrl.actuator_cmd[1] = 0.0f;
                eff_ctrl.actuator_cmd[3] = 0.0f;
            } else {
                const float rscale = kSpeedRangeScale[v.op.speed_range_idx < 3u ? v.op.speed_range_idx : 1u];
                eff_uc.max_speed_mps *= rscale;
                eff_uc.max_reverse_mps *= rscale;
                eff_uc.pivot_turn_rate_rad *= clampf(rscale + 0.15f, 0.45f, 1.0f);
                if (v.op.boom_float != 0u && absf(eff_ctrl.actuator_cmd[0]) < 0.05f && v.anim.actuator_val[0] > -0.05f) {
                    eff_ctrl.actuator_cmd[0] = -0.35f;
                }
            }
        }
        if (local_auth) {
            eff_ctrl.throttle = v.smooth_throttle;
            eff_ctrl.brake = v.smooth_brake;
            eff_ctrl.steer = v.smooth_steer;
        }
        out_payload_kg = 0.0f;
        Vec3 payload_pos_local{};
        if (is_skidsteer && v.bucket_load_m3 > 0.001f && bp.collision.cutting_edge.enabled
            && bp.collision.cutting_edge.parent_part_idx >= 0) {
            out_payload_kg = clampf(v.bucket_load_m3 * bp.collision.cutting_edge.soil_density_kg_m3, 0.0f, 850.0f);
            const Vec3 mid_bkt = (bp.collision.cutting_edge.lip_center_local + bp.collision.cutting_edge.heel_center_local) * 0.5f;
            payload_pos_local = v.pose.point_in_vehicle_space(
                static_cast<uint32_t>(bp.collision.cutting_edge.parent_part_idx), mid_bkt);
        }
        out_com_local = compute_effective_com_local(eff_uc, out_payload_kg, payload_pos_local);
    }

    /* Advance all local ground vehicles by one fixed 120 Hz physics substep (zero frame-rate spring ringing
     * and smooth Baumgarte wall/V2V deflection instead of single-frame teleports). */
    void step_ground_fixed_substep(float h, TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx,
                                   float frame_max_impact[kMaxActiveVehicles]) {
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL) continue;
            if (v.auth.active_controller() != local_player_slot) continue;

            // Snapshot exact pose before this fixed step so render_alpha interpolates smoothly!
            v.prev_pos = v.pos;
            v.prev_rot = v.rot;

            const Mat3 basis = quat_to_mat3(v.rot);
            DriveControls eff_ctrl{};
            UndercarriageSpec eff_uc{};
            float payload_kg = 0.0f;
            Vec3 eff_com_local{};
            build_ground_substep_params(v, bp, true, eff_ctrl, eff_uc, payload_kg, eff_com_local);
            const float tyre_k_scale = vehicle_tyre_spring_scale(v, bp);
            const float eff_total_mass = maxf(250.0f, eff_uc.mass_kg) + payload_kg;

            v.chain.step_winch(bp.hooks, v.pose, v.pos, basis, v.vel, v.ang_vel, eff_ctrl.winch_reel, h);

            const CollisionContactResult col = evaluate_terrain_and_water(
                bp.collision, v.pose, v.pos, basis, v.vel, v.ang_vel, terrain_fn, water_fn, world_ctx,
                v.undercarriage.wheel_radius_m, tyre_k_scale, eff_com_local, eff_total_mass
            );
            if (col.max_impact_speed_mps > frame_max_impact[i]) frame_max_impact[i] = col.max_impact_speed_mps;
            v.last_tool_dig_load = col.tool_dig_load;
            v.last_has_cutting_edge = col.has_cutting_edge;
            v.last_bucket_world_pitch_rad = col.bucket_world_pitch_rad;
            v.last_tool_contact_pen_m = col.tool_contact_pen_m;
            v.last_tool_contact_world = col.tool_contact_world;
            for (uint32_t k = 0u; k < kToolEdgeSampleCount; ++k) {
                v.last_edge_world[k] = col.edge_world[k];
                v.last_edge_pen_m[k] = col.edge_pen_m[k];
            }
            for (int w = 0; w < 4; ++w) v.last_wheel_comp[w] = col.wheel_comp[w];
            v.engine_flooded = col.engine_flooded;
            v.was_grounded = (col.grounded_probes > 0u) ? 1u : 0u;
            if (terrain_fn) {
                const float gy = terrain_fn(v.pos.x, v.pos.z, static_cast<float>(v.pos.y), world_ctx);
                if (isfinite_f(gy)) v.last_ground_y = gy;
            }

            v.last_loco = step_ground_locomotion(
                eff_uc, eff_ctrl,
                col.force_world, col.torque_world,
                v.chain.ext_force_world, v.chain.ext_torque_world,
                col.grounded_probes, col.tool_dig_load, col.engine_flooded, h,
                v.pos, v.rot, v.vel, v.ang_vel, tyre_k_scale, payload_kg
            );

            // Smooth Baumgarte perimeter obstacle deflection (zero 35 cm single-frame teleports or pinball bounce!)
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
                float hardest_impact = 0.0f;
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

                    // Gentle per-substep Baumgarte slide-out (<= 1.8 cm per 8.33 ms tick)
                    const float push = minf(pen * 0.22f, 0.018f);
                    v.pos.x += static_cast<double>(nrm.x * push);
                    v.pos.z += static_cast<double>(nrm.z * push);
                    const float vn = dot(v.vel, nrm);
                    if (vn < 0.0f) {
                        if (-vn > hardest_impact) hardest_impact = -vn;
                        v.vel -= nrm * (vn * 1.05f); // Heavy steel-on-solid arrest & smooth tangent slide
                        const Vec3 arm = probe_dirs[pi] * hit.dist_m;
                        const Vec3 imp = nrm * (-vn * 0.35f);
                        v.ang_vel.y += clampf(cross(arm, imp).y * 0.28f, -1.2f, 1.2f);
                    }
                }
                if (hardest_impact > 1.35f && v.impact_sfx_cooldown_s <= 0.0f) {
                    v.sfx_oneshot_mask |= kSfxEvtChassisImpact;
                    v.impact_sfx_cooldown_s = 0.25f;
                }
            }
            v.net_steer_rad = v.last_loco.steer_rad;
            v.net_wheel_speed_l = v.last_loco.wheel_speed_l;
            v.net_wheel_speed_r = v.last_loco.wheel_speed_r;
        }

        // Pairwise framework vehicle-to-vehicle collision with smooth Baumgarte separation inside 120 Hz substeps
        Aabb aabbs[kMaxActiveVehicles]{};
        bool has_aabb[kMaxActiveVehicles]{};
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            if (!vehicles[i].active || vehicles[i].blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[vehicles[i].blueprint_idx];
            aabbs[i] = compute_vehicle_world_aabb(bp.collision, vehicles[i].pose, vehicles[i].pos, quat_to_mat3(vehicles[i].rot));
            has_aabb[i] = true;
        }
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            if (!has_aabb[i]) continue;
            const auto& bp_a = blueprints[vehicles[i].blueprint_idx];
            const bool dyn_a = (bp_a.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL)
                            && (vehicles[i].auth.active_controller() == local_player_slot);
            for (uint32_t j = i + 1u; j < kMaxActiveVehicles; ++j) {
                if (!has_aabb[j]) continue;
                if (!aabb_overlaps(aabbs[i], aabbs[j])) continue;
                const auto& bp_b = blueprints[vehicles[j].blueprint_idx];
                const bool dyn_b = (bp_b.undercarriage.locomotion_kind != DT_VF_LOCO_EXTERNAL)
                                && (vehicles[j].auth.active_controller() == local_player_slot);
                if (!dyn_a && !dyn_b) continue;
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
                    }
                    if (dyn_b) {
                        clamp_corr(cb, vb_tmp, vehicles[j]);
                        if (length(vb_tmp - vehicles[j].vel) > 1.5f) vehicles[j].sfx_oneshot_mask |= kSfxEvtChassisImpact;
                        vehicles[j].pos = vehicles[j].pos + cb;
                        vehicles[j].vel = vb_tmp;
                    }
                }
            }
        }
    }

    /* Step all active vehicles: 120 Hz fixed-step physics + render_alpha interpolation, collisions,
     * chain/winch, animations, engine sounds, and 30 Hz MP sync. */
    void step_all(float dt, TerrainHeightFn terrain_fn, TerrainHeightFn water_fn, void* world_ctx) {
        dt = clampf(dt, 1.0f / 240.0f, 0.05f);
        ++sim_tick;

        float frame_prev_dig[kMaxActiveVehicles]{};
        float frame_max_impact[kMaxActiveVehicles]{};
        float frame_prev_vel_y[kMaxActiveVehicles]{};

        // Phase A: Per-frame prep, external plugins, cab mechanisms, input ramping, and remote dead-reckoning
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (!v.has_render_pose) v.snap_render_pose();

            const bool local_auth = (v.auth.active_controller() == local_player_slot);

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
                        ext_load = clampf(ext.external_load, 0.0f, 1.0f);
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

                if (local_auth && terrain_fn) {
                    const float gy = terrain_fn(v.pos.x, v.pos.z, static_cast<float>(v.pos.y), world_ctx);
                    if (isfinite_f(gy)) {
                        v.last_ground_y = gy;
                        v.was_grounded = (static_cast<float>(v.pos.y) - v.last_ground_y < 0.75f) ? 1u : 0u;
                    }
                }
                if (local_auth && net_send_fn && ((sim_tick + i) & 1u) == 0u) {
                    emit_state_packet(v, 0.0f, 0.0f, 0.0f);
                }
                continue;
            }

            const bool is_skidsteer = cstr_eq(bp.id, "dt_skidsteer_compact");
            const bool is_buggy = cstr_eq(bp.id, "dt_buggy_maverick");
            v.light_mode = v.op.light_mode;
            if (v.impact_sfx_cooldown_s > 0.0f) v.impact_sfx_cooldown_s = maxf(0.0f, v.impact_sfx_cooldown_s - dt);
            frame_prev_dig[i] = v.last_tool_dig_load;
            frame_prev_vel_y[i] = v.vel.y;
            for (int w = 0; w < 4; ++w) v.prev_wheel_comp[w] = v.last_wheel_comp[w];

            if (is_buggy && local_auth) {
                if (v.controls.reverse_gear != v.prev_rev_gear || v.controls.low_range != v.prev_low_range) {
                    v.sfx_oneshot_mask |= kSfxEvtGearShift;
                }
                v.prev_rev_gear = v.controls.reverse_gear;
                v.prev_low_range = v.controls.low_range;
                const uint8_t cur_vgear = (v.controls.reverse_gear != 0u) ? 0u
                    : ((v.current_speed_mps < 6.5f) ? 1u
                    : ((v.current_speed_mps < 14.0f) ? 2u
                    : ((v.current_speed_mps < 22.0f) ? 3u : 4u)));
                if (cur_vgear != v.prev_buggy_vgear && v.controls.throttle > 0.12f && cur_vgear > 0u && v.prev_buggy_vgear > 0u) {
                    v.sfx_oneshot_mask |= kSfxEvtGearShift;
                }
                v.prev_buggy_vgear = cur_vgear;
            }

            if (is_skidsteer) {
                const float drive_signed = v.controls.reverse_gear ? -v.controls.throttle : v.controls.throttle;
                if (v.op.step_cab_mechanisms(drive_signed, v.controls.steer,
                                             v.controls.actuator_cmd[0], v.controls.actuator_cmd[1],
                                             maxf(v.controls.brake, v.controls.handbrake), dt)) {
                    v.sfx_oneshot_mask |= kSfxEvtWiperSweep;
                }
            }

            if (local_auth) {
                const float t_tgt = (is_skidsteer && v.op.hydraulics_interlocked) ? 0.0f : v.controls.throttle;
                const float b_tgt = (is_skidsteer && v.op.hydraulics_interlocked) ? 1.0f : v.controls.brake;
                const float s_tgt = (is_skidsteer && v.op.hydraulics_interlocked) ? 0.0f : v.controls.steer;
                auto ramp_axis = [&](float cur, float tgt, float rise_s) -> float {
                    if (rise_s <= 0.01f) return tgt;
                    return exp_smooth(cur, tgt, (1.0f / rise_s) * 2.4f, dt);
                };
                v.smooth_throttle = ramp_axis(v.smooth_throttle, t_tgt, v.undercarriage.throttle_rise_s);
                v.smooth_brake    = ramp_axis(v.smooth_brake,    b_tgt, v.undercarriage.brake_rise_s);
                v.smooth_steer    = ramp_axis(v.smooth_steer,    s_tgt, v.undercarriage.steer_rise_s);
            } else {
                // Smooth velocity dead-reckoning + render pose smoothing for remote MP proxies
                v.pos.x += v.vel.x * dt;
                v.pos.y += v.vel.y * dt;
                v.pos.z += v.vel.z * dt;
                v.vel = v.vel * clampf(1.0f - 0.5f * dt, 0.85f, 1.0f);
                if (length_sq(v.pos - v.render_pos) > 12.25f) {
                    v.snap_render_pose();
                } else {
                    const float rk = 1.0f - expf_fast(-16.0f * dt);
                    v.render_pos = lerp_vec3d(v.render_pos, v.pos, rk);
                    v.render_rot = quat_nlerp(v.render_rot, v.rot, rk);
                    const Vec3 rfwd = quat_to_mat3(v.render_rot).forward();
                    v.render_yaw = atan2f_fast(rfwd.x, rfwd.z);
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
                    if (absf(inst_rate) > 0.02f) {
                        v.remote_hyd_rate[ha] = clampf(inst_rate, -2.5f, 2.5f);
                    } else {
                        v.remote_hyd_rate[ha] = exp_smooth(v.remote_hyd_rate[ha], 0.0f, 9.0f, dt);
                    }
                }
            }
        }

        // Phase B: 120 Hz fixed-timestep ground physics + smooth obstacle/V2V deflection
        fixed_accum_s = minf(fixed_accum_s + dt, kFixedStepS * 6.0f);
        uint32_t substeps = 0u;
        while (fixed_accum_s >= kFixedStepS - 1e-5f && substeps < 6u) {
            fixed_accum_s = maxf(0.0f, fixed_accum_s - kFixedStepS);
            ++substeps;
            step_ground_fixed_substep(kFixedStepS, terrain_fn, water_fn, world_ctx, frame_max_impact);
        }
        last_interp_alpha = clampf(fixed_accum_s / kFixedStepS, 0.0f, 1.0f);

        // Phase C: Render-alpha pose interpolation, digging, animations, audio, Jolt dirty check & 30 Hz MP broadcast
        for (uint32_t i = 0; i < kMaxActiveVehicles; ++i) {
            auto& v = vehicles[i];
            if (!v.active || v.blueprint_idx >= blueprint_count) continue;
            const auto& bp = blueprints[v.blueprint_idx];
            if (bp.undercarriage.locomotion_kind == DT_VF_LOCO_EXTERNAL) continue;

            const bool local_auth = (v.auth.active_controller() == local_player_slot);
            const bool is_skidsteer = cstr_eq(bp.id, "dt_skidsteer_compact");
            const bool is_buggy = cstr_eq(bp.id, "dt_buggy_maverick");

            DriveControls eff_ctrl{};
            UndercarriageSpec eff_uc{};
            float payload_kg = 0.0f;
            Vec3 eff_com_local{};
            build_ground_substep_params(v, bp, local_auth, eff_ctrl, eff_uc, payload_kg, eff_com_local);
            const Mat3 basis = quat_to_mat3(v.rot);

            if (local_auth) {
                // Exact Dirt Town fixed-step alpha pose interpolation -> buttery 60..240 Hz visual motion!
                v.render_pos = lerp_vec3d(v.prev_pos, v.pos, last_interp_alpha);
                v.render_rot = quat_nlerp(v.prev_rot, v.rot, last_interp_alpha);
                const Vec3 rfwd = quat_to_mat3(v.render_rot).forward();
                v.render_yaw = atan2f_fast(rfwd.x, rfwd.z);

                if (is_skidsteer) {
                    const float accel_y = (v.vel.y - frame_prev_vel_y[i]) / dt;
                    v.op.step_seat_suspension(accel_y, dt);
                }
                if (frame_max_impact[i] > 2.6f && v.impact_sfx_cooldown_s <= 0.0f) {
                    v.sfx_oneshot_mask |= kSfxEvtChassisImpact;
                    v.impact_sfx_cooldown_s = 0.28f;
                }
                if (is_skidsteer && v.last_tool_dig_load > 0.35f && frame_prev_dig[i] <= 0.05f
                    && (eff_ctrl.actuator_cmd[0] < -0.1f || v.vel.y < -0.8f)) {
                    v.sfx_oneshot_mask |= kSfxEvtBucketSlam;
                }
            }

            // Vanilla-like 5-point bucket cutting-edge digging, back-drag grading, and 3-point world-pitch pouring (20 Hz)
            if (is_skidsteer && local_auth && ((v.pose.module_mask & 0x04u) != 0u) && ((sim_tick + i) % 3u == 0u)) {
                const float v_fwd_now = dot(v.vel, basis.forward());
                const float cap_m3 = (bp.collision.cutting_edge.enabled && bp.collision.cutting_edge.bucket_capacity_m3 > 0.05f)
                    ? bp.collision.cutting_edge.bucket_capacity_m3
                    : 0.38f;
                const float bkt_pitch = v.last_has_cutting_edge ? v.last_bucket_world_pitch_rad
                                                                : (v.anim.actuator_val[1] - v.anim.actuator_val[0]);
                const bool edge_engaged = (v.last_tool_contact_pen_m > 0.008f);
                const bool scoop_angle = (bkt_pitch >= -0.32f && bkt_pitch <= 0.38f);
                const bool active_scoop = edge_engaged && scoop_angle
                    && (v_fwd_now > 0.12f || eff_ctrl.actuator_cmd[1] < -0.10f || eff_ctrl.actuator_cmd[0] < -0.10f);
                const bool active_backdrag = edge_engaged && !active_scoop
                    && (v_fwd_now < -0.15f) && (bkt_pitch >= -0.05f && bkt_pitch <= 0.95f);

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
                            // Fill cleanly up to rated capacity; never pump overflow into narrow spikes in front of the lip!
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
                        // Wide natural angle-of-repose pour across left/right bucket thirds (smooth mound, never narrow cones)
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

            if (is_buggy && local_auth) {
                float max_comp_rate = 0.0f;
                float max_comp_val = 0.0f;
                bool any_rebound = false;
                for (int w = 0; w < 4; ++w) {
                    const float rate = (v.last_wheel_comp[w] - v.prev_wheel_comp[w]) / dt;
                    if (rate > max_comp_rate) max_comp_rate = rate;
                    if (v.last_wheel_comp[w] > max_comp_val) max_comp_val = v.last_wheel_comp[w];
                    if (v.prev_wheel_comp[w] > 0.25f && v.last_wheel_comp[w] <= 0.02f) any_rebound = true;
                }
                if (max_comp_val > 0.90f && max_comp_rate > 1.8f) {
                    v.sfx_oneshot_mask |= kSfxEvtSuspBottomOut;
                } else if (max_comp_rate > 2.4f) {
                    v.sfx_oneshot_mask |= kSfxEvtSuspCompress;
                }
                if (any_rebound && v.current_speed_mps > 5.0f) {
                    v.sfx_oneshot_mask |= kSfxEvtSuspRebound;
                }
            }

            const auto& loco = v.last_loco;
            v.last_gravel_scrub = loco.gravel_scrub;
            v.last_lateral_skid = loco.lateral_skid;
            v.current_speed_mps = length(v.vel);
            const Vec3 fwd = basis.forward();
            v.yaw = atan2f_fast(fwd.x, fwd.z);

            AnimInputSignals asig{};
            asig.wheel_speed_l = loco.wheel_speed_l;
            asig.wheel_speed_r = loco.wheel_speed_r;
            asig.steer_rad = loco.steer_rad;
            asig.live_wheel_radius_m = v.undercarriage.wheel_radius_m;
            for (int w = 0; w < 4; ++w) asig.susp_comp[w] = v.last_wheel_comp[w];
            for (uint32_t a = 0; a < kMaxActuators; ++a) {
                asig.actuator_cmd[a] = local_auth ? eff_ctrl.actuator_cmd[a] : 0.0f;
            }
            asig.speed_norm = clampf(v.current_speed_mps / maxf(v.undercarriage.max_speed_mps, 1.0f), 0.0f, 1.0f);
            asig.sling_pull_local = v.chain.sling_pull_local;

            const float prev_boost = v.last_boost_norm;
            const float rpm_span = maxf(100.0f, bp.redline_rpm - bp.idle_rpm);
            const float combined_load = clampf(maxf(loco.effective_load, v.anim.hydraulic_load_out), 0.0f, 1.0f);
            if (v.audio_voice_handle != 0u) {
                DtEngineVoiceInput ein{};
                ein.dt = dt;
                ein.throttle = v.engine_flooded ? 0.0f : clampf(maxf(eff_ctrl.throttle, v.anim.hydraulic_load_out * 0.65f), 0.0f, 1.0f);
                ein.brake = local_auth ? eff_ctrl.brake : 0.0f;
                ein.external_load = combined_load;
                ein.surface_gravel = loco.gravel_scrub;
                ein.world_pos[0] = static_cast<float>(v.pos.x);
                ein.world_pos[1] = static_cast<float>(v.pos.y);
                ein.world_pos[2] = static_cast<float>(v.pos.z);
                ein.override_rpm = (!local_auth && v.current_rpm > 1.0f) ? v.current_rpm : 0.0f;
                const float contact_spd = (v.was_grounded != 0u)
                    ? maxf(v.current_speed_mps, 0.5f * (absf(loco.wheel_speed_l) + absf(loco.wheel_speed_r)))
                    : v.current_speed_mps;
                ein.override_speed_mps = contact_spd;
                ein.gear_mode = local_auth
                    ? (eff_ctrl.reverse_gear ? 3u : (eff_ctrl.low_range ? 1u : 2u))
                    : static_cast<uint32_t>(v.net_gear <= 3u ? v.net_gear : 2u);
                const bool local_player_seated = (v.auth.find_player_seat(local_player_slot) >= 0);
                ein.cab_camera = (local_player_seated && v.cab_camera) ? 1u : 0u;
                ein.running_hint = local_auth ? (v.engine_flooded ? 0u : 1u) : ((v.net_flags & 1u) ? 1u : 0u);
                ein.active = 1u;
                ein.contact_kind = infer_engine_contact_kind(v.undercarriage, bp.default_contact_kind);
                audio.update(v.audio_voice_handle, ein);

                DtEngineVoiceTelemetry etel{};
                if (audio.read_telemetry(v.audio_voice_handle, etel)) {
                    if (local_auth || v.current_rpm <= 1.0f) v.current_rpm = etel.rpm;
                    asig.engine_rpm_norm = clampf((v.current_rpm - bp.idle_rpm) / rpm_span, 0.0f, 1.0f);
                    asig.boost_norm = clampf(etel.boost_psi / 22.0f, 0.0f, 1.0f);
                }
            } else {
                if (local_auth) {
                    const float target_rpm = v.engine_flooded
                        ? 0.0f
                        : lerpf(bp.idle_rpm, bp.redline_rpm * 0.92f,
                                clampf(maxf(eff_ctrl.throttle * 0.75f + asig.speed_norm * 0.35f,
                                            v.anim.hydraulic_load_out * 0.55f), 0.0f, 1.0f));
                    v.current_rpm = exp_smooth(v.current_rpm, target_rpm, 6.0f, dt);
                }
                asig.engine_rpm_norm = clampf((v.current_rpm - bp.idle_rpm) / rpm_span, 0.0f, 1.0f);
                asig.boost_norm = clampf(v.controls.throttle * asig.engine_rpm_norm, 0.0f, 1.0f);
            }
            v.last_boost_norm = asig.boost_norm;
            if (is_buggy && local_auth && v.audio_voice_handle == 0u
                && prev_boost > 0.35f && v.controls.throttle < 0.08f && asig.boost_norm < prev_boost - 0.04f) {
                v.sfx_oneshot_mask |= kSfxEvtTurboBov;
            }

            const float lift_before = v.anim.actuator_val[0];
            const float tilt_before = v.anim.actuator_val[1];
            v.anim.step_and_apply(bp.anim_rig, bp.arrangement, asig, dt, v.pose);

            v.hyd_relief_active = 0u;
            if (is_skidsteer) {
                const float lift_after = v.anim.actuator_val[0];
                const float dlift = lift_after - lift_before;
                if (local_auth && v.op.auto_level != 0u && absf(eff_ctrl.actuator_cmd[1]) < 0.05f && absf(dlift) > 1e-5f) {
                    v.anim.actuator_val[1] = clampf(
                        v.anim.actuator_val[1] + dlift,
                        bp.anim_rig.actuators[1].min_val,
                        bp.anim_rig.actuators[1].max_val
                    );
                    const uint32_t p_qa = 6u;
                    if (p_qa < bp.arrangement.part_count) {
                        v.pose.local_delta[p_qa].rot = quat_from_axis_angle({1.0f, 0.0f, 0.0f}, v.anim.actuator_val[1]);
                    }
                }
                if (local_auth) {
                    const bool boom_at_hi = (lift_after >= bp.anim_rig.actuators[0].max_val - 0.004f) && (eff_ctrl.actuator_cmd[0] > 0.1f);
                    const bool boom_at_lo = (lift_after <= bp.anim_rig.actuators[0].min_val + 0.004f) && (eff_ctrl.actuator_cmd[0] < -0.1f);
                    const bool tilt_at_hi = (v.anim.actuator_val[1] >= bp.anim_rig.actuators[1].max_val - 0.004f) && (eff_ctrl.actuator_cmd[1] > 0.1f);
                    const bool tilt_at_lo = (v.anim.actuator_val[1] <= bp.anim_rig.actuators[1].min_val + 0.004f) && (eff_ctrl.actuator_cmd[1] < -0.1f);
                    if (boom_at_hi || boom_at_lo || tilt_at_hi || tilt_at_lo) {
                        v.hyd_relief_active = 1u;
                        const bool just_hit_boom = (absf(lift_before - lift_after) > 1e-4f) && (boom_at_hi || boom_at_lo);
                        const bool just_hit_tilt = (absf(tilt_before - v.anim.actuator_val[1]) > 1e-4f) && (tilt_at_hi || tilt_at_lo);
                        if (just_hit_boom || just_hit_tilt) v.sfx_oneshot_mask |= kSfxEvtBucketClonk;
                    }
                }
                v.op.prev_lift_rad = v.anim.actuator_val[0];
                apply_skidsteer_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.anim.actuator_val[1], v.op, v.pose);
                apply_undercarriage_visuals(v, bp);
            } else if (is_buggy) {
                apply_buggy_suspension_pose(
                    bp.arrangement, v.last_wheel_comp, v.pose,
                    loco.steer_rad, asig.speed_norm, eff_ctrl.throttle,
                    local_auth ? eff_ctrl.reverse_gear : (v.net_gear == 3u ? 1u : 0u),
                    local_auth ? eff_ctrl.low_range : (v.net_gear == 1u ? 1u : 0u),
                    vehicle_wheel_visual_scale(v, bp));
                apply_undercarriage_visuals(v, bp);
            }

            {
                bool moved = false;
                for (uint32_t a = 0u; a < bp.anim_rig.actuator_count && a < 3u; ++a) {
                    if (absf(v.anim.actuator_val[a] - v.last_jolt_actuators[a]) > 0.035f) {
                        moved = true;
                        break;
                    }
                }
                if (!moved) {
                    for (int w = 0; w < 4; ++w) {
                        if (absf(v.last_wheel_comp[w] - v.last_jolt_wheel_comp[w]) > 0.14f) {
                            moved = true;
                            break;
                        }
                    }
                }
                if (moved && (sim_tick - v.last_jolt_rebuild_tick) >= 3u) {
                    v.jolt_shapes_dirty = 1u;
                    v.last_jolt_rebuild_tick = sim_tick;
                    for (uint32_t a = 0u; a < kMaxActuators; ++a) v.last_jolt_actuators[a] = v.anim.actuator_val[a];
                    for (int w = 0; w < 4; ++w) v.last_jolt_wheel_comp[w] = v.last_wheel_comp[w];
                }
            }

            v.chain.ext_force_world = {};
            v.chain.ext_torque_world = {};

            if (local_auth && net_send_fn && ((sim_tick + i) & 1u) == 0u) {
                emit_state_packet(v, loco.steer_rad, loco.wheel_speed_l, loco.wheel_speed_r);
            }
        }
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
            for (uint32_t a = 0; a < kMaxActuators; ++a) rec.actuators[a] = v.anim.actuator_val[a];
            for (uint32_t c = 0; c < kMaxPaintAreas; ++c) {
                rec.paint_rgb8[c][0] = float_to_u8_color(v.paint.colors[c].r);
                rec.paint_rgb8[c][1] = float_to_u8_color(v.paint.colors[c].g);
                rec.paint_rgb8[c][2] = float_to_u8_color(v.paint.colors[c].b);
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
            v.snap_render_pose();
            v.last_ground_y = live_gy;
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
            for (uint32_t a = 0; a < kMaxActuators; ++a) {
                if (a < bp.anim_rig.actuator_count) {
                    v.anim.actuator_val[a] = clampf(
                        rec.actuators[a], bp.anim_rig.actuators[a].min_val, bp.anim_rig.actuators[a].max_val);
                } else {
                    v.anim.actuator_val[a] = 0.0f;
                }
            }
            // Restore persisted operator states (or legacy door_open_target from actuator_val[2])!
            if ((rec.op_packed_bits & kVfOpPackedValid) != 0u) {
                apply_operator_bits_to_vehicle(v, bp, rec.op_packed_bits);
            } else if (cstr_eq(bp.id, "dt_skidsteer_compact")) {
                v.op.door_open_target = (v.anim.actuator_val[2] > 0.35f) ? 1u : 0u;
            }
            // Re-evaluate articulated rig & specialized kinematics immediately so Jolt shapes, coaxial rods & hooks match!
            AnimInputSignals rest_sig{};
            rest_sig.live_wheel_radius_m = v.undercarriage.wheel_radius_m;
            v.anim.step_and_apply(bp.anim_rig, bp.arrangement, rest_sig, 1.0f / 60.0f, v.pose);
            if (cstr_eq(bp.id, "dt_skidsteer_compact")) {
                apply_skidsteer_articulation_pose(bp.arrangement, v.anim.actuator_val[0], v.anim.actuator_val[1], v.op, v.pose);
            } else if (cstr_eq(bp.id, "dt_buggy_maverick")) {
                apply_buggy_suspension_pose(bp.arrangement, v.last_wheel_comp, v.pose, 0.0f, 0.0f, 0.0f, 0u, 0u,
                                            vehicle_wheel_visual_scale(v, bp));
            }
            apply_undercarriage_visuals(v, bp);
            for (uint32_t a = 0u; a < kMaxActuators; ++a) {
                v.last_jolt_actuators[a] = v.anim.actuator_val[a];
                v.prev_net_actuators[a] = v.anim.actuator_val[a];
            }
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

} // namespace dt_vf
