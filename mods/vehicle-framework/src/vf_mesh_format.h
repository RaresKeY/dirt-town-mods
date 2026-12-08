#pragma once
/* Dirt Town Vehicle Framework — QH4M v2 Binary Mesh ABI (vf_mesh_format.h)
 *
 * Bit-compatible with mods/qh400-helicopter/src/qh400_mesh_format.h and
 * dirt-town-vehicles/tools/export_dt_vehicle_pack.py:
 *   - FileHeader (24 B): magic="QH4M", version=2, part_count, chunk_count, vertex_count, index_count
 *   - PartDesc[N] (20 B): float origin[3], int32 parent_id, uint32 flags
 *   - ChunkDesc[M] (16 B): uint32 part_id, uint32 bucket, uint32 first_index, uint32 index_count
 *   - Vertex32[V] (32 B): float pos[3], float normal[3], uint8 rgba[4], uint8 pbr[4]
 *   - uint32 indices[I]
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_vf_mesh {

static constexpr uint32_t kMagic = 0x4D344851u; // "QH4M"
static constexpr uint32_t kVersion = 2u;
static constexpr uint32_t kMaxParts = 64u;
static constexpr uint32_t kMaxChunks = 128u;

enum DrawBucket : uint32_t {
    BUCKET_OPAQUE = 0u,
    BUCKET_LAMP = 1u,
    BUCKET_GLASS = 2u,
    BUCKET_ROTOR_BLUR = 3u,
    BUCKET_LIGHT_FX = 4u,
    BUCKET_SHADOW = 5u,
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
    /* pbr: [0]=baked AO, [1]=roughness, [2]=metallic, [3]=((em_7b << 1) | isCabBit) */
    uint8_t pbr[4];
};
static_assert(sizeof(Vertex32) == 32);

inline uint8_t part_flags_paint_area(uint32_t flags) { return static_cast<uint8_t>(flags & 0xFFu); }
inline uint8_t part_flags_modular_group(uint32_t flags) { return static_cast<uint8_t>((flags >> 8u) & 0xFFu); }
inline bool part_flags_is_interior(uint32_t flags) { return ((flags >> 16u) & 1u) != 0u; }
inline uint8_t part_flags_role_id(uint32_t flags) { return static_cast<uint8_t>((flags >> 20u) & 0xFFu); }

} // namespace dt_vf_mesh
