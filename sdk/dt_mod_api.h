#pragma once
/* Dirt Town Native Mod Loader — Runtime Plugin Host ABI v1
 *
 * Clean-room C ABI shared between the mod loader runtime host (version.dll)
 * and independent native plugin DLLs loaded from <game_dir>/mods/<id>/.
 *
 * Every plugin exports:
 *   extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api);
 * Return 0 (DT_MOD_OK) on success, or a non-zero error code if skipped/failed.
 */

#include <stddef.h>
#include <stdint.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif

#ifdef __cplusplus
extern "C" {
#define DT_ENUM_U32 : uint32_t
#else
#define DT_ENUM_U32
#endif

#define DT_HOST_API_VERSION 1u

enum DtModResult DT_ENUM_U32 {
    DT_MOD_OK = 0u,
    DT_MOD_ERR_INVALID_ARG = 1u,
    DT_MOD_ERR_UNSUPPORTED_BUILD = 2u,
    DT_MOD_ERR_BYTES_MISMATCH = 3u,
    DT_MOD_ERR_CONFLICT = 4u,
    DT_MOD_ERR_NO_TRAMPOLINE_SPACE = 5u,
    DT_MOD_ERR_PROTECT_FAILED = 6u,
    DT_MOD_ERR_LIMIT_REACHED = 7u,
    DT_MOD_ERR_STALE_CONFIGURATION = 8u,
    DT_MOD_ERR_MISSING_REQUIREMENT = 9u,
};

enum DtLogLevel DT_ENUM_U32 {
    DT_LOG_INFO = 0u,
    DT_LOG_WARN = 1u,
    DT_LOG_ERROR = 2u,
};

typedef void (*DtGraphicsRowFn)(void* settings_ptr, float row_height, void* user_data);
typedef void (*DtModSettingsSectionFn)(float row_height, void* user_data);
typedef void (*DtPostInitFn)(void* user_data);

enum DtModSkipReason DT_ENUM_U32 {
    DT_MOD_SKIP_NONE = 0u,
    DT_MOD_SKIP_DISABLED = 1u,
    DT_MOD_SKIP_UNSUPPORTED_BUILD = 2u,
    DT_MOD_SKIP_CONFLICT = 3u,
    DT_MOD_SKIP_MISSING_REQUIREMENT = 4u,
    DT_MOD_SKIP_CYCLE = 5u,
    DT_MOD_SKIP_INIT_FAILED = 6u,
    DT_MOD_SKIP_MISSING_PROVIDER = 7u,
};

typedef struct DtModChoice {
    const char* id;
    const char* name;
    uint8_t enabled;
} DtModChoice;

typedef struct DtModStatus {
    const char* id;
    const char* name;
    uint8_t enabled;
    uint8_t loaded;
    uint8_t skip_reason;
    uint8_t reserved0;
    const char* detail;
    const char* requires_csv;
    const char* conflicts_csv;
} DtModStatus;

typedef struct DtHostApi {
    uint32_t api_version;
    uint32_t struct_size;

    /* Runtime base address of dirttown.exe (ASLR-safe) and ImageSize in bytes. */
    uintptr_t exe_base;
    uint32_t exe_image_size;
    uint32_t reserved0;

    /* Running executable SHA-256 (ASCII hex) and build ID. dt_stock_builds.h
     * enumerates known identities only. Select a verified layout separately.
     * Service-only consumers should check their provider's ABI and capabilities.
     * Plugins opting into unknown builds must decline absent or ambiguous targets. */
    const char* exe_sha256;
    const char* build_id;

    /* UTF-8 game directory (folder containing dirttown.exe) and this plugin's directory (mods/<id>). */
    const char* game_dir;
    const char* mod_dir;

    /* Log a formatted message to dt_mod_loader.log and OutputDebugStringA. */
    void (*log)(uint32_t level, const char* tag, const char* message);

    /* Convert an RVA (offset from exe_base, e.g. VA - 0x140000000) to a live runtime address. */
    void* (*resolve_rva)(uint32_t rva);

    /* Patch a small verified byte sequence at exe_base + rva.
     * Idempotent if another plugin already wrote identical replacement bytes. */
    uint32_t (*patch_bytes)(
        uint32_t rva,
        const uint8_t* expected,
        const uint8_t* replacement,
        size_t length
    );

    /* Chainably hook a 5-byte relative CALL (E8 rel32) or tail-JMP (E9 rel32) at exe_base + rva.
     * On first hook, verifies stock target == exe_base + expected_target_rva and preserves opcode.
     * On subsequent hooks at the same site, chains in front of the previous hook
     * and writes the previous target into *out_orig_target so plugins call through cleanly. */
    uint32_t (*hook_call)(
        uint32_t call_site_rva,
        uint32_t expected_target_rva,
        void* replacement_fn,
        void** out_orig_target
    );

    /* Chainably hook a 7-byte indirect JMP thunk (48 FF 25 rel32 -> iat_slot_rva)
     * such as SDL_GPU dynapi thunks in dirttown.exe.
     * On first hook, captures *slot as original; subsequent hooks chain cleanly. */
    uint32_t (*hook_sdl_thunk)(
        uint32_t thunk_rva,
        uint32_t slot_rva,
        void* replacement_fn,
        void** out_orig_fn
    );

    /* Hook a mid-function instruction block (length >= 5) with a 5-byte relative JMP
     * (NOP-padded to length). Writes exe_base + rva + length to *out_continue_addr.
     * Non-chainable: returns DT_MOD_ERR_CONFLICT if another plugin already hooked rva. */
    uint32_t (*hook_jump)(
        uint32_t site_rva,
        const uint8_t* expected,
        size_t length,
        void* replacement_fn,
        void** out_continue_addr
    );

    /* Register a composable UI callback rendered at the bottom of Settings -> Graphics.
     * Multiple plugins can register rows without colliding on Graphics UI offsets. */
    uint32_t (*register_graphics_row)(DtGraphicsRowFn callback, void* user_data);
    /* Optional ABI v1 tail. Check struct_size before using it.
     * Enumerate installed plugins in stable order until the call returns false.
     * Save an enabled flag for every row in that same order for the next launch. */
    bool (*read_mod_choice)(size_t index, DtModChoice* choice);
    uint32_t (*save_mod_choices)(const uint8_t* enabled, size_t count);

    /* Optional ABI v1 tail (after save_mod_choices). Check struct_size before using it.
     * Register a titled section inside the native MOD SETTINGS submenu accessible from
     * both the ESC Pause Menu and the Main Menu. */
    uint32_t (*register_mod_settings_section)(
        const char* title,
        DtModSettingsSectionFn callback,
        void* user_data
    );

    /* Optional ABI v1 tail (after register_mod_settings_section). Check struct_size before using it.
     * Transactional inter-mod service registry: lets runtime/framework plugins publish versioned
     * C vtables (e.g. "dt.engine_sounds", "dt.vehicle_framework") without breaking dt_mod_init-only
     * PE export hygiene. Register synchronously on the thread executing dt_mod_init().
     * That thread can query its staged registrations. Other callers see committed services.
     * Services registered during a failed dt_mod_init() are rolled back. */
    uint32_t (*register_service)(
        const char* name,
        uint32_t version,
        const void* service_ptr
    );
    const void* (*query_service)(
        const char* name,
        uint32_t min_version,
        uint32_t* out_version
    );

    /* Optional ABI v1 tail (after query_service). Check struct_size before using it.
     * Register a callback invoked once after every enabled plugin has finished dt_mod_init()
     * (and W^X is locked), so service consumers can bind providers regardless of load order.
     * Rolled back if the registering plugin returns an error from dt_mod_init(). */
    uint32_t (*register_post_init)(
        DtPostInitFn callback,
        void* user_data
    );

    /* Optional ABI v1 tail (after register_post_init). Check DT_HOST_HAS_FIELD before using it.
     * Extended mod-control helpers so in-game mod menus can show runtime skip/load status,
     * dependency/conflict metadata, detailed validation error text, and avoid overlapping the
     * native MOD SETTINGS modal. */
    bool (*read_mod_status)(size_t index, DtModStatus* out_status);
    uint32_t (*save_mod_choices_ex)(
        const uint8_t* enabled,
        size_t count,
        char* detail_out,
        size_t detail_cap
    );
    bool (*is_mod_settings_open)(void);
    void (*set_mod_settings_open)(uint8_t open);

    /* Optional ABI v1 tail (after set_mod_settings_open). Check DT_HOST_HAS_FIELD before using it.
     * Read-only embedded build commit ID (12-hex string extracted from .rdata, or "" if absent)
     * plus fail-closed unique-match AOB and .rdata string-xref scanners for build-tolerant plugins. */
    const char* exe_commit_id;

    /* Fail-closed unique-match byte pattern scanner within a named PE section (e.g. ".text", ".rdata").
     * mask == NULL requires exact match on every byte; otherwise mask[i] == 0 treats byte i as a wildcard
     * and non-zero requires an exact byte match.
     * Returns DT_MOD_OK iff exactly 1 match exists (writing its RVA to *out_rva),
     * DT_MOD_ERR_BYTES_MISMATCH on 0 matches, and DT_MOD_ERR_CONFLICT on >=2 matches. */
    uint32_t (*find_pattern)(
        const char* section_name,
        const uint8_t* bytes,
        const uint8_t* mask,
        size_t length,
        uint32_t* out_rva
    );

    /* Fail-closed unique-match .rdata NUL-terminated string + .text RIP-relative LEA xref resolver.
     * Finds a unique NUL-terminated ASCII literal in .rdata and a unique 7-byte RIP-relative LEA
     * (48 8D ?? disp32 or 4C 8D ?? disp32) referencing it in .text.
     * Returns DT_MOD_OK iff both the string and xref match uniquely, DT_MOD_ERR_BYTES_MISMATCH on
     * 0 hits, and DT_MOD_ERR_CONFLICT on >=2 hits. */
    uint32_t (*find_rdata_string_xref)(
        const char* ascii_literal,
        uint32_t* out_ins_rva,
        uint32_t* out_str_rva
    );

    /* Optional ABI v1 tail. Translate one known void(void) UI render call to this
     * executable by its role. This is a lookup only. hook_call still verifies the site. */
    uint32_t (*translate_ui_render_call)(
        const char* source_exe_sha256, uint32_t source_site, uint32_t source_target,
        uint32_t* out_site, uint32_t* out_target
    );
} DtHostApi;

#undef DT_ENUM_U32

#define DT_HOST_HAS_FIELD(api, field) \
    ((api) != NULL && (api)->struct_size >= (offsetof(DtHostApi, field) + sizeof((api)->field)))

typedef uint32_t (*DtModInitFn)(const DtHostApi* api);

#ifdef __cplusplus
}
#endif
