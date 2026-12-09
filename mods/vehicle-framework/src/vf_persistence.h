#pragma once
/* Dirt Town Vehicle Framework — Vanilla-Safe Atomic Sidecar Persistence (vf_persistence.h)
 *
 * GOLDEN VANILLA ROUND-TRIP CONTRACT (proven in Bend laws Vf.vanilla_*):
 *   - NEVER writes custom vehicles into Dirt Town's binary DIGSAVEG world save.
 *   - NEVER writes custom vehicle IDs into vanilla player/owned.toml or player/paint.toml.
 *   - Stores all custom vehicles, ownerships, colors, modular arrangements, and undercarriage
 *     choices in a dedicated versioned, checksummed sidecar binary blob (VFSV v2) saved alongside
 *     mod settings via atomic .tmp -> rename + .bak backup fallback.
 *   - On reload after a vanilla session where the player excavated/piled terrain beneath a parked
 *     mod vehicle, gently resettles the vehicle onto the live terrain surface (never buried or falling).
 */

#include "vf_collision.h"
#include "vf_math.h"
#include "vf_multiplayer.h"
#include "vf_paint.h"
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kVfSaveMagic = 0x56534656u; /* "VFSV" */
constexpr uint32_t kVfSaveVersion = 2u;
constexpr uint32_t kMaxSavedBlueprints = 32u;
constexpr size_t kVfSaveIoBufCap = 16384u;

#pragma pack(push, 1)

struct VfSaveHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t site_hash;
    uint32_t owned_count;
    uint32_t vehicle_count;
    uint32_t payload_crc32; /* FNV1a-32 over all bytes following header */
};

struct VfSavedOwnedBlueprint {
    uint32_t blueprint_hash;
    int32_t owner_slot;
    uint8_t unlocked;
    uint8_t pad[3];
};

struct VfSavedVehicleRecord {
    uint32_t instance_uid;
    uint32_t blueprint_hash;
    int32_t owner_slot;
    uint8_t undercarriage_source;
    uint8_t locomotion_kind;
    uint8_t module_mask;
    uint8_t paint_count;
    uint8_t was_grounded;
    uint8_t adopted_from_disconnect;
    uint16_t op_packed_bits; /* Packed VehicleOperatorState + winch state (kVfOpPackedValid bit15; 0 in legacy saves) */
    char stock_donor_class[24];
    char custom_mesh_tag[32];
    double pos[3];
    float saved_ground_y;
    float quat[4];
    float actuators[4];
    uint8_t paint_rgb8[kMaxPaintAreas][3];
};

#pragma pack(pop)

static_assert(sizeof(VfSaveHeader) == 24);
static_assert(sizeof(VfSavedOwnedBlueprint) == 12);
static_assert(sizeof(VfSavedVehicleRecord) == 160);
constexpr size_t kMaxVfSaveBytes =
    sizeof(VfSaveHeader)
    + (kMaxSavedBlueprints * kMaxPlayers16) * sizeof(VfSavedOwnedBlueprint)
    + kMaxActiveVehicles * sizeof(VfSavedVehicleRecord);
static_assert(kMaxVfSaveBytes <= kVfSaveIoBufCap, "Worst-case VFSV snapshot must fit inside g_save_io_buf!");

struct VfSaveSnapshot {
    uint32_t site_hash;
    VfSavedOwnedBlueprint owned[kMaxSavedBlueprints * kMaxPlayers16];
    uint32_t owned_count;
    VfSavedVehicleRecord vehicles[kMaxActiveVehicles];
    uint32_t vehicle_count;

    void clear(uint32_t site = 0u) {
        site_hash = site;
        owned_count = 0u;
        vehicle_count = 0u;
    }
};

/* Serialize snapshot into caller buffer. Returns bytes written, or 0 on capacity overflow. */
inline size_t serialize_vf_save(const VfSaveSnapshot& snap, uint8_t* out_buf, size_t cap) {
    if (!out_buf) return 0u;
    if (snap.owned_count > kMaxSavedBlueprints * kMaxPlayers16 || snap.vehicle_count > kMaxActiveVehicles)
        return 0u;
    const size_t owned_bytes = static_cast<size_t>(snap.owned_count) * sizeof(VfSavedOwnedBlueprint);
    const size_t veh_bytes = static_cast<size_t>(snap.vehicle_count) * sizeof(VfSavedVehicleRecord);
    const size_t total = sizeof(VfSaveHeader) + owned_bytes + veh_bytes;
    if (total > cap) return 0u;

    uint8_t* payload = out_buf + sizeof(VfSaveHeader);
    if (owned_bytes) __builtin_memcpy(payload, snap.owned, owned_bytes);
    if (veh_bytes) __builtin_memcpy(payload + owned_bytes, snap.vehicles, veh_bytes);

    VfSaveHeader hdr{};
    hdr.magic = kVfSaveMagic;
    hdr.version = kVfSaveVersion;
    hdr.site_hash = snap.site_hash;
    hdr.owned_count = snap.owned_count;
    hdr.vehicle_count = snap.vehicle_count;
    hdr.payload_crc32 = fnv1a_32(payload, owned_bytes + veh_bytes);
    __builtin_memcpy(out_buf, &hdr, sizeof(hdr));
    return total;
}

/* Strictly validate magic, version, bounds, site_hash (if expected_site != 0), payload checksum,
 * numeric finiteness, string NUL-termination, owned[] slots, and UID uniqueness.
 * Atomic: on ANY error, leaves `out_snap` untouched and returns false! */
inline bool deserialize_vf_save(const uint8_t* data, size_t len, uint32_t expected_site_hash, VfSaveSnapshot& out_snap) {
    if (!data || len < sizeof(VfSaveHeader)) return false;
    VfSaveHeader hdr{};
    __builtin_memcpy(&hdr, data, sizeof(hdr));
    if (hdr.magic != kVfSaveMagic || hdr.version != kVfSaveVersion) return false;
    if (expected_site_hash != 0u && hdr.site_hash != expected_site_hash) return false;
    if (hdr.owned_count > kMaxSavedBlueprints * kMaxPlayers16 || hdr.vehicle_count > kMaxActiveVehicles) return false;

    const size_t owned_bytes = static_cast<size_t>(hdr.owned_count) * sizeof(VfSavedOwnedBlueprint);
    const size_t veh_bytes = static_cast<size_t>(hdr.vehicle_count) * sizeof(VfSavedVehicleRecord);
    if (len != sizeof(VfSaveHeader) + owned_bytes + veh_bytes) return false;

    const uint8_t* payload = data + sizeof(VfSaveHeader);
    const uint32_t got_crc = fnv1a_32(payload, owned_bytes + veh_bytes);
    if (got_crc != hdr.payload_crc32) return false;

    // Validate ownership records
    for (uint32_t i = 0; i < hdr.owned_count; ++i) {
        VfSavedOwnedBlueprint ow{};
        __builtin_memcpy(&ow, payload + i * sizeof(VfSavedOwnedBlueprint), sizeof(ow));
        if (!is_valid_player_slot(ow.owner_slot) || ow.unlocked > 1u || ow.blueprint_hash == 0u) return false;
    }

    // Validate individual vehicle records & UID uniqueness before committing (atomic rejection!)
    uint32_t seen_uids[kMaxActiveVehicles]{};
    for (uint32_t i = 0; i < hdr.vehicle_count; ++i) {
        VfSavedVehicleRecord rec{};
        __builtin_memcpy(&rec, payload + owned_bytes + i * sizeof(VfSavedVehicleRecord), sizeof(rec));
        if (rec.instance_uid == 0u || rec.blueprint_hash == 0u) return false;
        if (!is_valid_player_slot(rec.owner_slot) || rec.paint_count > kMaxPaintAreas) return false;
        if (rec.undercarriage_source > DT_VF_UNDER_CUSTOM_MESH || rec.locomotion_kind > DT_VF_LOCO_EXTERNAL) return false;
        if (rec.was_grounded > 1u || rec.adopted_from_disconnect > 1u) return false;
        if (rec.stock_donor_class[sizeof(rec.stock_donor_class) - 1u] != '\0') return false;
        if (rec.custom_mesh_tag[sizeof(rec.custom_mesh_tag) - 1u] != '\0') return false;
        for (int k = 0; k < 3; ++k) {
            if (!isfinite_d(rec.pos[k]) || absd(rec.pos[k]) > 1e7) return false;
        }
        if (!isfinite_f(rec.saved_ground_y) || absf(rec.saved_ground_y) > 1e6f) return false;
        float qnorm2 = 0.0f;
        for (int k = 0; k < 4; ++k) {
            if (!isfinite_f(rec.quat[k]) || !isfinite_f(rec.actuators[k])) return false;
            qnorm2 += rec.quat[k] * rec.quat[k];
        }
        if (qnorm2 < 1e-4f || qnorm2 > 16.0f) return false;
        for (uint32_t prev = 0; prev < i; ++prev) {
            if (seen_uids[prev] == rec.instance_uid) return false;
        }
        seen_uids[i] = rec.instance_uid;
    }

    out_snap.site_hash = hdr.site_hash;
    out_snap.owned_count = hdr.owned_count;
    out_snap.vehicle_count = hdr.vehicle_count;
    if (owned_bytes) __builtin_memcpy(out_snap.owned, payload, owned_bytes);
    if (veh_bytes) __builtin_memcpy(out_snap.vehicles, payload + owned_bytes, veh_bytes);
    return true;
}

/* Re-settle a reloaded vehicle cleanly after a vanilla session:
 *   1. Always lifts if dirt was piled above saved_y (saved_y < live_floor).
 *   2. Gently lowers onto new quarry floor ONLY if vehicle was grounded AND terrain dropped (>0.35m),
 *      working for both 2 m and 40 m deep excavations while preserving elevated bridges/trailers/roofs! */
inline double resettle_altitude_after_vanilla(
    double saved_y,
    float saved_ground_y,
    float live_terrain_y,
    bool was_grounded,
    float min_clearance_m = 0.15f
) {
    const double floor_y = static_cast<double>(live_terrain_y + min_clearance_m);
    if (saved_y < floor_y) return floor_y;
    if (was_grounded && live_terrain_y < saved_ground_y - 0.35f) return floor_y;
    return saved_y;
}

} // namespace dt_vf
