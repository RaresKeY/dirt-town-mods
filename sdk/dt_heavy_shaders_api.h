#pragma once
/* Dirt Town Heavy Shaders & Materials — Public Inter-Mod Service ABI v1 ("dt.heavy_shaders")
 *
 * Published through DtHostApi::register_service("dt.heavy_shaders", 1, &vtable).
 *
 * Allows Outline Toggle ("outlines") and other post-process plugins to query live
 * whether Heavy Shaders' editorial interior-outline polish is currently active
 * (accounting for master_enable, outline_mode, quality_scaling, and live Graphics tier)
 * so fast 0-copy outline bypass paths can activate automatically with zero reloads.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DT_HEAVY_SHADERS_SERVICE_NAME "dt.heavy_shaders"
#define DT_HEAVY_SHADERS_ABI_VERSION 1u

typedef struct DtHeavyShadersService {
    uint32_t abi_version;
    uint32_t struct_size;
    /* Returns 1 iff Heavy Shaders editorial outline polish is active on the current frame,
     * 0 when master_enable=Off, outline_mode=Stock, or Auto quality scaling is on Low. */
    uint8_t (*is_outline_polish_active)(void);
} DtHeavyShadersService;

#ifdef __cplusplus
}
#endif
