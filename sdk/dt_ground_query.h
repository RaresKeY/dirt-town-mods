#pragma once
/* Internal helpers for native vehicle plugins that sample Dirt Town surfaces. */

#ifdef _WIN32
#define DT_GROUND_QUERY_CALL
#else
#define DT_GROUND_QUERY_CALL __attribute__((ms_abi))
#endif

typedef float (DT_GROUND_QUERY_CALL *DtSurfaceHeightFn)(const void*, float, float, float);
typedef float (DT_GROUND_QUERY_CALL *DtTerrainHeightNormalFn)(const void*, float, float, float, float*);

typedef struct DtTerrainQuery {
    void* address;
    int writes_normal;
} DtTerrainQuery;

static inline float dt_sample_terrain_height(
    DtTerrainQuery query, const void* world, float x, float z, float reference_y) {
    if (!world || !query.address) return 0.0f;
    if (query.writes_normal) {
        // Staging also writes a four-float terrain normal when the caller only needs the height.
#ifdef __cplusplus
        alignas(16)
#else
        _Alignas(16)
#endif
        float normal[4];
        return ((DtTerrainHeightNormalFn)query.address)(world, x, z, reference_y, normal);
    }
    return ((DtSurfaceHeightFn)query.address)(world, x, z, reference_y);
}

#undef DT_GROUND_QUERY_CALL
