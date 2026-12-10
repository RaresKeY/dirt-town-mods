#pragma once
// Binary multi-LOD PBR mesh + embedded texture container (QH4M v4) for RIDGE 10 Hang Glider.
// Compact 44-byte vertices (SNORM8 tangent+sign), 16-bit indices, true PART_HARNESS split, and 3 LODs.

#include <stdint.h>

namespace r10_mesh {

static constexpr uint32_t kMagic = 0x4D344851u; // "QH4M"
static constexpr uint32_t kVersion = 4u;
static constexpr uint32_t kMaxParts = 8u;
static constexpr uint32_t kMaxChunks = 64u;
static constexpr uint32_t kMaxTextures = 8u;
static constexpr uint32_t kMaxLods = 3u;
static constexpr uint32_t kLodAll = 0xFFu;

static constexpr uint32_t kFlagIndices16Bit = 1u << 0;
static constexpr uint32_t kFlagVertex44     = 1u << 1;

enum PartId : uint32_t {
    PART_WING_FRAME    = 0u, // Sail, battens, aluminum frame, cables, control bar, upper hang collar
    PART_HARNESS       = 1u, // Swinging prone harness pod, chest lining, straps, webbing, rescue handle
    PART_GROUND_SHADOW = 2u, // Projected ground shadow quad
    PART_COUNT         = 3u,
};

enum TexId : uint32_t {
    TEX_WING_BASECOLOR  = 0u,
    TEX_WING_NORMAL     = 1u,
    TEX_WING_ORM        = 2u,
    TEX_NYLON_NORMAL    = 3u,
    TEX_NYLON_ORM       = 4u,
    TEX_ALUMINUM_NORMAL = 5u,
    TEX_ALUMINUM_ORM    = 6u,
    TEX_COUNT           = 7u,
};

enum MaterialSet : uint8_t {
    MAT_CONST_PBR = 0u, // Flat baseColor + metallic + roughness (Anodized_Dark, Steel_Hardware, Thread)
    MAT_WING_SAIL = 1u, // Textured wing_basecolor + wing_normal + wing_orm + backlit sail translucency
    MAT_NYLON     = 2u, // Flat baseColor + tiling nylon_normal + nylon_orm (harness, edge, grips, webbing)
    MAT_ALUMINUM  = 3u, // Flat baseColor + tiling aluminum_normal + aluminum_orm (satin frame tubes)
    MAT_SHADOW    = 4u, // Soft alpha ground shadow quad
};

enum DrawBucket : uint32_t {
    BUCKET_OPAQUE = 0u,
    BUCKET_SHADOW = 1u,
};

struct FileHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t part_count;
    uint32_t chunk_count;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t texture_count;
    uint32_t flags_and_lods; // low 16 bits = kFlag*, high 16 bits = lod_count (1..3)
};
static_assert(sizeof(FileHeader) == 32);

struct PartDesc {
    float origin[3]; // Pivot in glider local space (+X right, +Y up, -Z forward)
    int32_t parent_id;
    uint32_t flags;
};
static_assert(sizeof(PartDesc) == 20);

struct ChunkDesc {
    uint32_t part_id;
    uint32_t bucket;
    uint32_t first_index;
    uint32_t index_count;
    uint32_t mat_set;
    uint32_t lod_level; // 0, 1, 2, or kLodAll (0xFF) for ground shadow
};
static_assert(sizeof(ChunkDesc) == 24);

struct TextureBlobDesc {
    uint32_t tex_id;
    uint32_t byte_offset; // Offset from start of file
    uint32_t byte_size;   // PNG-compressed byte count
    uint32_t flags;       // bit 0 = sRGB color, bit 1 = clamp UV (else repeat)
};
static_assert(sizeof(TextureBlobDesc) == 16);

// Compact 44-byte GPU vertex (21.4% smaller than legacy 56-byte layout, full FP32 pos/normal/uv,
// verified SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM tangent+handedness).
struct Vertex44 {
    float pos[3];        // +0:  Part-local position (relative to PartDesc::origin)
    float normal[3];     // +12: Part-local unit normal
    int8_t tangent[4];   // +24: Part-local SNORM8 unit tangent (xyz) + handedness sign (w = +/-127)
    float uv[2];         // +28: Texture coordinates
    uint8_t rgba[4];     // +36: sRGB base color (R, G, B, A)
    // pbr: [0]=baked AO/sailMask, [1]=roughness, [2]=metallic, [3]=MaterialSet id
    uint8_t pbr[4];      // +40
};
static_assert(sizeof(Vertex44) == 44);

// Exact RIDGE 10 measured socket coordinates in glider local space (+X right, +Y up, -Z forward).
// Rubber grip runs along (x = +/-0.32..+/-0.66, y = -1.70, z = -0.973..-0.830), radius = 0.029 m.
// Note: Dirt Town's bar-wrist solver mirrors left/right hand bone axes internally, so both grips
// share the -X (right-to-left along control bar) tangent polarity for symmetrical overhand grips.
static constexpr float kHangPointLocal[3]    = {  0.000f, -0.320f, -0.100f };
static constexpr float kControlBarLeft[3]    = { -0.345f, -1.700f, -0.961f };
static constexpr float kControlBarRight[3]   = {  0.345f, -1.700f, -0.961f };
static constexpr float kControlBarAxisL[3]   = { -0.922f,  0.000f,  0.388f };
static constexpr float kControlBarAxisR[3]   = { -0.922f,  0.000f, -0.388f };
static constexpr float kControlBarRadiusM    = 0.029f;
static constexpr float kHarnessPelvisLocal[3]= {  0.000f, -1.350f, -0.380f };
static constexpr float kHarnessFeetLocal[3]  = {  0.000f, -1.430f,  0.440f };

} // namespace r10_mesh
