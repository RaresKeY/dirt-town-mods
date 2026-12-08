#pragma once
/* Dirt Town Stock Vehicle Optimization — Public Inter-Mod Service ABI v2 ("dt.vehicle_opt")
 *
 * Published through DtHostApi::register_service("dt.vehicle_opt", 2, &vtable).
 * Strictly backwards-compatible with v1 consumers (abi_version at offset 0,
 * get_baked_binding at offset 8).
 *
 * Allows Materials & Shaders ("materials"), Vehicle Framework ("vehicle-framework"),
 * and custom vehicle mods to:
 *   - Bind the baked bevel/normal/AO Texture2DArray (BC7 or RGBA8) with 1x1x1 neutral fallback
 *   - Dynamically register or unregister companion 8 B/vert MikkTSpace UV+tangent VBs or .dtuv files
 *   - Query live 16-player adaptive LOD transition distances and telemetry
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#define DT_VOPT_ENUM_U32 : uint32_t
#else
#define DT_VOPT_ENUM_U32
#endif

#define DT_VEHICLE_OPT_SERVICE_NAME "dt.vehicle_opt"
#define DT_VEHICLE_OPT_ABI_VERSION 2u

enum DtVehicleLodMode DT_VOPT_ENUM_U32 {
    DT_VOPT_LOD_AUTO = 0u,        /* 16-player dynamic density-adaptive LOD distances */
    DT_VOPT_LOD_BALANCED = 1u,    /* Fixed comfortable distances */
    DT_VOPT_LOD_PERFORMANCE = 2u, /* Fixed aggressive 16-player distances */
    DT_VOPT_LOD_STOCK = 3u,       /* Stock distances / pristine LOD0 safeguard */
};

typedef struct DtVehicleOptLodDistances {
    float coarse_m;        /* Active LOD0 -> LOD1 transition distance (meters) */
    float coarse_far_m;    /* Active LOD1 -> LOD2 transition distance (meters) */
    int32_t coarse_shadow; /* Active shadow pass LOD level (0, 1, or 2) */
    uint32_t tier;         /* Current adaptive density tier (0..3) */
} DtVehicleOptLodDistances;

typedef struct DtVehicleOptStats {
    uint32_t struct_size;
    uint32_t enabled;
    uint32_t lod_mode;            /* DtVehicleLodMode */
    uint32_t baked_bevels;
    uint32_t active_vehicles;     /* Unique mesh vehicle groups seen in latest frame */
    uint32_t adaptive_tier;       /* 0..3 */
    uint32_t quality_preset;      /* Renderer quality preset 0..3 */
    uint32_t catalog_entries;     /* Indexed .dtuv sidecars */
    uint32_t dynamic_uv_bindings; /* Active mesh_vb -> uv_vb bindings */
    uint32_t atlas_format;        /* 0=neutral, 4=RGBA8_UNORM, 18=BC7_RGBA_UNORM */
    uint32_t atlas_layers;
    uint32_t dummy_uv_verts;
    float coarse_m;
    float coarse_far_m;
    int32_t coarse_shadow;
    uint32_t reserved0;
} DtVehicleOptStats;

typedef struct DtVehicleOptService {
    /* v1 ABI prefix (exact binary layout preserved for v1 consumers). */
    uint32_t abi_version;
    uint32_t struct_size; /* v2+: sizeof(DtVehicleOptService), occupies v1 alignment slot */
    uint32_t (*get_baked_binding)(void* device, void** out_tex, void** out_sampler);

    /* v2 extensions (guard with DT_VOPT_SVC_HAS_FIELD before calling). */

    /* Register a companion 8 B/vert MikkTSpace UV+tangent stream dynamically:
     *   - mesh_vb != NULL && uv_vb != NULL: bind caller-owned uv_vb (not freed by vehicle_optimization).
     *   - mesh_vb != NULL && uv_vb == NULL && dtuv_path_utf8 != NULL: upload .dtuv to a new owned uv_vb.
     *   - mesh_vb == NULL && dtuv_path_utf8 != NULL: index .dtuv sidecar into the runtime catalog.
     * Returns 1 on success, 0 on error. */
    uint8_t (*register_dynamic_uv)(
        void* device,
        void* mesh_vb,
        void* uv_vb,
        uint32_t vertex_count,
        const char* dtuv_path_utf8
    );

    /* Remove a mesh_vb -> uv_vb binding (releases uv_vb only if owned by vehicle_optimization).
     * Returns 1 if removed, 0 if not found. */
    uint8_t (*unregister_dynamic_uv)(void* device, void* mesh_vb);

    /* Read active LOD transition distances for the current mode and quality preset.
     * Returns 1 on success, 0 on invalid argument. */
    uint8_t (*get_lod_distances)(DtVehicleOptLodDistances* out_distances);

    /* Read live runtime LOD, catalog, and atlas telemetry.
     * Returns 1 on success, 0 on invalid argument. */
    uint8_t (*get_lod_stats)(DtVehicleOptStats* out_stats);
} DtVehicleOptService;

#define DT_VOPT_SVC_HAS_FIELD(svc, field) \
    ((svc) != NULL && (svc)->abi_version >= 2u \
     && (svc)->struct_size >= (offsetof(DtVehicleOptService, field) + sizeof((svc)->field)))

#undef DT_VOPT_ENUM_U32

#ifdef __cplusplus
}
#endif
