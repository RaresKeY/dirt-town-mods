#pragma once
/* Optional Dirt Town grain palette service published through DtHostApi::register_service. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DT_GRAIN_PALETTE_SERVICE_NAME "dt.grain_palette"
#define DT_GRAIN_PALETTE_ABI_VERSION 1u

typedef struct DtGrainPaletteService {
    uint32_t abi_version;
    uint32_t struct_size;

    /* The caller supplies the live World's exact GrainSystem pointer. Return 0 for an
     * unknown system or inactive variant. Return 17–32 only while the same World's
     * expanded palette is active throughout its synchronous terrain and grain step. */
    uint32_t (*active_material_count)(const void* grain_system);
} DtGrainPaletteService;

#ifdef __cplusplus
}
#endif
