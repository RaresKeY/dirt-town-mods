#pragma once
/* Dirt Town Vehicle Framework — Multi-Zone Coloring & Paint System (vf_paint.h)
 *
 * Matches Dirt Town's paints.toml 9 named swatches + arbitrary custom sRGB colors across
 * up to 8 named paint areas per vehicle (chassis, rollcage, hood, arms, bucket, rims, etc.).
 * Persisted exclusively in framework sidecar state — NEVER writes unknown vehicle IDs into
 * vanilla player/paint.toml.
 */

#include "../../../sdk/dt_vehicle_framework_api.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kMaxPaintAreas = 8u;
constexpr uint32_t kStockSwatchCount = 9u;
constexpr uint32_t kDefaultPaintPanelPrice = 300u; /* Matches Dirt Town shop.toml [paint].panel */
constexpr uint32_t kDefaultPaintColorPrice = 200u; /* Matches Dirt Town shop.toml [paint].color */

struct PaintSwatch {
    const char* name;
    DtVfColorRgb rgb;
};

/* Matches Dirt Town artifacts/assets/pack/files/paints.toml 9 stock palette swatches. */
constexpr PaintSwatch kStockSwatches[kStockSwatchCount] = {
    {"White",  {0.92f, 0.92f, 0.90f}},
    {"Black",  {0.10f, 0.11f, 0.12f}},
    {"Red",    {0.78f, 0.14f, 0.12f}},
    {"Orange", {0.90f, 0.42f, 0.08f}},
    {"Yellow", {0.92f, 0.76f, 0.12f}},
    {"Green",  {0.18f, 0.56f, 0.24f}},
    {"Blue",   {0.15f, 0.40f, 0.78f}},
    {"Purple", {0.48f, 0.22f, 0.68f}},
    {"Pink",   {0.88f, 0.38f, 0.62f}},
};

struct PaintAreaDef {
    char name[24];
    DtVfColorRgb default_rgb;
};

struct PaintProfileDef {
    PaintAreaDef areas[kMaxPaintAreas];
    uint32_t area_count;

    bool add_area(const char* name, float r, float g, float b) {
        if (area_count >= kMaxPaintAreas) return false;
        auto& a = areas[area_count++];
        cstr_copy(a.name, sizeof(a.name), name);
        a.default_rgb = {clampf(r, 0.0f, 1.0f), clampf(g, 0.0f, 1.0f), clampf(b, 0.0f, 1.0f)};
        return true;
    }
};

struct PaintState {
    DtVfColorRgb colors[kMaxPaintAreas];
    uint32_t area_count;

    void reset_defaults(const PaintProfileDef& def) {
        area_count = (def.area_count <= kMaxPaintAreas) ? def.area_count : kMaxPaintAreas;
        for (uint32_t i = 0; i < kMaxPaintAreas; ++i) {
            colors[i] = (i < area_count) ? def.areas[i].default_rgb : DtVfColorRgb{0.8f, 0.8f, 0.8f};
        }
    }

    /* Matches Bend law Vf.paint_slot_bounds: invalid area index leaves palette completely untouched. */
    bool set_area_color(uint32_t area_idx, DtVfColorRgb rgb) {
        if (area_idx >= area_count || area_idx >= kMaxPaintAreas) return false;
        colors[area_idx].r = clampf(rgb.r, 0.0f, 1.0f);
        colors[area_idx].g = clampf(rgb.g, 0.0f, 1.0f);
        colors[area_idx].b = clampf(rgb.b, 0.0f, 1.0f);
        return true;
    }

    bool apply_swatch(uint32_t area_idx, uint32_t swatch_idx) {
        if (swatch_idx >= kStockSwatchCount) return false;
        return set_area_color(area_idx, kStockSwatches[swatch_idx].rgb);
    }

    DtVfColorRgb color_for_part(uint8_t paint_area) const {
        if (paint_area < area_count && paint_area < kMaxPaintAreas) {
            return colors[paint_area];
        }
        return {1.0f, 1.0f, 1.0f};
    }

    /* Exact credit cost for repainting a zone (0 if invalid area or already that color). */
    uint32_t quote_paint_cost(uint32_t area_idx, DtVfColorRgb target, bool is_custom_color) const {
        if (area_idx >= area_count || area_idx >= kMaxPaintAreas) return 0u;
        const float tr = clampf(target.r, 0.0f, 1.0f);
        const float tg = clampf(target.g, 0.0f, 1.0f);
        const float tb = clampf(target.b, 0.0f, 1.0f);
        const float diff = absf(colors[area_idx].r - tr) + absf(colors[area_idx].g - tg) + absf(colors[area_idx].b - tb);
        if (diff < 0.01f) return 0u;
        return is_custom_color ? kDefaultPaintColorPrice : kDefaultPaintPanelPrice;
    }

    /* Paid repaint with exact credit conservation (matches Bend law Vf.paint_credit_conservation). */
    bool purchase_area_color(uint32_t area_idx, DtVfColorRgb target, bool is_custom_color, double& io_credits) {
        if (area_idx >= area_count || area_idx >= kMaxPaintAreas) return false;
        if (!isfinite_d(io_credits) || io_credits < 0.0) return false;
        const uint32_t cost = quote_paint_cost(area_idx, target, is_custom_color);
        if (cost == 0u) return false;
        if (io_credits + 1e-6 < static_cast<double>(cost)) return false;
        io_credits -= static_cast<double>(cost);
        if (io_credits < 0.0) io_credits = 0.0;
        return set_area_color(area_idx, target);
    }
};

} // namespace dt_vf
