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

#include "vf_animation.h"
#include "vf_collision.h"
#include "vf_math.h"
#include "vf_multiplayer.h"
#include "vf_paint.h"
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kVfSaveMagic = 0x56534656u; /* "VFSV" */
constexpr uint32_t kVfSaveVersionV2 = 2u;      /* Legacy 160-byte vehicle record format (read-compatible) */
constexpr uint32_t kVfSaveVersion = 3u;        /* Extended 232-byte vehicle record format */
constexpr uint32_t kMaxSavedBlueprints = 32u;
constexpr size_t kVfSaveIoBufCap = 16384u;

constexpr uint8_t kVfSaveV3FlagValid       = 0x01u; /* Set in VFSV v3 records; 0 when upconverted from v2 */
constexpr uint8_t kVfSaveV3FlagHasTrencher = 0x02u; /* TX240 tx_* fields populated */
constexpr uint8_t kVfSaveV3FlagHasWinch    = 0x04u; /* Baja/winch anchor & cable length populated */
constexpr uint8_t kVfSaveV3FlagHasBucket   = 0x08u; /* S70/excavation bucket payload populated */
constexpr uint8_t kVfSaveV3FlagHasExtState = 0x10u; /* External plugin (QH-400) fuel & flags populated */

constexpr uint8_t kVfSaveTxFlagCabElevTarget = 0x01u;
constexpr uint8_t kVfSaveTxFlagCrumberStowed = 0x02u;
constexpr uint8_t kVfSaveTxFlagDepthHold     = 0x04u;

static_assert(kMaxActuators == 6u, "VFSV v3 persists all 6 framework actuators!");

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

/* Legacy VFSV v2 vehicle record (exact 160-byte layout retained for 100% backwards-compatible loading). */
struct VfSavedVehicleRecordV2 {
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

/* VFSV v3 vehicle record (exact 232-byte layout preserving all 6 actuators + TX240/Baja/S70/QH-400 state). */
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
    float actuators[kMaxActuators]; /* All 6 actuators (incl. TX240 act[4] conveyor_shift & act[5] safety_lock) */
    uint8_t paint_rgb8[kMaxPaintAreas][3];
    // --- VFSV v3 extended vehicle state (64 bytes) ---
    uint8_t v3_flags;               /* kVfSaveV3Flag* */
    uint8_t tx_chain_mode;          /* TrencherChainMode: 0=Off, 1=Cut, 2=Reverse */
    int8_t tx_conveyor_dir;         /* TrencherConveyorDir: -1=Right, 0=Off, +1=Left */
    uint8_t tx_flags;               /* kVfSaveTxFlag*: cab_elev_target | crumber_stowed | depth_hold_enabled */
    float tx_cab_elev_m;            /* TX240 cab elevation (m) */
    float tx_depth_hold_target_m;   /* TX240 depth-hold target (m) */
    double winch_target_world[3];   /* Baja / winch world anchor point (m) */
    float winch_cable_len_m;        /* Baja / winch active cable length (m) */
    float bucket_load_m3;           /* S70 bucket soil volume (m^3) */
    float bucket_load_kg;           /* S70 bucket GPU payload mass (kg) */
    uint32_t bucket_mat_id;         /* S70 excavated Dirt Town material ID */
    float ext_fuel_pct;             /* QH-400 external fuel level [0..100] */
    uint8_t ext_flags;              /* QH-400 kVfExtFlag*: doors_open | landing_lights | wipers_on | crashed */
    uint8_t winch_hook_idx;         /* Winch fairlead hook index (0..7) */
    uint8_t v3_reserved[6];         /* Zero-filled for deterministic CRC32 */
};

#pragma pack(pop)

static_assert(sizeof(VfSaveHeader) == 24);
static_assert(sizeof(VfSavedOwnedBlueprint) == 12);
static_assert(sizeof(VfSavedVehicleRecordV2) == 160);
static_assert(alignof(VfSavedVehicleRecordV2) == 1);
static_assert(sizeof(VfSavedVehicleRecord) == 232);
static_assert(alignof(VfSavedVehicleRecord) == 1);
constexpr size_t kMaxVfSaveBytes =
    sizeof(VfSaveHeader)
    + (kMaxSavedBlueprints * kMaxPlayers16) * sizeof(VfSavedOwnedBlueprint)
    + kMaxActiveVehicles * sizeof(VfSavedVehicleRecord);
static_assert(kMaxVfSaveBytes <= kVfSaveIoBufCap, "Worst-case VFSV snapshot must fit inside g_save_io_buf!");

inline void upconvert_vf_record_v2_to_v3(const VfSavedVehicleRecordV2& v2, VfSavedVehicleRecord& out) {
    out = VfSavedVehicleRecord{};
    out.instance_uid = v2.instance_uid;
    out.blueprint_hash = v2.blueprint_hash;
    out.owner_slot = v2.owner_slot;
    out.undercarriage_source = v2.undercarriage_source;
    out.locomotion_kind = v2.locomotion_kind;
    out.module_mask = v2.module_mask;
    out.paint_count = v2.paint_count;
    out.was_grounded = v2.was_grounded;
    out.adopted_from_disconnect = v2.adopted_from_disconnect;
    out.op_packed_bits = v2.op_packed_bits;
    __builtin_memcpy(out.stock_donor_class, v2.stock_donor_class, sizeof(out.stock_donor_class));
    __builtin_memcpy(out.custom_mesh_tag, v2.custom_mesh_tag, sizeof(out.custom_mesh_tag));
    for (int k = 0; k < 3; ++k) out.pos[k] = v2.pos[k];
    out.saved_ground_y = v2.saved_ground_y;
    for (int k = 0; k < 4; ++k) out.quat[k] = v2.quat[k];
    for (int k = 0; k < 4; ++k) out.actuators[k] = v2.actuators[k];
    __builtin_memcpy(out.paint_rgb8, v2.paint_rgb8, sizeof(out.paint_rgb8));
    out.v3_flags = 0u; /* Marks upconverted v2 record so importer keeps defaults for v3-only fields */
}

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

/* Serialize VFSV v3 snapshot into caller buffer. Returns bytes written, or 0 on capacity overflow. */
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

/* Serialize legacy VFSV v2 blob (used by compatibility tests to verify authentic v2 file loading). */
inline size_t serialize_vf_save_v2(const VfSaveSnapshot& snap, uint8_t* out_buf, size_t cap) {
    if (!out_buf) return 0u;
    if (snap.owned_count > kMaxSavedBlueprints * kMaxPlayers16 || snap.vehicle_count > kMaxActiveVehicles)
        return 0u;
    const size_t owned_bytes = static_cast<size_t>(snap.owned_count) * sizeof(VfSavedOwnedBlueprint);
    const size_t veh_bytes = static_cast<size_t>(snap.vehicle_count) * sizeof(VfSavedVehicleRecordV2);
    const size_t total = sizeof(VfSaveHeader) + owned_bytes + veh_bytes;
    if (total > cap) return 0u;

    uint8_t* payload = out_buf + sizeof(VfSaveHeader);
    if (owned_bytes) __builtin_memcpy(payload, snap.owned, owned_bytes);
    for (uint32_t i = 0u; i < snap.vehicle_count; ++i) {
        const auto& src = snap.vehicles[i];
        VfSavedVehicleRecordV2 v2{};
        v2.instance_uid = src.instance_uid;
        v2.blueprint_hash = src.blueprint_hash;
        v2.owner_slot = src.owner_slot;
        v2.undercarriage_source = src.undercarriage_source;
        v2.locomotion_kind = src.locomotion_kind;
        v2.module_mask = src.module_mask;
        v2.paint_count = src.paint_count;
        v2.was_grounded = src.was_grounded;
        v2.adopted_from_disconnect = src.adopted_from_disconnect;
        v2.op_packed_bits = src.op_packed_bits;
        __builtin_memcpy(v2.stock_donor_class, src.stock_donor_class, sizeof(v2.stock_donor_class));
        __builtin_memcpy(v2.custom_mesh_tag, src.custom_mesh_tag, sizeof(v2.custom_mesh_tag));
        for (int k = 0; k < 3; ++k) v2.pos[k] = src.pos[k];
        v2.saved_ground_y = src.saved_ground_y;
        for (int k = 0; k < 4; ++k) v2.quat[k] = src.quat[k];
        for (int k = 0; k < 4; ++k) v2.actuators[k] = src.actuators[k];
        __builtin_memcpy(v2.paint_rgb8, src.paint_rgb8, sizeof(v2.paint_rgb8));
        __builtin_memcpy(payload + owned_bytes + i * sizeof(VfSavedVehicleRecordV2), &v2, sizeof(v2));
    }

    VfSaveHeader hdr{};
    hdr.magic = kVfSaveMagic;
    hdr.version = kVfSaveVersionV2;
    hdr.site_hash = snap.site_hash;
    hdr.owned_count = snap.owned_count;
    hdr.vehicle_count = snap.vehicle_count;
    hdr.payload_crc32 = fnv1a_32(payload, owned_bytes + veh_bytes);
    __builtin_memcpy(out_buf, &hdr, sizeof(hdr));
    return total;
}

/* Strictly validate magic, version (v2 or v3), bounds, site_hash (if expected_site != 0), payload checksum,
 * numeric finiteness, string NUL-termination, owned[] slots, and UID uniqueness.
 * Atomic: on ANY error, leaves `out_snap` untouched and returns false! */
inline bool deserialize_vf_save(const uint8_t* data, size_t len, uint32_t expected_site_hash, VfSaveSnapshot& out_snap) {
    if (!data || len < sizeof(VfSaveHeader)) return false;
    VfSaveHeader hdr{};
    __builtin_memcpy(&hdr, data, sizeof(hdr));
    if (hdr.magic != kVfSaveMagic) return false;
    const bool is_v2 = (hdr.version == kVfSaveVersionV2);
    const bool is_v3 = (hdr.version == kVfSaveVersion);
    if (!is_v2 && !is_v3) return false;
    if (expected_site_hash != 0u && hdr.site_hash != expected_site_hash) return false;
    if (hdr.owned_count > kMaxSavedBlueprints * kMaxPlayers16 || hdr.vehicle_count > kMaxActiveVehicles) return false;

    const size_t owned_bytes = static_cast<size_t>(hdr.owned_count) * sizeof(VfSavedOwnedBlueprint);
    const size_t rec_size = is_v2 ? sizeof(VfSavedVehicleRecordV2) : sizeof(VfSavedVehicleRecord);
    const size_t veh_bytes = static_cast<size_t>(hdr.vehicle_count) * rec_size;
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
        if (is_v2) {
            VfSavedVehicleRecordV2 v2{};
            __builtin_memcpy(&v2, payload + owned_bytes + i * sizeof(VfSavedVehicleRecordV2), sizeof(v2));
            upconvert_vf_record_v2_to_v3(v2, rec);
        } else {
            __builtin_memcpy(&rec, payload + owned_bytes + i * sizeof(VfSavedVehicleRecord), sizeof(rec));
        }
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
            if (!isfinite_f(rec.quat[k])) return false;
            qnorm2 += rec.quat[k] * rec.quat[k];
        }
        if (qnorm2 < 1e-4f || qnorm2 > 16.0f) return false;
        const uint32_t act_n = is_v2 ? 4u : kMaxActuators;
        for (uint32_t a = 0u; a < act_n; ++a) {
            if (!isfinite_f(rec.actuators[a]) || absf(rec.actuators[a]) > 1e4f) return false;
        }
        if (is_v3) {
            if (rec.tx_chain_mode > 2u) return false;
            if (rec.tx_conveyor_dir < -1 || rec.tx_conveyor_dir > 1) return false;
            if (!isfinite_f(rec.tx_cab_elev_m) || rec.tx_cab_elev_m < 0.0f || rec.tx_cab_elev_m > 2.5f) return false;
            if (!isfinite_f(rec.tx_depth_hold_target_m) || rec.tx_depth_hold_target_m < 0.0f
                || rec.tx_depth_hold_target_m > 10.0f) return false;
            for (int k = 0; k < 3; ++k) {
                if (!isfinite_d(rec.winch_target_world[k]) || absd(rec.winch_target_world[k]) > 1e7) return false;
            }
            if (!isfinite_f(rec.winch_cable_len_m) || rec.winch_cable_len_m < 0.0f
                || rec.winch_cable_len_m > 200.0f) return false;
            if (rec.winch_hook_idx >= 8u) return false;
            if (!isfinite_f(rec.bucket_load_m3) || rec.bucket_load_m3 < 0.0f || rec.bucket_load_m3 > 20.0f) return false;
            if (!isfinite_f(rec.bucket_load_kg) || rec.bucket_load_kg < 0.0f || rec.bucket_load_kg > 100000.0f) return false;
            if (rec.bucket_mat_id >= 64u) return false;
            if (!isfinite_f(rec.ext_fuel_pct) || rec.ext_fuel_pct < 0.0f || rec.ext_fuel_pct > 100.0f) return false;
        }
        for (uint32_t prev = 0; prev < i; ++prev) {
            if (seen_uids[prev] == rec.instance_uid) return false;
        }
        seen_uids[i] = rec.instance_uid;
    }

    out_snap.site_hash = hdr.site_hash;
    out_snap.owned_count = hdr.owned_count;
    out_snap.vehicle_count = hdr.vehicle_count;
    if (owned_bytes) __builtin_memcpy(out_snap.owned, payload, owned_bytes);
    if (is_v2) {
        for (uint32_t i = 0; i < hdr.vehicle_count; ++i) {
            VfSavedVehicleRecordV2 v2{};
            __builtin_memcpy(&v2, payload + owned_bytes + i * sizeof(VfSavedVehicleRecordV2), sizeof(v2));
            upconvert_vf_record_v2_to_v3(v2, out_snap.vehicles[i]);
        }
    } else if (veh_bytes) {
        __builtin_memcpy(out_snap.vehicles, payload + owned_bytes, veh_bytes);
    }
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

// Unified FNV1a-32 site identity hash shared identically by World* load AND SerializeSave.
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
    return (h != 0u) ? h : 0x44545646u;
}

// Read World::site_dir as either std::string ({ptr, len, cap}) or raw C-string (27601761+,
// where World+off_site_dir is passed straight to strlen) and hash with site_uid.
inline uint32_t compute_world_site_hash_layout(
    const void* world,
    uint32_t off_site_dir,
    bool site_dir_c_string,
    uint64_t site_uid) {
    if (!world) return 0u;
    if (off_site_dir == 0u) return 0x44545646u;
    const auto* w = static_cast<const uint8_t*>(world);
    const char* name_ptr = *reinterpret_cast<const char* const*>(w + off_site_dir);
    size_t name_len = 0u;
    if (site_dir_c_string) {
        if (name_ptr) {
            while (name_len < 4096u && name_ptr[name_len] != '\0') ++name_len;
        }
    } else {
        name_len = *reinterpret_cast<const size_t*>(w + off_site_dir + 8u);
    }
    return hash_site_identity(name_ptr, name_len, site_uid);
}

} // namespace dt_vf
