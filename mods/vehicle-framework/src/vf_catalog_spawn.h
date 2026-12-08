#pragma once
/* Dirt Town Vehicle Framework — Buy Menu Catalog & Safe Spawning (vf_catalog_spawn.h)
 *
 * Implements:
 *   - Dealership / Forward Station catalog & credits economy (exact balance conservation,
 *     matches Bend laws Vf.buy_requires_credits & Vf.buy_conserves_credits)
 *   - Safe ground spawn placement beside Forward Station or site pad using Dirt Town's exact
 *     delivery constraints (deliver_reach = 40 m, deliver_slope_deg = 10 deg, dry above water,
 *     collision-free footprint clearance against all active vehicles)
 */

#include "vf_collision.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

constexpr float kDeliverMaxReachM = 40.0f;
constexpr float kDeliverMaxSlopeTan = 0.17632698f; /* tan(10 deg), matches avatar.toml deliver_slope_deg=10 */
constexpr float kDeliverWaterMarginM = 0.15f;

enum class PurchaseStatus : uint8_t {
    Ok = 0u,
    AlreadyOwned = 1u,
    InsufficientCredits = 2u,
    UnknownBlueprint = 3u,
    InvalidPlayer = 4u,
};

struct EconomyResult {
    PurchaseStatus status;
    uint32_t debited;
};

/* Atomic credit debit for purchasing a custom vehicle blueprint (exact balance conservation). */
inline EconomyResult try_purchase_blueprint(bool already_owned, uint32_t price, double& io_credits) {
    if (already_owned) return {PurchaseStatus::AlreadyOwned, 0u};
    if (!isfinite_d(io_credits) || io_credits < 0.0 || io_credits < static_cast<double>(price))
        return {PurchaseStatus::InsufficientCredits, 0u};
    io_credits -= static_cast<double>(price);
    if (io_credits < 0.0) io_credits = 0.0;
    return {PurchaseStatus::Ok, price};
}

struct SpawnClearanceCircle {
    double x;
    double z;
    float radius_m;
};

struct SpawnCandidateResult {
    bool found;
    Vec3d pos;
    float yaw;
    float ground_slope_tan;
};

/* Search concentric rings around `origin` (Forward Station or player pad) for flat (<= 10 deg),
 * dry (above water), unobstructed ground with radius `vehicle_radius_m + 0.75 m` clearance. */
inline SpawnCandidateResult find_safe_spawn_pad(
    const Vec3d& origin,
    float preferred_yaw,
    float vehicle_radius_m,
    TerrainHeightFn terrain_fn,
    TerrainHeightFn water_fn,
    void* world_ctx,
    const SpawnClearanceCircle* obstacles,
    uint32_t obstacle_count
) {
    SpawnCandidateResult out{};
    preferred_yaw = wrap_pi(preferred_yaw);
    out.yaw = preferred_yaw;
    const float rad = maxf(1.5f, vehicle_radius_m);
    const float probe_step = maxf(1.2f, rad * 0.65f);

    static constexpr float kRings[5] = {6.5f, 11.5f, 17.5f, 25.0f, 34.0f};
    constexpr int kAngles = 12;

    for (int ri = 0; ri < 5; ++ri) {
        const float r = kRings[ri];
        if (r > kDeliverMaxReachM) break;
        for (int ai = 0; ai < kAngles; ++ai) {
            const float ang = preferred_yaw + (static_cast<float>(ai) * kTwoPi / static_cast<float>(kAngles));
            const double cx = origin.x + static_cast<double>(sinf_fast(ang) * r);
            const double cz = origin.z + static_cast<double>(cosf_fast(ang) * r);

            // Clearance check against all active vehicles / pads
            bool blocked = false;
            for (uint32_t oi = 0; oi < obstacle_count; ++oi) {
                const float dx = static_cast<float>(cx - obstacles[oi].x);
                const float dz = static_cast<float>(cz - obstacles[oi].z);
                const float min_d = rad + obstacles[oi].radius_m + 0.75f;
                if (dx * dx + dz * dz < min_d * min_d) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;

            float cy = static_cast<float>(origin.y);
            float max_slope = 0.0f;
            if (terrain_fn) {
                cy = terrain_fn(cx, cz, cy, world_ctx);
                const float y_px = terrain_fn(cx + probe_step, cz, cy, world_ctx);
                const float y_nx = terrain_fn(cx - probe_step, cz, cy, world_ctx);
                const float y_pz = terrain_fn(cx, cz + probe_step, cy, world_ctx);
                const float y_nz = terrain_fn(cx, cz - probe_step, cy, world_ctx);
                if (!isfinite_f(cy) || !isfinite_f(y_px) || !isfinite_f(y_nx)
                    || !isfinite_f(y_pz) || !isfinite_f(y_nz)) {
                    continue;
                }
                const float gx = absf(y_px - y_nx) / (2.0f * probe_step);
                const float gz = absf(y_pz - y_nz) / (2.0f * probe_step);
                max_slope = sqrtf_fast(gx * gx + gz * gz);
                if (max_slope > kDeliverMaxSlopeTan) continue;
            }
            if (water_fn) {
                const float wy = water_fn(cx, cz, cy, world_ctx);
                if (!isfinite_f(wy) || cy < wy + kDeliverWaterMarginM) continue;
            }

            out.found = true;
            out.pos = {cx, static_cast<double>(cy) + 0.12, cz};
            out.yaw = preferred_yaw;
            out.ground_slope_tan = max_slope;
            return out;
        }
    }
    return out;
}

} // namespace dt_vf
