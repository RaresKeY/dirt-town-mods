#pragma once
/* Dirt Town Asset & TOML Overlay Mod — Public Inter-Mod Service ABI v1 ("dt.asset_overlay")
 *
 * Published through DtHostApi::register_service("dt.asset_overlay", 1, &vtable).
 * Allows native framework/content plugins (Vehicle Framework, Engine Sounds, custom maps,
 * tweaks) to override or add data.pack paths and apply composable key-level TOML patches
 * without modifying stock data.pack on disk.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DT_ASSET_OVERLAY_SERVICE_NAME "dt.asset_overlay"
#define DT_ASSET_OVERLAY_API_VERSION 1u

typedef struct DtAssetOverlayStats {
    uint32_t file_overrides;
    uint32_t toml_patches;
    uint32_t virtual_dirs;
    uint32_t disk_roots;
    uint64_t read_hits;
    uint64_t read_misses;
    uint64_t toml_merges;
} DtAssetOverlayStats;

typedef struct DtAssetOverlayApi {
    uint32_t api_version;
    uint32_t struct_size;

    /* Register an in-memory file override or virtual file for a data.pack relative path
     * (e.g. "shop.toml" or "machines/custom_truck.toml"). Bytes are copied into overlay
     * storage so caller may free `data` after return. Higher `priority` wins.
     * Returns 1 on success, 0 on invalid path / capacity limit. */
    uint8_t (*register_file_override)(
        const char* pack_path,
        const uint8_t* data,
        size_t size,
        int32_t priority
    );

    /* Register a composable key-level TOML patch applied to `pack_path` in ascending
     * priority order (higher priority overrides earlier keys; [[array_table]] blocks append).
     * Returns 1 on success, 0 on invalid path / capacity limit. */
    uint8_t (*register_toml_patch)(
        const char* pack_path,
        const char* patch_toml,
        size_t length,
        int32_t priority
    );

    /* Mount a loose directory on disk at `priority`. Regular files override matching
     * data.pack paths; `*.toml.patch` files register as composable key-level TOML patches
     * targeting the stripped `*.toml` path. Returns 1 on success, 0 on error. */
    uint8_t (*register_disk_root)(
        const char* dir_utf8,
        int32_t priority
    );

    /* Returns 1 if `pack_path` has a registered file override or TOML patch, else 0. */
    uint8_t (*has_override)(const char* pack_path);

    /* Read live overlay index & lookup telemetry. */
    void (*get_stats)(DtAssetOverlayStats* out_stats);
} DtAssetOverlayApi;

#ifdef __cplusplus
}
#endif
