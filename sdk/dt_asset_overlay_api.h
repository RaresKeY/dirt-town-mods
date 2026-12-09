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

    /* Optional ABI v1 tail (check DT_ASSET_OVERLAY_HAS_FIELD(api, field) via struct_size).
     * Mount a loose directory on disk at `priority`. When `merge_toml != 0`, standard `*.toml`
     * files register as key-level TOML patches (with fallback base-file serving when absent
     * from stock data.pack) instead of clobbering untouched stock keys. */
    uint8_t (*register_disk_root_ex)(
        const char* dir_utf8,
        int32_t priority,
        uint8_t merge_toml
    );

    /* Optional ABI v1 tail (check DT_ASSET_OVERLAY_HAS_FIELD(api, register_site_edit)).
     * Register an in-memory text find/replace and/or append edit applied to `pack_path`
     * after base file read and key-level TOML merges. `find_text` requires an exact single
     * occurrence in the buffer (0 or >1 occurrences skip safely without mutating).
     * Pass NULL for unused parameters (empty string `""` for `replace_text` deletes `find_text`). */
    uint8_t (*register_site_edit)(
        const char* pack_path,
        const char* find_text,
        const char* replace_text,
        const char* append_text
    );

    /* Optional ABI v1 tail (check DT_ASSET_OVERLAY_HAS_FIELD(api, rescan_overlays)).
     * Re-scans dt_overlays/order.toml, active mod overlays, <game_dir>/overlay/, and
     * dt_overlays/site_edits.toml under lock while replaying any plugin-registered
     * service overrides, patches, disk roots, and site edits cleanly.
     * Returns 1 on success, 0 on failure. */
    uint8_t (*rescan_overlays)(void);
} DtAssetOverlayApi;

#define DT_ASSET_OVERLAY_HAS_FIELD(api, field) \
    ((api) != NULL && (api)->struct_size >= (offsetof(DtAssetOverlayApi, field) + sizeof((api)->field)))

#ifdef __cplusplus
}
#endif
