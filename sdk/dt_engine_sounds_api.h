#pragma once
/* Dirt Town Engine Sounds Mod — Public Inter-Mod Service ABI v1 ("dt.engine_sounds")
 *
 * Published through DtHostApi::register_service("dt.engine_sounds", 1, &vtable).
 * Allows the Vehicle Framework and standalone vehicle mods (buggy, skidsteer, helicopter,
 * heavy trucks) to drive 48 kHz physical/harmonic engine voices without duplicating audio code.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#define DT_ENG_ENUM_U32 : uint32_t
#define DT_ENG_NULL_DEFAULT = nullptr
#else
#define DT_ENG_ENUM_U32
#define DT_ENG_NULL_DEFAULT
#endif

#define DT_ENGINE_SOUNDS_SERVICE_NAME "dt.engine_sounds"
#define DT_ENGINE_SOUNDS_API_VERSION 1u
#define DT_ENG_API_HAS_FIELD(api, field) \
    ((api) != 0 && (api)->struct_size >= (offsetof(DtEngineSoundsApi, field) + sizeof((api)->field)))

enum DtEngineStockMode DT_ENG_ENUM_U32 {
    DT_ENG_STOCK_CUSTOM_ONLY = 0u,   /* Only play voices acquired via service API; stock audio untouched */
    DT_ENG_STOCK_BLEND = 1u,         /* Layer our DSP engine synthesis over stock Dirt Town vehicles */
    DT_ENG_STOCK_REPLACE = 2u,       /* Attenuate stock engine voice gain and drive our 48 kHz DSP engine */
};

enum DtEngineOneShotKind DT_ENG_ENUM_U32 {
    DT_ENG_SHOT_START = 0u,
    DT_ENG_SHOT_STOP = 1u,
    DT_ENG_SHOT_BOV = 2u,
    DT_ENG_SHOT_LIMITER = 3u,
};

enum DtEngineDrivetrainKind DT_ENG_ENUM_U32 {
    DT_ENG_DT_CVT = 0u,
    DT_ENG_DT_POWERSHIFT = 1u,
    DT_ENG_DT_HYDROSTATIC = 2u,
};

enum DtEngineContactKind DT_ENG_ENUM_U32 {
    DT_ENG_CONTACT_AUTO = 0u,          /* Resolve from profile default */
    DT_ENG_CONTACT_MOTO_TIRES = 1u,    /* Narrow lightweight 2-wheel knobby dirt/gravel tires */
    DT_ENG_CONTACT_OFFROAD_TIRES = 2u, /* 4-wheel knobby UTV / Baja Buggy / 4x4 pickup tires */
    DT_ENG_CONTACT_HEAVY_TIRES = 3u,   /* Heavy pneumatic skidsteer / loader / hauler / tractor tires */
    DT_ENG_CONTACT_RUBBER_TRACKS = 4u, /* Articulated rubber belt tracks (Bandvagn, Snowmobile, rubber CTL) */
    DT_ENG_CONTACT_STEEL_TRACKS = 5u,  /* Heavy steel grouser crawler tracks (Dozer, Excavator, steel CTL) */
    DT_ENG_CONTACT_NONE = 6u,          /* No rolling ground contact (paved, airborne, rotorcraft) */
};

typedef struct DtEngineVoiceConfig {
    float idle_rpm;
    float mid_anchor_rpm;
    float high_anchor_rpm;
    float redline_rpm;
    float crank_rpm;
    float engage_rpm;       /* CVT engage, torque-converter stall, or governor work RPM */
    float shift_rpm;        /* CVT shift target or governor max RPM */
    float top_speed_mps;
    float max_boost_psi;
    float turbo_spool_rate;
    float spool_up_rate;
    float engine_brake_rate;
    uint32_t drivetrain_kind; /* DtEngineDrivetrainKind */
    uint32_t num_gears;       /* 1..6 */
    float gear_ratios[6];
    float shift_up_frac;
    float shift_cut_s;
    float load_rpm_surge;
    uint8_t has_cvt;
    uint8_t has_turbo;
    uint8_t contact_kind;     /* DtEngineContactKind (0 = auto) */
    uint8_t pad0;
} DtEngineVoiceConfig;

typedef struct DtEngineVoiceInput {
    float dt;               /* Frame delta seconds (clamped [1/240 .. 0.05]) */
    float throttle;         /* [0..1] */
    float brake;            /* [0..1] */
    float external_load;    /* [0..1] hill grade / mud / hydraulic bucket or blade resistance */
    float surface_gravel;   /* [0..1] loose surface scrub factor */
    float world_pos[3];     /* World XYZ for listener distance attenuation */
    float override_rpm;     /* If > 0, synchronizes mixer RPM directly to vehicle sim */
    float override_speed_mps; /* If >= 0, overrides simulated speed */
    uint32_t gear_mode;     /* 0=N, 1=L, 2=H, 3=R */
    uint8_t cab_camera;
    uint8_t running_hint;   /* 1=ensure running, 0=allow off/crank */
    uint8_t trig_ignition;
    uint8_t trig_bov;
    uint8_t auto_start_on_throttle;
    uint8_t active;         /* 0=pause voice contribution without releasing handle */
    uint8_t contact_kind;   /* DtEngineContactKind live override (0 = profile default) */
    uint8_t pad0;
} DtEngineVoiceInput;

typedef struct DtEngineVoiceTelemetry {
    float rpm;
    float speed_mps;
    float boost_psi;
    float engine_load;
    float cvt_ratio;
    int32_t current_gear;
    uint8_t running;
    uint8_t cranking;
    uint8_t shift_cutting;
    uint8_t active_in_mix;
} DtEngineVoiceTelemetry;

typedef struct DtEngineLayerMix {
    float combustion_gain; /* [0..2.0], default 1.0 */
    float overrun_gain;    /* [0..2.0], default 1.0 */
    float turbo_gain;      /* [0..2.0], default 1.0 */
    float cvt_gain;        /* [0..2.0], default 1.0 */
    float gravel_gain;     /* [0..2.0], default 1.0 */
    float shots_gain;      /* [0..2.0], default 1.0 */
} DtEngineLayerMix;

typedef struct DtEngineSoundsApi {
    uint32_t api_version;
    uint32_t struct_size;

    /* Acquire a polyphonic engine voice (1..40) bound to a built-in or registered profile ID.
     * Built-in profiles: utv_turbo_i3, utv_vtwin, hauler_diesel, dozer_diesel,
     * excavator_diesel, medium_loader, truck_v8, bandvagn_v6, dirtbike_2t, snowmobile_2t,
     * tractor_diesel, dirtbike_450_4t, dozer_liebherr_v8.
     * Returns handle > 0 on success, or 0 if pool exhausted / unknown profile. */
    uint32_t (*acquire_voice)(const char* profile_id);
    void (*release_voice)(uint32_t handle);

    /* Switch profile on an active voice handle. Returns 1 on success. */
    uint8_t (*set_voice_profile)(uint32_t handle, const char* profile_id);

    /* Register an external custom WAV bank directory (17 standard 48 kHz mono PCM16 WAVs). */
    uint8_t (*register_custom_bank)(
        const char* profile_id,
        const char* bank_dir_utf8,
        const DtEngineVoiceConfig* cfg
    );

    /* Step and update a voice from vehicle simulation inputs. */
    void (*update_voice)(uint32_t handle, const DtEngineVoiceInput* input);

    /* Trigger an explicit one-shot sound on a voice handle. */
    void (*trigger_oneshot)(uint32_t handle, uint32_t shot_kind, float strength);

    /* Read live powertrain telemetry back from a voice handle. */
    uint8_t (*get_voice_telemetry)(uint32_t handle, DtEngineVoiceTelemetry* out_tel);

    /* Global mixer settings & queries. */
    uint32_t (*get_profile_count)(void);
    const char* (*get_profile_id)(uint32_t index);
    void (*set_master_gain)(float gain);
    float (*get_master_gain)(void);
    void (*set_stock_mode)(uint32_t mode);
    uint32_t (*get_stock_mode)(void);
    uint32_t (*get_active_voice_count)(void);

    /* Additive v1 tail: global per-layer mix trims (check DT_ENG_API_HAS_FIELD before calling). */
    void (*set_layer_mix)(const DtEngineLayerMix* mix) DT_ENG_NULL_DEFAULT;
    void (*get_layer_mix)(DtEngineLayerMix* out_mix) DT_ENG_NULL_DEFAULT;
    /* Additive v1 tail: independent tracked-undercarriage gain trim [0..2.0] (default 1.0). */
    void (*set_track_gain)(float gain) DT_ENG_NULL_DEFAULT;
    float (*get_track_gain)(void) DT_ENG_NULL_DEFAULT;
} DtEngineSoundsApi;

#undef DT_ENG_NULL_DEFAULT
#undef DT_ENG_ENUM_U32

#ifdef __cplusplus
}
#endif
