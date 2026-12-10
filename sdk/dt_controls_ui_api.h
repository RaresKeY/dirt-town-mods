#ifndef DT_CONTROLS_UI_API_H
#define DT_CONTROLS_UI_API_H
/* Dirt Town Shared Native Controls UI Coordinator ABI v1 ("dt.controls_ui")
 *
 * Published through DtHostApi::register_service("dt.controls_ui", 1, &vtable).
 *
 * Allows multiple native plugins (vehicle-framework, qh400-helicopter, ridge10-glider,
 * and third-party mods) to coexist inside Dirt Town's native Settings -> Controls -> EDIT
 * panel without clobbering the single `int32_t* showing_ptr = 14` category sentinel.
 *
 * Coexistence protocol:
 *   1. On controls_panel entry, call `clear_if_vanilla_changed(*showing_ptr)`.
 *      Any vanilla category (>= 0 && != 14) clears the active mod filter; `-1`
 *      (Everything), `-2` (open combo guard), and `14` (mod-mask sentinel) preserve it.
 *   2. In showing_begin ("##view"), if `is_filter_active(my_id)` is non-zero, replace
 *      the combo preview label with the mod's display name. When the combo opens and
 *      `get_active_filter() != NULL` while `*showing_ptr == -1`, set `*showing_ptr = -2`
 *      so vanilla's "everything" item is not highlighted.
 *   3. In showing_end (before chaining to EndCombo), draw the mod's selectable item:
 *      - If clicked, call `set_active_filter(my_id)` and set `*showing_ptr = -2` so
 *        later hooks in the chain do not misinterpret the pick as vanilla Everything.
 *      - Else if `*showing_ptr >= -1`, vanilla handled a click: call `set_active_filter(NULL)`.
 *   4. In before_filter, if `get_active_filter() != NULL` and `*showing_ptr` is `-1` or `-2`,
 *      temporarily set `*showing_ptr = 14` (skipping vanilla categories).
 *   5. In scroll_end, restore `14`/`-2` back to `-1` and render the mod's sections iff
 *      `is_filter_active(my_id)` is non-zero OR (`get_active_filter() == NULL && *showing_ptr == -1`).
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DT_CONTROLS_UI_SERVICE_NAME "dt.controls_ui"
#define DT_CONTROLS_UI_API_VERSION 1u

#define DT_CONTROLS_UI_SHOWING_EVERYTHING  (-1)
#define DT_CONTROLS_UI_SHOWING_COMBO_GUARD (-2)
#define DT_CONTROLS_UI_SHOWING_MOD_MASK    14

typedef struct DtControlsUiApi {
    uint32_t api_version;
    uint32_t struct_size;

    /* Select a mod filter category in Settings -> Controls -> EDIT (e.g. "vehicle_framework",
     * "qh400_helicopter", "ridge10_glider"). Pass NULL or "" for vanilla / Everything. */
    void (*set_active_filter)(const char* filter_id);

    /* Return the currently selected mod filter ID, or NULL when vanilla / Everything is active. */
    const char* (*get_active_filter)(void);

    /* Return 1 iff the currently active mod filter matches `filter_id`, 0 otherwise. */
    uint8_t (*is_filter_active)(const char* filter_id);

    /* Clear the active mod filter whenever Dirt Town's native showing_ptr changes to a
     * vanilla category (`showing_val >= 0 && showing_val != 14`). */
    void (*clear_if_vanilla_changed)(int32_t showing_val);
} DtControlsUiApi;

#define DT_CONTROLS_UI_HAS_FIELD(api, field) \
    ((api) != NULL && (api)->struct_size >= (offsetof(DtControlsUiApi, field) + sizeof((api)->field)))

#ifdef __cplusplus
}
#endif

#endif /* DT_CONTROLS_UI_API_H */
