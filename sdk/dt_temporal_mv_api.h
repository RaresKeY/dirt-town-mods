#pragma once
/* Dirt Town Temporal Motion Vector Service ABI v1 ("dt.temporal_mv")
 *
 * Clean-room C11 inter-mod service contract published by temporal upscaler
 * plugins (dlss.dll, fsr.dll) via DtHostApi::register_service() so custom
 * 3D rendering mods (vehicle-framework, qh400-helicopter, etc.) can submit
 * per-object opaque mesh draws for per-pixel rigid motion-vector replay.
 *
 * Consumers query it in register_post_init():
 *   uint32_t ver = 0;
 *   const DtTemporalMvApi* mv = (const DtTemporalMvApi*)api->query_service(
 *       DT_TEMPORAL_MV_SERVICE_NAME, DT_TEMPORAL_MV_API_VERSION, &ver);
 */

#include <stddef.h>
#include <stdint.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define DT_TEMPORAL_MV_SERVICE_NAME "dt.temporal_mv"
#define DT_TEMPORAL_MV_API_VERSION 1u

/* Rigid mesh draw submitted for motion-vector replay during the current frame.
 * Vertex buffer layout must place float3 position at offset 0 and float3 normal
 * at offset 12, with vertex_stride equal to 28 (stock) or 32 (QH4M Vertex32). */
typedef struct DtTemporalRigidDraw {
    void* vertex_buffer;
    void* index_buffer;
    uint32_t vertex_offset;
    uint32_t index_offset;
    uint32_t vertex_stride;
    uint32_t index_size;    /* 0 = 16-bit indices, 1 = 32-bit indices (SDL_GPUIndexElementSize) */
    uint32_t index_count;
    uint32_t first_index;
    int32_t base_vertex;
    uint32_t owner_id;      /* Stable vehicle / entity UID across frames */
    uint32_t part_id;       /* Stable part / chunk index within owner_id */
    uint32_t flags;         /* Reserved (0) */
    float mvp[16];          /* Camera-relative clip transform (4 vec4 columns, matching rigid-motion.hlsl) */
    float model_basis[12];  /* 3 vec4 columns; identity if left zeroed (bevel = 0 for custom draws) */
    double anchor[3];       /* World-space origin used when constructing camera-relative mvp */
} DtTemporalRigidDraw;

typedef struct DtTemporalMvApi {
    uint32_t api_version;
    uint32_t struct_size;

    /* Returns non-zero when the temporal upscaler is actively producing motion vectors this frame. */
    uint8_t (*is_active)(void);

    /* Submit one opaque rigid draw for per-pixel motion-vector replay in the current frame.
     * Safe to call on the render thread before the temporal motion pass executes. */
    uint8_t (*submit_rigid_draw)(const DtTemporalRigidDraw* draw);
} DtTemporalMvApi;

#define DT_TEMPORAL_MV_HAS_FIELD(api, field) \
    ((api) != NULL && (api)->struct_size >= (offsetof(DtTemporalMvApi, field) + sizeof((api)->field)))

#ifdef __cplusplus
}
#endif
