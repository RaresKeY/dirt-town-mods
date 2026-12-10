#pragma once
/* Dirt Town Vehicle Framework — Hierarchical Vehicle Arrangement (vf_arrangement.h)
 *
 * Defines a 64-part hierarchical assembly tree per vehicle (compatible with QH4M v2 and
 * future Skidsteer / Buggy articulated rigs), modular visibility/attachment slots,
 * DAG acyclicity validation (matching Bend law Vf.arrangement_is_acyclic), and
 * single-pass topological forward kinematics so anchors on moving parts (buckets, lift arms,
 * steering wheels, doors, rotor heads, belly hooks) stay locked to their owning part.
 */

#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kMaxPartsPerVehicle = 64u;
constexpr uint32_t kMaxSeatsPerVehicle = 4u;
constexpr uint32_t kMaxCamerasPerVehicle = 4u;
constexpr uint32_t kMaxExclusiveModuleSets = 4u;

enum class MeshPackFormat : uint8_t {
    StockDonor = 0u,
    Qh4mV2 = 1u,
};

enum MaterialRenderFlags : uint8_t {
    kMatFlagNone = 0u,
    kMatFlagPaintable = 1u << 0,
    kMatFlagGlass = 1u << 1,
    kMatFlagEmissiveHeadlight = 1u << 2,
    kMatFlagEmissiveBeacon = 1u << 3,
    kMatFlagRubber = 1u << 4,
    kMatFlagTrackSteel = 1u << 5,
};

struct MeshAssetDesc {
    MeshPackFormat format;
    uint8_t pad[3];
    char asset_path[96]; /* Relative to mod assets/ (e.g. "assets/skidsteer.qh4m" or "assets/buggy.glb") */
};

enum class PartRole : uint8_t {
    Chassis = 0u,
    Cabin = 1u,
    Door = 2u,
    Boom = 3u,
    Stick = 4u,
    Bucket = 5u,
    Blade = 6u,
    Wheel = 7u,
    TrackShoe = 8u,
    TrackRoller = 9u,
    MainRotor = 10u,
    TailRotor = 11u,
    SteeringWheel = 12u,
    GaugeNeedle = 13u,
    Light = 14u,
    HookRing = 15u,
    Exhaust = 16u,
    SuspensionArm = 17u,
    QuickAttach = 18u,
    Custom = 19u,
};

struct PartDef {
    char name[32];
    int32_t parent_idx;     /* -1 for root (idx 0); must satisfy parent_idx < idx for topological DAG */
    PartRole role;
    uint8_t paint_area;     /* 0..7 paint slot, or 0xFF = unpainted */
    uint8_t modular_group;  /* 0 = always visible, 1..7 = toggleable module / attachment group */
    uint8_t default_visible;
    uint32_t submesh_hash;  /* Optional FNV-1a hash of submesh inside blueprint MeshAssetDesc */
    uint8_t material_flags; /* MaterialRenderFlags bitmask */
    uint8_t pad_part[3];
    Vec3 rest_pos;
    Quat rest_rot;
    Vec3 rest_scale;
};

struct SeatIkDef {
    char anim_clip[32]{};
    uint8_t left_hand_part = 0xFFu;
    uint8_t right_hand_part = 0xFFu;
    uint8_t left_foot_part = 0xFFu;
    uint8_t right_foot_part = 0xFFu;
    uint8_t steering_wheel_part = 0xFFu;
    Vec3 left_hand_offset{};
    Vec3 right_hand_offset{};
    Vec3 left_foot_offset{};
    Vec3 right_foot_offset{};
    Vec3 steering_wheel_axis{0.0f, 0.0f, 1.0f};
    float steering_wheel_radius = 0.18f;
    Vec3 elbow_pole_l{};
    Vec3 elbow_pole_r{};
    Vec3 knee_pole_l{};
    Vec3 knee_pole_r{};
    bool configured = false;
    // Optional explicit grip-back & bar-radius overrides (zero = derive from shoulder vector / default radius)
    Vec3 grip_back_l{};
    Vec3 grip_back_r{};
    float grip_radius_m = 0.0f;
};

struct SeatDef {
    char name[24];
    int32_t parent_part_idx;
    Vec3 local_pos;
    Vec3 exit_offset;
    uint8_t is_driver;
    uint8_t hide_avatar_in_cab;
    uint8_t hide_head_only_in_cab;
    uint8_t pad;
    SeatIkDef ik{};
};

struct CameraRigDef {
    char name[24];
    int32_t parent_part_idx;
    Vec3 local_pos;
    float fov_deg;
    float chase_dist_m;
    float chase_height_m;
    uint8_t is_cab;
    uint8_t pad[3];
    float max_look_yaw_rad = 0.0f;    /* 0 = use default look yaw clamp; e.g. TX240 sets 2.5307 rad (145 deg) */
    float work_yaw_offset_rad = 0.0f; /* Optional yaw offset for mounted work cameras (e.g. TX240 trench_work) */
    bool apply_seat_heave = false;    /* Apply air-ride cab seat vertical heave to eye position */
    bool is_rear_cam = false;         /* Rear-facing mounted camera (+pi yaw flip) */
};
using CameraDef = CameraRigDef;

// Declarative vehicle capabilities & subsystem metadata (POD, zero-safe defaults for .bss / clear_blueprint).
enum VehicleCapBits : uint32_t {
    kCapNone          = 0u,
    kCapCabDoor       = 1u << 0,
    kCapBicsInterlock = 1u << 1,
    kCapWiper         = 1u << 2,
    kCapAirRideSeat   = 1u << 3,
    kCapCabLift       = 1u << 4,
    kCapSpeedRanges   = 1u << 5,
    kCapTyrePressure  = 1u << 6,
    kCapBoomFloat     = 1u << 7,
    kCapDepthHold     = 1u << 8,
    kCapAutoLevel     = 1u << 9,
    kCapQuickAttach   = 1u << 10,
    kCapRoofLightbar  = 1u << 11,
    kCapWinch         = 1u << 12,
    kCapExcavation    = 1u << 13,
    kCapTreeFelling   = 1u << 14,
    kCapCabDisplays   = 1u << 15,
    kCapAckermann     = 1u << 16,
    kCapSmartCreep    = 1u << 17,
    kCapAutoGearSfx   = 1u << 18,
    kCapSuspSfx       = 1u << 19,
    kCapBeacon        = 1u << 20,
};

struct VehicleMetaDef {
    char short_title[28]{};
    char pack_slug[32]{};
    char audio_toml_rel[64]{};
    uint32_t cap_flags = 0u;

    bool has_cap(uint32_t bit) const { return (cap_flags & bit) != 0u; }
};

struct SpeedRangeConfig {
    uint8_t count = 0u;
    uint8_t default_idx = 0u;
    float scales[3]{1.0f, 1.0f, 1.0f};
    float smart_creep_min_scale = 1.0f;
    float smart_creep_load_start = 0.35f;
    float pivot_range_bias = 0.15f;
    float pivot_range_min = 0.45f;

    float scale_for(uint8_t idx) const {
        if (count == 0u) return 1.0f;
        const uint8_t lim = (count > 3u) ? 3u : count;
        const uint8_t clamped = (idx < lim) ? idx : ((default_idx < lim) ? default_idx : 0u);
        const float s = scales[clamped];
        return (isfinite_f(s) && s > 0.0f) ? s : 1.0f;
    }
};

struct CabLiftDef {
    bool enabled = false;
    uint8_t cab_part_idx = 0xFFu;
    float max_elev_m = 0.0f;
    float rate_mps = 0.45f;
    float hyd_load_weight = 0.25f;
    bool require_interlock_clear = true;
};

struct PowertrainAudioProfile {
    float idle_rpm = 0.0f;
    float engage_rpm = 0.0f;
    float redline_rpm = 0.0f;
    float load_rpm_surge = 0.0f;
    float max_boost_psi = 22.0f;
    float steer_throttle_weight = 0.0f;
    float hyd_throttle_weight = 0.65f;
    float tool_throttle_weight = 0.85f;
    uint8_t virtual_gear_count = 0u;
    float virtual_gear_speeds_mps[4]{};
    bool has_bov = false;
};

struct CoaxialCylinderDef {
    uint8_t anchor_a_part = 0u;
    Vec3 anchor_a_local{};
    uint8_t anchor_b_part = 0u;
    Vec3 anchor_b_local{};
    uint8_t barrel_part_idx = 0xFFu;
    uint8_t rod_part_idx = 0xFFu;
    Vec3 rod_base_local{};
    float axis_sign = 1.0f;
    float barrel_len_m = 1.0f;
    float rod_len_m = 1.0f;
};

struct CabDisplayPanelDef {
    uint8_t parent_part_idx = 0xFFu;
    float redline_rpm = 2600.0f;
    bool has_right_digital = false;
    bool has_left_analog = false;
    Vec3 right_origin{}, right_right{}, right_up{}, right_fwd{};
    Vec3 left_origin{}, left_right{}, left_up{}, left_fwd{};
};

struct ArrangementDef {
    PartDef parts[kMaxPartsPerVehicle];
    uint32_t part_count;
    SeatDef seats[kMaxSeatsPerVehicle];
    uint32_t seat_count;
    CameraRigDef cameras[kMaxCamerasPerVehicle];
    uint32_t camera_count;
    MeshAssetDesc mesh_asset;
    uint8_t default_module_mask; /* Bitmask for modular_group 1..7 visibility */
    uint8_t exclusive_module_masks[kMaxExclusiveModuleSets]; /* Mutually-exclusive Quick-Attach groups (XOR) */
    uint8_t exclusive_mask_count;
    uint8_t pad_arr[2];

    bool add_exclusive_module_set(uint8_t group_bitmask) {
        if (exclusive_mask_count >= kMaxExclusiveModuleSets) return false;
        const uint8_t clean = static_cast<uint8_t>(group_bitmask & 0xFEu); /* groups 1..7 only */
        if (clean == 0u) return false;
        exclusive_module_masks[exclusive_mask_count++] = clean;
        return true;
    }

    int32_t add_part(const char* name, int32_t parent_idx, PartRole role,
                     Vec3 pos, Quat rot = quat_identity(), uint8_t paint_area = 0u,
                     uint8_t modular_group = 0u, uint8_t visible = 1u,
                     uint8_t material_flags = kMatFlagPaintable) {
        if (part_count >= kMaxPartsPerVehicle) return -1;
        const int32_t idx = static_cast<int32_t>(part_count);
        if (idx == 0 && parent_idx != -1) return -1;
        if (idx > 0 && (parent_idx < 0 || parent_idx >= idx)) return -1;
        auto& p = parts[part_count++];
        cstr_copy(p.name, sizeof(p.name), name);
        p.parent_idx = parent_idx;
        p.role = role;
        p.paint_area = paint_area;
        p.modular_group = modular_group;
        p.default_visible = visible;
        p.submesh_hash = fnv1a_str(name);
        p.material_flags = material_flags;
        p.rest_pos = pos;
        p.rest_rot = quat_normalize(rot);
        p.rest_scale = {1.0f, 1.0f, 1.0f};
        return idx;
    }

    int32_t find_part(const char* name) const {
        for (uint32_t i = 0; i < part_count; ++i) {
            if (cstr_eq(parts[i].name, name)) return static_cast<int32_t>(i);
        }
        return -1;
    }

    bool add_seat(const char* name, int32_t parent_part, Vec3 pos, Vec3 exit_off, bool is_driver,
                  bool hide_cab = true, bool hide_head_only = false) {
        if (seat_count >= kMaxSeatsPerVehicle) return false;
        if (parent_part < 0 || static_cast<uint32_t>(parent_part) >= part_count) return false;
        auto& s = seats[seat_count++];
        cstr_copy(s.name, sizeof(s.name), name);
        s.parent_part_idx = parent_part;
        s.local_pos = pos;
        s.exit_offset = exit_off;
        s.is_driver = is_driver ? 1u : 0u;
        s.hide_avatar_in_cab = hide_cab ? 1u : 0u;
        s.hide_head_only_in_cab = hide_head_only ? 1u : 0u;
        s.pad = 0u;
        s.ik = SeatIkDef{};
        return true;
    }

    bool add_camera(const char* name, int32_t parent_part, Vec3 pos, float fov, float chase_d, float chase_h, bool is_cab,
                    float max_look_yaw_rad = 0.0f, float work_yaw_offset_rad = 0.0f,
                    bool apply_seat_heave = false, bool is_rear_cam = false) {
        if (camera_count >= kMaxCamerasPerVehicle) return false;
        if (parent_part < 0 || static_cast<uint32_t>(parent_part) >= part_count) return false;
        auto& c = cameras[camera_count++];
        cstr_copy(c.name, sizeof(c.name), name);
        c.parent_part_idx = parent_part;
        c.local_pos = pos;
        c.fov_deg = clampf(fov, 45.0f, 110.0f);
        c.chase_dist_m = chase_d;
        c.chase_height_m = chase_h;
        c.is_cab = is_cab ? 1u : 0u;
        c.pad[0] = 0u;
        c.pad[1] = 0u;
        c.pad[2] = 0u;
        c.max_look_yaw_rad = max_look_yaw_rad;
        c.work_yaw_offset_rad = work_yaw_offset_rad;
        c.apply_seat_heave = apply_seat_heave;
        c.is_rear_cam = is_rear_cam;
        return true;
    }

    /* Strictly verifies topological DAG acyclicity, root invariant, and seat/camera anchor bounds. */
    bool validate() const {
        if (part_count == 0u || part_count > kMaxPartsPerVehicle) return false;
        if (exclusive_mask_count > kMaxExclusiveModuleSets) return false;
        if (parts[0].parent_idx != -1) return false;
        for (uint32_t i = 0u; i < part_count; ++i) {
            if (i > 0u && (parts[i].parent_idx < 0 || static_cast<uint32_t>(parts[i].parent_idx) >= i))
                return false;
            if (parts[i].modular_group > 7u) return false;
            if (parts[i].paint_area >= 8u && parts[i].paint_area != 0xFFu) return false;
        }
        if (seat_count > kMaxSeatsPerVehicle || camera_count > kMaxCamerasPerVehicle) return false;
        for (uint32_t i = 0; i < seat_count; ++i) {
            if (seats[i].parent_part_idx < 0 || static_cast<uint32_t>(seats[i].parent_part_idx) >= part_count)
                return false;
            if (seats[i].ik.configured) {
                const auto& ik = seats[i].ik;
                if (ik.left_hand_part != 0xFFu && ik.left_hand_part >= part_count) return false;
                if (ik.right_hand_part != 0xFFu && ik.right_hand_part >= part_count) return false;
                if (ik.left_foot_part != 0xFFu && ik.left_foot_part >= part_count) return false;
                if (ik.right_foot_part != 0xFFu && ik.right_foot_part >= part_count) return false;
                if (ik.steering_wheel_part != 0xFFu && ik.steering_wheel_part >= part_count) return false;
            }
        }
        for (uint32_t i = 0; i < camera_count; ++i) {
            if (cameras[i].parent_part_idx < 0 || static_cast<uint32_t>(cameras[i].parent_part_idx) >= part_count)
                return false;
        }
        return true;
    }
};

/* Per-instance evaluated pose state (vehicle-local space for every articulated part). */
struct ArrangementPose {
    Transform local_delta[kMaxPartsPerVehicle];  /* Animated offset applied on top of rest pose */
    Transform model_space[kMaxPartsPerVehicle];  /* Evaluated transform relative to vehicle root */
    uint8_t visible[kMaxPartsPerVehicle];
    uint8_t module_mask;

    void reset(const ArrangementDef& def) {
        for (uint32_t i = 0; i < kMaxPartsPerVehicle; ++i) {
            local_delta[i] = Transform{};
            model_space[i] = Transform{};
            visible[i] = (i < def.part_count) ? def.parts[i].default_visible : 0u;
        }
        apply_module_mask(def, def.default_module_mask);
        evaluate(def);
    }

    /* Synchronize visible[] with an authoritative module_mask (used on reset, MP 0xF3, and VFSV load). */
    void apply_module_mask(const ArrangementDef& def, uint8_t mask) {
        mask = static_cast<uint8_t>(mask & 0xFEu); // Bit 0 is reserved for always-visible base parts
        // Enforce mutual exclusivity invariant on any exclusive Quick-Attach set: keep lowest set bit.
        for (uint32_t e = 0; e < def.exclusive_mask_count && e < kMaxExclusiveModuleSets; ++e) {
            const uint8_t ex = def.exclusive_module_masks[e];
            const uint8_t active = static_cast<uint8_t>(mask & ex);
            if (active != 0u && (active & static_cast<uint8_t>(active - 1u)) != 0u) {
                const uint8_t lowest = static_cast<uint8_t>(active & static_cast<uint8_t>(0u - active));
                mask = static_cast<uint8_t>((mask & ~ex) | lowest);
            }
        }
        module_mask = mask;
        for (uint32_t i = 0; i < def.part_count && i < kMaxPartsPerVehicle; ++i) {
            const uint8_t grp = def.parts[i].modular_group;
            if (grp == 0u) {
                visible[i] = def.parts[i].default_visible;
            } else if (grp <= 7u) {
                visible[i] = ((module_mask & static_cast<uint8_t>(1u << grp)) != 0u) ? 1u : 0u;
            }
        }
    }

    void set_module_group_visible(const ArrangementDef& def, uint8_t group, bool on) {
        if (group == 0u || group > 7u) return;
        uint8_t next_mask = module_mask;
        const uint8_t bit = static_cast<uint8_t>(1u << group);
        if (on) {
            for (uint32_t e = 0; e < def.exclusive_mask_count && e < kMaxExclusiveModuleSets; ++e) {
                if ((def.exclusive_module_masks[e] & bit) != 0u) {
                    next_mask = static_cast<uint8_t>(next_mask & ~def.exclusive_module_masks[e]);
                }
            }
            next_mask = static_cast<uint8_t>(next_mask | bit);
        } else {
            next_mask = static_cast<uint8_t>(next_mask & ~bit);
        }
        apply_module_mask(def, next_mask);
    }

    /* Atomically equip Quick-Attach module group_id, automatically stowing any conflicting group. */
    bool swap_exclusive_group(const ArrangementDef& def, uint8_t group_id) {
        if (group_id == 0u || group_id > 7u) return false;
        set_module_group_visible(def, group_id, true);
        return true;
    }

    /* Single-pass O(N) forward kinematics leveraging parent_idx < i topological invariant. */
    void evaluate(const ArrangementDef& def) {
        for (uint32_t i = 0; i < def.part_count && i < kMaxPartsPerVehicle; ++i) {
            const auto& p = def.parts[i];
            Transform rest{p.rest_pos, p.rest_rot, p.rest_scale};
            Transform animated = combine_transform(rest, local_delta[i]);
            if (p.parent_idx < 0 || static_cast<uint32_t>(p.parent_idx) >= i) {
                model_space[i] = animated;
            } else {
                model_space[i] = combine_transform(model_space[p.parent_idx], animated);
            }
        }
    }

    Vec3 point_in_vehicle_space(uint32_t part_idx, const Vec3& local_pt) const {
        if (part_idx >= kMaxPartsPerVehicle) return local_pt;
        const auto& t = model_space[part_idx];
        const Vec3 scaled{local_pt.x * t.scale.x, local_pt.y * t.scale.y, local_pt.z * t.scale.z};
        return t.pos + quat_rotate(t.rot, scaled);
    }

    Vec3 dir_in_vehicle_space(uint32_t part_idx, const Vec3& local_dir) const {
        if (part_idx >= kMaxPartsPerVehicle) return local_dir;
        return quat_rotate(model_space[part_idx].rot, local_dir);
    }
};

} // namespace dt_vf
