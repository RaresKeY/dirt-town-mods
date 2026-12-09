#pragma once
/* Dirt Town Vehicle Framework — Chain Hooks, Tow Points & Winch System (vf_chain_hooks.h)
 *
 * Exposes recovery eyes, belly cargo slings, tow hitches, winch fairleads, and lashing tie-downs
 * on any framework vehicle (anchored to fixed chassis OR moving articulated parts like a
 * skidsteer bucket!).
 *
 * Namespacing invariant (proven in Bend law Vf.hook_marker_disjoint):
 *   - Stock Dirt Town machines occupy obj_idx 0..4095
 *   - Quartz QH-400 standalone occupies kHeliObjMarker = 0x51483430 ("QH40")
 *   - Vehicle Framework occupies [kVfObjMarkerBase .. kVfObjMarkerBase + 4096)
 *     where kVfObjMarkerBase = 0x56460000 ("VF\0\0"), encoding (vehicle_slot << 4) | hook_idx.
 *   Zero overlap with stock machines OR standalone QH-400!
 */

#include "dt_vehicle_framework_api.h"
#include "vf_arrangement.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kMaxHooksPerVehicle = 8u;
constexpr int32_t kVfObjMarkerBase = 0x56460000; /* "VF\0\0" — disjoint from stock & QH-400 */
constexpr int32_t kVfObjMarkerEnd = 0x56461000;

struct ChainHookDef {
    char label[16];          /* <= 15 chars to fit Dirt Town DtPickCandidate inline SSO buffer */
    int32_t parent_part_idx; /* Part index in ArrangementDef (0 = chassis, or moving bucket/arm!) */
    uint32_t kind;           /* DtVfHookKind */
    Vec3 local_pos;          /* Offset in parent_part local space */
    Vec3 local_normal;       /* Outward attachment offset normal */
    float rated_pull_n;      /* Max continuous pull force before break/slip protection */
    float winch_max_len_m;   /* > 0 if powered winch fairlead */
    float winch_rate_mps;    /* Reel-in/out rate in m/s */
};

struct ChainHookProfileDef {
    ChainHookDef hooks[kMaxHooksPerVehicle];
    uint32_t hook_count;

    bool add_hook(const char* label, int32_t part, uint32_t kind, Vec3 pos, Vec3 nrm,
                  float rated_n = 75000.0f, float winch_len_m = 0.0f, float winch_rate = 0.35f) {
        if (hook_count >= kMaxHooksPerVehicle) return false;
        auto& h = hooks[hook_count++];
        cstr_copy(h.label, sizeof(h.label), label);
        h.parent_part_idx = part;
        h.kind = kind;
        h.local_pos = pos;
        h.local_normal = normalize_or(nrm, {0.0f, 0.0f, 1.0f});
        h.rated_pull_n = clampf(rated_n, 2000.0f, 850000.0f);
        h.winch_max_len_m = maxf(0.0f, winch_len_m);
        h.winch_rate_mps = clampf(winch_rate, 0.05f, 3.0f);
        return true;
    }

    bool validate(uint32_t part_count) const {
        if (hook_count > kMaxHooksPerVehicle) return false;
        for (uint32_t i = 0; i < hook_count; ++i) {
            if (hooks[i].parent_part_idx >= 0 && static_cast<uint32_t>(hooks[i].parent_part_idx) >= part_count)
                return false;
        }
        return true;
    }

    int32_t find_winch_hook() const {
        for (uint32_t i = 0u; i < hook_count && i < kMaxHooksPerVehicle; ++i) {
            if (hooks[i].winch_max_len_m > 0.1f) return static_cast<int32_t>(i);
        }
        return -1;
    }

    Vec3d hook_world_pos(uint32_t hook_idx, const ArrangementPose& pose,
                         const Vec3d& veh_pos, const Mat3& basis) const {
        if (hook_idx >= hook_count) return veh_pos;
        const auto& h = hooks[hook_idx];
        const uint32_t p = (h.parent_part_idx >= 0) ? static_cast<uint32_t>(h.parent_part_idx) : 0u;
        const Vec3 lp = pose.point_in_vehicle_space(p, h.local_pos);
        return veh_pos + basis.mul(lp);
    }
};

/* Encode/decode namespaced DtPickCandidate obj_idx <-> (vehicle_slot, hook_idx). */
inline int32_t encode_vf_hook_marker(uint32_t vehicle_slot, uint32_t hook_idx) {
    return kVfObjMarkerBase + static_cast<int32_t>(((vehicle_slot & 0xFFu) << 4) | (hook_idx & 0x0Fu));
}

inline bool decode_vf_hook_marker(int32_t obj_idx, uint32_t& out_slot, uint32_t& out_hook) {
    if (obj_idx < kVfObjMarkerBase || obj_idx >= kVfObjMarkerEnd) return false;
    const uint32_t rel = static_cast<uint32_t>(obj_idx - kVfObjMarkerBase);
    out_slot = (rel >> 4) & 0xFFu;
    out_hook = rel & 0x0Fu;
    return out_hook < kMaxHooksPerVehicle;
}

/* Compute exact world-space hook anchor & normal for a moving or fixed part. */
inline void compute_hook_world_pose(
    const ChainHookDef& hook,
    const ArrangementPose& pose,
    const Vec3d& veh_pos,
    const Mat3& basis,
    Vec3d& out_world_pos,
    Vec3& out_world_normal,
    Vec3& out_veh_local_pos
) {
    const uint32_t p = (hook.parent_part_idx >= 0) ? static_cast<uint32_t>(hook.parent_part_idx) : 0u;
    out_veh_local_pos = pose.point_in_vehicle_space(p, hook.local_pos);
    const Vec3 veh_nrm = pose.dir_in_vehicle_space(p, hook.local_normal);
    const Vec3 r_w = basis.mul(out_veh_local_pos);
    out_world_pos = veh_pos + r_w;
    out_world_normal = normalize_or(basis.mul(veh_nrm), {0.0f, 1.0f, 0.0f});
}

/* Per-instance live winch & chain force accumulation state. */
struct WinchAndChainState {
    bool winch_attached;
    uint32_t winch_hook_idx;
    Vec3d winch_target_world;
    float winch_cable_len_m;
    float last_tension_n;
    Vec3 ext_force_world;
    Vec3 ext_torque_world;
    Vec3 sling_pull_local;

    void reset() {
        winch_attached = false;
        winch_hook_idx = 0u;
        winch_target_world = {};
        winch_cable_len_m = 0.0f;
        last_tension_n = 0.0f;
        ext_force_world = {};
        ext_torque_world = {};
        sling_pull_local = {0.0f, -1.0f, 0.0f};
    }

    bool attach_winch(const ChainHookProfileDef& prof, uint32_t hook_idx,
                      const ArrangementPose& pose, const Vec3d& veh_pos, const Mat3& basis,
                      const Vec3d& anchor_world) {
        if (hook_idx >= prof.hook_count) return false;
        if (!isfinite_d(anchor_world.x) || !isfinite_d(anchor_world.y) || !isfinite_d(anchor_world.z)) return false;
        const auto& h = prof.hooks[hook_idx];
        if (h.winch_max_len_m <= 0.1f) return false;
        Vec3d hp{}; Vec3 hn{}; Vec3 hl{};
        compute_hook_world_pose(h, pose, veh_pos, basis, hp, hn, hl);
        const float dist = length(anchor_world - hp);
        if (dist > h.winch_max_len_m || dist < 0.25f) return false;
        winch_attached = true;
        winch_hook_idx = hook_idx;
        winch_target_world = anchor_world;
        winch_cable_len_m = dist;
        return true;
    }

    void detach_winch() {
        winch_attached = false;
        winch_cable_len_m = 0.0f;
        last_tension_n = 0.0f;
        sling_pull_local = {0.0f, -1.0f, 0.0f};
    }

    /* Step powered winch reel-in/out (-1=reel in, +1=pay out) and apply bounded pull force. */
    void step_winch(const ChainHookProfileDef& prof, const ArrangementPose& pose,
                    const Vec3d& veh_pos, const Mat3& basis, const Vec3& vel, const Vec3& ang_vel,
                    float reel_cmd, float dt) {
        if (!winch_attached || winch_hook_idx >= prof.hook_count) return;
        dt = clampf(dt, 1.0f / 240.0f, 0.05f);
        reel_cmd = clampf(reel_cmd, -1.0f, 1.0f);
        const auto& h = prof.hooks[winch_hook_idx];
        winch_cable_len_m = clampf(winch_cable_len_m + reel_cmd * h.winch_rate_mps * dt, 0.4f, h.winch_max_len_m);

        Vec3d hp{}; Vec3 hn{}; Vec3 hl{};
        compute_hook_world_pose(h, pose, veh_pos, basis, hp, hn, hl);
        const Vec3 seg = winch_target_world - hp;
        const float dist = length(seg);
        if (dist <= winch_cable_len_m || dist < 1e-4f) {
            last_tension_n = 0.0f;
            sling_pull_local = {0.0f, -1.0f, 0.0f};
            return;
        }
        const float stretch = dist - winch_cable_len_m;
        // Break safety proportional to 120% of hook's rated pull force (stiffness = 48 kN/m)
        const float break_stretch = maxf(0.45f, (1.2f * h.rated_pull_n) / 48000.0f);
        if (stretch > break_stretch) {
            detach_winch();
            return;
        }
        const Vec3 dir = seg * (1.0f / dist);
        const Vec3 r_w = basis.mul(hl);
        const Vec3 pt_vel = vel + cross(ang_vel, r_w);
        const float rel_v = dot(pt_vel, dir);
        const float raw_tension = stretch * 48000.0f - rel_v * 1200.0f;
        const float tension = clampf(raw_tension, 0.0f, h.rated_pull_n);
        last_tension_n = tension;
        const Vec3 f = dir * tension;
        ext_force_world += f;
        ext_torque_world += cross(r_w, f);
        sling_pull_local = basis.mul_transpose(dir);
    }
};

} // namespace dt_vf
