#pragma once
/* Dirt Town Vehicle Framework Mod — Public Inter-Mod Service ABI v1 ("dt.vehicle_framework")
 *
 * Published through DtHostApi::register_service("dt.vehicle_framework", 1, &vtable).
 * Provides unified registration and lifecycle management for custom & hybrid vehicles
 * (Quartz QH-400 Helicopter, Skidsteer Loader, Off-Road Sport Buggy, and third-party mods):
 *   - Hierarchical part arrangement (up to 64 parts) & procedural/keyframed animations
 *   - Compound multi-shape collisions (Box/Sphere/Capsule/Cylinder/Convex/Walkable/Trigger)
 *   - Chain/winch/tow/sling hooks (namespaced obj_idx, dynamic moving-part anchors)
 *   - Reusing Dirt Town stock tracks/wheels OR mounting custom tracks/wheels
 *   - Engine Sounds Mod hookup ("dt.engine_sounds") with clean fallback
 *   - Forward Station / Buy Menu catalog & safe terrain-validated spawning
 *   - Multi-zone vehicle coloring / painting
 *   - 16-player co-op ownership, quotas, and wire sync (opcodes 0xF3..0xF6)
 *   - Vanilla-safe sidecar persistence (never mutates DIGSAVEG / owned.toml / paint.toml)
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#define DT_VF_ENUM_U32 : uint32_t
#define DT_VF_DEFAULT_NULL = nullptr
#else
#define DT_VF_ENUM_U32
#define DT_VF_DEFAULT_NULL
#endif

#define DT_VEHICLE_FRAMEWORK_SERVICE_NAME "dt.vehicle_framework"
#define DT_VEHICLE_FRAMEWORK_API_VERSION 1u

enum DtVfCategory DT_VF_ENUM_U32 {
    DT_VF_CAT_UTILITY = 0u,
    DT_VF_CAT_EARTHMOVING = 1u,
    DT_VF_CAT_OFFROAD = 2u,
    DT_VF_CAT_AVIATION = 3u,
    DT_VF_CAT_TRANSPORT = 4u,
};

enum DtVfLocomotionKind DT_VF_ENUM_U32 {
    DT_VF_LOCO_WHEELED = 0u,         /* Ackermann or 4WD/AWD wheeled suspension */
    DT_VF_LOCO_SKIDSTEER_WHEEL = 1u, /* 4-wheel differential skid-steer */
    DT_VF_LOCO_TRACKED = 2u,         /* Differential dual tracks (hydrostatic) */
    DT_VF_LOCO_EXTERNAL = 3u,        /* External physics plugin (e.g. QH-400 Helicopter) */
};

enum DtVfUndercarriageSource DT_VF_ENUM_U32 {
    DT_VF_UNDER_STOCK_REUSE = 0u,    /* Reuse Dirt Town stock wheel/track rigs & physics profiles */
    DT_VF_UNDER_CUSTOM_MESH = 1u,    /* Use custom mod wheel/track meshes & geometry */
};

enum DtVfColliderKind DT_VF_ENUM_U32 {
    DT_VF_COL_BOX = 0u,
    DT_VF_COL_SPHERE = 1u,
    DT_VF_COL_CAPSULE = 2u,
    DT_VF_COL_CYLINDER = 3u,
    DT_VF_COL_CONVEX_HULL = 4u,
    DT_VF_COL_WALKABLE_DECK = 5u,    /* ObjectLayer 8: avatar can walk/climb on vehicle */
    DT_VF_COL_TRIGGER_ZONE = 6u,     /* Non-solid boarding/interaction volume */
};

enum DtVfHookKind DT_VF_ENUM_U32 {
    DT_VF_HOOK_RECOVERY_EYE = 0u,
    DT_VF_HOOK_BELLY_SLING = 1u,
    DT_VF_HOOK_TOW_HITCH = 2u,
    DT_VF_HOOK_WINCH_FAIRLEAD = 3u,
    DT_VF_HOOK_LASHING_TIEDOWN = 4u,
};

enum DtVfAttachmentKind DT_VF_ENUM_U32 {
    DT_VF_ATT_BUCKET = 0u,
    DT_VF_ATT_FORKS = 1u,
    DT_VF_ATT_BLADE = 2u,
    DT_VF_ATT_GRAPPLE = 3u,
    DT_VF_ATT_HAMMER = 4u,
    DT_VF_ATT_UTILITY = 5u,
};

typedef struct DtVfColorRgb {
    float r;
    float g;
    float b;
} DtVfColorRgb;

/* Optional flags for DtVfDynamicLight::flags. */
#define DT_VF_DYN_LIGHT_OMNI 0x01u /* Omnidirectional point light (cos_outer <= -0.99f) */
#define DT_VF_DYN_LIGHT_HERO 0x02u /* High-priority occupied/hero emitter under 128-lamp cap */

/* Dynamic world light submitted into Dirt Town's clustered Forward+ lighting pipeline (Lights_0). */
typedef struct DtVfDynamicLight {
    double world_pos[3]; /* World-space position in meters */
    float world_dir[3];  /* Unit world aim direction (light-to-target) */
    float color_rgb[3];  /* Linear HDR RGB color already scaled by intensity */
    float range_m;       /* Attenuation radius in meters */
    float cos_inner;     /* cos(inner_half_angle_rad); -1.0f for omnidirectional */
    float cos_outer;     /* cos(outer_half_angle_rad); <= -0.99f (e.g. -1.1f) for omnidirectional */
    uint8_t priority;    /* Culling priority (higher kept first under 128-lamp cap) */
    uint8_t flags;       /* Optional DT_VF_DYN_LIGHT_* bitmask */
    uint8_t pad[2];
} DtVfDynamicLight;

/* External vehicle plugin bridge callbacks (used by QH-400 Helicopter and future custom sim mods). */
typedef struct DtVfExternalSimState {
    double pos[3];
    float basis[9];          /* Row-major 3x3 orientation matrix */
    float vel[3];
    float ang_vel[3];
    float rpm;
    float throttle;
    float external_load;
    float ext_force_in[3];   /* Chain/tow pull force computed by framework */
    float ext_torque_in[3];  /* Chain/tow pull torque computed by framework */
    uint8_t occupied;
    uint8_t spawned;
    uint8_t cab_camera;
    uint8_t is_remote_proxy; /* 0 = local authoritative (write pose out), 1 = remote MP proxy (read pose from io_state) */
} DtVfExternalSimState;

typedef void (*DtVfExternalSyncFn)(uint32_t instance_id, DtVfExternalSimState* io_state, void* user_data);
typedef void (*DtVfExternalPaintFn)(uint32_t instance_id, uint32_t area_index, DtVfColorRgb color, void* user_data);
typedef uint8_t (*DtVfExternalSpawnFn)(uint32_t instance_id, const double pos[3], float yaw, void* user_data);
typedef void (*DtVfExternalDespawnFn)(uint32_t instance_id, void* user_data);
typedef void (*DtVfExternalSeatFn)(uint32_t instance_id, uint32_t seat_index, int32_t player_slot, void* user_data);
typedef uint8_t (*DtVfExternalEquipFn)(uint32_t instance_id, const char* attachment_id, uint8_t modular_group, void* user_data);

typedef struct DtVfAttachmentRegistration {
    uint32_t struct_size;            /* Set to sizeof(DtVfAttachmentRegistration) */
    uint32_t reserved0;
    const char* attachment_id;       /* Stable unique ID, e.g. "s70_pallet_forks" */
    const char* display_name;        /* Trailer UI display name, e.g. "S70 Heavy-Duty Pallet Forks" */
    const char* carrier_blueprint_id;/* Owning vehicle blueprint ID, e.g. "dt_skidsteer_compact" */
    const char* tagline;             /* Optional short Shop description (may be NULL) */
    uint32_t kind;                   /* DtVfAttachmentKind */
    uint32_t price_credits;          /* 0 = standard included, >0 = purchasable in Shop -> Attachments */
    uint8_t modular_group;           /* Quick-Attach modular group 1..7 on carrier, or 0 for callback-only */
    uint8_t starts_unlocked;         /* 1 = included with carrier on Dispatch -> Attachments, 0 = buy in Shop */
    uint8_t pad[2];
    DtVfExternalEquipFn on_equip;    /* Optional callback for external plugin vehicles (NULL for built-in) */
    void* user_data;
} DtVfAttachmentRegistration;

typedef struct DtVfAttachmentSummary {
    char attachment_id[48];
    char display_name[64];
    char carrier_blueprint_id[48];
    uint32_t kind;
    uint32_t price_credits;
    uint8_t modular_group;
    uint8_t starts_unlocked;
    uint8_t owned_by_player;
    uint8_t carrier_spawnable;
} DtVfAttachmentSummary;

typedef struct DtVfExternalRegistration {
    uint32_t struct_size;            /* Set to sizeof(DtVfExternalRegistration) */
    uint32_t reserved0;
    const char* blueprint_id;
    const char* display_name;
    const char* engine_profile_id;   /* Optional: empty string if plugin owns its own audio */
    uint32_t category;               /* DtVfCategory */
    uint32_t price_credits;
    uint8_t starts_unlocked;
    uint8_t seat_count;
    uint8_t paint_area_count;
    uint8_t hook_count;
    DtVfExternalSyncFn on_sync;
    DtVfExternalPaintFn on_paint;
    void* user_data;
    /* Optional v1.1 lifecycle callbacks (may be NULL; guarded via DT_VF_REG_HAS_FIELD). */
    DtVfExternalSpawnFn on_spawn;
    DtVfExternalDespawnFn on_despawn;
    DtVfExternalSeatFn on_seat_change;
} DtVfExternalRegistration;

typedef struct DtVfVehicleSummary {
    uint32_t instance_id;
    char blueprint_id[48];
    int32_t owner_slot;              /* 0..15 */
    int32_t driver_slot;             /* -1 if unoccupied, else 0..15 */
    double pos[3];
    float yaw;
    float rpm;
    float speed_mps;
    uint8_t active;
    uint8_t uses_stock_undercarriage;
    uint8_t pad[2];
} DtVfVehicleSummary;

typedef struct DtVehicleFrameworkApi {
    uint32_t api_version;
    uint32_t struct_size;

    /* Register an external vehicle plugin (e.g., QH-400 Helicopter, future Skidsteer/Buggy DLL).
     * Returns 1 on success, 0 on duplicate/invalid/limit. */
    uint8_t (*register_external_vehicle)(const DtVfExternalRegistration* reg);

    /* Query registered blueprints & active vehicle instances. */
    uint32_t (*get_blueprint_count)(void);
    const char* (*get_blueprint_id)(uint32_t index);
    uint32_t (*get_active_vehicle_count)(void);
    uint8_t (*get_vehicle_summary)(uint32_t index, DtVfVehicleSummary* out_summary);

    /* Buy, spawn, despawn, and repaint vehicles cleanly for player slot 0..15. */
    uint8_t (*buy_vehicle)(int32_t player_slot, const char* blueprint_id, double* io_credits);
    uint32_t (*spawn_vehicle)(int32_t owner_slot, const char* blueprint_id, const double pos[3], float yaw);
    uint8_t (*despawn_vehicle)(uint32_t instance_id, int32_t requester_slot);
    uint8_t (*set_vehicle_paint)(uint32_t instance_id, uint32_t area_idx, DtVfColorRgb rgb, int32_t requester_slot);

    /* Persist or reload sidecar world state cleanly (vanilla-isolated). */
    uint8_t (*save_sidecar_state)(const char* site_key);
    uint8_t (*load_sidecar_state)(const char* site_key);

    /* Optional v1.1 extensions (check struct_size before calling):
     * Quick-attach swap, paid repainting, multi-seat boarding, and late-joiner MP sync. */
    uint8_t (*swap_attachment)(uint32_t instance_id, uint8_t group_id, int32_t requester_slot);
    uint8_t (*purchase_vehicle_paint)(
        uint32_t instance_id,
        uint32_t area_idx,
        DtVfColorRgb rgb,
        uint8_t is_custom_color,
        int32_t requester_slot,
        double* io_credits
    );
    int32_t (*enter_seat)(uint32_t instance_id, int32_t player_slot, int32_t preferred_seat);
    uint8_t (*exit_seat)(uint32_t instance_id, int32_t player_slot);
    void (*request_mp_sync)(void);

    /* Optional v1.2 extension: register a standalone vehicle pack mod directory (e.g., s70-skidsteer,
     * baja-buggy) so Vehicle Framework resolves that blueprint's QH4M mesh, SFX WAVs, and custom
     * engine bank from the vehicle mod's own mod_dir. Returns 1 on success. */
    uint8_t (*register_vehicle_pack)(const char* blueprint_id, const char* pack_mod_dir_utf8);

    /* Optional v1.3 extensions (check DT_VF_HAS_FIELD before calling):
     * Data-driven custom attachment catalog (buckets, forks, blades, etc.) cleanly separated into
     * Forward Station Shop -> Attachments (buy) and Dispatch -> Attachments (equip), distinct from
     * normal Spawn Vehicle in Dispatch -> Vehicles. */
    uint8_t (*register_attachment)(const DtVfAttachmentRegistration* reg);
    uint32_t (*get_attachment_count)(void);
    uint8_t (*get_attachment_summary)(uint32_t index, int32_t player_slot, DtVfAttachmentSummary* out_summary);
    uint8_t (*buy_attachment)(int32_t player_slot, const char* attachment_id, double* io_credits);
    uint8_t (*equip_attachment)(int32_t player_slot, uint32_t vehicle_instance_id, const char* attachment_id);

    /* Optional v1.4 extension (check DT_VF_HAS_FIELD before calling):
     * Submit per-frame external dynamic world lights (e.g., QH-400 searchlights, beacons, strobes)
     * into the unified Dirt Town clustered Forward+ light collector. Replaces the previous batch
     * for `source_id`; pass lights == NULL or count == 0 to clear `source_id`. Returns accepted count. */
    uint32_t (*submit_external_dynamic_lights)(
        const char* source_id,
        const DtVfDynamicLight* lights,
        uint32_t count
    ) DT_VF_DEFAULT_NULL;
} DtVehicleFrameworkApi;

#define DT_VF_HAS_FIELD(api, field) \
    ((api) && (api)->struct_size >= (offsetof(DtVehicleFrameworkApi, field) + sizeof((api)->field)))

#define DT_VF_REG_HAS_FIELD(reg, field) \
    ((reg) && (reg)->struct_size >= (offsetof(DtVfExternalRegistration, field) + sizeof((reg)->field)))

#define DT_VF_ATT_HAS_FIELD(reg, field) \
    ((reg) && (reg)->struct_size >= (offsetof(DtVfAttachmentRegistration, field) + sizeof((reg)->field)))

#undef DT_VF_DEFAULT_NULL
#undef DT_VF_ENUM_U32

#ifdef __cplusplus
}
#endif
