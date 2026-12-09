#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_fw {

constexpr size_t kMaxPathLen = 512u;
constexpr size_t kMaxNameLen = 64u;
constexpr size_t kShaderMapCap = 64u;
constexpr size_t kPipelineMapCap = 128u;
constexpr uint32_t kWaterExtraSamplers = 1u;
constexpr uint32_t kWaterStockUniformBuffers = 2u; // Stock water_fs / water_patch_fs declare cb0..cb1 (2 cbuffers)
constexpr uint32_t kWaterUniformBuffers = 3u; // Patched: cb0 (V_0), cb1 (lights_0), cb2 (WaterParams)

enum WaterPreset : uint32_t {
    preset_classic_2d   = 0u, // Balanced classic 2D flow-advected ripples, caustics, shore & rapids foam (default)
    preset_crisp_stream = 1u, // Livelier mountain creek: brisk flow, crisp sparkles, vivid caustics & whitewater
    preset_calm_glass   = 2u, // Gentle lake/pond ripples, calmer reflections, subtle shore lace
    preset_stylized_2d  = 3u, // Classic PS2 / Wind-Waker-inspired crisp stepped caustics, shore rings & glint
    preset_stock        = 4u, // 100% exact stock bypass (zero shader reload!)
    preset_custom       = 5u,
};

struct WaterConfig {
    uint32_t master_enable;     // 0 = Stock bypass, 1 = Active
    WaterPreset preset;
    float ripple_strength;      // 0.0 .. 2.0 (default 1.0)
    float flow_speed_scale;     // 0.0 .. 2.0 (default 1.0)
    float foam_strength;        // 0.0 .. 2.0 (default 1.0)
    float caustics_strength;    // 0.0 .. 2.0 (default 1.0)
    float sparkle_strength;     // 0.0 .. 2.0 (default 1.0)
    float clarity_boost;        // 0.0 .. 2.0 (default 1.0)
    float tint_richness;        // 0.0 .. 2.0 (default 1.0)
    float shore_foam_scale;     // 0.0 .. 2.0 (default 1.0)
    float sss_strength;         // 0.0 .. 2.0 (default 1.0)
    float retro_stylized;       // 0.0 .. 1.0 (default 0.0)
};

// Exact 64-byte ABI matching WaterParams (cb2, space3) in flowing_water.hlsl.
struct WaterParams {
    float wp_weights[4]; // x=master_enable, y=ripple_strength, z=foam_strength, w=caustics_strength
    float wp_flow[4];    // x=elapsed_time_s, y=flow_speed_scale, z=sparkle_strength, w=clarity_boost
    float wp_style[4];   // x=tint_richness, y=shore_foam_scale, z=sss_strength, w=retro_stylized
    float wp_lod[4];     // x=detail_fade_near, y=detail_fade_far, z=ocean_uv_scale, w=river_uv_scale
};
static_assert(sizeof(WaterParams) == 64u);

struct Psv0Resources {
    uint32_t space2_samplers;
    uint32_t space3_cbuffers;
};

using FileExistsFn = bool (*)(const char* path, void* user);

// Freestanding string helpers
size_t str_len(const char* s);
void str_copy(char* dst, size_t dst_cap, const char* src);
void str_append(char* dst, size_t dst_cap, const char* src);
void str_append_uint(char* dst, size_t dst_cap, uint32_t v);
bool str_eq(const char* a, const char* b);
bool str_ieq(const char* a, const char* b);
float clamp_param(float v, float lo, float hi);

// Presets, config parsing/formatting & WaterParams builder
WaterConfig make_preset_config(WaterPreset preset);
WaterPreset detect_preset(const WaterConfig& cfg);
const char* preset_label(WaterPreset preset);
const char* preset_toml_name(WaterPreset preset);
bool parse_preset_token(const char* text, WaterPreset& out);
bool parse_config_toml(const char* text, size_t len, WaterConfig& out);
size_t format_config_toml(const WaterConfig& cfg, char* out, size_t out_cap);
void format_strength_label(float val, char* out, size_t out_cap);

WaterParams build_water_params(const WaterConfig& cfg, float elapsed_time_s);

// Shader stem matching & override path resolution (touches ONLY water_patch_fs, water_patch_culvert_fs, water_fs)
bool extract_shader_stem(const char* stock_path, char* out_stem, size_t out_cap);
bool is_water_shader_stem(const char* stem);
bool resolve_water_shader_override(const char* mod_dir, const char* stock_path,
                                   char* out_path, size_t out_cap,
                                   FileExistsFn file_exists, void* user);

// DXBC PSV0 reflection & +1 water texture sampler gate.
// Strictly disjoint from:
//   - Visual Overhaul / Heavy Shaders / Materials (+2/+3 atlas samplers, cbuffers == 4)
//   - Vehicle Optimization standalone (+1 Texture2DArray on mesh_fs/part_fs where stock_cbuffers == 3)
bool parse_dxil_psv0_resources(const uint8_t* code, size_t code_size, Psv0Resources& out);
inline constexpr bool is_water_extra_sampler(uint32_t stock_samplers, uint32_t stock_cbuffers,
                                             uint32_t dxil_samplers, uint32_t dxil_cbuffers) {
    return stock_cbuffers == kWaterStockUniformBuffers
        && dxil_samplers <= 16u
        && dxil_samplers == stock_samplers + kWaterExtraSamplers
        && dxil_cbuffers == kWaterUniformBuffers;
}

inline constexpr bool is_water_extra_sampler(uint32_t stock_samplers, uint32_t dxil_samplers,
                                             uint32_t dxil_cbuffers) {
    return is_water_extra_sampler(stock_samplers, kWaterStockUniformBuffers, dxil_samplers, dxil_cbuffers);
}

// Compact fixed-capacity handle map (zero heap allocations, freestanding)
template <size_t Cap, typename V>
struct HandleMap {
    struct Slot {
        void* key;
        V val;
        uint8_t used;
    };
    Slot slots[Cap];

    void clear() {
        for (size_t i = 0u; i < Cap; ++i)
            slots[i].used = 0u;
    }

    bool insert(void* key, const V& val) {
        if (!key) return false;
        size_t free_idx = Cap;
        for (size_t i = 0u; i < Cap; ++i) {
            if (slots[i].used && slots[i].key == key) {
                slots[i].val = val;
                return true;
            }
            if (!slots[i].used && free_idx == Cap)
                free_idx = i;
        }
        if (free_idx == Cap) return false;
        slots[free_idx].key = key;
        slots[free_idx].val = val;
        slots[free_idx].used = 1u;
        return true;
    }

    bool lookup(void* key, V& out) const {
        if (!key) return false;
        for (size_t i = 0u; i < Cap; ++i) {
            if (slots[i].used && slots[i].key == key) {
                out = slots[i].val;
                return true;
            }
        }
        return false;
    }

    void remove(void* key) {
        if (!key) return;
        for (size_t i = 0u; i < Cap; ++i) {
            if (slots[i].used && slots[i].key == key)
                slots[i].used = 0u;
        }
    }
};

} // namespace dt_fw
