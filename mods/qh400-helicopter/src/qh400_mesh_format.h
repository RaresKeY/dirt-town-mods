#pragma once
// Binary mesh container ABI shared between tools/build_mesh.py and src/qh400_render.h.

#include <stdint.h>

namespace qh_mesh {

static constexpr uint32_t kMagic = 0x4D344851u; // "QH4M"
static constexpr uint32_t kVersion = 2u;
static constexpr uint32_t kMaxParts = 64u;
static constexpr uint32_t kMaxChunks = 128u;

enum PartId : uint32_t {
    PART_BODY = 0,
    PART_MAIN_ROTOR = 1,
    PART_TAIL_ROTOR = 2,
    PART_LEFT_DOOR = 3,
    PART_RIGHT_DOOR = 4,
    PART_LEFT_DOOR_HANDLE = 5,
    PART_RIGHT_DOOR_HANDLE = 6,
    PART_LEFT_WIPER = 7,
    PART_RIGHT_WIPER = 8,
    PART_PILOT_CYCLIC = 9,
    PART_COPILOT_CYCLIC = 10,
    PART_PILOT_COLLECTIVE = 11,
    PART_PEDAL_LEFT = 12,
    PART_PEDAL_RIGHT = 13,
    PART_COPEDAL_LEFT = 14,
    PART_COPEDAL_RIGHT = 15,
    PART_LAMP_LANDING_L = 16,
    PART_LAMP_LANDING_R = 17,
    PART_LAMP_NAV_RED = 18,
    PART_LAMP_NAV_GREEN = 19,
    PART_LAMP_TAIL_NAV = 20,
    PART_LAMP_TOP_BEACON = 21,
    PART_LAMP_BELLY_STROBE = 22,
    PART_LAMP_DOME_LIGHT = 23,
    PART_SWEPT_MAIN_DISC = 24,
    PART_SWEPT_TAIL_DISC = 25,
    PART_BEAM_CONE_L = 26,
    PART_BEAM_CONE_R = 27,
    PART_HALO_TOP_BEACON = 28,
    PART_HALO_BELLY_STROBE = 29,
    // Live 3D First-Person Cockpit Gauges & Annunciators + Belly Hook + Ground Shadow (QH4M v2)
    PART_NEEDLE_RPM = 30,      // Rotor NR 0..120% (Ctr0)
    PART_NEEDLE_SPEED = 31,    // Airspeed IAS 0..240 km/h (Top0)
    PART_NEEDLE_ALT = 32,      // Altimeter 10m/rev long hand (Top2)
    PART_ATTITUDE_BALL = 33,   // Attitude Indicator shader disc (Top1)
    PART_DASH_LAMP_ENG = 34,   // TURB annunciator
    PART_DASH_LAMP_WARN = 35,  // LOW RPM / WARN annunciator
    PART_DASH_LAMP_HOVER = 36, // HOVER / BRAKE annunciator
    PART_DASH_LAMP_LIGHTS = 37,// LIGHTS / SAS annunciator
    PART_GROUND_SHADOW = 38,
    PART_NEEDLE_ALT100 = 39,   // Altimeter 100m/rev short broad hand (Top2)
    PART_TURN_COORD = 40,      // Turn Coordinator + slip ball shader disc (Bot0)
    PART_NEEDLE_HDG = 41,      // Magnetic Heading compass pointer (Bot1)
    PART_NEEDLE_VSI = 42,      // Vertical Speed -12..+12 m/s (Bot2)
    PART_NEEDLE_TRQ = 43,      // Gearbox Torque 0..120% (Ctr1)
    PART_NEEDLE_FUEL = 44,     // Jet-A Fuel 0..100% (Ctr2)
    PART_NEEDLE_ITT = 45,      // Turbine ITT 200..900 C (Ctr3)
    PART_BELLY_HOOK = 46,      // Center belly forged cargo hook (live gimbal/pendulum)
    PART_SKID_EYES = 47,       // 4 landing-skid wrap-around tow collars/shackles
    PART_COUNT = 48
};

enum DrawBucket : uint32_t {
    BUCKET_OPAQUE = 0,
    BUCKET_LAMP = 1,
    BUCKET_GLASS = 2,
    BUCKET_ROTOR_BLUR = 3,
    BUCKET_LIGHT_FX = 4,
    BUCKET_SHADOW = 5,
};

struct FileHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t part_count;
    uint32_t chunk_count;
    uint32_t vertex_count;
    uint32_t index_count;
};
static_assert(sizeof(FileHeader) == 24);

struct PartDesc {
    float origin[3];
    int32_t parent_id;
    uint32_t flags;
};
static_assert(sizeof(PartDesc) == 20);

struct ChunkDesc {
    uint32_t part_id;
    uint32_t bucket;
    uint32_t first_index;
    uint32_t index_count;
};
static_assert(sizeof(ChunkDesc) == 16);

struct Vertex32 {
    float pos[3];
    float normal[3];
    uint8_t rgba[4];
    // pbr: [0]=baked AO, [1]=specGlossMask, [2]=interiorFlag(0=ext,255=cab), [3]=emissive
    uint8_t pbr[4];
};
static_assert(sizeof(Vertex32) == 32);

} // namespace qh_mesh
