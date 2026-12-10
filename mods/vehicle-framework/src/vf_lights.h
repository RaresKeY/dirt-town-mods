#pragma once
/* Dirt Town Vehicle Framework — Declarative Lighting & Clustered Forward+ Collector (vf_lights.h)
 *
 * Pure freestanding C++20 (zero Win32 / CRT / STL dependencies; safe under -ffreestanding
 * -fno-exceptions -fno-rtti -Wframe-larger-than=3584). Shared 1:1 between vehicle_framework.dll
 * and host-side ASan+UBSan tests.
 *
 * Provides:
 *   - Declarative per-blueprint emitter bank (`VehicleLightBankDef`, up to 16 emitters/vehicle)
 *   - Circuit & waveform evaluation (`evaluate_light_emitter`) supporting worklights, headlights,
 *     high-beam lightbars, taillights, brake/reverse lamps, QH-400 cubic beacon envelopes,
 *     aviation double-flash strobes, directional beacon eye-flash, rotating sweep beams & cab dome
 *   - Binary-exact Dirt Town clustered Forward+ structs (`DtLights0Cbuf` 0x5C10 B, `DtClusterLamp` 0x30 B)
 *   - External mod light intake (`ExternalLightBank`, frame-stamped TTL) & priority-ordered
 *     128-lamp budget collector (`DynamicLightCollector`)
 */

#include <stddef.h>
#include <stdint.h>

#if __has_include("dt_vehicle_framework_api.h")
#include "dt_vehicle_framework_api.h"
#else
#include "../../../sdk/dt_vehicle_framework_api.h"
#endif
#include "vf_arrangement.h"
#include "vf_math.h"

namespace dt_vf {

static constexpr uint32_t kMaxLightEmitters = 16u;

enum class VfLightCircuit : uint8_t {
    Headlight      = 0u,
    WorklightRear  = 1u,
    HighBeamBar    = 2u,
    Taillight      = 3u,
    BrakeLight     = 4u,
    ReverseLight   = 5u,
    RotatingBeacon = 6u,
    NavLight       = 7u,
    StrobeFlash    = 8u,
    CabDome        = 9u,
};

enum VfLightEmitterFlags : uint8_t {
    kLightEmitNone             = 0u,
    kLightEmitWorldLight       = 1u << 0, /* Submits a dynamic lamp into Dirt Town Lights_0 */
    kLightEmitBeamCone         = 1u << 1, /* Renders Fresnel-feathered volumetric light cone */
    kLightEmitLensGlow         = 1u << 2, /* Renders soft radial lens-glow billboard sprite */
    kLightEmitRotatingSweep    = 1u << 3, /* Sweeps aim around part +Y by beacon_phase_rad */
    kLightEmitDirectionalFlare = 1u << 4, /* Modulates glow by pow(max(0, dot(aim, to_eye)), 6) */
};

/* Declarative light emitter definition anchored to a part in ArrangementDef.
 * Coordinates and aim vectors are in the owning part's local space (+X left, +Y up, +Z forward).
 * `inner_deg` / `outer_deg` are spotlight cone half-angles in degrees; set `outer_deg >= 179.0f`
 * for an omnidirectional point light. */
struct VfLightEmitterDef {
    uint8_t part_idx;
    VfLightCircuit circuit;
    uint8_t flags;
    uint8_t module_group_gate; /* 0 = always active, 1..7 = require bit (1u << group) in module_mask */
    float local_pos[3];
    float local_aim[3];
    float color_rgb[3];        /* Linear RGB tint */
    float intensity_night;
    float intensity_day;
    float range_m;
    float inner_deg;
    float outer_deg;
    float glow_size_m;
    float beam_len_m;
    float beam_r0_m;
    float beam_r1_m;
    float sweep_tilt_deg;      /* Positive tilts rotating sweep downward toward -Y (ground splash) */
};

struct VehicleLightBankDef {
    uint32_t emitter_count = 0u;
    VfLightEmitterDef emitters[kMaxLightEmitters]{};

    void clear() {
        emitter_count = 0u;
        __builtin_memset(emitters, 0, sizeof(emitters));
    }

    bool add_emitter(const VfLightEmitterDef& def) {
        if (emitter_count >= kMaxLightEmitters) return false;
        if (def.part_idx >= kMaxPartsPerVehicle) return false;
        if (def.module_group_gate > 7u) return false;

        VfLightEmitterDef clean = def;
        const Vec3 aim = normalize_or({def.local_aim[0], def.local_aim[1], def.local_aim[2]}, {0.0f, 0.0f, 1.0f});
        clean.local_aim[0] = aim.x;
        clean.local_aim[1] = aim.y;
        clean.local_aim[2] = aim.z;
        clean.color_rgb[0] = maxf(0.0f, isfinite_f(def.color_rgb[0]) ? def.color_rgb[0] : 0.0f);
        clean.color_rgb[1] = maxf(0.0f, isfinite_f(def.color_rgb[1]) ? def.color_rgb[1] : 0.0f);
        clean.color_rgb[2] = maxf(0.0f, isfinite_f(def.color_rgb[2]) ? def.color_rgb[2] : 0.0f);
        clean.intensity_night = maxf(0.0f, isfinite_f(def.intensity_night) ? def.intensity_night : 0.0f);
        clean.intensity_day   = maxf(0.0f, isfinite_f(def.intensity_day)   ? def.intensity_day   : 0.0f);
        clean.range_m         = clampf(def.range_m, 0.0f, 250.0f);
        clean.outer_deg       = clampf(def.outer_deg, 1.0f, 180.0f);
        clean.inner_deg       = clampf(def.inner_deg, 0.0f, clean.outer_deg);
        clean.glow_size_m     = maxf(0.0f, isfinite_f(def.glow_size_m) ? def.glow_size_m : 0.0f);
        clean.beam_len_m      = maxf(0.0f, isfinite_f(def.beam_len_m)  ? def.beam_len_m  : 0.0f);
        clean.beam_r0_m       = maxf(0.0f, isfinite_f(def.beam_r0_m)   ? def.beam_r0_m   : 0.0f);
        clean.beam_r1_m       = maxf(0.0f, isfinite_f(def.beam_r1_m)   ? def.beam_r1_m   : 0.0f);
        clean.sweep_tilt_deg  = clampf(def.sweep_tilt_deg, -85.0f, 85.0f);

        emitters[emitter_count++] = clean;
        return true;
    }

    bool add_emitter(
        uint8_t part_idx,
        VfLightCircuit circuit,
        uint8_t flags,
        const Vec3& local_pos,
        const Vec3& local_aim,
        const Vec3& color_rgb,
        float intensity_night,
        float intensity_day,
        float range_m,
        float inner_deg,
        float outer_deg,
        float glow_size_m = 0.0f,
        float beam_len_m = 0.0f,
        float beam_r0_m = 0.0f,
        float beam_r1_m = 0.0f,
        float sweep_tilt_deg = 0.0f,
        uint8_t module_group_gate = 0u
    ) {
        VfLightEmitterDef def{};
        def.part_idx = part_idx;
        def.circuit = circuit;
        def.flags = flags;
        def.module_group_gate = module_group_gate;
        def.local_pos[0] = local_pos.x;
        def.local_pos[1] = local_pos.y;
        def.local_pos[2] = local_pos.z;
        def.local_aim[0] = local_aim.x;
        def.local_aim[1] = local_aim.y;
        def.local_aim[2] = local_aim.z;
        def.color_rgb[0] = color_rgb.x;
        def.color_rgb[1] = color_rgb.y;
        def.color_rgb[2] = color_rgb.z;
        def.intensity_night = intensity_night;
        def.intensity_day = intensity_day;
        def.range_m = range_m;
        def.inner_deg = inner_deg;
        def.outer_deg = outer_deg;
        def.glow_size_m = glow_size_m;
        def.beam_len_m = beam_len_m;
        def.beam_r0_m = beam_r0_m;
        def.beam_r1_m = beam_r1_m;
        def.sweep_tilt_deg = sweep_tilt_deg;
        return add_emitter(def);
    }

    bool has_world_lights() const {
        for (uint32_t i = 0u; i < emitter_count && i < kMaxLightEmitters; ++i) {
            if ((emitters[i].flags & kLightEmitWorldLight) != 0u) return true;
        }
        return false;
    }

    bool has_fx_emitters() const {
        for (uint32_t i = 0u; i < emitter_count && i < kMaxLightEmitters; ++i) {
            if ((emitters[i].flags & (kLightEmitBeamCone | kLightEmitLensGlow)) != 0u) return true;
        }
        return false;
    }
};

// ============================================================================
// Lighting Waveforms & Circuit Evaluator
// ============================================================================

/* QH-400 realistic cubic rotating-beacon intensity envelope in [0.18 .. 1.00]. */
inline float beacon_cubic_envelope(float clock_s) {
    if (!isfinite_f(clock_s)) return 0.18f;
    const float s = 0.5f + 0.5f * sinf_fast(clock_s * 5.4f);
    return 0.18f + 0.82f * (s * s * s);
}

/* QH-400 crisp double-flash aviation strobe: pulses in [0..0.065) and [0.155..0.220) mod 1.35 s. */
inline float strobe_double_flash(float clock_s) {
    if (!isfinite_f(clock_s)) return 0.0f;
    const float t = wrap_mod(clock_s, 1.35f);
    return ((t >= 0.00f && t < 0.065f) || (t >= 0.155f && t < 0.220f)) ? 1.0f : 0.0f;
}

/* Stock-style directional beacon eye-flash: pow(max(0, dot(rot_dir, to_eye)), 6.0f). */
inline float directional_beacon_flash(const Vec3& rot_dir, const Vec3& to_eye) {
    const Vec3 a = normalize_or(rot_dir, {0.0f, 0.0f, 1.0f});
    const Vec3 b = normalize_or(to_eye, {0.0f, 0.0f, 1.0f});
    const float d = clampf(dot(a, b), 0.0f, 1.0f);
    const float d2 = d * d;
    return d2 * d2 * d2;
}

/* Rotating downward-tilted sweep direction around local +Y for `kLightEmitRotatingSweep`.
 * Note: For 1x synchronized rotation, attach the sweep emitter to a stationary parent part
 * (e.g., `rops_cab` or `chassis`) or pass `beacon_phase_rad = 0` if the owning part already
 * rotates by `beacon_phase_rad`. */
inline Vec3 rotating_sweep_local_dir(float phase_rad, float sweep_tilt_deg) {
    const float phase = isfinite_f(phase_rad) ? phase_rad : 0.0f;
    const float tilt_rad = clampf(sweep_tilt_deg, -85.0f, 85.0f) * kDegToRad;
    const float ct = cosf_fast(tilt_rad);
    const float st = sinf_fast(tilt_rad);
    return normalize_or({
        sinf_fast(phase) * ct,
        -st,
        cosf_fast(phase) * ct
    }, {0.0f, 0.0f, 1.0f});
}

struct VfLightEvalInput {
    uint8_t light_mode = 0u;       /* 0 = Off, 1 = Worklights/Headlights, 2 = Worklights + Beacon */
    uint8_t high_beam_on = 0u;     /* High-beam / roof LED lightbar switch */
    uint8_t engine_running = 0u;   /* 1 when engine running (0 when flooded/off) */
    uint8_t braking = 0u;          /* 1 when service brake active */
    uint8_t reversing = 0u;        /* 1 when reverse gear engaged */
    uint8_t door_open = 0u;        /* 1 when cab door open (courtesy dome) */
    uint8_t cab_camera = 0u;       /* 1 when local 1st-person cab camera active */
    uint8_t module_mask = 0u;      /* ArrangementPose::module_mask (groups 1..7) */
    float night_factor = 0.0f;     /* [0..1] Dirt Town View_0 night factor */
    float beacon_clock_s = 0.0f;   /* Continuous time clock (seconds) */
    float beacon_phase_rad = 0.0f; /* Rotating reflector azimuth (radians) */
    Vec3 to_eye_local{0.0f, 0.0f, 1.0f}; /* Optional unit vector toward camera in emitter part space */
    uint8_t has_to_eye = 0u;       /* 1 if to_eye_local is populated */
    uint8_t pad[3]{};
};

struct VfLightEvalOut {
    bool active = false;
    float circuit_gain = 0.0f;      /* Waveform / switch envelope [0..1] */
    float intensity = 0.0f;         /* Final scalar intensity = lerp(day, night, night_factor) * circuit_gain */
    float directional_flash = 0.0f; /* Exact pow(max(0, dot(aim, to_eye)), 6.0f) when has_to_eye != 0 */
    float flare_gain = 0.0f;        /* Ready-to-render lens glow / directional flash sprite gain */
    Vec3 world_color{};             /* Linear HDR color = color_rgb * intensity */
    Vec3 local_aim{0.0f, 0.0f, 1.0f};
};

/* Evaluates a declarative emitter's circuit truth table, waveforms, sweep aim, and color:
 *   - Headlight / WorklightRear / Taillight: on when light_mode >= 1
 *   - HighBeamBar: on when light_mode >= 1 && high_beam_on != 0
 *   - BrakeLight: on when braking != 0
 *   - ReverseLight: on when reversing != 0 && engine_running != 0
 *   - RotatingBeacon: cubic pulse envelope when light_mode >= 2
 *   - NavLight: on when engine_running != 0 || light_mode >= 1
 *   - StrobeFlash: double-flash strobe when light_mode >= 2
 *   - CabDome: full on door_open; day/night legibility on cab_camera; subtle night glow when running + lights on */
inline VfLightEvalOut evaluate_light_emitter(const VfLightEmitterDef& def, const VfLightEvalInput& in) {
    VfLightEvalOut out{};

    Vec3 aim = normalize_or({def.local_aim[0], def.local_aim[1], def.local_aim[2]}, {0.0f, 0.0f, 1.0f});
    if ((def.flags & kLightEmitRotatingSweep) != 0u) {
        aim = rotating_sweep_local_dir(in.beacon_phase_rad, def.sweep_tilt_deg);
    }
    out.local_aim = aim;

    if (def.module_group_gate >= 1u && def.module_group_gate <= 7u) {
        const uint8_t bit = static_cast<uint8_t>(1u << def.module_group_gate);
        if ((in.module_mask & bit) == 0u) return out;
    }

    const float night = clampf(in.night_factor, 0.0f, 1.0f);
    float gain = 0.0f;
    switch (def.circuit) {
    case VfLightCircuit::Headlight:
    case VfLightCircuit::WorklightRear:
    case VfLightCircuit::Taillight:
        gain = (in.light_mode >= 1u) ? 1.0f : 0.0f;
        break;
    case VfLightCircuit::HighBeamBar:
        gain = (in.light_mode >= 1u && in.high_beam_on != 0u) ? 1.0f : 0.0f;
        break;
    case VfLightCircuit::BrakeLight:
        gain = (in.braking != 0u) ? 1.0f : 0.0f;
        break;
    case VfLightCircuit::ReverseLight:
        gain = (in.reversing != 0u && in.engine_running != 0u) ? 1.0f : 0.0f;
        break;
    case VfLightCircuit::RotatingBeacon:
        gain = (in.light_mode >= 2u) ? beacon_cubic_envelope(in.beacon_clock_s) : 0.0f;
        break;
    case VfLightCircuit::NavLight:
        gain = (in.engine_running != 0u || in.light_mode >= 1u) ? 1.0f : 0.0f;
        break;
    case VfLightCircuit::StrobeFlash:
        gain = (in.light_mode >= 2u) ? strobe_double_flash(in.beacon_clock_s) : 0.0f;
        break;
    case VfLightCircuit::CabDome:
        if (in.door_open != 0u) {
            gain = 1.0f;
        } else if (in.cab_camera != 0u) {
            gain = lerpf(0.55f, 1.0f, night);
        } else if (in.engine_running != 0u && in.light_mode >= 1u) {
            gain = 0.35f * night;
        }
        break;
    default:
        gain = 0.0f;
        break;
    }

    if (gain <= 1e-4f) return out;

    const float base_int = maxf(0.0f, lerpf(def.intensity_day, def.intensity_night, night));
    const float final_int = base_int * gain;
    if (final_int <= 1e-4f) return out;

    out.active = true;
    out.circuit_gain = gain;
    out.intensity = final_int;
    out.world_color = {
        maxf(0.0f, def.color_rgb[0]) * final_int,
        maxf(0.0f, def.color_rgb[1]) * final_int,
        maxf(0.0f, def.color_rgb[2]) * final_int,
    };

    if ((def.flags & kLightEmitDirectionalFlare) != 0u && in.has_to_eye != 0u) {
        out.directional_flash = directional_beacon_flash(aim, in.to_eye_local);
        out.flare_gain = final_int * (0.15f + 0.85f * out.directional_flash);
    } else {
        out.directional_flash = 1.0f;
        out.flare_gain = final_int;
    }
    return out;
}

/* Transform an evaluated emitter's position & aim vector into world space via ArrangementPose. */
inline void compute_emitter_world_pose(
    const VfLightEmitterDef& def,
    const VfLightEvalOut& ev,
    const ArrangementPose& pose,
    const Vec3d& veh_world_pos,
    const Mat3& veh_world_basis,
    Vec3d& out_world_pos,
    Vec3& out_world_aim
) {
    const Vec3 pos_veh = pose.point_in_vehicle_space(
        def.part_idx, {def.local_pos[0], def.local_pos[1], def.local_pos[2]});
    const Vec3 aim_veh = pose.dir_in_vehicle_space(def.part_idx, ev.local_aim);
    out_world_pos = veh_world_pos + veh_world_basis.mul(pos_veh);
    out_world_aim = normalize_or(veh_world_basis.mul(aim_veh), {0.0f, 0.0f, 1.0f});
}

/* Convenience world-space directional beacon flash: pow(max(0, dot(world_aim, to_eye)), 6.0f). */
inline float evaluate_emitter_world_directional_flash(
    const Vec3& world_aim,
    const Vec3d& emitter_world_pos,
    const Vec3d& cam_world_pos
) {
    const Vec3 to_eye = cam_world_pos - emitter_world_pos;
    return directional_beacon_flash(world_aim, to_eye);
}

// ============================================================================
// Stock Dirt Town Clustered Forward+ ABI (`Lights_0` & `ClusterLamp`)
// ============================================================================

static constexpr uint32_t kDtMaxClusterLamps  = 128u;
static constexpr uint32_t kDtClusterGridX     = 16u;
static constexpr uint32_t kDtClusterGridY     = 9u;
static constexpr uint32_t kDtClusterGridZ     = 16u;
static constexpr uint32_t kDtClusterCellCount = kDtClusterGridX * kDtClusterGridY * kDtClusterGridZ; // 2304u
static constexpr uint32_t kDtClusterIdxCap    = 8192u;
static constexpr float    kDtClusterZScale    = 2.805156f; // 16.0 / ln(300.0 / 1.0)
static constexpr float    kDtClusterNearZ     = 1.0f;
static constexpr float    kDtOmniCosOuter     = -1.1f;
static constexpr float    kDtOmniCosInner     = -1.0f;

/* Exact 0x5C10-byte Dirt Town Lights_0 pixel-shader cbuffer (register b1, space3). */
struct DtLights0Cbuf {
    float    lampN[4];                        /* +0x0000: .x=count (0..128), .y=0, .z=2.805156, .w=1.0 (nearZ) */
    float    lampPos[kDtMaxClusterLamps][4];  /* +0x0010: .xyz=cam-relative pos, .w=range_m */
    float    lampDir[kDtMaxClusterLamps][4];  /* +0x0810: .xyz=unit aim dir (light-to-target), .w=cos_outer */
    float    lampCol[kDtMaxClusterLamps][4];  /* +0x1010: .rgb=linear HDR color*intensity, .w=cos_inner */
    uint32_t lightCells[kDtClusterCellCount]; /* +0x1810: 16x9x16 packed (count_u8 << 16) | (offset_u16 & 0xFFFF) */
    uint8_t  lightIdx[kDtClusterIdxCap];      /* +0x3C10: packed uint8 lamp indices (0..127) */
};
static_assert(sizeof(DtLights0Cbuf) == 0x5C10u);
static_assert(offsetof(DtLights0Cbuf, lampN)      == 0x0000u);
static_assert(offsetof(DtLights0Cbuf, lampPos)    == 0x0010u);
static_assert(offsetof(DtLights0Cbuf, lampDir)    == 0x0810u);
static_assert(offsetof(DtLights0Cbuf, lampCol)    == 0x1010u);
static_assert(offsetof(DtLights0Cbuf, lightCells) == 0x1810u);
static_assert(offsetof(DtLights0Cbuf, lightIdx)   == 0x3C10u);

/* Exact 0x30-byte per-lamp descriptor consumed by Dirt Town's cluster builder. */
struct DtClusterLamp {
    float    rel_pos[4]; /* +0x00: camera-relative XYZ, .w = 0.0f */
    float    dir[4];     /* +0x10: unit aim XYZ, .w = 0.0f */
    float    range_m;    /* +0x20 */
    float    cos_outer;  /* +0x24 */
    uint32_t pad[2];     /* +0x28 */
};
static_assert(sizeof(DtClusterLamp) == 0x30u);
static_assert(offsetof(DtClusterLamp, rel_pos)   == 0x00u);
static_assert(offsetof(DtClusterLamp, dir)       == 0x10u);
static_assert(offsetof(DtClusterLamp, range_m)   == 0x20u);
static_assert(offsetof(DtClusterLamp, cos_outer) == 0x24u);

inline void init_empty_lights0_cbuf(DtLights0Cbuf& cbuf) {
    __builtin_memset(&cbuf, 0, sizeof(cbuf));
    cbuf.lampN[0] = 0.0f;
    cbuf.lampN[1] = 0.0f;
    cbuf.lampN[2] = kDtClusterZScale;
    cbuf.lampN[3] = kDtClusterNearZ;
}

// ============================================================================
// External Mod Light Intake & Priority-Ordered Dynamic Light Collector
// ============================================================================

static constexpr uint32_t kMaxExternalLightSources    = 8u;
static constexpr uint32_t kMaxLightsPerExternalSource = 16u;
static constexpr uint32_t kMaxLightCandidates         = kDtMaxClusterLamps;

struct ExternalLightSourceSlot {
    char source_id[32];
    uint32_t source_hash;
    uint32_t last_frame_stamp;
    uint32_t light_count;
    uint8_t active;
    uint8_t pad[3];
    DtVfDynamicLight lights[kMaxLightsPerExternalSource];
};

/* Holds per-source external mod dynamic lights (e.g. QH-400 searchlights, beacons, strobes).
 * Keep in persistent .bss storage (never allocate on Win64 freestanding stack). */
struct ExternalLightBank {
    ExternalLightSourceSlot slots[kMaxExternalLightSources]{};

    void clear() {
        __builtin_memset(slots, 0, sizeof(slots));
    }

    void clear_source(const char* source_id) {
        if (!source_id || !source_id[0]) return;
        const uint32_t h = fnv1a_str(source_id);
        for (uint32_t i = 0u; i < kMaxExternalLightSources; ++i) {
            if (slots[i].active && slots[i].source_hash == h && cstr_eq(slots[i].source_id, source_id)) {
                slots[i].active = 0u;
                slots[i].light_count = 0u;
                return;
            }
        }
    }

    void expire_stale(uint32_t current_frame_stamp, uint32_t max_age_frames = 2u) {
        for (uint32_t i = 0u; i < kMaxExternalLightSources; ++i) {
            if (!slots[i].active) continue;
            const uint32_t age = current_frame_stamp - slots[i].last_frame_stamp;
            if (age > max_age_frames) {
                slots[i].active = 0u;
                slots[i].light_count = 0u;
            }
        }
    }

    uint32_t submit(const char* source_id, const DtVfDynamicLight* lights, uint32_t count,
                    uint32_t frame_stamp = 0u) {
        if (!source_id || !source_id[0]) return 0u;
        const uint32_t h = fnv1a_str(source_id);

        int32_t match_idx = -1;
        int32_t free_idx = -1;
        for (uint32_t i = 0u; i < kMaxExternalLightSources; ++i) {
            if (slots[i].active && slots[i].source_hash == h && cstr_eq(slots[i].source_id, source_id)) {
                match_idx = static_cast<int32_t>(i);
                break;
            }
            if (!slots[i].active && free_idx < 0) {
                free_idx = static_cast<int32_t>(i);
            }
        }

        if (!lights || count == 0u) {
            if (match_idx >= 0) {
                slots[match_idx].active = 0u;
                slots[match_idx].light_count = 0u;
            }
            return 0u;
        }

        const int32_t target_idx = (match_idx >= 0) ? match_idx : free_idx;
        if (target_idx < 0) return 0u;

        auto& slot = slots[target_idx];
        cstr_copy(slot.source_id, sizeof(slot.source_id), source_id);
        slot.source_hash = h;
        slot.last_frame_stamp = frame_stamp;
        slot.light_count = 0u;
        slot.active = 1u;

        const uint32_t limit = (count < kMaxLightsPerExternalSource) ? count : kMaxLightsPerExternalSource;
        for (uint32_t i = 0u; i < limit; ++i) {
            const auto& in = lights[i];
            if (!isfinite_d(in.world_pos[0]) || !isfinite_d(in.world_pos[1]) || !isfinite_d(in.world_pos[2])) continue;
            if (!isfinite_f(in.range_m) || in.range_m <= 0.05f) continue;
            if (!isfinite_f(in.color_rgb[0]) || !isfinite_f(in.color_rgb[1]) || !isfinite_f(in.color_rgb[2])) continue;

            const float cr = maxf(0.0f, in.color_rgb[0]);
            const float cg = maxf(0.0f, in.color_rgb[1]);
            const float cb = maxf(0.0f, in.color_rgb[2]);
            if (cr + cg + cb <= 1e-4f) continue;

            DtVfDynamicLight clean{};
            clean.world_pos[0] = in.world_pos[0];
            clean.world_pos[1] = in.world_pos[1];
            clean.world_pos[2] = in.world_pos[2];
            clean.color_rgb[0] = cr;
            clean.color_rgb[1] = cg;
            clean.color_rgb[2] = cb;
            clean.range_m = clampf(in.range_m, 0.1f, 250.0f);
            clean.priority = in.priority;
            clean.flags = in.flags;

            const bool is_omni = ((in.flags & DT_VF_DYN_LIGHT_OMNI) != 0u)
                || !isfinite_f(in.cos_outer)
                || (in.cos_outer <= -0.99f);
            if (is_omni) {
                clean.world_dir[0] = 0.0f;
                clean.world_dir[1] = -1.0f;
                clean.world_dir[2] = 0.0f;
                clean.cos_outer = kDtOmniCosOuter;
                clean.cos_inner = kDtOmniCosInner;
            } else {
                const Vec3 d = normalize_or({in.world_dir[0], in.world_dir[1], in.world_dir[2]}, {0.0f, 0.0f, 1.0f});
                clean.world_dir[0] = d.x;
                clean.world_dir[1] = d.y;
                clean.world_dir[2] = d.z;
                clean.cos_outer = clampf(in.cos_outer, -0.98f, 0.998f);
                clean.cos_inner = clampf(isfinite_f(in.cos_inner) ? in.cos_inner : 1.0f,
                                         clean.cos_outer + 0.002f, 1.0f);
            }
            slot.lights[slot.light_count++] = clean;
        }

        if (slot.light_count == 0u) {
            slot.active = 0u;
        }
        return slot.light_count;
    }

    uint32_t active_light_count() const {
        uint32_t total = 0u;
        for (uint32_t i = 0u; i < kMaxExternalLightSources; ++i) {
            if (slots[i].active) total += slots[i].light_count;
        }
        return total;
    }
};

struct DynamicLightCandidate {
    Vec3 rel_pos;
    Vec3 world_dir;
    Vec3 color_rgb;
    float range_m;
    float cos_inner;
    float cos_outer;
    float dist_sq;
    uint8_t priority;
    uint8_t is_local_occupied;
    uint8_t flags;
    uint8_t pad;
};

/* Priority-ordered per-frame dynamic light collector for Dirt Town's 128-lamp Forward+ budget.
 * Keep in persistent .bss storage (never allocate on Win64 freestanding stack). */
struct DynamicLightCollector {
    Vec3d cam_world{};
    float max_cull_dist = 260.0f;
    uint32_t candidate_count = 0u;
    DynamicLightCandidate candidates[kMaxLightCandidates]{};

    static bool candidate_ranks_before(const DynamicLightCandidate& a, const DynamicLightCandidate& b) {
        if (a.is_local_occupied != b.is_local_occupied) {
            return a.is_local_occupied > b.is_local_occupied;
        }
        if (a.priority != b.priority) {
            return a.priority > b.priority;
        }
        return a.dist_sq < b.dist_sq;
    }

    void begin_frame(const Vec3d& cam_world_pos, float max_cull_dist_m = 260.0f) {
        cam_world = cam_world_pos;
        max_cull_dist = clampf(max_cull_dist_m, 10.0f, 1000.0f);
        candidate_count = 0u;
    }

    bool add_candidate(
        const Vec3d& world_pos,
        const Vec3& world_dir,
        const Vec3& color_rgb,
        float range_m,
        float cos_inner,
        float cos_outer,
        uint8_t priority,
        bool is_local_occupied = false,
        uint8_t flags = 0u
    ) {
        if (!isfinite_d(world_pos.x) || !isfinite_d(world_pos.y) || !isfinite_d(world_pos.z)) return false;
        if (!isfinite_f(range_m) || range_m <= 0.05f) return false;
        if (!isfinite_f(color_rgb.x) || !isfinite_f(color_rgb.y) || !isfinite_f(color_rgb.z)) return false;

        const float cr = maxf(0.0f, color_rgb.x);
        const float cg = maxf(0.0f, color_rgb.y);
        const float cb = maxf(0.0f, color_rgb.z);
        if (cr + cg + cb <= 1e-4f) return false;

        const float clamped_range = clampf(range_m, 0.1f, 250.0f);
        const Vec3 rel = world_pos - cam_world;
        const float d2 = length_sq(rel);
        const float cull_r = max_cull_dist + clamped_range;
        if (!isfinite_f(d2) || d2 > cull_r * cull_r) return false;

        DynamicLightCandidate c{};
        c.rel_pos = rel;
        c.color_rgb = {cr, cg, cb};
        c.range_m = clamped_range;
        c.dist_sq = d2;
        c.priority = priority;
        c.is_local_occupied = is_local_occupied ? 1u : 0u;
        c.flags = flags;

        const bool is_omni = ((flags & DT_VF_DYN_LIGHT_OMNI) != 0u)
            || !isfinite_f(cos_outer)
            || (cos_outer <= -0.99f);
        if (is_omni) {
            c.world_dir = {0.0f, -1.0f, 0.0f};
            c.cos_outer = kDtOmniCosOuter;
            c.cos_inner = kDtOmniCosInner;
        } else {
            c.world_dir = normalize_or(world_dir, {0.0f, 0.0f, 1.0f});
            c.cos_outer = clampf(cos_outer, -0.98f, 0.998f);
            c.cos_inner = clampf(isfinite_f(cos_inner) ? cos_inner : 1.0f, c.cos_outer + 0.002f, 1.0f);
        }

        if (candidate_count < kMaxLightCandidates) {
            candidates[candidate_count++] = c;
            return true;
        }

        // Pool full: replace the lowest-ranked candidate only if the incoming light outranks it.
        uint32_t worst_idx = 0u;
        for (uint32_t i = 1u; i < kMaxLightCandidates; ++i) {
            if (candidate_ranks_before(candidates[worst_idx], candidates[i])) {
                worst_idx = i;
            }
        }
        if (candidate_ranks_before(c, candidates[worst_idx])) {
            candidates[worst_idx] = c;
            return true;
        }
        return false;
    }

    /* Evaluate all world-light emitters in a vehicle blueprint's light bank and submit active ones. */
    uint32_t add_vehicle_lights(
        const VehicleLightBankDef& bank,
        const ArrangementPose& pose,
        const Vec3d& veh_world_pos,
        const Mat3& veh_world_basis,
        const VfLightEvalInput& eval_in,
        uint8_t priority = 100u,
        bool is_local_occupied = false
    ) {
        uint32_t added = 0u;
        for (uint32_t i = 0u; i < bank.emitter_count && i < kMaxLightEmitters; ++i) {
            const auto& def = bank.emitters[i];
            if ((def.flags & kLightEmitWorldLight) == 0u) continue;
            if (def.part_idx >= kMaxPartsPerVehicle || pose.visible[def.part_idx] == 0u) continue;

            const VfLightEvalOut ev = evaluate_light_emitter(def, eval_in);
            if (!ev.active) continue;

            Vec3d wpos{};
            Vec3 waim{};
            compute_emitter_world_pose(def, ev, pose, veh_world_pos, veh_world_basis, wpos, waim);

            float cos_outer = kDtOmniCosOuter;
            float cos_inner = kDtOmniCosInner;
            uint8_t dyn_flags = DT_VF_DYN_LIGHT_OMNI;
            if (def.outer_deg < 179.0f) {
                const float out_deg = clampf(def.outer_deg, 1.0f, 175.0f);
                const float in_deg  = clampf(def.inner_deg, 0.0f, maxf(0.0f, out_deg - 0.5f));
                cos_outer = cosf_fast(out_deg * kDegToRad);
                cos_inner = cosf_fast(in_deg * kDegToRad);
                dyn_flags = 0u;
            }
            if (is_local_occupied) dyn_flags |= DT_VF_DYN_LIGHT_HERO;

            if (add_candidate(wpos, waim, ev.world_color, def.range_m, cos_inner, cos_outer,
                              priority, is_local_occupied, dyn_flags)) {
                ++added;
            }
        }
        return added;
    }

    /* Ingest all active, non-stale external mod lights from ExternalLightBank. */
    uint32_t add_external_bank(const ExternalLightBank& bank, uint32_t current_frame_stamp,
                               uint32_t max_age_frames = 2u) {
        uint32_t added = 0u;
        for (uint32_t si = 0u; si < kMaxExternalLightSources; ++si) {
            const auto& slot = bank.slots[si];
            if (!slot.active) continue;
            if ((current_frame_stamp - slot.last_frame_stamp) > max_age_frames) continue;

            for (uint32_t li = 0u; li < slot.light_count && li < kMaxLightsPerExternalSource; ++li) {
                const auto& l = slot.lights[li];
                const bool hero = (l.flags & DT_VF_DYN_LIGHT_HERO) != 0u;
                if (add_candidate(
                        {l.world_pos[0], l.world_pos[1], l.world_pos[2]},
                        {l.world_dir[0], l.world_dir[1], l.world_dir[2]},
                        {l.color_rgb[0], l.color_rgb[1], l.color_rgb[2]},
                        l.range_m, l.cos_inner, l.cos_outer, l.priority, hero, l.flags)) {
                    ++added;
                }
            }
        }
        return added;
    }

    void sort_candidates() {
        for (uint32_t i = 1u; i < candidate_count; ++i) {
            const DynamicLightCandidate key = candidates[i];
            uint32_t j = i;
            while (j > 0u && candidate_ranks_before(key, candidates[j - 1u])) {
                candidates[j] = candidates[j - 1u];
                --j;
            }
            candidates[j] = key;
        }
    }

    /* Merge priority-sorted candidates into Dirt Town's Lights_0 cbuffer & cluster lamp scratch
     * immediately after `stock_count` stock lamps, strictly enforcing the 128-lamp cap.
     * Returns the new total lamp count (`stock_count + added`, <= 128). */
    uint32_t merge_into_lights0(
        DtLights0Cbuf* io_cbuf,
        DtClusterLamp* io_cluster_lamps,
        uint32_t stock_count,
        uint32_t* out_added = nullptr
    ) {
        const uint32_t base_count = (stock_count > kDtMaxClusterLamps) ? kDtMaxClusterLamps : stock_count;
        const uint32_t avail = kDtMaxClusterLamps - base_count;

        if (io_cbuf) {
            if (!isfinite_f(io_cbuf->lampN[2]) || io_cbuf->lampN[2] <= 0.0f) {
                io_cbuf->lampN[2] = kDtClusterZScale;
            }
            if (!isfinite_f(io_cbuf->lampN[3]) || io_cbuf->lampN[3] <= 0.0f) {
                io_cbuf->lampN[3] = kDtClusterNearZ;
            }
        }

        if (avail == 0u || candidate_count == 0u) {
            if (io_cbuf) io_cbuf->lampN[0] = static_cast<float>(base_count);
            if (out_added) *out_added = 0u;
            return base_count;
        }

        sort_candidates();

        const uint32_t write_n = (candidate_count < avail) ? candidate_count : avail;
        for (uint32_t k = 0u; k < write_n; ++k) {
            const uint32_t idx = base_count + k;
            const auto& c = candidates[k];

            if (io_cbuf) {
                io_cbuf->lampPos[idx][0] = c.rel_pos.x;
                io_cbuf->lampPos[idx][1] = c.rel_pos.y;
                io_cbuf->lampPos[idx][2] = c.rel_pos.z;
                io_cbuf->lampPos[idx][3] = c.range_m;

                io_cbuf->lampDir[idx][0] = c.world_dir.x;
                io_cbuf->lampDir[idx][1] = c.world_dir.y;
                io_cbuf->lampDir[idx][2] = c.world_dir.z;
                io_cbuf->lampDir[idx][3] = c.cos_outer;

                io_cbuf->lampCol[idx][0] = c.color_rgb.x;
                io_cbuf->lampCol[idx][1] = c.color_rgb.y;
                io_cbuf->lampCol[idx][2] = c.color_rgb.z;
                io_cbuf->lampCol[idx][3] = c.cos_inner;
            }

            if (io_cluster_lamps) {
                io_cluster_lamps[idx].rel_pos[0] = c.rel_pos.x;
                io_cluster_lamps[idx].rel_pos[1] = c.rel_pos.y;
                io_cluster_lamps[idx].rel_pos[2] = c.rel_pos.z;
                io_cluster_lamps[idx].rel_pos[3] = 0.0f;

                io_cluster_lamps[idx].dir[0] = c.world_dir.x;
                io_cluster_lamps[idx].dir[1] = c.world_dir.y;
                io_cluster_lamps[idx].dir[2] = c.world_dir.z;
                io_cluster_lamps[idx].dir[3] = 0.0f;

                io_cluster_lamps[idx].range_m = c.range_m;
                io_cluster_lamps[idx].cos_outer = c.cos_outer;
                io_cluster_lamps[idx].pad[0] = 0u;
                io_cluster_lamps[idx].pad[1] = 0u;
            }
        }

        const uint32_t total = base_count + write_n;
        if (io_cbuf) io_cbuf->lampN[0] = static_cast<float>(total);
        if (out_added) *out_added = write_n;
        return total;
    }
};

} // namespace dt_vf
