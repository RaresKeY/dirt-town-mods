#pragma once
/* Dirt Town Vehicle Framework — Multi-Shape Collision System (vf_collision.h)
 *
 * Supports ALL collision kinds needed for Dirt Town vehicles:
 *   1. Solid chassis & attachment colliders: Box, Sphere, Capsule, Cylinder, ConvexHull
 *      (exported to Dirt Town's Jolt StaticCompoundShape via exact 64-byte DtChildShapeDesc)
 *   2. Walkable deck hulls (ObjectLayer 8 so avatars can walk/climb onto vehicles/trailers)
 *   3. Trigger zones (non-solid seat boarding & hook/cargo interaction volumes)
 *   4. Multi-point spring-damper terrain & water contact + engine water flood-box ingestion
 *   5. Fast broadphase AABB + narrowphase sphere/OBB vehicle-to-vehicle impulse separation
 *   6. Dynamic attachment tool ground contact (skidsteer bucket / dozer blade scrape & dig load)
 */

#include "dt_vehicle_framework_api.h"
#include "vf_arrangement.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kMaxCollidersPerVehicle = 24u;
constexpr uint32_t kMaxGroundProbes = 10u;

enum GrainToolMode : uint8_t {
    kGrainToolNone        = 0u, /* Excluded from GPU grain solver (triggers, walkable decks) */
    kGrainToolObbBody     = 1u, /* Solid chassis, boom, coupler, fork OBB */
    kGrainToolBucketShell = 2u, /* Hollow bucket/blade shell panel (min thickness + payload force readback) */
    kGrainToolWheelCyl    = 3u, /* Cylinder aligned with local +X axle (shape_type = 1.0f) */
};

/* Exact 64-byte Jolt compound child layout verified on Dirt Town builds 27184849 & 27140130. */
struct alignas(16) DtJoltChildShapeDesc {
    float pos[4];
    float quat[4];
    float extents[4];
    float convex_radius;
    uint8_t pad34;
    uint8_t is_capsule;
    uint8_t pad36[2];
    float hull_flag;
};
static_assert(sizeof(DtJoltChildShapeDesc) == 0x40);
static_assert(offsetof(DtJoltChildShapeDesc, is_capsule) == 0x35);

struct ColliderShapeDef {
    char name[24];
    uint32_t kind;            /* DtVfColliderKind */
    int32_t parent_part_idx;  /* Moves with articulated part (e.g., bucket, lift arm, hull) */
    Vec3 local_pos;
    Quat local_rot;
    Vec3 half_extents;        /* Box/Hull/Trigger half-XYZ; Sphere: x=radius; Capsule/Cyl: x=half_len, y=radius */
    float convex_radius;
    uint8_t is_dynamic_tool;  /* 1 = bucket/blade tool that scrapes terrain and reports dig load */
    uint8_t grain_tool_mode;  /* GrainToolMode: 0=none, 1=obb_body, 2=bucket_shell, 3=wheel_cyl */
    bool skip_when_cutting_edge_active = false; /* true => omit from chassis terrain contact when cutting_edge handles tool */
    uint8_t pad_col = 0u;
};

struct GroundProbeDef {
    Vec3 local_pos;
    float rest_length_m;
    float spring_k;
    float damper_c;
    float radius_m;
    int8_t wheel_slot; /* 0=FL, 1=FR, 2=RL, 3=RR, -1=skid/bumper */
    uint8_t pad[3];
};

struct FloodBoxDef {
    Vec3 center;
    Vec3 half_extents;
    bool enabled;
};

/* Explicit cutting-edge / blade contact geometry for vanilla-like width-aligned digging & grading. */
struct ToolCuttingEdgeDef {
    int32_t parent_part_idx = -1;
    Vec3 lip_center_local{};    /* Cutting edge center in parent part local space */
    Vec3 heel_center_local{};   /* Rear floor heel center in parent part local space */
    float half_width_m = 0.0f;  /* Half cutting width across local X */
    float bucket_capacity_m3 = 0.38f;
    float soil_density_kg_m3 = 1650.0f;
    float world_pitch_min_rad = -0.80f;  /* Coupled min world pitch (prevents high-lift back-spill over cab) */
    float world_pitch_max_rad =  0.96f;  /* Coupled max world pitch (prevents deep downward tuck) */
    float pitch_zero_offset_rad = 0.02f; /* Rest floor pitch offset at lift=0, tilt=0 */
    uint8_t required_module_bit = 0x04u; /* ArrangementPose::module_mask bit required (0 = always active) */
    uint8_t low_lift_dump_guard = 0u;    /* 1 = cap max dump tilt at low boom lift to clear front tyres */
    bool enabled = false;
};

struct CollisionProfileDef {
    ColliderShapeDef shapes[kMaxCollidersPerVehicle];
    uint32_t shape_count;
    GroundProbeDef probes[kMaxGroundProbes];
    uint32_t probe_count;
    FloodBoxDef flood_box;
    ToolCuttingEdgeDef cutting_edge;
    float bounding_radius_m;
    float min_hull_bottom_y = 0.0f; /* Dynamic hull underbody clearance clamp (0 => default 0.20 m; clamped [0.14, 0.40] when > 0) */

    bool add_box(const char* name, int32_t part, Vec3 pos, Vec3 half_ext,
                 Quat rot = quat_identity(), bool dynamic_tool = false,
                 uint8_t grain_mode = 0xFFu, bool skip_on_cutting_edge = false) {
        if (shape_count >= kMaxCollidersPerVehicle) return false;
        auto& s = shapes[shape_count++];
        cstr_copy(s.name, sizeof(s.name), name);
        s.kind = DT_VF_COL_BOX;
        s.parent_part_idx = part;
        s.local_pos = pos;
        s.local_rot = quat_normalize(rot);
        s.half_extents = half_ext;
        s.convex_radius = 0.03f;
        s.is_dynamic_tool = dynamic_tool ? 1u : 0u;
        s.grain_tool_mode = (grain_mode != 0xFFu)
            ? grain_mode
            : static_cast<uint8_t>(dynamic_tool ? kGrainToolBucketShell : kGrainToolObbBody);
        s.skip_when_cutting_edge_active = skip_on_cutting_edge;
        return true;
    }

    bool add_capsule(const char* name, int32_t part, Vec3 pos, float half_len, float radius, Quat rot = quat_identity()) {
        if (shape_count >= kMaxCollidersPerVehicle) return false;
        auto& s = shapes[shape_count++];
        cstr_copy(s.name, sizeof(s.name), name);
        s.kind = DT_VF_COL_CAPSULE;
        s.parent_part_idx = part;
        s.local_pos = pos;
        s.local_rot = quat_normalize(rot);
        s.half_extents = {half_len, radius, radius};
        s.convex_radius = 0.0f;
        s.is_dynamic_tool = 0u;
        s.grain_tool_mode = kGrainToolObbBody;
        s.skip_when_cutting_edge_active = false;
        return true;
    }

    bool add_sphere(const char* name, int32_t part, Vec3 pos, float radius) {
        if (shape_count >= kMaxCollidersPerVehicle) return false;
        auto& s = shapes[shape_count++];
        cstr_copy(s.name, sizeof(s.name), name);
        s.kind = DT_VF_COL_SPHERE;
        s.parent_part_idx = part;
        s.local_pos = pos;
        s.local_rot = quat_identity();
        s.half_extents = {radius, radius, radius};
        s.convex_radius = radius;
        s.is_dynamic_tool = 0u;
        s.grain_tool_mode = kGrainToolObbBody;
        s.skip_when_cutting_edge_active = false;
        return true;
    }

    bool add_cylinder(const char* name, int32_t part, Vec3 pos, float half_height, float radius,
                      Quat rot = quat_identity(), uint8_t grain_mode = kGrainToolWheelCyl) {
        if (shape_count >= kMaxCollidersPerVehicle) return false;
        auto& s = shapes[shape_count++];
        cstr_copy(s.name, sizeof(s.name), name);
        s.kind = DT_VF_COL_CYLINDER;
        s.parent_part_idx = part;
        s.local_pos = pos;
        s.local_rot = quat_normalize(rot);
        s.half_extents = {half_height, radius, radius};
        s.convex_radius = minf(radius * 0.25f, 0.04f);
        s.is_dynamic_tool = 0u;
        s.grain_tool_mode = grain_mode;
        s.skip_when_cutting_edge_active = false;
        return true;
    }

    bool add_convex_hull(const char* name, int32_t part, Vec3 pos, Vec3 half_ext,
                         Quat rot = quat_identity(), float conv_radius = 0.04f) {
        if (shape_count >= kMaxCollidersPerVehicle) return false;
        auto& s = shapes[shape_count++];
        cstr_copy(s.name, sizeof(s.name), name);
        s.kind = DT_VF_COL_CONVEX_HULL;
        s.parent_part_idx = part;
        s.local_pos = pos;
        s.local_rot = quat_normalize(rot);
        s.half_extents = half_ext;
        s.convex_radius = maxf(0.01f, conv_radius);
        s.is_dynamic_tool = 0u;
        s.grain_tool_mode = kGrainToolObbBody;
        s.skip_when_cutting_edge_active = false;
        return true;
    }

    bool add_walkable_deck(const char* name, int32_t part, Vec3 pos, Vec3 half_ext, Quat rot = quat_identity()) {
        if (shape_count >= kMaxCollidersPerVehicle) return false;
        auto& s = shapes[shape_count++];
        cstr_copy(s.name, sizeof(s.name), name);
        s.kind = DT_VF_COL_WALKABLE_DECK;
        s.parent_part_idx = part;
        s.local_pos = pos;
        s.local_rot = quat_normalize(rot);
        s.half_extents = half_ext;
        s.is_dynamic_tool = 0u;
        s.grain_tool_mode = kGrainToolNone;
        s.skip_when_cutting_edge_active = false;
        return true;
    }

    bool add_trigger(const char* name, int32_t part, Vec3 pos, Vec3 half_ext, Quat rot = quat_identity()) {
        if (shape_count >= kMaxCollidersPerVehicle) return false;
        auto& s = shapes[shape_count++];
        cstr_copy(s.name, sizeof(s.name), name);
        s.kind = DT_VF_COL_TRIGGER_ZONE;
        s.parent_part_idx = part;
        s.local_pos = pos;
        s.local_rot = quat_normalize(rot);
        s.half_extents = half_ext;
        s.is_dynamic_tool = 0u;
        s.grain_tool_mode = kGrainToolNone;
        s.skip_when_cutting_edge_active = false;
        return true;
    }

    bool validate(uint32_t part_count) const {
        if (shape_count > kMaxCollidersPerVehicle || probe_count > kMaxGroundProbes) return false;
        for (uint32_t i = 0; i < shape_count; ++i) {
            if (shapes[i].parent_part_idx >= 0 && static_cast<uint32_t>(shapes[i].parent_part_idx) >= part_count)
                return false;
        }
        return true;
    }

    bool add_probe(Vec3 pos, float rest_len, float k, float c, float radius, int8_t wheel_slot = -1) {
        if (probe_count >= kMaxGroundProbes) return false;
        auto& p = probes[probe_count++];
        p.local_pos = pos;
        p.rest_length_m = rest_len;
        p.spring_k = k;
        p.damper_c = c;
        p.radius_m = radius;
        p.wheel_slot = wheel_slot;
        return true;
    }

    /* Export all solid (ObjectLayer 1 dynamic / ObjectLayer 2 kinematic) shapes into Jolt compound descriptors.
     * Excludes hidden modular parts, TriggerZones (non-solid), and WalkableDecks (ObjectLayer 8).
     * When `for_dynamic_hull` is true (live Jolt Dynamic rigid bodies driven by Wheel/Track stations):
     *   - Skips wheel cylinders & wheel spheres (handled by multi-ray suspension/traction; retained for GrainSystem)
     *   - Optionally skips submerging cutting tools (`exclude_submerging_tool`, e.g. spinning TX240 rock boom)
     *   - Enforces a clean 0.18 m underbody bump-stop clearance on root chassis/track frames so hull boxes
     *     never double-bounce or snag against ground facets while suspension stations carry the machine. */
    uint32_t export_jolt_solid_shapes(
        const ArrangementPose& pose,
        DtJoltChildShapeDesc* out_buf,
        uint32_t cap,
        bool for_dynamic_hull = false,
        bool exclude_submerging_tool = false
    ) const {
        uint32_t n = 0u;
        for (uint32_t i = 0; i < shape_count && n < cap; ++i) {
            const auto& s = shapes[i];
            if (s.kind == DT_VF_COL_TRIGGER_ZONE || s.kind == DT_VF_COL_WALKABLE_DECK) continue;
            if (for_dynamic_hull) {
                if (s.grain_tool_mode == kGrainToolWheelCyl || s.kind == DT_VF_COL_SPHERE) continue;
                if (exclude_submerging_tool && s.is_dynamic_tool != 0u) continue;
            }
            if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle
                && pose.visible[s.parent_part_idx] == 0u) {
                continue;
            }
            Vec3 vp = (s.parent_part_idx >= 0)
                ? pose.point_in_vehicle_space(static_cast<uint32_t>(s.parent_part_idx), s.local_pos)
                : s.local_pos;
            Quat vq = s.local_rot;
            if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle) {
                vq = quat_normalize(quat_mul(pose.model_space[s.parent_part_idx].rot, s.local_rot));
            }
            Vec3 ext = s.half_extents;
            if (for_dynamic_hull && s.kind == DT_VF_COL_BOX && s.is_dynamic_tool == 0u) {
                // Keep all non-tool structural chassis & track-frame hulls clear of static ground plane
                // so wheels/tracks ride purely on our critically-damped suspension probes (hull acts as bump-stop).
                // Per-profile min_hull_bottom_y (when > 0, clamped >= 0.14 m) avoids oversized gaps on heavy crawlers.
                const float bottom_y = vp.y - ext.y;
                const float min_hull_bottom = (isfinite_f(min_hull_bottom_y) && min_hull_bottom_y > 0.0f)
                    ? clampf(min_hull_bottom_y, 0.14f, 0.40f)
                    : 0.20f;
                if (bottom_y < min_hull_bottom && ext.y > 0.14f) {
                    const float trim = minf(min_hull_bottom - bottom_y, ext.y - 0.10f);
                    ext.y -= trim * 0.5f;
                    vp.y  += trim * 0.5f;
                }
            }
            DtJoltChildShapeDesc d{};
            d.pos[0] = vp.x; d.pos[1] = vp.y; d.pos[2] = vp.z; d.pos[3] = 0.0f;
            d.quat[0] = vq.x; d.quat[1] = vq.y; d.quat[2] = vq.z; d.quat[3] = vq.w;
            if (s.kind == DT_VF_COL_CAPSULE) {
                d.extents[0] = ext.x;
                d.extents[1] = ext.y;
                d.extents[2] = ext.y;
                d.is_capsule = 1u;
            } else if (s.kind == DT_VF_COL_CYLINDER) {
                // Export cylinder as rounded capsule approximation matching radius and axial length
                const float r = maxf(0.02f, ext.y);
                const float half_len = maxf(0.01f, ext.x - r * 0.25f);
                d.extents[0] = half_len;
                d.extents[1] = r;
                d.extents[2] = r;
                d.is_capsule = 1u;
                d.convex_radius = minf(s.convex_radius, r * 0.25f);
            } else if (s.kind == DT_VF_COL_SPHERE) {
                // Export sphere as zero-axis capsule with true radius = half_extents.x
                const float r = maxf(0.02f, ext.x);
                d.extents[0] = 0.005f;
                d.extents[1] = r;
                d.extents[2] = r;
                d.is_capsule = 1u;
                d.convex_radius = r;
            } else if (s.kind == DT_VF_COL_CONVEX_HULL) {
                d.extents[0] = ext.x;
                d.extents[1] = ext.y;
                d.extents[2] = ext.z;
                d.is_capsule = 0u;
                d.convex_radius = s.convex_radius;
                d.hull_flag = 1.0f;
            } else {
                d.extents[0] = ext.x;
                d.extents[1] = ext.y;
                d.extents[2] = ext.z;
                d.is_capsule = 0u;
                d.convex_radius = s.convex_radius;
            }
            out_buf[n++] = d;
        }
        return n;
    }

    uint32_t export_jolt_walkable_shapes(const ArrangementPose& pose, DtJoltChildShapeDesc* out_buf, uint32_t cap) const {
        uint32_t n = 0u;
        for (uint32_t i = 0; i < shape_count && n < cap; ++i) {
            const auto& s = shapes[i];
            if (s.kind != DT_VF_COL_WALKABLE_DECK) continue;
            if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle
                && pose.visible[s.parent_part_idx] == 0u) {
                continue;
            }
            const Vec3 vp = (s.parent_part_idx >= 0)
                ? pose.point_in_vehicle_space(static_cast<uint32_t>(s.parent_part_idx), s.local_pos)
                : s.local_pos;
            Quat vq = s.local_rot;
            if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle) {
                vq = quat_normalize(quat_mul(pose.model_space[s.parent_part_idx].rot, s.local_rot));
            }
            DtJoltChildShapeDesc d{};
            d.pos[0] = vp.x; d.pos[1] = vp.y; d.pos[2] = vp.z;
            d.quat[0] = vq.x; d.quat[1] = vq.y; d.quat[2] = vq.z; d.quat[3] = vq.w;
            d.extents[0] = s.half_extents.x;
            d.extents[1] = s.half_extents.y;
            d.extents[2] = s.half_extents.z;
            d.convex_radius = 0.02f;
            out_buf[n++] = d;
        }
        return n;
    }
};

using TerrainHeightFn = float (*)(double x, double z, float ref_y, void* ctx);

/* Generic terrain excavation cut parameters (shared across buckets, blades, rippers, and trenchers). */
struct TerrainDigParams {
    float max_cut_m = 0.026f;
    float hardness_scale = 1.0f;
};

constexpr uint32_t kToolEdgeSampleCount = 5u;

struct CollisionContactResult {
    Vec3 force_world{};
    Vec3 torque_world{};
    Vec3 support_normal_world{0.0f, 1.0f, 0.0f}; /* Average grounded slope normal (clamped <= 35 deg tilt) */
    float wheel_comp[8] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    uint32_t grounded_probes = 0u;
    float tool_dig_load = 0.0f; /* Dynamic blade/bucket ground contact resistance [0..1] */
    bool engine_flooded = false;
    float lowest_clearance_m = 999.0f;
    float max_impact_speed_mps = 0.0f; /* Hard chassis/underbody vertical landing impact speed */
    Vec3 tool_contact_world{};         /* World position of deepest dynamic tool terrain contact */
    float tool_contact_pen_m = 0.0f;
    float tool_contact_speed_mps = 0.0f;
    // Multi-point cutting-edge contact telemetry (5 width-spaced samples across bucket/blade lip)
    uint8_t has_cutting_edge = 0u;
    Vec3 edge_world[kToolEdgeSampleCount]{};
    float edge_pen_m[kToolEdgeSampleCount]{};
    float bucket_world_pitch_rad = 0.0f; /* 0=level floor, +ve=tipped nose-down (dump/bite), -ve=curled back */
    Vec3 bucket_fwd_world{};             /* Unit floor vector from heel to cutting lip in world space */
};

/* Compute world-space AABB enveloping all solid shapes of a vehicle instance. */
inline Aabb compute_vehicle_world_aabb(const CollisionProfileDef& col, const ArrangementPose& pose,
                                       const Vec3d& world_pos, const Mat3& basis) {
    Aabb box{};
    bool first = true;
    for (uint32_t i = 0; i < col.shape_count; ++i) {
        const auto& s = col.shapes[i];
        if (s.kind == DT_VF_COL_TRIGGER_ZONE) continue;
        if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle
            && pose.visible[s.parent_part_idx] == 0u) {
            continue;
        }
        const Vec3 vp = (s.parent_part_idx >= 0)
            ? pose.point_in_vehicle_space(static_cast<uint32_t>(s.parent_part_idx), s.local_pos)
            : s.local_pos;
        const Vec3 wp_rel = basis.mul(vp);
        const Vec3 wp{
            static_cast<float>(world_pos.x) + wp_rel.x,
            static_cast<float>(world_pos.y) + wp_rel.y,
            static_cast<float>(world_pos.z) + wp_rel.z,
        };
        Quat vq = s.local_rot;
        if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle) {
            vq = quat_normalize(quat_mul(pose.model_space[s.parent_part_idx].rot, s.local_rot));
        }
        const Mat3 sm = quat_to_mat3(vq);
        const Vec3 wx = basis.mul(sm.right());
        const Vec3 wy = basis.mul(sm.up());
        const Vec3 wz = basis.mul(sm.forward());
        const float ex = absf(wx.x) * s.half_extents.x + absf(wy.x) * s.half_extents.y + absf(wz.x) * s.half_extents.z + 0.05f;
        const float ey = absf(wx.y) * s.half_extents.x + absf(wy.y) * s.half_extents.y + absf(wz.y) * s.half_extents.z + 0.05f;
        const float ez = absf(wx.z) * s.half_extents.x + absf(wy.z) * s.half_extents.y + absf(wz.z) * s.half_extents.z + 0.05f;
        const Vec3 lo{wp.x - ex, wp.y - ey, wp.z - ez};
        const Vec3 hi{wp.x + ex, wp.y + ey, wp.z + ez};
        if (first) {
            box.min_pt = lo;
            box.max_pt = hi;
            first = false;
        } else {
            box.min_pt.x = minf(box.min_pt.x, lo.x);
            box.min_pt.y = minf(box.min_pt.y, lo.y);
            box.min_pt.z = minf(box.min_pt.z, lo.z);
            box.max_pt.x = maxf(box.max_pt.x, hi.x);
            box.max_pt.y = maxf(box.max_pt.y, hi.y);
            box.max_pt.z = maxf(box.max_pt.z, hi.z);
        }
    }
    if (first) {
        const float r = maxf(1.2f, col.bounding_radius_m);
        const Vec3 c{static_cast<float>(world_pos.x), static_cast<float>(world_pos.y), static_cast<float>(world_pos.z)};
        box.min_pt = {c.x - r, c.y - r, c.z - r};
        box.max_pt = {c.x + r, c.y + r, c.z + r};
    }
    return box;
}

/* Test whether a world-space point (e.g. avatar position) lies inside any visible TriggerZone (OBB). */
inline bool point_in_trigger_zone(const CollisionProfileDef& col, const ArrangementPose& pose,
                                  const Vec3d& veh_pos, const Mat3& basis, const Vec3d& test_pt) {
    const Vec3 rel_v = basis.mul_transpose(test_pt - veh_pos);
    for (uint32_t i = 0; i < col.shape_count; ++i) {
        const auto& s = col.shapes[i];
        if (s.kind != DT_VF_COL_TRIGGER_ZONE) continue;
        if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle
            && pose.visible[s.parent_part_idx] == 0u) {
            continue;
        }
        const Vec3 ctr = (s.parent_part_idx >= 0)
            ? pose.point_in_vehicle_space(static_cast<uint32_t>(s.parent_part_idx), s.local_pos)
            : s.local_pos;
        Quat vq = s.local_rot;
        if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle) {
            vq = quat_normalize(quat_mul(pose.model_space[s.parent_part_idx].rot, s.local_rot));
        }
        const Vec3 d = quat_rotate(quat_conjugate(vq), rel_v - ctr);
        if (absf(d.x) <= s.half_extents.x && absf(d.y) <= s.half_extents.y && absf(d.z) <= s.half_extents.z) {
            return true;
        }
    }
    return false;
}

/* Evaluate terrain spring-damper probes, multi-point cutting-edge/tool contact, chassis terrain contact,
 * and water flood ingestion. All contact torques are computed around `com_local` (Center of Mass) so
 * braking, acceleration, and digging never generate spurious ground-origin flip torques! */
inline CollisionContactResult evaluate_terrain_and_water(
    const CollisionProfileDef& col,
    const ArrangementPose& pose,
    const Vec3d& pos,
    const Mat3& basis,
    const Vec3& vel,
    const Vec3& ang_vel,
    TerrainHeightFn terrain_fn,
    TerrainHeightFn water_fn,
    void* world_ctx,
    float live_wheel_radius_m = 0.0f,
    float spring_scale = 1.0f,
    Vec3 com_local = {0.0f, 0.55f, 0.0f},
    float vehicle_mass_kg = 2680.0f,
    bool allow_dynamic_tool_submerge = false
) {
    CollisionContactResult out{};
    const float k_scale = clampf(spring_scale, 0.35f, 1.75f);
    const float c_scale = sqrtf_fast(k_scale);
    const Vec3 com_w = basis.mul(com_local);
    const float veh_weight_n = maxf(250.0f, vehicle_mass_kg) * 9.81f;

    if (terrain_fn) {
        const Vec3 veh_up = basis.up();
        Vec3 support_nrm_acc{};
        constexpr double kPatchStepM = 0.16;
        constexpr float kInvTwoPatch = 1.0f / static_cast<float>(2.0 * kPatchStepM);

        // Reject wheel/track ground probes when rolled past ~81 deg or inverted so roof/side rests on chassis hulls only!
        for (uint32_t i = 0; veh_up.y > 0.15f && i < col.probe_count && i < kMaxGroundProbes; ++i) {
            const auto& pr = col.probes[i];
            const Vec3 r_w = basis.mul(pr.local_pos);
            const Vec3 r_com = r_w - com_w;
            const double px = pos.x + r_w.x;
            const double py = pos.y + r_w.y;
            const double pz = pos.z + r_w.z;
            const float ref_y = static_cast<float>(py);
            const float hc = terrain_fn(px, pz, ref_y, world_ctx);
            if (!isfinite_f(hc)) continue;

            // 5-point tyre contact-patch filter suppresses sharp 0.25 m heightfield facet kinks
            // while recovering the true local terrain surface normal for slope-aligned suspension.
            float gy = hc;
            Vec3 ground_nrm{0.0f, 1.0f, 0.0f};
            if (pr.wheel_slot >= 0) {
                float hpx = terrain_fn(px + kPatchStepM, pz, ref_y, world_ctx);
                float hmx = terrain_fn(px - kPatchStepM, pz, ref_y, world_ctx);
                float hpz = terrain_fn(px, pz + kPatchStepM, ref_y, world_ctx);
                float hmz = terrain_fn(px, pz - kPatchStepM, ref_y, world_ctx);
                if (!isfinite_f(hpx)) hpx = hc;
                if (!isfinite_f(hmx)) hmx = hc;
                if (!isfinite_f(hpz)) hpz = hc;
                if (!isfinite_f(hmz)) hmz = hc;
                gy = 0.40f * hc + 0.15f * (hpx + hmx + hpz + hmz);
                const float dhdx = (hpx - hmx) * kInvTwoPatch;
                const float dhdz = (hpz - hmz) * kInvTwoPatch;
                ground_nrm = normalize_or({-dhdx, 1.0f, -dhdz}, {0.0f, 1.0f, 0.0f});
            }

            const Vec3 support_axis = normalize_or({
                lerpf(veh_up.x, ground_nrm.x, 0.55f),
                lerpf(veh_up.y, ground_nrm.y, 0.55f),
                lerpf(veh_up.z, ground_nrm.z, 0.55f),
            }, {0.0f, 1.0f, 0.0f});
            const float cos_slope = clampf(support_axis.y, 0.72f, 1.0f);
            const float eff_rad = (pr.wheel_slot >= 0 && live_wheel_radius_m > 0.05f) ? live_wheel_radius_m : pr.radius_m;
            const float clearance = (ref_y - gy) * cos_slope - eff_rad;
            if (clearance < out.lowest_clearance_m) out.lowest_clearance_m = clearance;

            const float comp = pr.rest_length_m - clearance;
            if (comp > 0.0f) {
                ++out.grounded_probes;
                support_nrm_acc += ground_nrm;
                const float comp_norm = clampf(comp / maxf(pr.rest_length_m, 0.05f), 0.0f, 1.0f);
                if (pr.wheel_slot >= 0 && pr.wheel_slot < 8) {
                    out.wheel_comp[pr.wheel_slot] = comp_norm;
                }
                const Vec3 pt_vel = vel + cross(ang_vel, r_com);
                const float v_along_n = dot(pt_vel, support_axis);
                if (comp_norm > 0.85f && -v_along_n > out.max_impact_speed_mps) {
                    out.max_impact_speed_mps = -v_along_n;
                }
                const float eff_k = (pr.wheel_slot >= 0) ? (pr.spring_k * k_scale) : pr.spring_k;
                const float base_c = (pr.wheel_slot >= 0) ? (pr.damper_c * c_scale) : pr.damper_c;
                // Asymmetric rebound damping (1.27x on upward extension -> zeta_comp ~0.85, zeta_rebound ~1.08)
                const float eff_c = (pr.wheel_slot >= 0 && v_along_n > 0.0f) ? (base_c * 1.27f) : base_c;
                const float fn = clampf(comp * eff_k - v_along_n * eff_c, 0.0f, veh_weight_n * 1.85f);
                const Vec3 f = support_axis * fn;
                out.force_world += f;
                out.torque_world += cross(r_com, f);
            }
        }

        if (out.grounded_probes > 0u) {
            Vec3 avg_n = normalize_or(support_nrm_acc, {0.0f, 1.0f, 0.0f});
            // Clamp support normal to max 35 deg from vertical so rollover stabilization stays safe on cliffs
            constexpr float kCos35 = 0.819152f;
            constexpr float kSin35 = 0.573576f;
            if (avg_n.y < kCos35) {
                const float horiz = sqrtf_fast(avg_n.x * avg_n.x + avg_n.z * avg_n.z);
                if (horiz > 1e-5f) {
                    avg_n = {avg_n.x * (kSin35 / horiz), kCos35, avg_n.z * (kSin35 / horiz)};
                } else {
                    avg_n = {0.0f, 1.0f, 0.0f};
                }
            }
            out.support_normal_world = avg_n;
        }

        // Precision multi-point bucket/blade cutting-edge + heel terrain contact (prevents 6-panel force stacking & flipping!)
        const bool use_explicit_edge = col.cutting_edge.enabled
            && col.cutting_edge.parent_part_idx >= 0
            && static_cast<uint32_t>(col.cutting_edge.parent_part_idx) < kMaxPartsPerVehicle
            && pose.visible[col.cutting_edge.parent_part_idx] != 0u;
        if (use_explicit_edge) {
            out.has_cutting_edge = 1u;
            const uint32_t bpid = static_cast<uint32_t>(col.cutting_edge.parent_part_idx);
            const Vec3 lip_v  = pose.point_in_vehicle_space(bpid, col.cutting_edge.lip_center_local);
            const Vec3 heel_v = pose.point_in_vehicle_space(bpid, col.cutting_edge.heel_center_local);
            const Vec3 floor_w = basis.mul(lip_v - heel_v);
            out.bucket_fwd_world = normalize_or(floor_w, basis.forward());
            // +pitch = nose tipped downward toward ground (dumping / biting), 0 = level floor, -ve = curled back
            const float f_horiz = sqrtf_fast(out.bucket_fwd_world.x * out.bucket_fwd_world.x
                                           + out.bucket_fwd_world.z * out.bucket_fwd_world.z);
            out.bucket_world_pitch_rad = -atan2f_fast(out.bucket_fwd_world.y, maxf(f_horiz, 1e-4f));

            const float hw = maxf(0.10f, col.cutting_edge.half_width_m);
            static constexpr float kEdgeFrac[kToolEdgeSampleCount] = {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f};
            float sum_edge_pen = 0.0f;
            float sum_tool_fn = 0.0f;
            Vec3 tool_force_acc{};
            Vec3 tool_torque_acc{};

            // 5 cutting-edge points across bucket width
            for (uint32_t k = 0u; k < kToolEdgeSampleCount; ++k) {
                const Vec3 p_local{
                    col.cutting_edge.lip_center_local.x + kEdgeFrac[k] * hw,
                    col.cutting_edge.lip_center_local.y,
                    col.cutting_edge.lip_center_local.z,
                };
                const Vec3 vp = pose.point_in_vehicle_space(bpid, p_local);
                const Vec3 r_w = basis.mul(vp);
                const Vec3 r_com = r_w - com_w;
                const double wx = pos.x + r_w.x;
                const double wy = pos.y + r_w.y;
                const double wz = pos.z + r_w.z;
                out.edge_world[k] = {static_cast<float>(wx), static_cast<float>(wy), static_cast<float>(wz)};
                const float gy = terrain_fn(wx, wz, static_cast<float>(wy) + 0.5f, world_ctx);
                if (!isfinite_f(gy)) continue;
                const float pen = gy - static_cast<float>(wy);
                if (pen > 0.0f) {
                    out.edge_pen_m[k] = pen;
                    sum_edge_pen += pen;
                    const Vec3 pt_vel = vel + cross(ang_vel, r_com);
                    const float speed_h = sqrtf_fast(pt_vel.x * pt_vel.x + pt_vel.z * pt_vel.z);
                    if (pen > out.tool_contact_pen_m) {
                        out.tool_contact_pen_m = pen;
                        out.tool_contact_speed_mps = speed_h;
                        out.tool_contact_world = out.edge_world[k];
                    }
                    // Soft per-sample vertical support (5 samples share total weight cap cleanly!)
                    const float fn_i = clampf(pen * 9500.0f - pt_vel.y * 1100.0f, 0.0f, veh_weight_n * 0.24f);
                    sum_tool_fn += fn_i;
                    tool_force_acc.y += fn_i;
                    // Damp lever arm slightly so digging into soil smoothly props front tyres without ever backflipping
                    tool_torque_acc += cross(r_com * 0.65f, {0.0f, fn_i, 0.0f});
                }
            }

            // 2 rear heel points prevent bucket underside from sinking through ground when curled/carrying low
            static constexpr float kHeelFrac[2] = {-0.75f, 0.75f};
            for (int k = 0; k < 2; ++k) {
                const Vec3 p_local{
                    col.cutting_edge.heel_center_local.x + kHeelFrac[k] * hw,
                    col.cutting_edge.heel_center_local.y,
                    col.cutting_edge.heel_center_local.z,
                };
                const Vec3 vp = pose.point_in_vehicle_space(bpid, p_local);
                const Vec3 r_w = basis.mul(vp);
                const Vec3 r_com = r_w - com_w;
                const float gy = terrain_fn(pos.x + r_w.x, pos.z + r_w.z, static_cast<float>(pos.y + r_w.y) + 0.5f, world_ctx);
                if (!isfinite_f(gy)) continue;
                const float pen = gy - static_cast<float>(pos.y + r_w.y);
                if (pen > 0.0f) {
                    const Vec3 pt_vel = vel + cross(ang_vel, r_com);
                    const float fn_i = clampf(pen * 14000.0f - pt_vel.y * 1600.0f, 0.0f, veh_weight_n * 0.35f);
                    sum_tool_fn += fn_i;
                    tool_force_acc.y += fn_i;
                    tool_torque_acc += cross(r_com * 0.65f, {0.0f, fn_i, 0.0f});
                }
            }

            // Cap combined bucket vertical reaction at 0.88x vehicle weight (real hydraulic downforce can lightly
            // lift the front wheels when grading, never catapult or flip the chassis!)
            const float max_tool_fn = veh_weight_n * 0.88f;
            if (sum_tool_fn > max_tool_fn && sum_tool_fn > 1.0f) {
                const float s = max_tool_fn / sum_tool_fn;
                tool_force_acc = tool_force_acc * s;
                tool_torque_acc = tool_torque_acc * s;
            }
            out.force_world += tool_force_acc;
            out.torque_world += tool_torque_acc;

            // Smooth horizontal digging resistance applied through CoG (zero flip torque!)
            const float avg_pen = sum_edge_pen / static_cast<float>(kToolEdgeSampleCount);
            if (avg_pen > 0.004f) {
                const float v_h = sqrtf_fast(vel.x * vel.x + vel.z * vel.z);
                out.tool_dig_load = clampf(avg_pen * 6.5f * (0.28f + 0.72f * clampf(v_h / 2.2f, 0.0f, 1.0f)), 0.0f, 1.0f);
                if (v_h > 0.05f) {
                    const float drag_mag = minf(out.tool_dig_load * veh_weight_n * 0.42f, v_h * maxf(250.0f, vehicle_mass_kg) * 6.0f);
                    out.force_world.x -= (vel.x / v_h) * drag_mag;
                    out.force_world.z -= (vel.z / v_h) * drag_mag;
                }
            }
        } else {
            // Fallback generic dynamic tool terrain contact for blueprints without an explicit cutting edge
            float sum_dyn_fn = 0.0f;
            Vec3 dyn_force{};
            Vec3 dyn_torque{};
            for (uint32_t i = 0; i < col.shape_count; ++i) {
                const auto& s = col.shapes[i];
                if (!s.is_dynamic_tool) continue;
                if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle
                    && pose.visible[s.parent_part_idx] == 0u) {
                    continue;
                }
                const Vec3 vp = (s.parent_part_idx >= 0)
                    ? pose.point_in_vehicle_space(static_cast<uint32_t>(s.parent_part_idx), s.local_pos)
                    : s.local_pos;
                Quat vq = s.local_rot;
                if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle) {
                    vq = quat_normalize(quat_mul(pose.model_space[s.parent_part_idx].rot, s.local_rot));
                }
                const Mat3 sm = quat_to_mat3(vq);
                const Vec3 wx = basis.mul(sm.right());
                const Vec3 wy = basis.mul(sm.up());
                const Vec3 wz = basis.mul(sm.forward());
                const float half_y_world = absf(wx.y) * s.half_extents.x
                                         + absf(wy.y) * s.half_extents.y
                                         + absf(wz.y) * s.half_extents.z;

                const Vec3 r_w = basis.mul(vp);
                const Vec3 r_com = r_w - com_w;
                const float gy = terrain_fn(pos.x + r_w.x, pos.z + r_w.z, static_cast<float>(pos.y + r_w.y), world_ctx);
                if (!isfinite_f(gy)) continue;
                const float bottom_y = static_cast<float>(pos.y + r_w.y) - half_y_world;
                const float pen = gy - bottom_y;
                if (pen > 0.0f) {
                    const Vec3 pt_vel = vel + cross(ang_vel, r_com);
                    const float speed_h = sqrtf_fast(pt_vel.x * pt_vel.x + pt_vel.z * pt_vel.z);
                    const float dig = clampf(pen * 3.5f * (0.35f + 0.65f * clampf(speed_h / 3.0f, 0.0f, 1.0f)), 0.0f, 1.0f);
                    if (dig > out.tool_dig_load) out.tool_dig_load = dig;
                    if (pen > out.tool_contact_pen_m) {
                        out.tool_contact_pen_m = pen;
                        out.tool_contact_speed_mps = speed_h;
                        out.tool_contact_world = {
                            static_cast<float>(pos.x + r_w.x),
                            bottom_y,
                            static_cast<float>(pos.z + r_w.z),
                        };
                    }
                    if (!allow_dynamic_tool_submerge) {
                        const float fn = clampf(pen * 18000.0f - pt_vel.y * 2200.0f, 0.0f, veh_weight_n * 0.45f);
                        sum_dyn_fn += fn;
                        dyn_force.y += fn;
                        dyn_torque += cross(r_com * 0.65f, {0.0f, fn, 0.0f});
                    }
                }
            }
            const float max_dyn_fn = veh_weight_n * 0.90f;
            if (sum_dyn_fn > max_dyn_fn && sum_dyn_fn > 1.0f) {
                const float sc = max_dyn_fn / sum_dyn_fn;
                dyn_force = dyn_force * sc;
                dyn_torque = dyn_torque * sc;
            }
            out.force_world += dyn_force;
            out.torque_world += dyn_torque;
        }

        // Solid chassis / roll-cage / cab terrain contact (prevents inverted or bottomed-out vehicles from sinking)
        for (uint32_t i = 0; i < col.shape_count; ++i) {
            const auto& s = col.shapes[i];
            if (s.is_dynamic_tool) continue;
            if (s.kind == DT_VF_COL_TRIGGER_ZONE || s.kind == DT_VF_COL_WALKABLE_DECK
                || s.kind == DT_VF_COL_SPHERE || s.grain_tool_mode == kGrainToolWheelCyl) {
                continue;
            }
            if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle
                && pose.visible[s.parent_part_idx] == 0u) {
                continue;
            }
            // When explicit cutting edge handles front boom/bucket contact, skip flagged couplers/brackets from double-bouncing
            if (use_explicit_edge && (s.skip_when_cutting_edge_active || cstr_eq(s.name, "qa_coupler"))) continue;

            const Vec3 vp = (s.parent_part_idx >= 0)
                ? pose.point_in_vehicle_space(static_cast<uint32_t>(s.parent_part_idx), s.local_pos)
                : s.local_pos;
            Quat vq = s.local_rot;
            if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle) {
                vq = quat_normalize(quat_mul(pose.model_space[s.parent_part_idx].rot, s.local_rot));
            }
            const Mat3 sm = quat_to_mat3(vq);
            const Vec3 wx = basis.mul(sm.right());
            const Vec3 wy = basis.mul(sm.up());
            const Vec3 wz = basis.mul(sm.forward());
            float hx = s.half_extents.x, hy = s.half_extents.y, hz = s.half_extents.z;
            if (s.kind == DT_VF_COL_CAPSULE) {
                hx = s.half_extents.y;
                hy = s.half_extents.x + s.half_extents.y;
                hz = s.half_extents.y;
            } else if (s.kind == DT_VF_COL_CYLINDER) {
                hx = s.half_extents.x;
                hy = s.half_extents.y;
                hz = s.half_extents.y;
            }
            const float half_y_world = absf(wx.y) * hx + absf(wy.y) * hy + absf(wz.y) * hz;
            const Vec3 r_w = basis.mul(vp);
            const Vec3 r_com = r_w - com_w;
            const float gy = terrain_fn(pos.x + r_w.x, pos.z + r_w.z, static_cast<float>(pos.y + r_w.y), world_ctx);
            if (!isfinite_f(gy)) continue;
            const float bottom_y = static_cast<float>(pos.y + r_w.y) - half_y_world;
            const float pen = gy - bottom_y;
            if (pen > 0.0f) {
                const Vec3 pt_vel = vel + cross(ang_vel, r_com);
                if (-pt_vel.y > out.max_impact_speed_mps) out.max_impact_speed_mps = -pt_vel.y;
                const float fn = clampf(pen * 34000.0f - pt_vel.y * 3600.0f, 0.0f, veh_weight_n * 1.15f);
                const float fx = clampf(-pt_vel.x * 1200.0f, -fn * 0.50f, fn * 0.50f);
                const float fz = clampf(-pt_vel.z * 1200.0f, -fn * 0.50f, fn * 0.50f);
                out.force_world += {fx, fn, fz};
                // Vertical normal creates stabilizing CoG righting torque; apply ground friction smoothly at CoG
                out.torque_world += cross(r_com, {0.0f, fn, 0.0f});
                if (-pen < out.lowest_clearance_m) out.lowest_clearance_m = -pen;
            }
        }
    }

    // Water flood-box ingestion check (matches Dirt Town machines/*.toml flood_center/flood_half)
    if (col.flood_box.enabled && water_fn) {
        const Vec3 r_w = basis.mul(col.flood_box.center);
        const float wy = water_fn(pos.x + r_w.x, pos.z + r_w.z, static_cast<float>(pos.y + r_w.y), world_ctx);
        const float flood_hy = absf(basis.right().y) * col.flood_box.half_extents.x
                             + absf(basis.up().y) * col.flood_box.half_extents.y
                             + absf(basis.forward().y) * col.flood_box.half_extents.z;
        const float intake_top = static_cast<float>(pos.y + r_w.y) + flood_hy;
        if (isfinite_f(wy) && wy > intake_top) {
            out.engine_flooded = true;
        }
    }
    return out;
}

/* Pairwise solid collision & impulse separation between two framework vehicles. */
inline bool resolve_vehicle_pair_collision(
    const Vec3d& pos_a, float rad_a, float mass_a, Vec3& vel_a, Vec3d& out_corr_a,
    const Vec3d& pos_b, float rad_b, float mass_b, Vec3& vel_b, Vec3d& out_corr_b,
    float restitution = 0.15f,
    float sep_fraction = 0.85f
) {
    out_corr_a = {};
    out_corr_b = {};
    const Vec3 diff = pos_b - pos_a;
    const float dist_sq = length_sq(diff);
    const float min_d = rad_a + rad_b;
    if (dist_sq >= min_d * min_d) return false;

    const float dist = sqrtf_fast(dist_sq);
    const Vec3 nrm = (dist > 1e-4f) ? (diff * (1.0f / dist)) : Vec3{1.0f, 0.0f, 0.0f};
    const float pen = min_d - dist;

    const float inv_ma = (mass_a > 1.0f) ? (1.0f / mass_a) : 0.0f;
    const float inv_mb = (mass_b > 1.0f) ? (1.0f / mass_b) : 0.0f;
    const float inv_sum = inv_ma + inv_mb;
    if (inv_sum <= 1e-9f) return false;

    // Positional separation proportional to inverse mass (soft Baumgarte fraction in fixed substeps)
    const float sep = pen * clampf(sep_fraction, 0.05f, 1.0f);
    out_corr_a = {-(nrm.x * sep * (inv_ma / inv_sum)), -(nrm.y * sep * (inv_ma / inv_sum)), -(nrm.z * sep * (inv_ma / inv_sum))};
    out_corr_b = { (nrm.x * sep * (inv_mb / inv_sum)),  (nrm.y * sep * (inv_mb / inv_sum)),  (nrm.z * sep * (inv_mb / inv_sum))};

    // Velocity impulse along collision normal
    const Vec3 rel_v = vel_b - vel_a;
    const float vn = dot(rel_v, nrm);
    if (vn < 0.0f) {
        const float j = -(1.0f + restitution) * vn / inv_sum;
        vel_a -= nrm * (j * inv_ma);
        vel_b += nrm * (j * inv_mb);
    }
    return true;
}

/* Test whether a vertical on-foot Walker capsule at world foot position `foot_w` overlaps any active solid collider. */
inline bool capsule_overlaps_solid_vehicle_shapes(
    const CollisionProfileDef& col,
    const ArrangementPose& pose,
    const Vec3d& veh_pos,
    const Mat3& basis,
    const Vec3d& foot_w,
    float capsule_radius_m = 0.38f,
    float capsule_height_m = 1.75f
) {
    const float r = maxf(0.15f, capsule_radius_m);
    const float h = maxf(0.80f, capsule_height_m);
    const float sample_y[3] = {
        minf(0.35f, h * 0.25f),
        h * 0.52f,
        maxf(h - 0.25f, h * 0.75f),
    };
    const float margin = r + 0.05f;
    for (uint32_t i = 0u; i < col.shape_count && i < kMaxCollidersPerVehicle; ++i) {
        const auto& s = col.shapes[i];
        if (s.kind == DT_VF_COL_TRIGGER_ZONE || s.kind == DT_VF_COL_WALKABLE_DECK) continue;
        if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle
            && pose.visible[s.parent_part_idx] == 0u) {
            continue;
        }
        const Vec3 ctr = (s.parent_part_idx >= 0)
            ? pose.point_in_vehicle_space(static_cast<uint32_t>(s.parent_part_idx), s.local_pos)
            : s.local_pos;
        Quat vq = s.local_rot;
        if (s.parent_part_idx >= 0 && static_cast<uint32_t>(s.parent_part_idx) < kMaxPartsPerVehicle) {
            vq = quat_normalize(quat_mul(pose.model_space[s.parent_part_idx].rot, s.local_rot));
        }
        const Quat vq_inv = quat_conjugate(vq);
        const Vec3 ext = (s.kind == DT_VF_COL_SPHERE)
            ? Vec3{s.half_extents.x, s.half_extents.x, s.half_extents.x}
            : ((s.kind == DT_VF_COL_CAPSULE || s.kind == DT_VF_COL_CYLINDER)
                ? Vec3{s.half_extents.x + s.half_extents.y, s.half_extents.y, s.half_extents.y}
                : s.half_extents);
        for (int k = 0; k < 3; ++k) {
            const Vec3d pt_w{foot_w.x, foot_w.y + static_cast<double>(sample_y[k]), foot_w.z};
            const Vec3 rel_v = basis.mul_transpose(pt_w - veh_pos);
            const Vec3 d = quat_rotate(vq_inv, rel_v - ctr);
            const float dx = maxf(0.0f, absf(d.x) - ext.x);
            const float dy = maxf(0.0f, absf(d.y) - ext.y);
            const float dz = maxf(0.0f, absf(d.z) - ext.z);
            if ((dx * dx + dy * dy + dz * dz) < (margin * margin)) {
                return true;
            }
        }
    }
    return false;
}

/* Compute a capsule-clear, terrain-safe world foot position when dismounting a vehicle.
 * Checks authored `local_exit` first, nudges outward along the exit direction if any solid collider overlaps
 * (e.g., lowered front bucket or angled slope), and falls back to vehicle left/right side clearance if needed. */
inline Vec3d compute_safe_dismount_position(
    const CollisionProfileDef& col,
    const ArrangementPose& pose,
    const Vec3d& veh_pos,
    const Quat& veh_rot,
    const Vec3& local_exit,
    TerrainHeightFn terrain_fn,
    void* terrain_ctx,
    float capsule_radius_m = 0.38f,
    float capsule_height_m = 1.75f
) {
    const Mat3 basis = quat_to_mat3(veh_rot);
    auto place_on_ground = [&](Vec3d p) -> Vec3d {
        if (terrain_fn) {
            const float gy = terrain_fn(p.x, p.z, static_cast<float>(p.y) + 4.0f, terrain_ctx);
            if (isfinite_f(gy)) {
                const double min_y = static_cast<double>(gy) + 0.15;
                if (p.y < min_y) p.y = min_y;
            }
        }
        return p;
    };

    const Vec3d base_w = place_on_ground(veh_pos + basis.mul(local_exit));
    if (!capsule_overlaps_solid_vehicle_shapes(col, pose, veh_pos, basis, base_w, capsule_radius_m, capsule_height_m)) {
        return base_w;
    }

    // Horizontal outward nudge direction derived from authored exit offset (fallback: vehicle left +X).
    Vec3 horiz_local{local_exit.x, 0.0f, local_exit.z};
    if (length_sq(horiz_local) < 1e-4f) horiz_local = {1.0f, 0.0f, 0.0f};
    Vec3 push_w = basis.mul(normalize_or(horiz_local, {1.0f, 0.0f, 0.0f}));
    push_w.y = 0.0f;
    push_w = normalize_or(push_w, {1.0f, 0.0f, 0.0f});

    for (int step = 1; step <= 6; ++step) {
        const double dist = 0.25 * static_cast<double>(step);
        const Vec3d cand = place_on_ground({
            base_w.x + static_cast<double>(push_w.x) * dist,
            base_w.y,
            base_w.z + static_cast<double>(push_w.z) * dist,
        });
        if (!capsule_overlaps_solid_vehicle_shapes(col, pose, veh_pos, basis, cand, capsule_radius_m, capsule_height_m)) {
            return cand;
        }
    }

    // Side fallback (vehicle left +X, then right -X) if front exit is obstructed by a lowered bucket/attachment.
    const float side_base = clampf(col.bounding_radius_m * 0.45f + 0.85f, 1.55f, 2.75f);
    for (int side = 0; side < 2; ++side) {
        const float sx = (side == 0) ? 1.0f : -1.0f;
        for (int step = 0; step <= 5; ++step) {
            const float x_off = sx * (side_base + 0.30f * static_cast<float>(step));
            const Vec3d cand = place_on_ground(veh_pos + basis.mul({x_off, maxf(0.05f, local_exit.y), 0.0f}));
            if (!capsule_overlaps_solid_vehicle_shapes(col, pose, veh_pos, basis, cand, capsule_radius_m, capsule_height_m)) {
                return cand;
            }
        }
    }
    return base_w;
}

/* Bounded on-foot dismount velocity: zero when parked/creeping, gentle horizontal carryover (<= 2.5 m/s) when moving. */
inline Vec3 compute_safe_dismount_velocity(const Vec3& veh_vel) {
    if (!isfinite_f(veh_vel.x) || !isfinite_f(veh_vel.z)) return {};
    const float h_sq = veh_vel.x * veh_vel.x + veh_vel.z * veh_vel.z;
    if (h_sq <= 0.35f * 0.35f) return {};
    const float h = sqrtf_fast(h_sq);
    const float clamped = minf(h, 2.5f);
    const float scale = clamped / maxf(h, 1e-4f);
    return {veh_vel.x * scale, 0.0f, veh_vel.z * scale};
}

} // namespace dt_vf
