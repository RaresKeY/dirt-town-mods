#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_dlss {

// Matches SDL_GPUSamplerCreateInfo in SDL 3.4.16 (verified against D3D12_CreateSampler
// at 0x141517850 in dirttown.exe Build 27184849).
struct SdlGpuSamplerCreateInfo {
    uint32_t min_filter;
    uint32_t mag_filter;
    uint32_t mipmap_mode;
    uint32_t address_mode_u;
    uint32_t address_mode_v;
    uint32_t address_mode_w;
    float mip_lod_bias;
    float max_anisotropy;
    uint32_t compare_op;
    float min_lod;
    float max_lod;
    uint8_t enable_anisotropy;
    uint8_t enable_compare;
    uint8_t padding1;
    uint8_t padding2;
    uint32_t props;
};
static_assert(sizeof(SdlGpuSamplerCreateInfo) == 52);
static_assert(offsetof(SdlGpuSamplerCreateInfo, mip_lod_bias) == 24);
static_assert(offsetof(SdlGpuSamplerCreateInfo, min_lod) == 36);
static_assert(offsetof(SdlGpuSamplerCreateInfo, max_lod) == 40);
static_assert(offsetof(SdlGpuSamplerCreateInfo, enable_anisotropy) == 44);
static_assert(offsetof(SdlGpuSamplerCreateInfo, enable_compare) == 45);
static_assert(offsetof(SdlGpuSamplerCreateInfo, props) == 48);

struct SdlGpuTextureSamplerBinding {
    void* texture;
    void* sampler;
};
static_assert(sizeof(SdlGpuTextureSamplerBinding) == 16);

inline constexpr uint32_t kSdlFilterLinear = 1u;
inline constexpr uint32_t kSdlMipLinear = 1u;
inline constexpr float kDlssMipBiasMin = -3.0f;
inline constexpr float kDlssMipBiasMax = 0.0f;
inline constexpr float kD3d12MipBiasMin = -16.0f;
inline constexpr float kD3d12MipBiasMax = 15.99f;
inline constexpr float kMipBiasRefreshEpsilon = 0.05f;
inline constexpr size_t kMaxTrackedSamplers = 32u;
inline constexpr size_t kMipBiasModeSlots = 6u;
inline constexpr uint32_t kMaxSubstitutedBindings = 32u;

// Zero-CRT IEEE-754 log2f accurate to < 1 ULP for all positive finite normal floats.
inline float freestanding_log2f(float x) {
    if (!(x > 0.0f))
        return 0.0f;
    uint32_t bits = 0u;
    __builtin_memcpy(&bits, &x, sizeof(bits));
    int32_t exp = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127;
    if (exp == 128)
        return 0.0f; // Inf / NaN guard
    if (exp == -127) {
        // Normalize subnormals by multiplying by 2^24.
        x *= 16777216.0f;
        __builtin_memcpy(&bits, &x, sizeof(bits));
        exp = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127 - 24;
    }
    const uint32_t mant_bits = (bits & 0x007FFFFFu) | 0x3F800000u;
    float m_f = 1.0f;
    __builtin_memcpy(&m_f, &mant_bits, sizeof(m_f));
    double m = static_cast<double>(m_f);
    // Range-reduce m from [1, 2) to [sqrt(0.5), sqrt(2)] so |t| <= 0.171573.
    if (m >= 1.4142135623730950488) {
        m *= 0.5;
        ++exp;
    }
    const double t = (m - 1.0) / (m + 1.0);
    const double t2 = t * t;
    // ln(m) = 2*t * (1 + t^2/3 + t^4/5 + t^6/7 + t^8/9), max truncation error < 2e-9.
    const double poly = 1.0 + t2 * (1.0 / 3.0 + t2 * (1.0 / 5.0 + t2 * (1.0 / 7.0 + t2 * (1.0 / 9.0))));
    constexpr double kTwoInvLn2 = 2.8853900817779268147; // 2 / ln(2)
    return static_cast<float>(static_cast<double>(exp) + (kTwoInvLn2 * t) * poly);
}

// Mip LOD bias mode:
//   0 = Balanced (default): 0.5 * log2(render / display), clamped [-1.5, 0.0] (sharp + L1-cache-friendly)
//   1 = Full:               1.0 * log2(render / display), clamped [-3.0, 0.0] (exact display-footprint mip)
//   2 = Off:                0.0f (maximum GPU throughput on bandwidth-limited cards)
enum DlssMipBiasMode : uint8_t {
    kMipBiasBalanced = 0u,
    kMipBiasFull = 1u,
    kMipBiasOff = 2u,
};

inline constexpr bool is_valid_mip_bias_mode(uint32_t mode) {
    return mode <= static_cast<uint32_t>(kMipBiasOff);
}

inline bool parse_mip_bias_env_token(const char* value, uint32_t length, uint8_t& out_mode) {
    if (!value || length == 0u)
        return false;
    auto eq = [&](const char* tok) -> bool {
        for (uint32_t i = 0u; i < length; ++i) {
            char c = value[i];
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c + ('a' - 'A'));
            if (c != tok[i])
                return false;
        }
        return tok[length] == '\0';
    };
    if (eq("0") || eq("off") || eq("false") || eq("no") || eq("2")) {
        out_mode = kMipBiasOff;
        return true;
    }
    if (eq("full") || eq("1")) {
        out_mode = kMipBiasFull;
        return true;
    }
    if (eq("balanced") || eq("half")) {
        out_mode = kMipBiasBalanced;
        return true;
    }
    return false;
}

inline const char* mip_bias_mode_preview(uint8_t mode, bool env_locked) {
    if (env_locked) {
        if (mode == kMipBiasOff)
            return "Off [Env Locked]";
        if (mode == kMipBiasFull)
            return "Full (1.0x) [Env Locked]";
        return "Balanced (0.5x) [Env Locked]";
    }
    if (mode == kMipBiasOff)
        return "Off (Max FPS)";
    if (mode == kMipBiasFull)
        return "Full (1.0x)";
    return "Balanced (0.5x)";
}

inline float compute_dlss_mip_lod_bias_for_mode(uint32_t render_width, uint32_t display_width,
                                                bool dlss_active, uint8_t mode) {
    if (!dlss_active || mode == kMipBiasOff || render_width == 0u || display_width == 0u
        || render_width >= display_width)
        return 0.0f;
    const float ratio = static_cast<float>(render_width) / static_cast<float>(display_width);
    const float raw = freestanding_log2f(ratio);
    const float scale = (mode == kMipBiasFull) ? 1.0f : 0.5f;
    const float min_clamp = (mode == kMipBiasFull) ? kDlssMipBiasMin : -1.5f;
    float bias = raw * scale;
    if (bias < min_clamp)
        bias = min_clamp;
    if (bias > kDlssMipBiasMax)
        bias = kDlssMipBiasMax;
    return bias;
}

// Default (Balanced) DLSS mip LOD bias: clamp(0.5 * log2(render_width / display_width), -1.5, 0.0).
// Reverts to exact 0.0f when DLSS is inactive / Off / Native stock / DLAA (render >= display).
inline float compute_dlss_mip_lod_bias(uint32_t render_width, uint32_t display_width, bool dlss_active) {
    return compute_dlss_mip_lod_bias_for_mode(render_width, display_width, dlss_active, kMipBiasBalanced);
}

// Only trilinear mipmapped world-texture samplers qualify:
//   - Stock Dirt Town world sampler (renderer+0xbe0: LINEAR/LINEAR/LINEAR, min_lod=0, max_lod=16)
//   - Sibling mods' world texture atlases (materials 1K PBR atlas, vehicle-opt baked atlas:
//     LINEAR/LINEAR/LINEAR, aniso 8x, min_lod=0, max_lod=1000)
// Cleanly excludes:
//   - Point / shadow / depth / post-process samplers (max_lod == 0 or mipmap_mode == NEAREST)
//   - Depth comparison samplers (enable_compare != 0)
//   - ImGui's UI linear sampler (min_lod == -1000.0f < 0.0f)
inline bool is_world_mipmapped_sampler(const SdlGpuSamplerCreateInfo& info) {
    return info.min_filter == kSdlFilterLinear
        && info.mag_filter == kSdlFilterLinear
        && info.mipmap_mode == kSdlMipLinear
        && info.enable_compare == 0u
        && info.min_lod >= 0.0f
        && info.max_lod > info.min_lod;
}

// Clone a base sampler descriptor with an added negative mip LOD bias, clamped to D3D12 limits.
// Clears `props` so destroyed caller SDL_PropertiesIDs are never replayed.
inline SdlGpuSamplerCreateInfo make_biased_sampler_info(const SdlGpuSamplerCreateInfo& base, float bias_delta) {
    SdlGpuSamplerCreateInfo out = base;
    float biased = base.mip_lod_bias + bias_delta;
    if (biased < kD3d12MipBiasMin)
        biased = kD3d12MipBiasMin;
    if (biased > kD3d12MipBiasMax)
        biased = kD3d12MipBiasMax;
    out.mip_lod_bias = biased;
    out.props = 0u;
    return out;
}

inline bool env_token_is_disabled(const char* value, uint32_t length) {
    if (!value || length == 0u)
        return false;
    auto eq = [&](const char* tok) -> bool {
        for (uint32_t i = 0u; i < length; ++i) {
            char c = value[i];
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c + ('a' - 'A'));
            if (c != tok[i])
                return false;
        }
        return tok[length] == '\0';
    };
    return eq("0") || eq("off") || eq("false") || eq("no");
}

// Maps TemporalMode 1..6 to 1-based cache slot (0 = inactive / stock).
// Using 0 for inactive guarantees zero-initialized .bss globals start safely disabled.
inline uint32_t dlss_mode_to_bias_slot(uint32_t temporal_mode) {
    // TemporalMode 1..6: ultra_quality(1), performance(2), dlaa(3),
    // quality(4), balanced(5), ultra_performance(6). Mode 0 is stock (no bias).
    if (temporal_mode >= 1u && temporal_mode <= static_cast<uint32_t>(kMipBiasModeSlots))
        return temporal_mode;
    return 0u;
}

struct BiasedCloneSlot {
    void* sampler;
    float bias;
};

struct TrackedSamplerEntry {
    void* device;
    void* base_sampler;
    SdlGpuSamplerCreateInfo base_info;
    BiasedCloneSlot clones[kMipBiasModeSlots];
};

// Bounded, zero-leak runtime sampler substitution cache keyed by (base_sampler, mode_slot).
// Clones are created strictly outside render passes (at sampler creation or frame-end DLSS sync)
// and released deterministically on SDL_ReleaseGPUSampler and SDL_DestroyGPUDevice.
// Safe under freestanding zero-initialization (active_slot == 0 means inactive).
struct DlssMipBiasCache {
    TrackedSamplerEntry entries[kMaxTrackedSamplers];
    uint32_t entry_count;
    void* active_device;
    uint32_t active_slot; // 0 = inactive / stock / bias == 0.0f; 1..6 = clones[active_slot - 1]
    float active_bias;
    uint64_t clones_created;
    uint64_t clones_released;
    uint64_t bind_substitutions;

    void reset_state() {
        for (size_t i = 0u; i < kMaxTrackedSamplers; ++i)
            entries[i] = {};
        entry_count = 0u;
        active_device = nullptr;
        active_slot = 0u;
        active_bias = 0.0f;
    }

    static float abs_f(float v) { return v < 0.0f ? -v : v; }

    template <typename CreateFn>
    bool register_sampler(void* device, void* base_sampler, const SdlGpuSamplerCreateInfo& info, CreateFn&& create_fn) {
        if (!device || !base_sampler || !is_world_mipmapped_sampler(info))
            return false;
        for (uint32_t i = 0u; i < entry_count; ++i) {
            if (entries[i].device == device && entries[i].base_sampler == base_sampler)
                return true;
        }
        if (entry_count >= kMaxTrackedSamplers)
            return false;
        auto& entry = entries[entry_count++];
        entry = {};
        entry.device = device;
        entry.base_sampler = base_sampler;
        entry.base_info = info;
        if (active_slot >= 1u && active_slot <= static_cast<uint32_t>(kMipBiasModeSlots)
            && active_device == device && active_bias < 0.0f) {
            const uint32_t idx = active_slot - 1u;
            const auto biased = make_biased_sampler_info(entry.base_info, active_bias);
            if (void* clone = create_fn(device, &biased)) {
                entry.clones[idx] = {clone, active_bias};
                ++clones_created;
            }
        }
        return true;
    }

    template <typename ReleaseFn>
    void unregister_sampler(void* device, void* base_sampler, ReleaseFn&& release_fn) {
        if (!base_sampler)
            return;
        for (uint32_t i = 0u; i < entry_count; ++i) {
            if (entries[i].base_sampler == base_sampler && (!device || entries[i].device == device)) {
                void* owner_device = entries[i].device;
                for (size_t s = 0u; s < kMipBiasModeSlots; ++s) {
                    if (entries[i].clones[s].sampler) {
                        release_fn(owner_device, entries[i].clones[s].sampler);
                        entries[i].clones[s] = {};
                        ++clones_released;
                    }
                }
                entries[i] = entries[entry_count - 1u];
                entries[entry_count - 1u] = {};
                --entry_count;
                return;
            }
        }
    }

    void deactivate() {
        active_device = nullptr;
        active_slot = 0u;
        active_bias = 0.0f;
    }

    template <typename CreateFn, typename ReleaseFn>
    void sync_active(void* device, uint32_t temporal_mode, uint32_t render_width, uint32_t display_width,
                     bool dlss_active, CreateFn&& create_fn, ReleaseFn&& release_fn,
                     uint8_t bias_mode = kMipBiasBalanced) {
        const uint32_t slot = dlss_active ? dlss_mode_to_bias_slot(temporal_mode) : 0u;
        const float bias = compute_dlss_mip_lod_bias_for_mode(render_width, display_width, dlss_active, bias_mode);
        if (!device || slot == 0u || !(bias < 0.0f)) {
            deactivate();
            return;
        }
        // Fast-path: steady-state frame with unchanged device, slot, and bias.
        if (active_device == device && active_slot == slot && abs_f(active_bias - bias) <= kMipBiasRefreshEpsilon) {
            bool all_ready = true;
            const uint32_t idx = slot - 1u;
            for (uint32_t i = 0u; i < entry_count; ++i) {
                if (entries[i].device == device && !entries[i].clones[idx].sampler) {
                    all_ready = false;
                    break;
                }
            }
            if (all_ready)
                return;
        }
        active_device = device;
        active_slot = slot;
        active_bias = bias;
        const uint32_t idx = slot - 1u;

        for (uint32_t i = 0u; i < entry_count; ++i) {
            auto& entry = entries[i];
            if (entry.device != device)
                continue;
            auto& cached = entry.clones[idx];
            if (cached.sampler && abs_f(cached.bias - bias) > kMipBiasRefreshEpsilon) {
                release_fn(device, cached.sampler);
                cached = {};
                ++clones_released;
            }
            if (!cached.sampler) {
                const auto biased = make_biased_sampler_info(entry.base_info, bias);
                if (void* clone = create_fn(device, &biased)) {
                    cached = {clone, bias};
                    ++clones_created;
                }
            }
        }
    }

    template <typename ReleaseFn>
    void destroy_device(void* device, ReleaseFn&& release_fn) {
        if (!device)
            return;
        if (active_device == device)
            deactivate();
        uint32_t i = 0u;
        while (i < entry_count) {
            if (entries[i].device == device) {
                for (size_t s = 0u; s < kMipBiasModeSlots; ++s) {
                    if (entries[i].clones[s].sampler) {
                        release_fn(device, entries[i].clones[s].sampler);
                        entries[i].clones[s] = {};
                        ++clones_released;
                    }
                }
                entries[i] = entries[entry_count - 1u];
                entries[entry_count - 1u] = {};
                --entry_count;
            } else {
                ++i;
            }
        }
    }

    // Substitute biased clones into `out` if any binding matches a tracked world sampler.
    // Returns true only if at least one binding was rewritten (zero-copy when untouched).
    bool substitute_bindings(const SdlGpuTextureSamplerBinding* in, uint32_t count,
                             SdlGpuTextureSamplerBinding* out, uint32_t out_cap) {
        if (active_slot == 0u || active_slot > static_cast<uint32_t>(kMipBiasModeSlots)
            || !active_device || !in || !out || count == 0u || count > out_cap || entry_count == 0u)
            return false;
        const uint32_t idx = active_slot - 1u;
        bool modified = false;
        for (uint32_t i = 0u; i < count; ++i) {
            void* smp = in[i].sampler;
            void* replacement = nullptr;
            if (smp) {
                for (uint32_t e = 0u; e < entry_count; ++e) {
                    const auto& entry = entries[e];
                    if (entry.base_sampler == smp && entry.device == active_device) {
                        replacement = entry.clones[idx].sampler;
                        break;
                    }
                }
            }
            if (replacement) {
                if (!modified) {
                    for (uint32_t k = 0u; k < i; ++k)
                        out[k] = in[k];
                    modified = true;
                }
                out[i] = {in[i].texture, replacement};
                ++bind_substitutions;
            } else if (modified) {
                out[i] = in[i];
            }
        }
        return modified;
    }
};

} // namespace dt_dlss
