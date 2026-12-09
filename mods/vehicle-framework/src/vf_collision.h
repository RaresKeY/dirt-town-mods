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

constexpr uint32_t kMaxCollidersPerVehicle = 16u;
constexpr uint32_t kMaxGroundProbes = 8u;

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
    uint8_t pad[3];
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

struct CollisionProfileDef {
    ColliderShapeDef shapes[kMaxCollidersPerVehicle];
    uint32_t shape_count;
    GroundProbeDef probes[kMaxGroundProbes];
    uint32_t probe_count;
    FloodBoxDef flood_box;
    float bounding_radius_m;

    bool add_box(const char* name, int32_t part, Vec3 pos, Vec3 half_ext,
                 Quat rot = quat_identity(), bool dynamic_tool = false) {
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
        return true;
    }

    bool add_cylinder(const char* name, int32_t part, Vec3 pos, float half_height, float radius, Quat rot = quat_identity()) {
        if (shape_count >= kMaxCollidersPerVehicle) return false;
        auto& s = shapes[shape_count++];
        cstr_copy(s.name, sizeof(s.name), name);
        s.kind = DT_VF_COL_CYLINDER;
        s.parent_part_idx = part;
        s.local_pos = pos;
        s.local_rot = quat_normalize(rot);
        s.half_extents = {half_height, radius, radius};
        s.convex_radius = minf(radius * 0.25f, 0.04f);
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

    /* Export all solid (ObjectLayer 2) shapes into Jolt compound descriptors.
     * Excludes hidden modular parts, TriggerZones (non-solid), and WalkableDecks (ObjectLayer 8). */
    uint32_t export_jolt_solid_shapes(const ArrangementPose& pose, DtJoltChildShapeDesc* out_buf, uint32_t cap) const {
        uint32_t n = 0u;
        for (uint32_t i = 0; i < shape_count && n < cap; ++i) {
            const auto& s = shapes[i];
            if (s.kind == DT_VF_COL_TRIGGER_ZONE || s.kind == DT_VF_COL_WALKABLE_DECK) continue;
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
            d.pos[0] = vp.x; d.pos[1] = vp.y; d.pos[2] = vp.z; d.pos[3] = 0.0f;
            d.quat[0] = vq.x; d.quat[1] = vq.y; d.quat[2] = vq.z; d.quat[3] = vq.w;
            if (s.kind == DT_VF_COL_CAPSULE) {
                d.extents[0] = s.half_extents.x;
                d.extents[1] = s.half_extents.y;
                d.extents[2] = s.half_extents.y;
                d.is_capsule = 1u;
            } else if (s.kind == DT_VF_COL_CYLINDER) {
                // Export cylinder as rounded capsule approximation matching radius and axial length
                const float r = maxf(0.02f, s.half_extents.y);
                const float half_len = maxf(0.01f, s.half_extents.x - r * 0.25f);
                d.extents[0] = half_len;
                d.extents[1] = r;
                d.extents[2] = r;
                d.is_capsule = 1u;
                d.convex_radius = minf(s.convex_radius, r * 0.25f);
            } else if (s.kind == DT_VF_COL_SPHERE) {
                // Export sphere as zero-axis capsule with true radius = half_extents.x
                const float r = maxf(0.02f, s.half_extents.x);
                d.extents[0] = 0.005f;
                d.extents[1] = r;
                d.extents[2] = r;
                d.is_capsule = 1u;
                d.convex_radius = r;
            } else if (s.kind == DT_VF_COL_CONVEX_HULL) {
                d.extents[0] = s.half_extents.x;
                d.extents[1] = s.half_extents.y;
                d.extents[2] = s.half_extents.z;
                d.is_capsule = 0u;
                d.convex_radius = s.convex_radius;
                d.hull_flag = 1.0f;
            } else {
                d.extents[0] = s.half_extents.x;
                d.extents[1] = s.half_extents.y;
                d.extents[2] = s.half_extents.z;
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

struct CollisionContactResult {
    Vec3 force_world{};
    Vec3 torque_world{};
    float wheel_comp[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    uint32_t grounded_probes = 0u;
    float tool_dig_load = 0.0f; /* Dynamic blade/bucket ground contact resistance [0..1] */
    bool engine_flooded = false;
    float lowest_clearance_m = 999.0f;
    float max_impact_speed_mps = 0.0f; /* Hard chassis/underbody vertical landing impact speed */
    Vec3 tool_contact_world{};         /* World position of deepest dynamic tool terrain contact */
    float tool_contact_pen_m = 0.0f;
    float tool_contact_speed_mps = 0.0f;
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

/* Evaluate terrain spring-damper probes, dynamic tool ground scrape, and water flood ingestion. */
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
    float spring_scale = 1.0f
) {
    CollisionContactResult out{};
    const float k_scale = clampf(spring_scale, 0.35f, 1.75f);
    const float c_scale = sqrtf_fast(k_scale);
    if (terrain_fn) {
        for (uint32_t i = 0; i < col.probe_count && i < kMaxGroundProbes; ++i) {
            const auto& pr = col.probes[i];
            const Vec3 r_w = basis.mul(pr.local_pos);
            const double px = pos.x + r_w.x;
            const double py = pos.y + r_w.y;
            const double pz = pos.z + r_w.z;
            const float gy = terrain_fn(px, pz, static_cast<float>(py), world_ctx);
            if (!isfinite_f(gy)) continue;
            const float eff_rad = (pr.wheel_slot >= 0 && live_wheel_radius_m > 0.05f) ? live_wheel_radius_m : pr.radius_m;
            const float clearance = static_cast<float>(py) - eff_rad - gy;
            if (clearance < out.lowest_clearance_m) out.lowest_clearance_m = clearance;

            const float comp = pr.rest_length_m - clearance;
            if (comp > 0.0f) {
                ++out.grounded_probes;
                const float comp_norm = clampf(comp / maxf(pr.rest_length_m, 0.05f), 0.0f, 1.0f);
                if (pr.wheel_slot >= 0 && pr.wheel_slot < 4) {
                    out.wheel_comp[pr.wheel_slot] = comp_norm;
                }
                const Vec3 pt_vel = vel + cross(ang_vel, r_w);
                if (comp_norm > 0.85f && -pt_vel.y > out.max_impact_speed_mps) {
                    out.max_impact_speed_mps = -pt_vel.y;
                }
                const float eff_k = (pr.wheel_slot >= 0) ? (pr.spring_k * k_scale) : pr.spring_k;
                const float eff_c = (pr.wheel_slot >= 0) ? (pr.damper_c * c_scale) : pr.damper_c;
                const float fn = maxf(0.0f, comp * eff_k - pt_vel.y * eff_c);
                const Vec3 f{0.0f, fn, 0.0f};
                out.force_world += f;
                out.torque_world += cross(r_w, f);
            }
        }

        // Dynamic attachment tools (skidsteer bucket / blade) terrain scrape & dig load feedback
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
            const float gy = terrain_fn(pos.x + r_w.x, pos.z + r_w.z, static_cast<float>(pos.y + r_w.y), world_ctx);
            if (!isfinite_f(gy)) continue;
            const float bottom_y = static_cast<float>(pos.y + r_w.y) - half_y_world;
            const float pen = gy - bottom_y;
            if (pen > 0.0f) {
                const Vec3 pt_vel = vel + cross(ang_vel, r_w);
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
                // Damped upward ground reaction prevents bucket tunneling without undamped spring bounce
                const float fn = clampf(pen * 42000.0f - pt_vel.y * 3800.0f, 0.0f, 65000.0f);
                out.force_world.y += fn;
                out.torque_world += cross(r_w, {0.0f, fn, 0.0f});
            }
        }

        // Solid chassis / roll-cage / cab terrain contact (prevents inverted or bottomed-out vehicles from sinking)
        for (uint32_t i = 0; i < col.shape_count; ++i) {
            const auto& s = col.shapes[i];
            if (s.is_dynamic_tool) continue;
            if (s.kind == DT_VF_COL_TRIGGER_ZONE || s.kind == DT_VF_COL_WALKABLE_DECK || s.kind == DT_VF_COL_SPHERE) {
                continue;
            }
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
            float hx = s.half_extents.x, hy = s.half_extents.y, hz = s.half_extents.z;
            if (s.kind == DT_VF_COL_CAPSULE) {
                hx = s.half_extents.y;
                hy = s.half_extents.x + s.half_extents.y;
                hz = s.half_extents.y;
            } else if (s.kind == DT_VF_COL_CYLINDER) {
                hx = s.half_extents.y;
                hy = s.half_extents.x;
                hz = s.half_extents.y;
            }
            const float half_y_world = absf(wx.y) * hx + absf(wy.y) * hy + absf(wz.y) * hz;
            const Vec3 r_w = basis.mul(vp);
            const float gy = terrain_fn(pos.x + r_w.x, pos.z + r_w.z, static_cast<float>(pos.y + r_w.y), world_ctx);
            if (!isfinite_f(gy)) continue;
            const float bottom_y = static_cast<float>(pos.y + r_w.y) - half_y_world;
            const float pen = gy - bottom_y;
            if (pen > 0.0f) {
                const Vec3 pt_vel = vel + cross(ang_vel, r_w);
                if (-pt_vel.y > out.max_impact_speed_mps) out.max_impact_speed_mps = -pt_vel.y;
                const float fn = clampf(pen * 52000.0f - pt_vel.y * 4200.0f, 0.0f, 80000.0f);
                const float fx = clampf(-pt_vel.x * 1600.0f, -fn * 0.65f, fn * 0.65f);
                const float fz = clampf(-pt_vel.z * 1600.0f, -fn * 0.65f, fn * 0.65f);
                const Vec3 f{fx, fn, fz};
                out.force_world += f;
                out.torque_world += cross(r_w, f);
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
    float restitution = 0.15f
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

    // Positional separation proportional to inverse mass
    const float sep = pen * 0.85f;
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

} // namespace dt_vf
