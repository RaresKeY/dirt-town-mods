#pragma once
// Freestanding multi-instance Quartz QH-400 pool (up to 16 simultaneous helicopters),
// bidirectional Vehicle Framework v1.1 adapter routing, and vanilla-isolated standalone
// sidecar persistence (dt_qh400_<sitehash>.qhsave). Zero CRT or heap usage.

#include <stddef.h>
#include <stdint.h>

#if __has_include("dt_vehicle_framework_api.h")
#include "dt_vehicle_framework_api.h"
#else
#include "../../../sdk/dt_vehicle_framework_api.h"
#endif
#include "qh400_math.h"
#include "qh400_render.h"
#include "qh400_sim.h"

namespace qh_pool {

static constexpr uint32_t kMaxHelis = 16u;
static constexpr float kSummonYawOffset = 1.15f;
static constexpr uint32_t kStandaloneSaveMagic = 0x56534851u; // "QHSV"
static constexpr uint32_t kStandaloneSaveVersion = 1u;
static constexpr uint32_t kDefaultSiteHash = 0x51483430u; // "QH40" fallback when site_dir RVA unavailable

inline bool is_finite_f(float x) {
    uint32_t u = 0u;
    __builtin_memcpy(&u, &x, sizeof(u));
    return (u & 0x7F800000u) != 0x7F800000u;
}

inline bool is_finite_d(double x) {
    uint64_t u = 0ull;
    __builtin_memcpy(&u, &x, sizeof(u));
    return (u & 0x7FF0000000000000ull) != 0x7FF0000000000000ull;
}

inline uint8_t float_to_u8_color(float c) {
    const float clamped = qh::clampf(c, 0.0f, 1.0f);
    return static_cast<uint8_t>(clamped * 255.0f + 0.5f);
}

inline float u8_to_float_color(uint8_t c) {
    return static_cast<float>(c) * (1.0f / 255.0f);
}

inline uint32_t fnv1a_bytes(const uint8_t* data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

// Unified FNV1a-32 site identity hash shared identically by World* load and SerializeSave.
inline uint32_t hash_site_identity(const char* name_ptr, size_t name_len, uint64_t site_uid) {
    uint32_t h = 2166136261u;
    if (name_ptr && name_len > 0u && name_len < 256u) {
        for (size_t i = 0; i < name_len; ++i) {
            h ^= static_cast<uint8_t>(name_ptr[i]);
            h *= 16777619u;
        }
    }
    for (int b = 0; b < 8; ++b) {
        h ^= static_cast<uint8_t>((site_uid >> (b * 8)) & 0xFFu);
        h *= 16777619u;
    }
    return (h != 0u) ? h : kDefaultSiteHash;
}

inline bool basis_from_vf_row_major(const float m[9], qh::Mat3& out) {
    for (int i = 0; i < 9; ++i) {
        if (!is_finite_f(m[i])) return false;
    }
    qh::Mat3 b{
        {m[0], m[3], m[6]},
        {m[1], m[4], m[7]},
        {m[2], m[5], m[8]},
    };
    const float l0 = qh::length(b.c0);
    const float l1 = qh::length(b.c1);
    const float l2 = qh::length(b.c2);
    if (l0 < 0.25f || l1 < 0.25f || l2 < 0.25f) return false;
    b.orthonormalize();
    out = b;
    return true;
}

inline void basis_to_vf_row_major(const qh::Mat3& b, float out[9]) {
    out[0] = b.c0.x; out[1] = b.c1.x; out[2] = b.c2.x;
    out[3] = b.c0.y; out[4] = b.c1.y; out[5] = b.c2.y;
    out[6] = b.c0.z; out[7] = b.c1.z; out[8] = b.c2.z;
}

struct HeliSlot {
    bool active = false;
    uint32_t vf_uid = 0u;
    bool is_remote_proxy = false;
    bool remote_occupied = false;
    bool awaiting_first_vf_sync = false;
    int32_t seat_occupants[2] = {-1, -1}; // [0] = pilot, [1] = co-pilot (-1 = empty)

    bool can_relocate() const {
        return active && heli.spawned && !is_remote_proxy && !heli.occupied && !remote_occupied
            && seat_occupants[0] < 0 && seat_occupants[1] < 0;
    }

    qh::HeliState heli{};
    qh::Vec3 vf_ext_force_pending{0.0f, 0.0f, 0.0f};
    qh::Vec3 vf_ext_torque_pending{0.0f, 0.0f, 0.0f};
    DtVfColorRgb vf_paint[5]{};
    bool vf_paint_active[5]{};

    // Per-instance Jolt Kinematic bodies (Layer 2 solid hull + Layer 8 walkable skid_step_l deck)
    uint32_t jolt_solid_body = 0xFFFFFFFFu;
    uint32_t jolt_walk_body = 0xFFFFFFFFu;
    void* jolt_world = nullptr;

    void clear_paint() {
        for (uint32_t i = 0; i < 5u; ++i) {
            vf_paint[i] = {};
            vf_paint_active[i] = false;
        }
    }

    void fill_render_paint(qh_gpu::PaintSlot out[5]) const {
        for (uint32_t i = 0; i < 5u; ++i) {
            if (vf_paint_active[i]) {
                out[i] = {vf_paint[i].r, vf_paint[i].g, vf_paint[i].b, 1.0f};
            } else {
                out[i] = {};
            }
        }
    }

    uint32_t temporal_owner_id(uint32_t slot_idx) const {
        if (vf_uid != 0u) {
            // Preserve both creator slot (top 4 bits) and sequence (low 12 bits) in distinct QH namespace.
            const uint32_t creator = (vf_uid >> 28) & 0xFu;
            const uint32_t seq = vf_uid & 0x0FFFu;
            return 0x51480000u | (creator << 12) | seq;
        }
        return 0x5148F000u | (slot_idx & 0xFFu);
    }

    void reset(qh::ControlLayout layout) {
        active = false;
        vf_uid = 0u;
        is_remote_proxy = false;
        remote_occupied = false;
        awaiting_first_vf_sync = false;
        seat_occupants[0] = -1;
        seat_occupants[1] = -1;
        heli = qh::HeliState{};
        heli.layout = layout;
        vf_ext_force_pending = {0.0f, 0.0f, 0.0f};
        vf_ext_torque_pending = {0.0f, 0.0f, 0.0f};
        clear_paint();
        jolt_solid_body = 0xFFFFFFFFu;
        jolt_walk_body = 0xFFFFFFFFu;
        jolt_world = nullptr;
    }
};

struct HeliPool {
    HeliSlot slots[kMaxHelis]{};
    int32_t occupied_slot = -1;
    int32_t nearest_slot = -1;
    float nearest_dist = 999.0f;
    bool standalone_user_despawned = false;
    bool in_vf_spawn_cb = false;

    void reset_all(qh::ControlLayout layout) {
        for (uint32_t i = 0; i < kMaxHelis; ++i) {
            slots[i].reset(layout);
        }
        occupied_slot = -1;
        nearest_slot = -1;
        nearest_dist = 999.0f;
        standalone_user_despawned = false;
        in_vf_spawn_cb = false;
    }

    uint32_t active_count() const {
        uint32_t n = 0u;
        for (uint32_t i = 0; i < kMaxHelis; ++i) {
            if (slots[i].active && slots[i].heli.spawned) ++n;
        }
        return n;
    }

    int32_t find_by_uid(uint32_t uid) const {
        if (uid == 0u) return -1;
        for (uint32_t i = 0; i < kMaxHelis; ++i) {
            if (slots[i].active && slots[i].vf_uid == uid) return static_cast<int32_t>(i);
        }
        return -1;
    }

    int32_t alloc_slot_for_uid(uint32_t uid, qh::ControlLayout layout) {
        if (uid != 0u) {
            const int32_t existing = find_by_uid(uid);
            if (existing >= 0) return existing;
        }
        for (uint32_t i = 0; i < kMaxHelis; ++i) {
            if (!slots[i].active) {
                slots[i].reset(layout);
                slots[i].active = true;
                slots[i].vf_uid = uid;
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    HeliSlot* occupied() {
        if (occupied_slot < 0 || static_cast<uint32_t>(occupied_slot) >= kMaxHelis) return nullptr;
        auto& s = slots[occupied_slot];
        return (s.active && s.heli.spawned && s.heli.occupied) ? &s : nullptr;
    }

    const HeliSlot* occupied() const {
        if (occupied_slot < 0 || static_cast<uint32_t>(occupied_slot) >= kMaxHelis) return nullptr;
        const auto& s = slots[occupied_slot];
        return (s.active && s.heli.spawned && s.heli.occupied) ? &s : nullptr;
    }

    // Find closest active spawned helicopter to player position.
    int32_t update_nearest(double px, double py, double pz) {
        int32_t best = -1;
        float best_d = 1e9f;
        for (uint32_t i = 0; i < kMaxHelis; ++i) {
            const auto& s = slots[i];
            if (!s.active || !s.heli.spawned) continue;
            const double dx = px - s.heli.pos.x;
            const double dy = py - s.heli.pos.y;
            const double dz = pz - s.heli.pos.z;
            const float d = qh::sqrtf_fast(static_cast<float>(dx * dx + dy * dy + dz * dz));
            if (d < best_d) {
                best_d = d;
                best = static_cast<int32_t>(i);
            }
        }
        nearest_slot = best;
        nearest_dist = (best >= 0) ? best_d : 999.0f;
        return best;
    }

    // Preferred existing local-authoritative unoccupied slot for [F7] Summon (avoids VF duplicates).
    int32_t find_local_summon_slot() const {
        if (nearest_slot >= 0 && static_cast<uint32_t>(nearest_slot) < kMaxHelis) {
            const auto& ns = slots[nearest_slot];
            if (ns.can_relocate()) {
                return nearest_slot;
            }
        }
        for (uint32_t i = 0; i < kMaxHelis; ++i) {
            if (slots[i].can_relocate()) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    // Never move a slot to test a pad. F7 is the only caller, so flight ticks pay no search cost.
    bool find_summon_pad(qh::Vec3d player, float camera_yaw, int32_t existing,
                         qh::GroundQueryFn ground, void* world, qh::ObstacleRayFn ray, void* context,
                         qh::Vec3d& out) const {
        if (!ground || !ray || !is_finite_f(camera_yaw) || qh::absf(camera_yaw) > 1e4f
            || !is_finite_d(player.x)
            || !is_finite_d(player.y) || !is_finite_d(player.z)) return false;
        using H = qh::HeliState;
        const float sy = qh::sinf_fast(camera_yaw), cy = qh::cosf_fast(camera_yaw);
        const qh::Mat3 pose = qh::Mat3::rot_y(-camera_yaw + kSummonYawOffset);
        struct Offset { float forward, left; };
        static constexpr Offset pads[] = {
            {6.8f, 1.6f}, {9.0f, -5.0f}, {9.0f, 7.0f}, {13.0f, 0.0f},
            {5.0f, -10.0f}, {5.0f, 11.0f}, {15.0f, -8.0f}, {15.0f, 8.0f},
        };
        for (const auto pad : pads) {
            const double x = player.x + (sy * pad.forward - cy * pad.left);
            const double z = player.z + (-cy * pad.forward - sy * pad.left);
            const auto center = ground(x, z, 1e9f, world);
            auto dry = [](qh::GroundSample g) {
                return is_finite_f(g.ground_y) && is_finite_f(g.water_y) && g.water_y <= g.ground_y;
            };
            if (!dry(center) || qh::absf(center.ground_y - static_cast<float>(player.y)) > 3.0f) continue;
            const qh::Vec3d pos{x, center.ground_y + 0.02, z};
            auto level = [&](qh::Vec3 arm, float tolerance) {
                const auto g = ground(x + arm.x, z + arm.z, 1e9f, world);
                return dry(g) && qh::absf(g.ground_y - center.ground_y) <= tolerance;
            };
            auto clear = [&](qh::Vec3 from, qh::Vec3 span) {
                const auto start = pose.mul(from);
                const auto delta = pose.mul(span);
                return !ray({x + start.x, pos.y + start.y, z + start.z},
                            qh::normalize(delta), qh::length(delta), context).hit;
            };

            bool blocked = false;
            for (uint32_t i = 0; i < kMaxHelis; ++i) {
                if (static_cast<int32_t>(i) == existing || !slots[i].active || !slots[i].heli.spawned) continue;
                const auto d = slots[i].heli.pos - pos;
                if (d.x * d.x + d.z * d.z < 100.0 && d.y * d.y < 36.0) { blocked = true; break; }
            }
            if (blocked) continue;
            for (const auto contact : H::kContacts) {
                if (!level(pose.mul(contact), contact.y == 0.0f ? 0.20f : 0.8f)) { blocked = true; break; }
            }
            if (blocked || !level(pose.mul(qh::Vec3{0.26f, 0.0f, 6.28f}), 0.9f)) continue;

            constexpr qh::Vec3 cab{0.0f, 1.25f, -0.10f};
            if (!clear(cab, {0, 0, -2.4f}) || !clear(cab, {-1.4f, 0, 0}) || !clear(cab, {1.4f, 0, 0})
                || !clear(cab, {0, 3.0f, 0}) || !clear({0, 1.85f, 1.95f}, {0.26f, 1.01f, 4.30f})
                || !clear({0.26f, 1.90f, 5.42f}, {0, 2.0f, 0})) continue;
            for (int i = 0; i < 8; ++i) {
                const qh::Vec3 spoke{H::kCos8[i] * H::kMainRotorR, 0, H::kSin8[i] * H::kMainRotorR};
                if (!level(pose.mul(spoke), 0.9f) || !clear({0, 3.44f, 0}, spoke * 1.06f)) {
                    blocked = true;
                    break;
                }
            }
            if (!blocked) { out = pos; return true; }
        }
        return false;
    }

    // Opt-in standalone world-load auto-spawn (default disabled: vehicle-framework owns Trailer Dispatch/save,
    // and standalone players spawn via [F7] Summon, sidecar restore, or explicit auto_spawn opt-in).
    bool should_auto_spawn_standalone(bool vf_active, bool auto_spawn_enabled = false) const {
        return !vf_active && auto_spawn_enabled && active_count() == 0u && !standalone_user_despawned;
    }

    void set_all_layouts(qh::ControlLayout layout) {
        for (uint32_t i = 0; i < kMaxHelis; ++i) {
            slots[i].heli.layout = layout;
        }
    }

    // Bidirectional VF lifecycle callbacks (100% deterministic & unit-testable)
    uint8_t on_vf_spawn(uint32_t uid, const double pos[3], float yaw, qh::ControlLayout layout,
                        qh::GroundQueryFn ground_fn, void* ground_user) {
        if (!pos || !is_finite_d(pos[0]) || !is_finite_d(pos[1]) || !is_finite_d(pos[2]) || !is_finite_f(yaw)) {
            return 0u;
        }
        const int32_t idx = alloc_slot_for_uid(uid, layout);
        if (idx < 0) return 0u;
        auto& s = slots[idx];
        s.active = true;
        s.vf_uid = uid;
        s.is_remote_proxy = false;
        standalone_user_despawned = false;

        if (!in_vf_spawn_cb) {
            bool snap_to_pad = false;
            if (ground_fn) {
                qh::GroundSample g = ground_fn(pos[0], pos[2], static_cast<float>(pos[1]) + 4.0f, ground_user);
                float surf_y = g.ground_y;
                if (g.water_y > surf_y && g.water_y > -1e20f) surf_y = g.water_y;
                // Only snap to terrain on fresh ground-level pad spawn; preserve elevated save altitude!
                snap_to_pad = (pos[1] <= static_cast<double>(surf_y) + 0.45);
            }
            if (snap_to_pad) {
                s.heli.place_on_pad(pos[0], pos[2], yaw, ground_fn, ground_user);
            } else {
                s.heli.restore_pose({pos[0], pos[1], pos[2]}, qh::Mat3::rot_y(yaw), ground_fn, ground_user);
            }
            // Allow the first VF sync callback to deliver any saved non-level 3D pitch/roll basis!
            s.awaiting_first_vf_sync = true;
        }
        return 1u;
    }

    void on_vf_despawn(uint32_t uid, qh::ControlLayout layout,
                       void (*destroy_jolt_fn)(HeliSlot&, void*) = nullptr, void* destroy_ctx = nullptr) {
        if (uid == 0u) {
            for (uint32_t i = 0; i < kMaxHelis; ++i) {
                if (slots[i].active) {
                    if (destroy_jolt_fn) destroy_jolt_fn(slots[i], destroy_ctx);
                    slots[i].reset(layout);
                }
            }
            occupied_slot = -1;
            standalone_user_despawned = true;
            return;
        }
        const int32_t idx = find_by_uid(uid);
        if (idx < 0) return;
        if (occupied_slot == idx) occupied_slot = -1;
        if (destroy_jolt_fn) destroy_jolt_fn(slots[idx], destroy_ctx);
        slots[idx].reset(layout);
    }

    void on_vf_paint(uint32_t uid, uint32_t area_idx, DtVfColorRgb color) {
        if (area_idx >= 5u) return;
        const int32_t idx = (uid != 0u) ? find_by_uid(uid) : 0;
        if (idx < 0 || !slots[idx].active) return;
        slots[idx].vf_paint[area_idx] = color;
        slots[idx].vf_paint_active[area_idx] = !qh_gpu::is_stock_default_paint(area_idx, color.r, color.g, color.b);
    }

    void on_vf_sync(uint32_t uid, DtVfExternalSimState* io_state, qh::ControlLayout layout) {
        if (!io_state) return;
        int32_t idx = find_by_uid(uid);
        if (idx < 0) {
            if (io_state->spawned == 0u) return;
            idx = alloc_slot_for_uid(uid, layout);
            if (idx < 0) return;
        }
        auto& s = slots[idx];
        auto& h = s.heli;

        if (io_state->is_remote_proxy != 0u) {
            s.is_remote_proxy = true;
            s.awaiting_first_vf_sync = false;
            s.remote_occupied = (io_state->occupied != 0u);
            h.spawned = true;
            if (is_finite_d(io_state->pos[0]) && is_finite_d(io_state->pos[1]) && is_finite_d(io_state->pos[2])) {
                h.pos = {io_state->pos[0], io_state->pos[1], io_state->pos[2]};
            }
            qh::Mat3 b{};
            if (basis_from_vf_row_major(io_state->basis, b)) {
                h.basis = b;
            }
            if (is_finite_f(io_state->vel[0]) && is_finite_f(io_state->vel[1]) && is_finite_f(io_state->vel[2])) {
                h.vel = {io_state->vel[0], io_state->vel[1], io_state->vel[2]};
            }
            if (is_finite_f(io_state->ang_vel[0]) && is_finite_f(io_state->ang_vel[1]) && is_finite_f(io_state->ang_vel[2])) {
                h.ang_vel = {io_state->ang_vel[0], io_state->ang_vel[1], io_state->ang_vel[2]};
            }
            if (is_finite_f(io_state->rpm)) {
                h.rotor_rpm = qh::clampf(io_state->rpm, 0.0f, 600.0f);
                h.rotor_nr = qh::clampf(h.rotor_rpm / 390.0f, 0.0f, 1.15f);
            }
            if (is_finite_f(io_state->throttle)) {
                h.collective = qh::clampf(io_state->throttle, 0.0f, 1.0f);
            }
            // Auxiliary flag channel (values >= 2.0 encode bitmask: 1=doors, 2=lights, 4=wipers, 8=crashed)
            if (is_finite_f(io_state->external_load) && io_state->external_load >= 2.0f) {
                const uint32_t flags = static_cast<uint32_t>(io_state->external_load - 2.0f + 0.5f);
                h.doors_open = (flags & 1u) != 0u;
                h.landing_lights = (flags & 2u) != 0u;
                h.wipers_on = (flags & 4u) != 0u;
                h.crashed = (flags & 8u) != 0u;
            } else if (s.remote_occupied || !h.grounded) {
                h.doors_open = false;
            }
            h.extract_angles();
            return;
        }

        s.is_remote_proxy = false;
        s.remote_occupied = (s.seat_occupants[0] >= 0 || s.seat_occupants[1] >= 0);

        // Adopt saved 3D pitch/roll basis & elevated altitude on the very first sync after restore!
        if (s.awaiting_first_vf_sync) {
            s.awaiting_first_vf_sync = false;
            qh::Mat3 saved_b{};
            if (basis_from_vf_row_major(io_state->basis, saved_b)) {
                h.basis = saved_b;
                h.extract_angles();
            }
            if (is_finite_d(io_state->pos[0]) && is_finite_d(io_state->pos[1]) && is_finite_d(io_state->pos[2])) {
                if (io_state->pos[1] > h.pos.y + 0.25) {
                    h.pos = {io_state->pos[0], io_state->pos[1], io_state->pos[2]};
                    h.grounded = false;
                    h.was_grounded = false;
                }
            }
            if (is_finite_f(io_state->external_load) && io_state->external_load >= 2.0f) {
                const uint32_t flags = static_cast<uint32_t>(io_state->external_load - 2.0f + 0.5f);
                h.doors_open = (flags & 1u) != 0u;
                h.door_frac = h.doors_open ? 1.0f : 0.0f;
                h.landing_lights = (flags & 2u) != 0u;
                h.wipers_on = (flags & 4u) != 0u;
                h.crashed = (flags & 8u) != 0u;
            }
            h.snap_render_pose();
        }

        // Stage VF chain/winch forces so per-slot sling physics adds them AFTER zeroing!
        s.vf_ext_force_pending.x += io_state->ext_force_in[0];
        s.vf_ext_force_pending.y += io_state->ext_force_in[1];
        s.vf_ext_force_pending.z += io_state->ext_force_in[2];
        s.vf_ext_torque_pending.x += io_state->ext_torque_in[0];
        s.vf_ext_torque_pending.y += io_state->ext_torque_in[1];
        s.vf_ext_torque_pending.z += io_state->ext_torque_in[2];

        io_state->pos[0] = h.pos.x;
        io_state->pos[1] = h.pos.y;
        io_state->pos[2] = h.pos.z;
        basis_to_vf_row_major(h.basis, io_state->basis);
        io_state->vel[0] = h.vel.x;
        io_state->vel[1] = h.vel.y;
        io_state->vel[2] = h.vel.z;
        io_state->ang_vel[0] = h.ang_vel.x;
        io_state->ang_vel[1] = h.ang_vel.y;
        io_state->ang_vel[2] = h.ang_vel.z;
        io_state->rpm = h.rotor_rpm;
        io_state->throttle = h.collective;
        const uint32_t aux_flags = (h.doors_open ? 1u : 0u)
                                 | (h.landing_lights ? 2u : 0u)
                                 | (h.wipers_on ? 4u : 0u)
                                 | (h.crashed ? 8u : 0u);
        io_state->external_load = 2.0f + static_cast<float>(aux_flags);
        io_state->occupied = (h.occupied || s.seat_occupants[0] >= 0) ? 1u : 0u;
        io_state->spawned = h.spawned ? 1u : 0u;
        io_state->cab_camera = h.cab_camera ? 1u : 0u;
    }

    // Handle VF multi-seat callback for BOTH seat 0 (pilot) and seat 1 (co-pilot).
    // Writes out_jolt_toggle: -1 = disable local avatar Jolt body (entered), +1 = enable (exited), 0 = unchanged.
    int32_t on_vf_seat(uint32_t uid, uint32_t seat_idx, int32_t player_slot, int32_t local_slot, int8_t& out_jolt_toggle) {
        out_jolt_toggle = 0;
        if (seat_idx >= 2u) return -1;
        const int32_t idx = (uid != 0u) ? find_by_uid(uid) : 0;
        if (idx < 0 || !slots[idx].active) return -1;

        auto& s = slots[idx];
        s.seat_occupants[seat_idx] = player_slot;

        if (player_slot == local_slot) {
            if (occupied_slot >= 0 && occupied_slot != idx && static_cast<uint32_t>(occupied_slot) < kMaxHelis) {
                auto& prev = slots[occupied_slot];
                prev.heli.occupied = false;
                prev.heli.controls_locked_passenger = false;
                prev.heli.hover_lock_toggle = false;
            }
            occupied_slot = idx;
            s.heli.occupied = true;
            s.heli.local_seat = static_cast<int32_t>(seat_idx);
            s.heli.cam_initialized = false;
            s.heli.chase_yaw_offset = 0.0f;
            if (seat_idx == 0u) {
                s.is_remote_proxy = false;
                s.heli.controls_locked_passenger = false;
            } else {
                s.heli.controls_locked_passenger = (s.seat_occupants[0] >= 0 && s.seat_occupants[0] != local_slot);
            }
            out_jolt_toggle = -1;
        } else {
            if (occupied_slot == idx && s.heli.occupied && s.heli.local_seat == static_cast<int32_t>(seat_idx)) {
                s.heli.occupied = false;
                s.heli.controls_locked_passenger = false;
                s.heli.hover_lock_toggle = false;
                occupied_slot = -1;
                out_jolt_toggle = +1;
            } else if (occupied_slot == idx && s.heli.occupied && s.heli.local_seat == 1) {
                s.heli.controls_locked_passenger = (s.seat_occupants[0] >= 0 && s.seat_occupants[0] != local_slot);
            }
        }
        return idx;
    }
};

// ============================================================================
// Standalone Sidecar Persistence (dt_qh400_<sitehash>.qhsave) when VF is absent
// ============================================================================
struct StandaloneSaveRecord {
    uint32_t magic;
    uint32_t version;
    uint32_t site_hash;
    uint32_t checksum;
    double pos[3];
    float quat[4];
    float fuel_pct;
    uint8_t doors_open;
    uint8_t landing_lights;
    uint8_t wipers_on;
    uint8_t paint_active_mask;
    uint8_t paint_rgb8[5][3];
    uint8_t pad0;
};
static_assert(sizeof(StandaloneSaveRecord) == 80u);

inline size_t serialize_standalone_save(uint32_t site_hash, const HeliSlot& slot, uint8_t* out, size_t cap) {
    if (!out || cap < sizeof(StandaloneSaveRecord) || !slot.active || !slot.heli.spawned) return 0u;
    StandaloneSaveRecord rec{};
    rec.magic = kStandaloneSaveMagic;
    rec.version = kStandaloneSaveVersion;
    rec.site_hash = site_hash;
    rec.pos[0] = slot.heli.pos.x;
    rec.pos[1] = slot.heli.pos.y;
    rec.pos[2] = slot.heli.pos.z;
    qh::mat3_to_quat(slot.heli.basis, rec.quat);
    rec.fuel_pct = qh::clampf(slot.heli.fuel_pct, 0.0f, 100.0f);
    rec.doors_open = slot.heli.doors_open ? 1u : 0u;
    rec.landing_lights = slot.heli.landing_lights ? 1u : 0u;
    rec.wipers_on = slot.heli.wipers_on ? 1u : 0u;
    rec.paint_active_mask = 0u;
    for (uint32_t i = 0; i < 5u; ++i) {
        if (slot.vf_paint_active[i]) {
            rec.paint_active_mask |= static_cast<uint8_t>(1u << i);
            rec.paint_rgb8[i][0] = float_to_u8_color(slot.vf_paint[i].r);
            rec.paint_rgb8[i][1] = float_to_u8_color(slot.vf_paint[i].g);
            rec.paint_rgb8[i][2] = float_to_u8_color(slot.vf_paint[i].b);
        } else {
            rec.paint_rgb8[i][0] = float_to_u8_color(qh_gpu::kStockPaintDefaults[i][0]);
            rec.paint_rgb8[i][1] = float_to_u8_color(qh_gpu::kStockPaintDefaults[i][1]);
            rec.paint_rgb8[i][2] = float_to_u8_color(qh_gpu::kStockPaintDefaults[i][2]);
        }
    }
    const auto* payload = reinterpret_cast<const uint8_t*>(&rec) + 16u;
    rec.checksum = fnv1a_bytes(payload, sizeof(StandaloneSaveRecord) - 16u);
    __builtin_memcpy(out, &rec, sizeof(rec));
    return sizeof(rec);
}

inline bool deserialize_standalone_save(const uint8_t* buf, size_t len, uint32_t expected_site_hash,
                                        HeliSlot& out_slot, qh::ControlLayout layout,
                                        qh::GroundQueryFn ground_fn, void* ground_user) {
    if (!buf || len < sizeof(StandaloneSaveRecord)) return false;
    StandaloneSaveRecord rec{};
    __builtin_memcpy(&rec, buf, sizeof(rec));
    if (rec.magic != kStandaloneSaveMagic || rec.version != kStandaloneSaveVersion) return false;
    if (expected_site_hash != 0u && rec.site_hash != expected_site_hash) return false;

    const auto* payload = reinterpret_cast<const uint8_t*>(&rec) + 16u;
    const uint32_t want_crc = fnv1a_bytes(payload, sizeof(StandaloneSaveRecord) - 16u);
    if (rec.checksum != want_crc) return false;

    if (!is_finite_d(rec.pos[0]) || !is_finite_d(rec.pos[1]) || !is_finite_d(rec.pos[2])) return false;
    for (int i = 0; i < 4; ++i) {
        if (!is_finite_f(rec.quat[i])) return false;
    }
    if (!is_finite_f(rec.fuel_pct)) return false;

    out_slot.reset(layout);
    out_slot.active = true;
    const qh::Mat3 basis = qh::quat_to_mat3(rec.quat);
    out_slot.heli.restore_pose({rec.pos[0], rec.pos[1], rec.pos[2]}, basis, ground_fn, ground_user);
    out_slot.heli.fuel_pct = qh::clampf(rec.fuel_pct, 0.0f, 100.0f);
    out_slot.heli.fuel_exhausted = (out_slot.heli.fuel_pct <= 0.01f);
    out_slot.heli.doors_open = (rec.doors_open != 0u);
    out_slot.heli.door_frac = out_slot.heli.doors_open ? 1.0f : 0.0f;
    out_slot.heli.landing_lights = (rec.landing_lights != 0u);
    out_slot.heli.wipers_on = (rec.wipers_on != 0u);
    for (uint32_t i = 0; i < 5u; ++i) {
        if ((rec.paint_active_mask & (1u << i)) != 0u) {
            DtVfColorRgb c{
                u8_to_float_color(rec.paint_rgb8[i][0]),
                u8_to_float_color(rec.paint_rgb8[i][1]),
                u8_to_float_color(rec.paint_rgb8[i][2]),
            };
            out_slot.vf_paint[i] = c;
            out_slot.vf_paint_active[i] = !qh_gpu::is_stock_default_paint(i, c.r, c.g, c.b);
        }
    }
    return true;
}

} // namespace qh_pool
