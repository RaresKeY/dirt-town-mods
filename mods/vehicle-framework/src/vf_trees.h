#pragma once
/* Dirt Town Vehicle Framework — Generalized Tree Felling & Log Bucking Subsystem (vf_trees.h)
 *
 * Pure freestanding C++20 header (zero CRT/STL/Win32 dependencies; stack frames << 3584 B)
 * shared 1:1 between vehicle_framework.dll and host ASan+UBSan unit tests.
 *
 * Provides two orthogonal, declarative tree-interaction channels for any custom vehicle mod:
 *   - Channel 1 (Driving / Ramming): Heavy vehicles wake static standing trees on roots when
 *     overlapping an expanded chassis AABB, keep woken rooted Jolt bodies active while pressing
 *     against them, apply bounded low-speed tipping assist impulses and root-tear accumulation,
 *     fell cleanly on tear >= 1.0, and return tactile drag + engine audio load.
 *   - Channel 2 (Powered Tool Cutting & Log Bucking): Articulated cutting tools (rock-trencher
 *     booms, forestry saws, clearing blades) saw standing tree trunks via exact 3D segment-to-
 *     vertical-segment distance (scaling cut time by trunk cross-sectional area), fell with a
 *     directional fall impulse away from the vehicle, and buck felled logs into shorter pieces
 *     (or remove short stubs < 3.0 m) via exact 3D segment-to-segment distance.
 *
 * Safety & multiplayer invariants:
 *   - Strictly fail-closed on multiplayer clients (mp_is_client != 0): never mutates trees.
 *   - Strictly respects terrain_locked for Channel 2 tool cutting and log bucking.
 *   - Zero hardcoded build RVAs: World offsets are supplied at runtime via DtTreeMemoryLayout,
 *     and all native tree/physics operations flow through injectable TreeHostCallbacks.
 */

#include "vf_arrangement.h"
#include "vf_avatar_safety.h"
#include "vf_math.h"
#include <stddef.h>
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kInvalidTreeBodyId    = 0xFFFFFFFFu;
constexpr uint32_t kMaxLiveTreesSanity   = 262144u;
constexpr uint32_t kMaxTreeSpeciesSanity = 1024u;
constexpr float    kMinBuckableLogLenM   = 3.0f;

// ============================================================================
// Declarative Blueprint Capability Specs (Embedded in VehicleBlueprint)
// ============================================================================

struct ToolTreeCutterDef {
    bool    enabled = false;
    uint8_t parent_part_idx = 0u;
    Vec3    start_local{};               /* Cutter start anchor in parent part local space (m) */
    Vec3    end_local{};                 /* Cutter tip anchor in parent part local space (m) */
    float   cut_radius_m = 0.45f;        /* Radial cutting reach around tool segment (m) */
    float   cut_power_m2_per_s = 0.09f;  /* Cross-sectional wood area cut per second (m^2/s) */
    float   max_drag_weight_frac = 0.14f;/* Max opposing drag fraction of vehicle weight while sawing */
    bool    can_buck_logs = true;        /* Allow bucking/removing already-felled logs */
    bool    requires_powered_tool = true;/* Require tool_active (e.g. chain spinning & unlocked) */
};

struct TreeInteractionSpec {
    bool              can_push_trees = false;        /* Channel 1: driving/ramming into standing trees */
    float             min_push_mass_kg = 2500.0f;    /* Minimum vehicle operating mass to push/wake trees */
    float             push_wake_margin_m = 0.50f;    /* Expanded XZ/Y vehicle AABB wake margin (m) */
    float             push_assist_force_n = 0.0f;    /* Optional steady trunk tipping force at chest height (N) */
    float             push_tear_rate_per_s = 0.0f;   /* Optional root-tear rate while persistently pushing (1/s) */
    float             push_drag_weight_frac = 0.18f; /* Tactile chassis drag fraction of vehicle weight */
    ToolTreeCutterDef cutter{};                      /* Channel 2: powered boom / saw / blade cutter */
};

// ============================================================================
// Tree Snapshot & Injectable Host Callbacks
// ============================================================================

struct TreeSnapshot {
    Vec3d    root_pos{};                       /* Standing tree root world position (+0xC0) */
    float    trunk_radius = 0.0f;              /* Effective trunk radius = scale * species.trunk_radius (m) */
    float    height = 0.0f;                    /* Effective tree height  = scale * species.height (m) */
    float    canopy_radius = 0.0f;             /* Effective canopy radius = scale * species.canopy_radius (m) */
    float    root_radius = 0.0f;               /* Effective root radius   = scale * species.root_radius (m) */
    float    scale = 1.0f;                     /* Tree instance uniform scale (+0x04) */
    int32_t  species_idx = -1;                 /* Tree species index (+0x00) */
    uint8_t  standing = 0u;                    /* 1 = standing/rooted, 0 = felled (+0xE0) */
    uint8_t  is_log = 0u;                      /* 1 = crown-shed / bucked log (+0xE1) */
    uint8_t  awake_on_roots = 0u;              /* 1 = woken dynamic on roots (+0x144) */
    uint8_t  local_pushed = 0u;                /* 1 = locally pushed for MP fell broadcast (+0x145) */
    int32_t  root_owner_slot = -1;             /* -1 = local/unclaimed (+0x148) */
    float    log_t0 = 0.0f;                    /* Normalized stem start fraction [0..1] (+0xE4) */
    float    log_t1 = 1.0f;                    /* Normalized stem end fraction [0..1] (+0xE8) */
    float    crush_progress = 0.0f;            /* Log buck/crush progress [0..1] (+0xF0) */
    float    torn = 0.0f;                      /* Root tear damage [0..1]; >= 1.0 fells (+0xF4) */
    uint32_t jolt_body_id = kInvalidTreeBodyId;/* Jolt BodyID (+0x2C4; 0xFFFFFFFF = removed) */

    /* Current world stem frame for felled trees and bucked logs:
     * World position at stem parameter t in [log_t0, log_t1] is:
     *   log_origin + log_axis * (t * height) */
    Vec3d    log_origin{};
    Quat     body_rot = quat_identity();
    Vec3     log_axis{0.0f, 1.0f, 0.0f};
    bool     has_body_pose = false;
};

struct TreeHostCallbacks {
    void* user = nullptr;
    uint32_t (*get_tree_count)(void* user) = nullptr;
    bool (*read_tree)(void* user, uint32_t tree_idx, TreeSnapshot* out) = nullptr;
    bool (*wake_tree_on_roots)(void* user, uint32_t tree_idx, bool with_root_constraint) = nullptr;
    bool (*cut_tree_roots_through)(void* user, uint32_t tree_idx) = nullptr;
    void (*set_tree_torn)(void* user, uint32_t tree_idx, float torn) = nullptr;
    void (*set_tree_crush)(void* user, uint32_t tree_idx, float crush) = nullptr;
    void (*activate_body)(void* user, uint32_t jolt_body_id) = nullptr;
    void (*apply_impulse_at_point)(void* user, uint32_t jolt_body_id,
                                   const Vec3& impulse, const Vec3& world_point) = nullptr;
    bool (*split_buck_log)(void* user, uint32_t tree_idx, float cut_lo, float cut_hi) = nullptr;
    bool (*remove_whole_log)(void* user, uint32_t tree_idx) = nullptr;
};

struct TreeInteractionInput {
    TreeInteractionSpec spec{};
    Vec3d veh_pos{};
    Vec3  veh_vel{};
    Vec3  veh_fwd{0.0f, 0.0f, 1.0f};
    float veh_mass_kg = 0.0f;
    float throttle_mag = 0.0f;
    Vec3  veh_aabb_min{};
    Vec3  veh_aabb_max{};
    bool  tool_active = false;
    Vec3d tool_start_world{};
    Vec3d tool_end_world{};
    bool  mp_is_client = false;
    bool  terrain_locked = false;
    float dt = 0.0f;
};

struct TreeInteractionResult {
    uint32_t trees_woken = 0u;
    uint32_t trees_felled = 0u;
    uint32_t logs_bucked = 0u;
    float    active_load = 0.0f;          /* [0..1] combined push/saw load for engine audio */
    float    drag_force_n = 0.0f;         /* Bounded opposing drag force magnitude (N) */
    Vec3     drag_lever_world{};          /* World application point of dominant drag contact */
    bool     touching_tree_chassis = false;
    bool     sawing_tree_tool = false;
};

// ============================================================================
// Verified Live World Tree Memory Layout & Safe Accessors (Zero Build RVAs)
// ============================================================================

struct DtTreeMemoryLayout {
    /* Build-supplied World member offsets (populated from build table; never hardcoded here). */
    uint32_t off_world_trees = 0u;         /* std::vector<Tree> ({begin, end, cap} or {data, size, cap}) */
    uint32_t off_world_species = 0u;       /* TreeSpecies* pointer */
    uint32_t off_world_mp_is_client = 0u;  /* uint8_t mp_is_client */
    uint32_t off_world_terrain_lock = 0u;  /* uint8_t terrain_locked */
    uint32_t max_species_count = 64u;      /* Upper bound for species_idx validation */
    bool     vec_size_abi = false;         /* true for {data, size, cap} engine vector ABI */

    /* Verified Tree struct layout defaults (stride 0x2E0 through 27535554; 0x300 on 27601761). */
    static constexpr uint32_t kTreeStride          = 0x2E0u;
    static constexpr uint32_t kOffSpeciesIdx       = 0x00u;  /* int32_t */
    static constexpr uint32_t kOffScale            = 0x04u;  /* float */
    static constexpr uint32_t kOffRootWorldPos     = 0xC0u;  /* double[4] (x, y, z, w) */
    static constexpr uint32_t kOffStanding         = 0xE0u;  /* uint8_t */
    static constexpr uint32_t kOffIsLog            = 0xE1u;  /* uint8_t */
    static constexpr uint32_t kOffLogT0            = 0xE4u;  /* float */
    static constexpr uint32_t kOffLogT1            = 0xE8u;  /* float */
    static constexpr uint32_t kOffCrushProgress    = 0xF0u;  /* float [0..1] */
    static constexpr uint32_t kOffTorn             = 0xF4u;  /* float [0..1] */
    static constexpr uint32_t kOffAwakeOnRoots     = 0x144u; /* uint8_t */
    static constexpr uint32_t kOffLocalPushed      = 0x145u; /* uint8_t */
    static constexpr uint32_t kOffRootOwnerSlot    = 0x148u; /* int32_t */
    static constexpr uint32_t kOffJoltBodyId       = 0x2C4u; /* uint32_t */

    /* Build-selectable runtime Tree layout (defaults match legacy 0x2E0 ABI). */
    uint32_t tree_stride         = kTreeStride;
    uint32_t off_root_world_pos  = kOffRootWorldPos;
    uint32_t off_standing        = kOffStanding;
    uint32_t off_is_log          = kOffIsLog;
    uint32_t off_log_t0          = kOffLogT0;
    uint32_t off_log_t1          = kOffLogT1;
    uint32_t off_crush_progress  = kOffCrushProgress;
    uint32_t off_torn            = kOffTorn;
    uint32_t off_awake_on_roots  = kOffAwakeOnRoots;
    uint32_t off_local_pushed    = kOffLocalPushed;
    uint32_t off_root_owner_slot = kOffRootOwnerSlot;
    uint32_t off_jolt_body_id    = kOffJoltBodyId;

    /* Verified TreeSpecies struct layout (stride 0x138 across supported builds). */
    static constexpr uint32_t kSpeciesStride       = 0x138u;
    static constexpr uint32_t kOffSpecTrunkRadius  = 0x20u;  /* float */
    static constexpr uint32_t kOffSpecHeight       = 0x24u;  /* float */
    static constexpr uint32_t kOffSpecCanopyRadius = 0x28u;  /* float */
    static constexpr uint32_t kOffSpecRootRadius   = 0x30u;  /* float */
};

using TreeBodyPoseQueryFn = bool (*)(void* user, uint32_t jolt_body_id, Vec3d* out_pos, Quat* out_rot);

namespace tree_detail {

template <typename T>
inline T load_pod(const uint8_t* base, uint32_t off) {
    T val{};
    __builtin_memcpy(&val, base + off, sizeof(T));
    return val;
}

template <typename T>
inline void store_pod(uint8_t* base, uint32_t off, const T& val) {
    __builtin_memcpy(base + off, &val, sizeof(T));
}

inline bool vec3_finite(const Vec3& v) {
    return isfinite_f(v.x) && isfinite_f(v.y) && isfinite_f(v.z);
}

inline bool vec3d_finite(const Vec3d& v) {
    return isfinite_d(v.x) && isfinite_d(v.y) && isfinite_d(v.z);
}

} // namespace tree_detail

/* Validate World::trees vector header and return safe tree element count (0 on invalid state). */
inline uint32_t get_live_tree_count(const void* world, const DtTreeMemoryLayout& layout) {
    if (!is_aligned_user_ptr(world, 8u) || layout.off_world_trees == 0u) return 0u;
    const uint32_t stride = (layout.tree_stride != 0u) ? layout.tree_stride : DtTreeMemoryLayout::kTreeStride;
    const auto* w = static_cast<const uint8_t*>(world);
    const uintptr_t beg = tree_detail::load_pod<uintptr_t>(w, layout.off_world_trees);
    const uintptr_t second = tree_detail::load_pod<uintptr_t>(w, layout.off_world_trees + 8u);
    if (beg == 0u && second == 0u) return 0u;
    if (layout.vec_size_abi) {
        if (!is_canonical_user_ptr(beg) || second > kMaxLiveTreesSanity) return 0u;
        return static_cast<uint32_t>(second);
    }
    if (!is_canonical_user_ptr(beg) || !is_canonical_user_ptr(second) || second < beg) return 0u;
    const size_t bytes = static_cast<size_t>(second - beg);
    if ((bytes % stride) != 0u) return 0u;
    const size_t count = bytes / stride;
    if (count > kMaxLiveTreesSanity) return 0u;
    return static_cast<uint32_t>(count);
}

inline const uint8_t* get_live_tree_raw_ptr(
    const void* world,
    const DtTreeMemoryLayout& layout,
    uint32_t tree_idx
) {
    const uint32_t count = get_live_tree_count(world, layout);
    if (tree_idx >= count) return nullptr;
    const uint32_t stride = (layout.tree_stride != 0u) ? layout.tree_stride : DtTreeMemoryLayout::kTreeStride;
    const auto* w = static_cast<const uint8_t*>(world);
    const uintptr_t beg = tree_detail::load_pod<uintptr_t>(w, layout.off_world_trees);
    const uintptr_t addr = beg + static_cast<uintptr_t>(tree_idx) * stride;
    if (addr < beg || !is_canonical_user_ptr(addr)) return nullptr;
    return reinterpret_cast<const uint8_t*>(addr);
}

inline uint8_t* get_live_tree_raw_ptr(
    void* world,
    const DtTreeMemoryLayout& layout,
    uint32_t tree_idx
) {
    return const_cast<uint8_t*>(get_live_tree_raw_ptr(static_cast<const void*>(world), layout, tree_idx));
}

/* Fail-closed read of World::mp_is_client and World::terrain_locked.
 * If pointers or offsets are uninitialized, outputs mp_is_client=true, terrain_locked=true. */
inline bool read_live_world_tree_flags(
    const void* world,
    const DtTreeMemoryLayout& layout,
    bool& out_mp_is_client,
    bool& out_terrain_locked
) {
    out_mp_is_client = true;
    out_terrain_locked = true;
    if (!is_aligned_user_ptr(world, 8u)) return false;
    if (layout.off_world_mp_is_client == 0u || layout.off_world_terrain_lock == 0u) return false;
    const auto* w = static_cast<const uint8_t*>(world);
    out_mp_is_client   = (w[layout.off_world_mp_is_client] != 0u);
    out_terrain_locked = (w[layout.off_world_terrain_lock] != 0u);
    return true;
}

/* Read a validated TreeSnapshot from live World memory, resolving TreeSpecies dimensions
 * and optionally querying Jolt body position/rotation for felled logs. */
inline bool read_live_tree_snapshot(
    const void* world,
    const DtTreeMemoryLayout& layout,
    uint32_t tree_idx,
    TreeSnapshot* out,
    TreeBodyPoseQueryFn body_pose_fn = nullptr,
    void* body_pose_user = nullptr
) {
    if (!out) return false;
    *out = TreeSnapshot{};
    if (!is_aligned_user_ptr(world, 8u) || layout.off_world_trees == 0u || layout.off_world_species == 0u) {
        return false;
    }

    const uint8_t* t = get_live_tree_raw_ptr(world, layout, tree_idx);
    if (!t) return false;

    const int32_t species_idx = tree_detail::load_pod<int32_t>(t, DtTreeMemoryLayout::kOffSpeciesIdx);
    const float   scale       = tree_detail::load_pod<float>(t, DtTreeMemoryLayout::kOffScale);
    const uint32_t species_cap = (layout.max_species_count > 0u && layout.max_species_count <= kMaxTreeSpeciesSanity)
        ? layout.max_species_count
        : kMaxTreeSpeciesSanity;
    if (species_idx < 0 || static_cast<uint32_t>(species_idx) >= species_cap) return false;
    if (!isfinite_f(scale) || scale <= 0.01f || scale > 50.0f) return false;

    const auto* w = static_cast<const uint8_t*>(world);
    const uintptr_t species_base = tree_detail::load_pod<uintptr_t>(w, layout.off_world_species);
    if (!is_canonical_user_ptr(species_base)) return false;
    const uintptr_t spec_addr = species_base
        + static_cast<uintptr_t>(static_cast<uint32_t>(species_idx)) * DtTreeMemoryLayout::kSpeciesStride;
    if (spec_addr < species_base || !is_canonical_user_ptr(spec_addr)) return false;

    const auto* sp = reinterpret_cast<const uint8_t*>(spec_addr);
    const float spec_trunk_r  = tree_detail::load_pod<float>(sp, DtTreeMemoryLayout::kOffSpecTrunkRadius);
    const float spec_height   = tree_detail::load_pod<float>(sp, DtTreeMemoryLayout::kOffSpecHeight);
    const float spec_canopy_r = tree_detail::load_pod<float>(sp, DtTreeMemoryLayout::kOffSpecCanopyRadius);
    const float spec_root_r   = tree_detail::load_pod<float>(sp, DtTreeMemoryLayout::kOffSpecRootRadius);
    if (!isfinite_f(spec_trunk_r) || spec_trunk_r <= 0.005f) return false;
    if (!isfinite_f(spec_height)  || spec_height  <= 0.10f)  return false;

    const uint32_t off_root_pos = (layout.off_root_world_pos != 0u) ? layout.off_root_world_pos : DtTreeMemoryLayout::kOffRootWorldPos;
    const uint32_t off_stand    = (layout.off_standing != 0u)       ? layout.off_standing       : DtTreeMemoryLayout::kOffStanding;
    const uint32_t off_log      = (layout.off_is_log != 0u)         ? layout.off_is_log         : DtTreeMemoryLayout::kOffIsLog;
    const uint32_t off_t0       = (layout.off_log_t0 != 0u)         ? layout.off_log_t0         : DtTreeMemoryLayout::kOffLogT0;
    const uint32_t off_t1       = (layout.off_log_t1 != 0u)         ? layout.off_log_t1         : DtTreeMemoryLayout::kOffLogT1;
    const uint32_t off_crush    = (layout.off_crush_progress != 0u) ? layout.off_crush_progress : DtTreeMemoryLayout::kOffCrushProgress;
    const uint32_t off_torn     = (layout.off_torn != 0u)           ? layout.off_torn           : DtTreeMemoryLayout::kOffTorn;
    const uint32_t off_awake    = (layout.off_awake_on_roots != 0u) ? layout.off_awake_on_roots : DtTreeMemoryLayout::kOffAwakeOnRoots;
    const uint32_t off_pushed   = (layout.off_local_pushed != 0u)   ? layout.off_local_pushed   : DtTreeMemoryLayout::kOffLocalPushed;
    const uint32_t off_owner    = (layout.off_root_owner_slot != 0u)? layout.off_root_owner_slot: DtTreeMemoryLayout::kOffRootOwnerSlot;
    const uint32_t off_body     = (layout.off_jolt_body_id != 0u)   ? layout.off_jolt_body_id   : DtTreeMemoryLayout::kOffJoltBodyId;

    const double rx = tree_detail::load_pod<double>(t, off_root_pos + 0u);
    const double ry = tree_detail::load_pod<double>(t, off_root_pos + 8u);
    const double rz = tree_detail::load_pod<double>(t, off_root_pos + 16u);
    const Vec3d root_pos{rx, ry, rz};
    if (!tree_detail::vec3d_finite(root_pos)) return false;

    const uint8_t  standing        = t[off_stand];
    const uint8_t  is_log          = t[off_log];
    const float    log_t0          = tree_detail::load_pod<float>(t, off_t0);
    const float    log_t1          = tree_detail::load_pod<float>(t, off_t1);
    const float    crush_progress  = tree_detail::load_pod<float>(t, off_crush);
    const float    torn            = tree_detail::load_pod<float>(t, off_torn);
    const uint8_t  awake_on_roots  = t[off_awake];
    const uint8_t  local_pushed    = t[off_pushed];
    const int32_t  root_owner_slot = tree_detail::load_pod<int32_t>(t, off_owner);
    const uint32_t jolt_body_id    = tree_detail::load_pod<uint32_t>(t, off_body);

    out->root_pos        = root_pos;
    out->trunk_radius    = clampf(scale * spec_trunk_r, 0.03f, 5.0f);
    out->height          = clampf(scale * spec_height, 0.50f, 80.0f);
    out->canopy_radius   = (isfinite_f(spec_canopy_r) && spec_canopy_r > 0.0f) ? (scale * spec_canopy_r) : 0.0f;
    out->root_radius     = (isfinite_f(spec_root_r)   && spec_root_r   > 0.0f) ? (scale * spec_root_r)   : 0.0f;
    out->scale           = scale;
    out->species_idx     = species_idx;
    out->standing        = standing;
    out->is_log          = is_log;
    out->awake_on_roots  = awake_on_roots;
    out->local_pushed    = local_pushed;
    out->root_owner_slot = root_owner_slot;
    out->log_t0          = isfinite_f(log_t0) ? clampf(log_t0, 0.0f, 1.0f) : 0.0f;
    out->log_t1          = isfinite_f(log_t1) ? clampf(log_t1, 0.0f, 1.0f) : 1.0f;
    out->crush_progress  = isfinite_f(crush_progress) ? clampf(crush_progress, 0.0f, 1.0f) : 0.0f;
    out->torn            = isfinite_f(torn) ? clampf(torn, 0.0f, 1.0f) : 0.0f;
    out->jolt_body_id    = jolt_body_id;

    if (standing != 0u) {
        out->log_origin    = root_pos;
        out->body_rot      = quat_identity();
        out->log_axis      = {0.0f, 1.0f, 0.0f};
        out->has_body_pose = true;
    } else {
        out->log_origin    = root_pos;
        out->body_rot      = quat_identity();
        out->log_axis      = {0.0f, 0.0f, 0.0f}; /* Guard against bucking at stale standing root */
        out->has_body_pose = false;
        if (body_pose_fn != nullptr && jolt_body_id != kInvalidTreeBodyId) {
            Vec3d bpos{};
            Quat  brot = quat_identity();
            if (body_pose_fn(body_pose_user, jolt_body_id, &bpos, &brot)
                && tree_detail::vec3d_finite(bpos)
                && isfinite_f(brot.x) && isfinite_f(brot.y) && isfinite_f(brot.z) && isfinite_f(brot.w)) {
                const Quat qn = quat_normalize(brot);
                const Vec3 up = normalize_or(quat_rotate(qn, {0.0f, 1.0f, 0.0f}), {0.0f, 0.0f, 0.0f});
                if (length_sq(up) > 1e-4f) {
                    out->log_origin    = bpos;
                    out->body_rot      = qn;
                    out->log_axis      = up;
                    out->has_body_pose = true;
                }
            }
        }
    }
    return true;
}

/* Mark a live tree as locally pushed (for MP fell broadcast) and assign its root_owner_slot.
 * Strictly fail-closed if mp_is_client != 0 or off_world_mp_is_client is unset. */
inline bool mark_live_tree_local_pushed(
    void* world,
    const DtTreeMemoryLayout& layout,
    uint32_t tree_idx,
    int32_t root_owner_slot = -1
) {
    if (!is_aligned_user_ptr(world, 8u) || layout.off_world_mp_is_client == 0u) return false;
    const auto* w = static_cast<const uint8_t*>(world);
    if (w[layout.off_world_mp_is_client] != 0u) return false;
    uint8_t* t = get_live_tree_raw_ptr(world, layout, tree_idx);
    if (!t) return false;
    const uint32_t off_pushed = (layout.off_local_pushed != 0u)    ? layout.off_local_pushed    : DtTreeMemoryLayout::kOffLocalPushed;
    const uint32_t off_owner  = (layout.off_root_owner_slot != 0u) ? layout.off_root_owner_slot : DtTreeMemoryLayout::kOffRootOwnerSlot;
    t[off_pushed] = 1u;
    tree_detail::store_pod<int32_t>(t, off_owner, root_owner_slot);
    return true;
}

/* Write clamped root-tear damage [0..1] into live World tree memory (fail-closed on MP client). */
inline bool write_live_tree_torn(
    void* world,
    const DtTreeMemoryLayout& layout,
    uint32_t tree_idx,
    float torn
) {
    if (!is_aligned_user_ptr(world, 8u) || layout.off_world_mp_is_client == 0u) return false;
    const auto* w = static_cast<const uint8_t*>(world);
    if (w[layout.off_world_mp_is_client] != 0u) return false;
    uint8_t* t = get_live_tree_raw_ptr(world, layout, tree_idx);
    if (!t) return false;
    const uint32_t off_torn = (layout.off_torn != 0u) ? layout.off_torn : DtTreeMemoryLayout::kOffTorn;
    tree_detail::store_pod<float>(t, off_torn, clampf(torn, 0.0f, 1.0f));
    return true;
}

/* Write clamped log crush/buck progress [0..1] into live World tree memory (fail-closed on MP client). */
inline bool write_live_tree_crush(
    void* world,
    const DtTreeMemoryLayout& layout,
    uint32_t tree_idx,
    float crush
) {
    if (!is_aligned_user_ptr(world, 8u) || layout.off_world_mp_is_client == 0u) return false;
    const auto* w = static_cast<const uint8_t*>(world);
    if (w[layout.off_world_mp_is_client] != 0u) return false;
    uint8_t* t = get_live_tree_raw_ptr(world, layout, tree_idx);
    if (!t) return false;
    const uint32_t off_crush = (layout.off_crush_progress != 0u) ? layout.off_crush_progress : DtTreeMemoryLayout::kOffCrushProgress;
    tree_detail::store_pod<float>(t, off_crush, clampf(crush, 0.0f, 1.0f));
    return true;
}

// ============================================================================
// Exact Geometry & Articulated Tool World Segment Helpers
// ============================================================================

struct SegmentClosestResult {
    float s = 0.0f;       /* Closest parameter along segment 1 [0..1] */
    float t = 0.0f;       /* Closest parameter along segment 2 [0..1] */
    Vec3  c1{};           /* Closest point on segment 1 */
    Vec3  c2{};           /* Closest point on segment 2 */
    float dist_sq = 0.0f; /* Squared 3D distance ||c1 - c2||^2 */
};

/* Exact closest point pair between finite 3D line segments [p1, q1] and [p2, q2].
 * Handles point-degenerate, collinear, parallel (preferring midpoint s=0.5 on overlap),
 * and skew segments with zero division singularities. */
inline SegmentClosestResult closest_points_segments(
    const Vec3& p1, const Vec3& q1,
    const Vec3& p2, const Vec3& q2
) {
    constexpr float kEps = 1e-8f;
    const Vec3  d1 = q1 - p1;
    const Vec3  d2 = q2 - p2;
    const Vec3  r  = p1 - p2;
    const float a  = dot(d1, d1);
    const float e  = dot(d2, d2);
    const float f  = dot(d2, r);

    float s = 0.0f;
    float t = 0.0f;

    if (a <= kEps && e <= kEps) {
        s = 0.0f;
        t = 0.0f;
    } else if (a <= kEps) {
        s = 0.0f;
        t = clampf(f / e, 0.0f, 1.0f);
    } else {
        const float c = dot(d1, r);
        if (e <= kEps) {
            t = 0.0f;
            s = clampf(-c / a, 0.0f, 1.0f);
        } else {
            const float b = dot(d1, d2);
            const float denom = a * e - b * b;
            if (denom > kEps * a * e + kEps) {
                s = clampf((b * f - c * e) / denom, 0.0f, 1.0f);
            } else {
                /* Parallel segments: start at tool midpoint s=0.5 so overlapping parallel cuts
                 * target the center of the cutter bar while non-overlapping ends clamp cleanly. */
                s = 0.5f;
            }
            const float tnom = b * s + f;
            if (tnom < 0.0f) {
                t = 0.0f;
                s = clampf(-c / a, 0.0f, 1.0f);
            } else if (tnom > e) {
                t = 1.0f;
                s = clampf((b - c) / a, 0.0f, 1.0f);
            } else {
                t = tnom / e;
            }
        }
    }

    SegmentClosestResult res{};
    res.s = s;
    res.t = t;
    res.c1 = p1 + d1 * s;
    res.c2 = p2 + d2 * t;
    const Vec3 diff = res.c1 - res.c2;
    res.dist_sq = dot(diff, diff);
    return res;
}

/* Compute world-space endpoints of a vehicle's ToolTreeCutterDef from its evaluated ArrangementPose.
 * Returns false if the cutter is disabled, parent part is hidden/invalid, or transforms are non-finite. */
inline bool compute_tool_cutter_world_segment(
    const ToolTreeCutterDef& cutter,
    const ArrangementPose& pose,
    const Vec3d& veh_pos,
    const Mat3& basis,
    Vec3d& out_start_world,
    Vec3d& out_end_world
) {
    if (!cutter.enabled) return false;
    const uint32_t pid = static_cast<uint32_t>(cutter.parent_part_idx);
    if (pid >= kMaxPartsPerVehicle || pose.visible[pid] == 0u) return false;
    const Vec3 sv = pose.point_in_vehicle_space(pid, cutter.start_local);
    const Vec3 ev = pose.point_in_vehicle_space(pid, cutter.end_local);
    out_start_world = veh_pos + basis.mul(sv);
    out_end_world   = veh_pos + basis.mul(ev);
    return tree_detail::vec3d_finite(out_start_world) && tree_detail::vec3d_finite(out_end_world);
}

// ============================================================================
// Core Tree Interaction Step (Channel 1 Driving/Ramming + Channel 2 Saw/Buck)
// ============================================================================

namespace tree_detail {

inline void apply_directional_fell_impulse(
    const TreeHostCallbacks& cb,
    uint32_t jolt_body_id,
    const Vec3d& root_pos,
    float height,
    float trunk_radius,
    const Vec3& fall_dir_xz
) {
    if (jolt_body_id == kInvalidTreeBodyId) return;
    if (cb.activate_body) {
        cb.activate_body(cb.user, jolt_body_id);
    }
    if (!cb.apply_impulse_at_point) return;

    const Vec3 dir = normalize_or({fall_dir_xz.x, 0.0f, fall_dir_xz.z}, {0.0f, 0.0f, 1.0f});
    /* Scale tipping impulse with estimated trunk mass so saplings are never launched
     * while mature oaks still topple decisively away from the vehicle. */
    const float est_mass_kg = clampf(350.0f * kPi * trunk_radius * trunk_radius * height, 150.0f, 6000.0f);
    const float imp_mag_ns  = clampf(est_mass_kg * 1.40f, 250.0f, 6500.0f);
    const float lever_h     = minf(2.5f, maxf(0.5f, height * 0.65f));
    const Vec3  world_pt{
        static_cast<float>(root_pos.x),
        static_cast<float>(root_pos.y) + lever_h,
        static_cast<float>(root_pos.z),
    };
    cb.apply_impulse_at_point(cb.user, jolt_body_id, dir * imp_mag_ns, world_pt);
}

} // namespace tree_detail

inline void step_vehicle_tree_interaction(
    const TreeInteractionInput& in,
    const TreeHostCallbacks& cb,
    TreeInteractionResult& out
) {
    out = TreeInteractionResult{};

    // Strict fail-closed guards: never mutate trees on MP clients or without mandatory read hooks.
    if (in.mp_is_client) return;
    if (!cb.get_tree_count || !cb.read_tree) return;
    if (!isfinite_f(in.dt) || in.dt <= 0.0f) return;
    if (!tree_detail::vec3d_finite(in.veh_pos)) return;

    const float dt = clampf(in.dt, 0.0f, 0.25f);
    const float veh_mass_kg = isfinite_f(in.veh_mass_kg) ? maxf(0.0f, in.veh_mass_kg) : 0.0f;
    const float veh_weight_n = maxf(250.0f, veh_mass_kg) * 9.81f;
    const float throttle_mag = isfinite_f(in.throttle_mag) ? clampf(absf(in.throttle_mag), 0.0f, 1.0f) : 0.0f;

    const Vec3 safe_vel = tree_detail::vec3_finite(in.veh_vel) ? in.veh_vel : Vec3{};
    const float speed_xz = sqrtf_fast(safe_vel.x * safe_vel.x + safe_vel.z * safe_vel.z);
    const Vec3 veh_fwd_xz = tree_detail::vec3_finite(in.veh_fwd)
        ? normalize_or({in.veh_fwd.x, 0.0f, in.veh_fwd.z}, {0.0f, 0.0f, 1.0f})
        : Vec3{0.0f, 0.0f, 1.0f};
    const Vec3 vel_dir_xz = (speed_xz > 1e-4f)
        ? Vec3{safe_vel.x / speed_xz, 0.0f, safe_vel.z / speed_xz}
        : veh_fwd_xz;

    const bool aabb_valid = tree_detail::vec3_finite(in.veh_aabb_min) && tree_detail::vec3_finite(in.veh_aabb_max);
    const bool ch1_active = in.spec.can_push_trees
        && aabb_valid
        && veh_mass_kg > 1.0f
        && veh_mass_kg >= maxf(0.0f, in.spec.min_push_mass_kg);

    const bool tool_seg_valid = tree_detail::vec3d_finite(in.tool_start_world)
                             && tree_detail::vec3d_finite(in.tool_end_world);
    const bool ch2_active = in.spec.cutter.enabled
        && !in.terrain_locked
        && tool_seg_valid
        && (!in.spec.cutter.requires_powered_tool || in.tool_active);

    if (!ch1_active && !ch2_active) return;

    const uint32_t raw_count = cb.get_tree_count(cb.user);
    const uint32_t tree_count = (raw_count > kMaxLiveTreesSanity) ? kMaxLiveTreesSanity : raw_count;
    if (tree_count == 0u) return;

    // Channel 1 expanded world AABB
    const float push_margin = isfinite_f(in.spec.push_wake_margin_m)
        ? clampf(in.spec.push_wake_margin_m, 0.0f, 5.0f)
        : 0.50f;
    const Vec3 exp_min{
        minf(in.veh_aabb_min.x, in.veh_aabb_max.x) - push_margin,
        minf(in.veh_aabb_min.y, in.veh_aabb_max.y) - push_margin,
        minf(in.veh_aabb_min.z, in.veh_aabb_max.z) - push_margin,
    };
    const Vec3 exp_max{
        maxf(in.veh_aabb_min.x, in.veh_aabb_max.x) + push_margin,
        maxf(in.veh_aabb_min.y, in.veh_aabb_max.y) + push_margin,
        maxf(in.veh_aabb_min.z, in.veh_aabb_max.z) + push_margin,
    };

    // Channel 2 cutter parameters
    const float cut_radius_m = isfinite_f(in.spec.cutter.cut_radius_m)
        ? clampf(in.spec.cutter.cut_radius_m, 0.0f, 4.0f)
        : 0.45f;
    const float cut_power = isfinite_f(in.spec.cutter.cut_power_m2_per_s)
        ? maxf(0.0f, in.spec.cutter.cut_power_m2_per_s)
        : 0.0f;
    const double tool_min_y = (in.tool_start_world.y < in.tool_end_world.y)
        ? in.tool_start_world.y
        : in.tool_end_world.y;
    const double tool_max_y = (in.tool_start_world.y > in.tool_end_world.y)
        ? in.tool_start_world.y
        : in.tool_end_world.y;

    const float push_drag_cap_n = clampf(in.spec.push_drag_weight_frac, 0.0f, 0.60f) * veh_weight_n;
    const float saw_drag_cap_n  = clampf(in.spec.cutter.max_drag_weight_frac, 0.0f, 0.60f) * veh_weight_n;
    const float max_total_drag_n = maxf(push_drag_cap_n, saw_drag_cap_n);

    float accum_drag_n = 0.0f;
    float dominant_drag_n = 0.0f;
    Vec3  dominant_lever_world{};

    for (uint32_t idx = 0u; idx < tree_count; ++idx) {
        TreeSnapshot tree{};
        if (!cb.read_tree(cb.user, idx, &tree)) continue;
        if (tree.jolt_body_id == kInvalidTreeBodyId) continue;
        if (!tree_detail::vec3d_finite(tree.root_pos)) continue;
        if (!isfinite_f(tree.trunk_radius) || tree.trunk_radius <= 0.01f) continue;
        if (!isfinite_f(tree.height) || tree.height <= 0.10f) continue;

        bool felled_this_tick = false;

        // --------------------------------------------------------------------
        // Channel 1: Driving / Ramming into Standing Trees
        // --------------------------------------------------------------------
        if (ch1_active && tree.standing != 0u) {
            const float rx = static_cast<float>(tree.root_pos.x);
            const float ry = static_cast<float>(tree.root_pos.y);
            const float rz = static_cast<float>(tree.root_pos.z);

            const bool y_overlap = (exp_max.y >= ry - 0.35f) && (exp_min.y <= ry + tree.height);
            if (y_overlap) {
                const float cx = clampf(rx, exp_min.x, exp_max.x);
                const float cz = clampf(rz, exp_min.z, exp_max.z);
                const float dx = rx - cx;
                const float dz = rz - cz;
                const float dist_xz_sq = dx * dx + dz * dz;
                if (dist_xz_sq <= tree.trunk_radius * tree.trunk_radius) {
                    out.touching_tree_chassis = true;

                    // Wake static standing tree onto dynamic root constraint on contact/approach
                    if (tree.awake_on_roots == 0u && (speed_xz > 0.05f || throttle_mag > 0.05f)) {
                        if (cb.wake_tree_on_roots && cb.wake_tree_on_roots(cb.user, idx, true)) {
                            ++out.trees_woken;
                            tree.awake_on_roots = 1u;
                            // Re-read in case waking replaced the static Jolt body ID
                            TreeSnapshot woken{};
                            if (cb.read_tree(cb.user, idx, &woken) && woken.jolt_body_id != kInvalidTreeBodyId) {
                                tree.jolt_body_id   = woken.jolt_body_id;
                                tree.awake_on_roots = 1u;
                            }
                        }
                    }

                    // Keep woken rooted tree body active so stock sleep logic never freezes it mid-push
                    if (tree.awake_on_roots != 0u && tree.jolt_body_id != kInvalidTreeBodyId && cb.activate_body) {
                        cb.activate_body(cb.user, tree.jolt_body_id);
                    }

                    // Active push assist, root tear, and tactile chassis drag when driving toward trunk
                    const Vec3 rel_to_tree = tree.root_pos - in.veh_pos;
                    const Vec3 horiz_to_tree{rel_to_tree.x, 0.0f, rel_to_tree.z};
                    const Vec3 to_tree_xz = (length_sq(horiz_to_tree) > 1e-4f)
                        ? normalize_or(horiz_to_tree, veh_fwd_xz)
                        : veh_fwd_xz;

                    float push_dot = -1.0f;
                    if (speed_xz > 0.15f) {
                        push_dot = maxf(push_dot, dot(vel_dir_xz, to_tree_xz));
                    }
                    if (throttle_mag > 0.10f) {
                        push_dot = maxf(push_dot, dot(veh_fwd_xz, to_tree_xz));
                    }

                    if (tree.awake_on_roots != 0u && push_dot > 0.15f && (throttle_mag > 0.10f || speed_xz > 0.15f)) {
                        const float push_drive = clampf(maxf(throttle_mag, speed_xz / 2.0f), 0.0f, 1.0f);
                        const float align_scale = clampf((push_dot - 0.15f) / 0.85f, 0.20f, 1.0f);
                        const float push_h = minf(clampf(tree.height * 0.22f, 1.4f, 2.8f),
                                                  maxf(0.4f, tree.height * 0.85f));
                        const Vec3 push_pt{rx, ry + push_h, rz};

                        // Bounded trunk tipping assist impulse
                        if (isfinite_f(in.spec.push_assist_force_n)
                            && in.spec.push_assist_force_n > 0.0f
                            && cb.apply_impulse_at_point) {
                            const float safe_force_n = minf(in.spec.push_assist_force_n, veh_weight_n * 1.5f);
                            const float imp_mag = clampf(safe_force_n * push_drive * align_scale * dt,
                                                         0.0f, veh_weight_n * 0.25f);
                            if (imp_mag > 1e-3f) {
                                cb.apply_impulse_at_point(cb.user, tree.jolt_body_id, to_tree_xz * imp_mag, push_pt);
                            }
                        }

                        // Tactile chassis push drag & engine load
                        const float trunk_resist = clampf(tree.trunk_radius / 0.35f, 0.35f, 1.0f);
                        const float push_load = clampf((0.40f + 0.45f * trunk_resist) * push_drive * align_scale,
                                                       0.0f, 0.90f);
                        const float push_drag = push_drag_cap_n * trunk_resist * push_drive * align_scale;
                        out.active_load = maxf(out.active_load, push_load);
                        accum_drag_n += push_drag;
                        if (push_drag > dominant_drag_n) {
                            dominant_drag_n = push_drag;
                            dominant_lever_world = push_pt;
                        }

                        // Optional root-tear accumulation for heavy crawlers pushing persistently into trunks
                        if (isfinite_f(in.spec.push_tear_rate_per_s) && in.spec.push_tear_rate_per_s > 0.0f) {
                            const float veh_mass_ratio = clampf(veh_mass_kg / 10000.0f, 0.25f, 2.50f);
                            const float trunk_area = maxf(0.03f, kPi * tree.trunk_radius * tree.trunk_radius);
                            const float trunk_inv_scale = clampf((kPi * 0.30f * 0.30f) / trunk_area, 0.30f, 2.50f);
                            const float mass_factor = clampf(
                                veh_mass_ratio * trunk_inv_scale * push_drive * align_scale, 0.05f, 3.0f);

                            const float prev_torn = clampf(tree.torn, 0.0f, 1.0f);
                            const float next_torn = clampf(
                                prev_torn + in.spec.push_tear_rate_per_s * mass_factor * dt, 0.0f, 1.0f);
                            tree.torn = next_torn;
                            if (cb.set_tree_torn) {
                                cb.set_tree_torn(cb.user, idx, next_torn);
                            }
                            if (next_torn >= 1.0f && cb.cut_tree_roots_through) {
                                if (cb.cut_tree_roots_through(cb.user, idx)) {
                                    ++out.trees_felled;
                                    tree.standing = 0u;
                                    felled_this_tick = true;

                                    uint32_t fell_body_id = tree.jolt_body_id;
                                    TreeSnapshot post_cut{};
                                    if (cb.read_tree(cb.user, idx, &post_cut)
                                        && post_cut.jolt_body_id != kInvalidTreeBodyId) {
                                        fell_body_id = post_cut.jolt_body_id;
                                    }
                                    tree_detail::apply_directional_fell_impulse(
                                        cb, fell_body_id, tree.root_pos, tree.height, tree.trunk_radius, to_tree_xz);
                                }
                            }
                        }
                    }
                }
            }
        }

        // --------------------------------------------------------------------
        // Channel 2: Powered Tool Tree Sawing & Felled Log Bucking
        // --------------------------------------------------------------------
        if (!ch2_active || felled_this_tick) continue;

        if (tree.standing != 0u) {
            // Standing tree: exact 3D segment-to-vertical-segment distance on [root_y - 0.5, root_y + height]
            const double trunk_y_lo = tree.root_pos.y - 0.5;
            const double trunk_y_hi = tree.root_pos.y + static_cast<double>(tree.height);
            if (tool_max_y < trunk_y_lo || tool_min_y > trunk_y_hi) continue;

            const Vec3 a0 = in.tool_start_world - tree.root_pos;
            const Vec3 a1 = in.tool_end_world   - tree.root_pos;
            const Vec3 b0{0.0f, -0.5f, 0.0f};
            const Vec3 b1{0.0f, tree.height, 0.0f};
            const SegmentClosestResult cl = closest_points_segments(a0, a1, b0, b1);

            const float hdx = cl.c1.x - cl.c2.x;
            const float hdz = cl.c1.z - cl.c2.z;
            const float horiz_dist = sqrtf_fast(hdx * hdx + hdz * hdz);
            const float vert_dist  = absf(cl.c1.y - cl.c2.y);
            const float reach      = tree.trunk_radius + cut_radius_m;

            if (horiz_dist <= reach && vert_dist <= maxf(0.05f, cut_radius_m)) {
                out.sawing_tree_tool = true;

                // Wake static standing tree before sawing
                if (tree.awake_on_roots == 0u) {
                    if (cb.wake_tree_on_roots && cb.wake_tree_on_roots(cb.user, idx, true)) {
                        ++out.trees_woken;
                        tree.awake_on_roots = 1u;
                        TreeSnapshot woken{};
                        if (cb.read_tree(cb.user, idx, &woken) && woken.jolt_body_id != kInvalidTreeBodyId) {
                            tree.jolt_body_id = woken.jolt_body_id;
                        }
                    }
                }

                if (tree.jolt_body_id != kInvalidTreeBodyId && cb.activate_body) {
                    cb.activate_body(cb.user, tree.jolt_body_id);
                }

                // Cross-sectional area sawing progress
                const float trunk_area = maxf(0.03f, kPi * tree.trunk_radius * tree.trunk_radius);
                const float prev_torn = clampf(tree.torn, 0.0f, 1.0f);
                const float next_torn = clampf(prev_torn + (dt * cut_power) / trunk_area, 0.0f, 1.0f);
                tree.torn = next_torn;
                if (cb.set_tree_torn) {
                    cb.set_tree_torn(cb.user, idx, next_torn);
                }

                // Engine load [0.65..0.95] & bounded saw drag applied at closest tool point
                const Vec3d closest_tool_d = tree.root_pos + cl.c1;
                const Vec3  closest_tool_w{
                    static_cast<float>(closest_tool_d.x),
                    static_cast<float>(closest_tool_d.y),
                    static_cast<float>(closest_tool_d.z),
                };
                const float trunk_load_t = clampf((tree.trunk_radius - 0.15f) / 0.35f, 0.0f, 1.0f);
                const float saw_load = lerpf(0.65f, 0.95f, trunk_load_t);
                const float saw_drag = saw_drag_cap_n * lerpf(0.55f, 1.00f, trunk_load_t);
                out.active_load = maxf(out.active_load, saw_load);
                accum_drag_n += saw_drag;
                if (saw_drag > dominant_drag_n) {
                    dominant_drag_n = saw_drag;
                    dominant_lever_world = closest_tool_w;
                }

                // Fell standing tree when root tear reaches 1.0 and nudge away from vehicle
                if (next_torn >= 1.0f && cb.cut_tree_roots_through) {
                    if (cb.cut_tree_roots_through(cb.user, idx)) {
                        ++out.trees_felled;
                        tree.standing = 0u;

                        const Vec3 rel_away = tree.root_pos - in.veh_pos;
                        const Vec3 horiz_away{rel_away.x, 0.0f, rel_away.z};
                        const Vec3 fall_dir = (length_sq(horiz_away) > 1e-4f)
                            ? normalize_or(horiz_away, veh_fwd_xz)
                            : veh_fwd_xz;

                        uint32_t fell_body_id = tree.jolt_body_id;
                        TreeSnapshot post_cut{};
                        if (cb.read_tree(cb.user, idx, &post_cut)
                            && post_cut.jolt_body_id != kInvalidTreeBodyId) {
                            fell_body_id = post_cut.jolt_body_id;
                        }
                        tree_detail::apply_directional_fell_impulse(
                            cb, fell_body_id, tree.root_pos, tree.height, tree.trunk_radius, fall_dir);
                    }
                }
            }
        } else if (in.spec.cutter.can_buck_logs) {
            // Felled log: exact 3D segment-to-segment distance against world stem [t0, t1]
            if (!tree_detail::vec3d_finite(tree.log_origin)) continue;
            if (!tree_detail::vec3_finite(tree.log_axis) || length_sq(tree.log_axis) <= 1e-4f) continue;

            float t0 = clampf(tree.log_t0, 0.0f, 1.0f);
            float t1 = clampf(tree.log_t1, 0.0f, 1.0f);
            if (t1 <= t0 + 1e-3f) {
                if (tree.is_log == 0u && absf(tree.log_t0) < 1e-4f && absf(tree.log_t1) < 1e-4f) {
                    t0 = 0.0f;
                    t1 = 1.0f;
                } else {
                    continue;
                }
            }

            const float seg_len_m = (t1 - t0) * tree.height;
            if (seg_len_m <= 0.10f) continue;

            const Vec3 axis = normalize_or(tree.log_axis, {0.0f, 1.0f, 0.0f});
            const Vec3 a0 = in.tool_start_world - tree.log_origin;
            const Vec3 a1 = in.tool_end_world   - tree.log_origin;
            const Vec3 b0 = axis * (t0 * tree.height);
            const Vec3 b1 = axis * (t1 * tree.height);
            const SegmentClosestResult cl = closest_points_segments(a0, a1, b0, b1);

            const float dist_3d = sqrtf_fast(cl.dist_sq);
            const float reach   = tree.trunk_radius + cut_radius_m;
            if (dist_3d <= reach) {
                out.sawing_tree_tool = true;
                if (cb.activate_body) {
                    cb.activate_body(cb.user, tree.jolt_body_id);
                }

                const float trunk_area = maxf(0.03f, kPi * tree.trunk_radius * tree.trunk_radius);
                const float prev_crush = clampf(tree.crush_progress, 0.0f, 1.0f);
                const float next_crush = clampf(prev_crush + (dt * cut_power) / trunk_area, 0.0f, 1.0f);
                tree.crush_progress = next_crush;
                if (cb.set_tree_crush) {
                    cb.set_tree_crush(cb.user, idx, next_crush);
                }

                const Vec3d closest_tool_d = tree.log_origin + cl.c1;
                const Vec3  closest_tool_w{
                    static_cast<float>(closest_tool_d.x),
                    static_cast<float>(closest_tool_d.y),
                    static_cast<float>(closest_tool_d.z),
                };
                const float trunk_load_t = clampf((tree.trunk_radius - 0.15f) / 0.35f, 0.0f, 1.0f);
                const float saw_load = lerpf(0.65f, 0.92f, trunk_load_t);
                const float saw_drag = saw_drag_cap_n * lerpf(0.45f, 0.85f, trunk_load_t);
                out.active_load = maxf(out.active_load, saw_load);
                accum_drag_n += saw_drag;
                if (saw_drag > dominant_drag_n) {
                    dominant_drag_n = saw_drag;
                    dominant_lever_world = closest_tool_w;
                }

                if (next_crush >= 1.0f) {
                    if (seg_len_m < kMinBuckableLogLenM) {
                        if (cb.remove_whole_log && cb.remove_whole_log(cb.user, idx)) {
                            ++out.logs_bucked;
                        }
                    } else {
                        const float cut_t = lerpf(t0, t1, cl.t);
                        const float half_kerf_m = clampf(cut_radius_m * 0.40f, 0.10f, 0.30f);
                        const float half_kerf = half_kerf_m / maxf(tree.height, 0.50f);
                        const float cut_lo = clampf(cut_t - half_kerf, t0, t1);
                        const float cut_hi = clampf(cut_t + half_kerf, t0, t1);
                        if (cut_hi > cut_lo + 1e-4f && cb.split_buck_log) {
                            if (cb.split_buck_log(cb.user, idx, cut_lo, cut_hi)) {
                                ++out.logs_bucked;
                            }
                        } else if (cb.remove_whole_log && cb.remove_whole_log(cb.user, idx)) {
                            ++out.logs_bucked;
                        }
                    }
                }
            }
        }
    }

    out.active_load = clampf(out.active_load, 0.0f, 1.0f);
    out.drag_force_n = minf(accum_drag_n, max_total_drag_n);
    out.drag_lever_world = dominant_lever_world;
}

} // namespace dt_vf
