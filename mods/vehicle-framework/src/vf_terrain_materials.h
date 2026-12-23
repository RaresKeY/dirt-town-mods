#pragma once

#include "dt_grain_palette_api.h"
#include "dt_mod_api.h"
#include "vf_math.h"

namespace dt_vf {

constexpr uint32_t kGroundMaterialSlots = 32u;  /* Five-bit terrain layer ID. */
constexpr uint32_t kStockTerrainMaterialCount = 16u;
constexpr float kMaxDiggableSoilCutPa = 1000000.0f;
constexpr float kProtectedTerrainCutPa = 8000000.0f;

inline uint32_t active_grain_material_limit(
    const DtHostApi* api, bool verified_build, const void* grain_system
) {
    if (!verified_build || !grain_system || !DT_HOST_HAS_FIELD(api, query_service) || !api->query_service)
        return kStockTerrainMaterialCount;
    uint32_t version = 0u;
    const auto* service = static_cast<const DtGrainPaletteService*>(
        api->query_service(DT_GRAIN_PALETTE_SERVICE_NAME, DT_GRAIN_PALETTE_ABI_VERSION, &version));
    if (!service || version != DT_GRAIN_PALETTE_ABI_VERSION
        || service->abi_version != DT_GRAIN_PALETTE_ABI_VERSION
        || service->struct_size < sizeof(DtGrainPaletteService) || !service->active_material_count)
        return kStockTerrainMaterialCount;

    const uint32_t count = service->active_material_count(grain_system);
    return count > kStockTerrainMaterialCount && count <= kGroundMaterialSlots ? count : kStockTerrainMaterialCount;
}

struct TerrainMaterialCutTable {
    uint32_t count = 0u;
    float cut_pa[kGroundMaterialSlots]{};

    float pressure(uint32_t id) const {
        return id < count && id < kGroundMaterialSlots ? cut_pa[id] : kProtectedTerrainCutPa;
    }
};

inline TerrainMaterialCutTable read_terrain_material_cuts(
    const uintptr_t (&vector)[3], bool (*readable)(uintptr_t, size_t),
    uint32_t material_limit = kStockTerrainMaterialCount,
    bool vec_size_abi = false,
    size_t stride = 0x170u,
    size_t cut_offset = 0xDCu
) {
    constexpr size_t hard_offset = 0x40u;
    constexpr size_t key_inline_offset = 0x10u;
    constexpr size_t key_inline_size = 16u;

    const auto [begin, second, third] = vector;
    if (!readable || !begin || begin % alignof(uintptr_t) != 0u) return {};
    if (stride < hard_offset + 1u || cut_offset + sizeof(float) > stride) return {};
    if (material_limit < kStockTerrainMaterialCount || material_limit > kGroundMaterialSlots)
        material_limit = kStockTerrainMaterialCount;

    size_t elem_count = 0u;
    size_t bytes = 0u;
    uintptr_t cap = 0u;
    if (vec_size_abi) {
        if (second == 0u || second > material_limit || third < second || third > kGroundMaterialSlots * 64u) return {};
        elem_count = static_cast<size_t>(second);
        bytes = elem_count * stride;
        if (third > (UINTPTR_MAX - begin) / stride || !readable(begin, bytes)) return {};
        cap = begin + third * stride;
    } else {
        if (second <= begin || third < second) return {};
        bytes = second - begin;
        if (bytes % stride != 0u || bytes > material_limit * stride
            || (third - begin) % stride != 0u || !readable(begin, bytes)) return {};
        elem_count = bytes / stride;
        cap = third;
    }

    TerrainMaterialCutTable table{};
    table.count = static_cast<uint32_t>(elem_count);
    for (uint32_t i = 0u; i < table.count; ++i) {
        table.cut_pa[i] = kProtectedTerrainCutPa;
        const uintptr_t row = begin + i * stride;
        const auto* raw = reinterpret_cast<const uint8_t*>(row);
        float cut_pa;
        __builtin_memcpy(&cut_pa, raw + cut_offset, sizeof(cut_pa));
        const uint8_t hard = raw[hard_offset];
        if (!isfinite_f(cut_pa) || cut_pa < 0.0f || hard > 1u) continue;

        // The canonical material key is the row's first string.
        uintptr_t key_fields[2];
        __builtin_memcpy(key_fields, raw, sizeof(key_fields));
        const auto [key, length] = key_fields;
        if (!key || !length || length >= UINTPTR_MAX - key) continue;
        if (key == row + key_inline_offset) {
            if (length >= key_inline_size) continue;
        } else {
            uintptr_t key_capacity;
            __builtin_memcpy(&key_capacity, raw + key_inline_offset, sizeof(key_capacity));
            if (key_capacity < length || key_capacity >= UINTPTR_MAX - key
                || (key < cap && key + key_capacity + 1u > begin)
                || !readable(key, length + 1u)) continue;
        }
        const auto* name = reinterpret_cast<const char*>(key);
        if (!name[0] || name[length] != '\0' || (length == 7u && cstr_eq(name, "asphalt"))
            || (length == 8u && cstr_eq(name, "concrete"))) continue;
        table.cut_pa[i] = hard != 0u ? maxf(kMaxDiggableSoilCutPa, cut_pa) : cut_pa;
    }
    return table;
}

inline float cut_matching_terrain_layers(float (&layers)[4], uint32_t flags, uint32_t material, float max_depth) {
    if (!isfinite_f(max_depth) || max_depth <= 0.0f || material >= kGroundMaterialSlots) return 0.0f;
    for (float height : layers) {
        if (!isfinite_f(height) || height < 0.0f) return 0.0f;
    }

    float remaining = max_depth;
    float removed = 0.0f;
    for (int layer = 3; layer >= 0 && remaining > 1e-5f; --layer) {
        float& height = layers[layer];
        if (height == 0.0f) continue;
        const uint32_t id = (flags >> (static_cast<uint32_t>(layer) * 8u)) & 0x1Fu;
        if (id != material) break;
        const float take = minf(height, remaining);
        height -= take;
        remaining -= take;
        removed += take;
    }
    return removed;
}

} // namespace dt_vf
