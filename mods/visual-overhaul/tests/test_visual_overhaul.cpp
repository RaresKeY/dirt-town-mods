// Host ASan+UBSan unit tests for Dirt Town Visual Overhaul (vo_core + geo_bake).

#include "geo_bake.h"
#include "vo_core.h"
#include "vo_switch_trace.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace dt_vo;

namespace {

int g_failures = 0;

#define EXPECT_TRUE(cond) do { \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

#define EXPECT_EQ(a, b) do { \
    auto _a = (a); auto _b = (b); \
    if (!(_a == _b)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s != %s\n", __FILE__, __LINE__, #a, #b); \
        ++g_failures; \
    } \
} while (0)

#define EXPECT_NEAR(a, b, eps) do { \
    double _a = static_cast<double>(a); double _b = static_cast<double>(b); \
    if (std::fabs(_a - _b) > (eps)) { \
        std::fprintf(stderr, "FAIL %s:%d: |%.6f - %.6f| > %.6f\n", __FILE__, __LINE__, _a, _b, (double)(eps)); \
        ++g_failures; \
    } \
} while (0)

void push_u32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

struct PsvResEntry {
    uint32_t rtype, space, lo, hi;
};

std::vector<uint8_t> make_dxbc_psv0(const std::vector<PsvResEntry>& entries) {
    std::vector<uint8_t> psv;
    constexpr uint32_t info_size = 24u;
    push_u32(psv, info_size);
    for (uint32_t i = 0; i < info_size; ++i)
        psv.push_back(0u);
    push_u32(psv, static_cast<uint32_t>(entries.size()));
    push_u32(psv, 24u);
    for (const auto& e : entries) {
        push_u32(psv, e.rtype);
        push_u32(psv, e.space);
        push_u32(psv, e.lo);
        push_u32(psv, e.hi);
        push_u32(psv, 0u);
        push_u32(psv, 0u);
    }

    std::vector<uint8_t> dxbc;
    dxbc.insert(dxbc.end(), {'D', 'X', 'B', 'C'});
    for (int i = 0; i < 16; ++i) dxbc.push_back(0u);
    push_u32(dxbc, 1u);
    const uint32_t part_off = 36u;
    const uint32_t total = part_off + 8u + static_cast<uint32_t>(psv.size());
    push_u32(dxbc, total);
    push_u32(dxbc, 1u);
    push_u32(dxbc, part_off);
    dxbc.insert(dxbc.end(), {'P', 'S', 'V', '0'});
    push_u32(dxbc, static_cast<uint32_t>(psv.size()));
    dxbc.insert(dxbc.end(), psv.begin(), psv.end());
    return dxbc;
}

struct IsgElem {
    const char* name;
    uint32_t sem_idx;
    uint32_t sys_val;
    uint32_t comp_type;
};

std::vector<uint8_t> make_dxbc_isg(const std::vector<IsgElem>& elems, bool isg1) {
    const uint32_t stride = isg1 ? 32u : 24u;
    std::vector<uint8_t> part;
    push_u32(part, static_cast<uint32_t>(elems.size()));
    push_u32(part, 8u);
    const uint32_t strings_base = 8u + static_cast<uint32_t>(elems.size()) * stride;

    std::vector<uint8_t> strtab;
    std::vector<uint32_t> name_offs;
    for (const auto& e : elems) {
        name_offs.push_back(strings_base + static_cast<uint32_t>(strtab.size()));
        for (const char* p = e.name; *p; ++p)
            strtab.push_back(static_cast<uint8_t>(*p));
        strtab.push_back(0u);
    }

    for (size_t i = 0; i < elems.size(); ++i) {
        const auto& e = elems[i];
        if (isg1) push_u32(part, 0u);
        push_u32(part, name_offs[i]);
        push_u32(part, e.sem_idx);
        push_u32(part, e.sys_val);
        push_u32(part, e.comp_type);
        push_u32(part, static_cast<uint32_t>(i));
        push_u32(part, 0x0F0Fu);
        if (isg1) push_u32(part, 0u);
    }
    part.insert(part.end(), strtab.begin(), strtab.end());

    std::vector<uint8_t> dxbc;
    dxbc.insert(dxbc.end(), {'D', 'X', 'B', 'C'});
    for (int i = 0; i < 16; ++i) dxbc.push_back(0u);
    push_u32(dxbc, 1u);
    const uint32_t part_off = 36u;
    const uint32_t total = part_off + 8u + static_cast<uint32_t>(part.size());
    push_u32(dxbc, total);
    push_u32(dxbc, 1u);
    push_u32(dxbc, part_off);
    if (isg1)
        dxbc.insert(dxbc.end(), {'I', 'S', 'G', '1'});
    else
        dxbc.insert(dxbc.end(), {'I', 'S', 'G', 'N'});
    push_u32(dxbc, static_cast<uint32_t>(part.size()));
    dxbc.insert(dxbc.end(), part.begin(), part.end());
    return dxbc;
}

int g_alloc_count = 0;
int g_free_count = 0;

void* test_alloc(size_t bytes) {
    ++g_alloc_count;
    return std::malloc(bytes);
}

void test_free(void* ptr) {
    if (ptr) {
        ++g_free_count;
        std::free(ptr);
    }
}

void push_digm_vert(std::vector<uint8_t>& vb, float px, float py, float pz,
                    float nx, float ny, float nz,
                    uint8_t r = 200, uint8_t g = 180, uint8_t b = 40, uint8_t a = 255) {
    auto emit_f = [&](float f) {
        uint8_t raw[4];
        std::memcpy(raw, &f, 4);
        vb.insert(vb.end(), raw, raw + 4);
    };
    emit_f(px); emit_f(py); emit_f(pz);
    emit_f(nx); emit_f(ny); emit_f(nz);
    vb.push_back(r); vb.push_back(g); vb.push_back(b); vb.push_back(a);
}

bool always_exists(const char*, void*) { return true; }

bool match_in_list(const char* path, void* ctx) {
    const auto* allowed = static_cast<const std::vector<std::string>*>(ctx);
    for (const auto& s : *allowed) {
        if (s == path)
            return true;
    }
    return false;
}

void test_presets_and_visual_params() {
    VisualConfig cfg{};
    default_config(cfg);
    EXPECT_EQ(detect_preset(cfg), preset_full_heavy);
    EXPECT_TRUE(any_atlas_category_active(cfg));
    EXPECT_TRUE(is_geo_bake_active(cfg));
    EXPECT_TRUE(!is_grass_hidden_active(cfg));

    VisualParams vp = build_visual_params(cfg);
    EXPECT_NEAR(vp.master_enable, 1.0f, 1e-6);
    EXPECT_NEAR(vp.wear_strength, 1.0f, 1e-6);
    EXPECT_NEAR(vp.glass_strength, 1.0f, 1e-6);
    EXPECT_NEAR(vp.pbr_relight, 1.0f, 1e-6);
    EXPECT_NEAR(vp.world_strength, 1.0f, 1e-6);
    EXPECT_NEAR(vp.outline_interior, 0.45f, 1e-6);
    EXPECT_NEAR(vp.spec_strength, 1.0f, 1e-6);
    EXPECT_NEAR(vp.grass_strength, 1.0f, 1e-6);

    // Clean 1K (Light): clean vehicles (no GeoVert8), 1K world, v5 grass, GTAO off, wear off, glass off, stock outline.
    apply_preset(cfg, preset_clean_1k);
    EXPECT_EQ(detect_preset(cfg), preset_clean_1k);
    EXPECT_EQ(cfg.vehicles, veh_clean);
    EXPECT_EQ(cfg.gtao_mode, gtao_off);
    EXPECT_EQ(cfg.wear_mode, wear_off);
    EXPECT_EQ(cfg.glass_enable, 0u);
    EXPECT_EQ(cfg.outline_mode, outline_stock);
    EXPECT_TRUE(any_atlas_category_active(cfg));
    EXPECT_TRUE(!is_geo_bake_active(cfg));
    vp = build_visual_params(cfg);
    EXPECT_NEAR(vp.pbr_relight, 1.0f, 1e-6);
    EXPECT_NEAR(vp.wear_strength, 0.0f, 1e-6);
    EXPECT_NEAR(vp.glass_strength, 0.0f, 1e-6);
    EXPECT_NEAR(vp.outline_interior, 1.0f, 1e-6);
    EXPECT_NEAR(vp.grass_strength, 1.0f, 1e-6);

    // Clean 1K forces glass_strength == 0.0f even if glass_enable == 1 (Law 8: optical glass is Heavy-only).
    cfg.glass_enable = 1u;
    vp = build_visual_params(cfg);
    EXPECT_NEAR(vp.glass_strength, 0.0f, 1e-6);
    cfg.vehicles = veh_heavy;
    vp = build_visual_params(cfg);
    EXPECT_NEAR(vp.glass_strength, 1.0f, 1e-6);

    // Target Look: heavy vehicles + 1K world + v5 grass + GTAO High.
    apply_preset(cfg, preset_target_look);
    EXPECT_EQ(detect_preset(cfg), preset_target_look);
    EXPECT_EQ(cfg.gtao_mode, gtao_high);
    EXPECT_EQ(resolve_gtao_mode(cfg, 0u), gtao_high);

    // Vehicles + AO: heavy vehicles + stock world/particles/foliage/grass + GTAO Auto.
    apply_preset(cfg, preset_vehicles_ao);
    EXPECT_EQ(detect_preset(cfg), preset_vehicles_ao);
    EXPECT_TRUE(any_atlas_category_active(cfg));
    vp = build_visual_params(cfg);
    EXPECT_NEAR(vp.pbr_relight, 1.0f, 1e-6);
    EXPECT_NEAR(vp.world_strength, 0.0f, 1e-6);
    EXPECT_NEAR(vp.grass_strength, 0.0f, 1e-6);

    // Procedural (0 VRAM): zero atlas VRAM + zero GTAO + zero GeoVert8!
    apply_preset(cfg, preset_procedural);
    EXPECT_EQ(detect_preset(cfg), preset_procedural);
    EXPECT_TRUE(!any_atlas_category_active(cfg));
    EXPECT_TRUE(!is_geo_bake_active(cfg));
    EXPECT_TRUE(!is_grass_hidden_active(cfg));
    EXPECT_EQ(resolve_gtao_mode(cfg, 3u), gtao_off);
    vp = build_visual_params(cfg);
    EXPECT_NEAR(vp.pbr_relight, 0.0f, 1e-6);
    EXPECT_NEAR(vp.world_strength, 0.0f, 1e-6);
    EXPECT_NEAR(vp.grass_strength, 0.0f, 1e-6);

    // Performance (No Grass): zero atlas VRAM + zero GTAO + Grass Hidden!
    apply_preset(cfg, preset_performance_no_grass);
    EXPECT_EQ(detect_preset(cfg), preset_performance_no_grass);
    EXPECT_TRUE(!any_atlas_category_active(cfg));
    EXPECT_TRUE(!is_geo_bake_active(cfg));
    EXPECT_TRUE(is_grass_hidden_active(cfg));
    EXPECT_EQ(resolve_gtao_mode(cfg, 3u), gtao_off);

    // Stock (Off): master_enable=0, zero atlas, zero GTAO, grass hidden inactive!
    apply_preset(cfg, preset_off);
    EXPECT_EQ(detect_preset(cfg), preset_off);
    EXPECT_TRUE(!any_atlas_category_active(cfg));
    EXPECT_TRUE(!any_atlas_category_active(cfg, true)); // master_enable=0 overrides even external atlas
    EXPECT_TRUE(!is_grass_hidden_active(cfg));
    vp = build_visual_params(cfg);
    EXPECT_NEAR(vp.master_enable, 0.0f, 1e-6);
    EXPECT_NEAR(vp.wear_strength, 0.0f, 1e-6);
    EXPECT_NEAR(vp.pbr_relight, 0.0f, 1e-6);
    EXPECT_NEAR(vp.outline_interior, 1.0f, 1e-6);

    // Quality tier scaling + qs_ultra lock + resolve_gtao_mode + is_outline_polish_active
    default_config(cfg);
    EXPECT_EQ(resolve_gtao_mode(cfg, 0u), gtao_off);
    EXPECT_EQ(resolve_gtao_mode(cfg, 1u), gtao_fast);
    EXPECT_EQ(resolve_gtao_mode(cfg, 2u), gtao_fast);
    EXPECT_EQ(resolve_gtao_mode(cfg, 3u), gtao_high);
    EXPECT_TRUE(!is_outline_polish_active(cfg, 0u));
    EXPECT_TRUE(is_outline_polish_active(cfg, 1u));
    EXPECT_NEAR(resolve_contact_max_z(cfg, 0u), 0.0f, 1e-6);
    EXPECT_NEAR(resolve_contact_max_z(cfg, 2u), 56.0f, 1e-6);
    EXPECT_NEAR(resolve_contact_max_z(cfg, 3u), 72.0f, 1e-6);

    VisualParams vp_low = build_visual_params(cfg, 0u, default_look_distances(0u));
    EXPECT_NEAR(vp_low.hex_lod_far, 0.0f, 1e-6);
    EXPECT_NEAR(vp_low.outline_interior, 1.0f, 1e-6);
    EXPECT_NEAR(vp_low.world_fade_far, 110.0f, 1e-6);

    cfg.quality_scaling = qs_ultra;
    EXPECT_EQ(resolve_gtao_mode(cfg, 0u), gtao_high);
    EXPECT_TRUE(is_outline_polish_active(cfg, 0u));
    VisualParams vp_u = build_visual_params(cfg, 0u, default_look_distances(0u));
    EXPECT_NEAR(vp_u.hex_lod_far, 140.0f, 1e-6);
    EXPECT_NEAR(vp_u.outline_interior, 0.45f, 1e-6);

    // NaN / negative / >1.5 strength clamping + zero Pass D detection
    cfg.ao_strength = -2.0f;
    cfg.contact_strength = 0.0f;
    cfg.bounce_strength = std::nanf("");
    PostApplyStrengths ps = build_post_apply_strengths(cfg, 3u);
    EXPECT_NEAR(ps.ao_strength, 0.0f, 1e-6);
    EXPECT_NEAR(ps.contact_strength, 0.0f, 1e-6);
    EXPECT_NEAR(ps.bounce_strength, 0.0f, 1e-6);
    EXPECT_TRUE(!any_post_apply_strength_active(ps));
    cfg.spec_strength = 99.0f;
    EXPECT_NEAR(build_visual_params(cfg).spec_strength, 1.5f, 1e-6);
}

void test_shader_lanes_atlas_and_reload_logic() {
    VisualConfig cfg{};
    default_config(cfg);

    // Full Heavy -> shaders/ for all categories
    EXPECT_EQ(resolve_shader_lane(cfg, "mesh_vs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "mesh_fs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "terrain_fs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "clod_fs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "tree_fs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "grass_vs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "grass_fs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "grass_tuft_fs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "outline_fs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "scrub_vs"), lane_stock);

    // Clean 1K: vehicles (including skinned hoses) -> shaders_clean/, world/foliage/grass -> shaders/, outline -> Stock
    apply_preset(cfg, preset_clean_1k);
    EXPECT_EQ(resolve_shader_lane(cfg, "mesh_vs"), lane_clean);
    EXPECT_EQ(resolve_shader_lane(cfg, "part_fs"), lane_clean);
    EXPECT_EQ(resolve_shader_lane(cfg, "skin_tex_fs"), lane_clean);
    EXPECT_EQ(resolve_shader_lane(cfg, "skin_tex_fade_fs"), lane_clean);
    EXPECT_EQ(resolve_shader_lane(cfg, "terrain_fs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "grass_vs"), lane_heavy);
    EXPECT_EQ(resolve_shader_lane(cfg, "outline_fs"), lane_stock);

    // Grass Tileable 1K: grass_vs stays Stock, grass_fs & grass_tuft_fs go to shaders_clean/!
    cfg.grass = grass_tileable;
    EXPECT_EQ(resolve_shader_lane(cfg, "grass_vs"), lane_stock);
    EXPECT_EQ(resolve_shader_lane(cfg, "grass_fs"), lane_clean);
    EXPECT_EQ(resolve_shader_lane(cfg, "grass_tuft_fs"), lane_clean);

    // Procedural (0 VRAM): ONLY ground & particles -> shaders_procedural/
    apply_preset(cfg, preset_procedural);
    EXPECT_EQ(resolve_shader_lane(cfg, "terrain_fs"), lane_procedural);
    EXPECT_EQ(resolve_shader_lane(cfg, "rock_fs"), lane_procedural);
    EXPECT_EQ(resolve_shader_lane(cfg, "clod_fs"), lane_procedural);
    EXPECT_EQ(resolve_shader_lane(cfg, "dust_fs"), lane_procedural);
    EXPECT_EQ(resolve_shader_lane(cfg, "mesh_fs"), lane_stock);
    EXPECT_EQ(resolve_shader_lane(cfg, "tree_fs"), lane_stock);
    EXPECT_EQ(resolve_shader_lane(cfg, "grass_vs"), lane_stock);
    EXPECT_EQ(resolve_shader_lane(cfg, "grass_fs"), lane_stock);
    EXPECT_EQ(resolve_shader_lane(cfg, "outline_fs"), lane_stock);

    // Performance (No Grass): identical shader lanes to Procedural!
    VisualConfig perf{};
    apply_preset(perf, preset_performance_no_grass);
    EXPECT_TRUE(!needs_shader_reload(cfg, perf)); // Stock <-> Hidden = ZERO reload!
    EXPECT_TRUE(!needs_shader_reload(perf, cfg));

    // Switching grass_v5_blades <-> grass_tileable <-> grass_stock/hidden requires reload.
    VisualConfig a{}, b{};
    default_config(a);
    b = a;
    b.gtao_mode = gtao_off;
    b.wear_mode = wear_heavy;
    b.glass_enable = 0u;
    b.quality_scaling = qs_ultra;
    b.spec_strength = 0.5f;
    b.ao_strength = 1.5f;
    EXPECT_TRUE(!needs_shader_reload(a, b)); // All instant cb3/GTAO params!

    b = a; b.vehicles = veh_clean;
    EXPECT_TRUE(needs_shader_reload(a, b));
    b = a; b.ground = ground_procedural;
    EXPECT_TRUE(needs_shader_reload(a, b));
    b = a; b.particles = part_stock;
    EXPECT_TRUE(needs_shader_reload(a, b));
    b = a; b.foliage = foliage_stock;
    EXPECT_TRUE(needs_shader_reload(a, b));
    b = a; b.grass = grass_tileable;
    EXPECT_TRUE(needs_shader_reload(a, b));
    b = a; b.grass = grass_hidden;
    EXPECT_TRUE(needs_shader_reload(a, b)); // v5_blades -> hidden reloads off v5 blades!
    b = a; b.outline_mode = outline_stock;
    EXPECT_TRUE(needs_shader_reload(a, b));
    b = a; b.master_enable = 0u;
    EXPECT_TRUE(needs_shader_reload(a, b)); // Reloads back to stock & unloads atlas!
    EXPECT_TRUE(needs_shader_reload(a, a, -1, 0)); // External pack switch triggers reload!

    // Path resolution across lanes + external pack override precedence
    char out[kMaxPathLen];
    apply_preset(cfg, preset_clean_1k);
    cfg.grass = grass_tileable;
    EXPECT_TRUE(resolve_visual_shader_override(cfg, "C:/Game/mods/visual-overhaul", "C:/Game",
                                               nullptr, "shaders/mesh_fs.dxil",
                                               out, sizeof(out), always_exists, nullptr));
    EXPECT_TRUE(str_eq(out, "C:/Game/mods/visual-overhaul/shaders_clean/mesh_fs.dxil"));
    EXPECT_TRUE(!resolve_visual_shader_override(cfg, "C:/Game/mods/visual-overhaul", "C:/Game",
                                                nullptr, "shaders/grass_vs.dxil",
                                                out, sizeof(out), always_exists, nullptr));
    EXPECT_TRUE(resolve_visual_shader_override(cfg, "C:/Game/mods/visual-overhaul", "C:/Game",
                                               nullptr, "shaders/grass_fs.dxil",
                                               out, sizeof(out), always_exists, nullptr));
    EXPECT_TRUE(str_eq(out, "C:/Game/mods/visual-overhaul/shaders_clean/grass_fs.dxil"));

    // External pack takes priority over built-in lanes when active
    ExternalPackList packs{};
    reset_external_packs(packs);
    ExternalPackEntry ep{};
    const char* ext_toml = "id = \"retro-pack\"\nname = \"Retro Pack\"\npriority = 90\n";
    EXPECT_TRUE(parse_external_pack_manifest(ext_toml, std::strlen(ext_toml), "retro-pack", ep));
    ep.has_shaders = 1u;
    ep.has_atlas = 1u;
    EXPECT_TRUE(add_external_pack(packs, ep));
    EXPECT_TRUE(select_external_pack(packs, "retro-pack"));
    EXPECT_TRUE(has_active_external_atlas(packs));

    std::vector<std::string> files = {
        "C:/Game/mods/retro-pack/shaders/terrain_fs.dxil",
        "C:/Game/mods/retro-pack/materials.dtmat",
        "C:/Game/mods/visual-overhaul/shaders/rock_fs.dxil",
    };
    EXPECT_TRUE(resolve_visual_shader_override(cfg, "C:/Game/mods/visual-overhaul", "C:/Game",
                                               &packs, "shaders/terrain_fs.dxil",
                                               out, sizeof(out), match_in_list, &files));
    EXPECT_TRUE(str_eq(out, "C:/Game/mods/retro-pack/shaders/terrain_fs.dxil"));
    // Shader not in external pack falls back to built-in lane!
    EXPECT_TRUE(resolve_visual_shader_override(cfg, "C:/Game/mods/visual-overhaul", "C:/Game",
                                               &packs, "shaders/rock_fs.dxil",
                                               out, sizeof(out), match_in_list, &files));
    EXPECT_TRUE(str_eq(out, "C:/Game/mods/visual-overhaul/shaders/rock_fs.dxil"));
    EXPECT_TRUE(resolve_visual_atlas_path("C:/Game/mods/visual-overhaul", "C:/Game", &packs,
                                          out, sizeof(out), match_in_list, &files));
    EXPECT_TRUE(str_eq(out, "C:/Game/mods/retro-pack/materials.dtmat"));

    // External pack under dt_mods/ (v0.5.0+ isolated loader layout)
    ExternalPackList dt_packs{};
    reset_external_packs(dt_packs);
    ExternalPackEntry dtp{};
    const char* dt_toml = "id = \"desert-pack\"\nname = \"Desert Pack\"\npriority = 80\n";
    EXPECT_TRUE(parse_external_pack_manifest(dt_toml, std::strlen(dt_toml), "desert-pack", dtp));
    dtp.has_shaders = 1u;
    dtp.has_atlas = 1u;
    dtp.in_dt_mods = 1u;
    EXPECT_TRUE(add_external_pack(dt_packs, dtp));
    EXPECT_TRUE(select_external_pack(dt_packs, "desert-pack"));
    std::vector<std::string> dt_files = {
        "C:/Game/dt_mods/desert-pack/shaders/terrain_fs.dxil",
        "C:/Game/dt_mods/desert-pack/materials.dtmat",
    };
    EXPECT_TRUE(resolve_visual_shader_override(cfg, "C:/Game/dt_mods/visual-overhaul", "C:/Game",
                                               &dt_packs, "shaders/terrain_fs.dxil",
                                               out, sizeof(out), match_in_list, &dt_files));
    EXPECT_TRUE(str_eq(out, "C:/Game/dt_mods/desert-pack/shaders/terrain_fs.dxil"));
    EXPECT_TRUE(resolve_visual_atlas_path("C:/Game/dt_mods/visual-overhaul", "C:/Game", &dt_packs,
                                          out, sizeof(out), match_in_list, &dt_files));
    EXPECT_TRUE(str_eq(out, "C:/Game/dt_mods/desert-pack/materials.dtmat"));

    // Skipped plugin dirs
    EXPECT_TRUE(is_skipped_plugin_dir("materials"));
    EXPECT_TRUE(is_skipped_plugin_dir("heavy-shaders"));
    EXPECT_TRUE(is_skipped_plugin_dir("vehicle-optimization"));
    EXPECT_TRUE(is_skipped_plugin_dir("visual-overhaul"));
    EXPECT_TRUE(!is_skipped_plugin_dir("retro-pack"));
}

void test_config_presets_and_migration() {
    // 1. Serialize & parse round-trip
    VisualConfig cfg{};
    default_config(cfg);
    cfg.vehicles = veh_clean;
    cfg.ground = ground_procedural;
    cfg.particles = part_stock;
    cfg.foliage = foliage_stock;
    cfg.grass = grass_hidden;
    cfg.gtao_mode = gtao_ultra;
    cfg.wear_mode = wear_subtle;
    cfg.glass_enable = 0u;
    cfg.outline_mode = outline_stock;
    cfg.quality_scaling = qs_ultra;
    cfg.spec_strength = 0.75f;
    cfg.ao_strength = 1.25f;
    cfg.contact_strength = 0.50f;
    cfg.bounce_strength = 1.50f;

    char buf[1280];
    const size_t n = serialize_visual_config(cfg, "retro-pack", buf, sizeof(buf));
    EXPECT_TRUE(n > 64u);

    VisualConfig parsed{};
    default_config(parsed);
    char ext_id[kMaxNameLen]{};
    EXPECT_TRUE(parse_visual_config(buf, n, parsed, ext_id, sizeof(ext_id)));
    EXPECT_TRUE(configs_equal(cfg, parsed));
    EXPECT_EQ(parsed.quality_scaling, qs_ultra);
    EXPECT_TRUE(str_eq(ext_id, "retro-pack"));

    // 2. Custom TOML user presets + env token matching
    UserPresetList ulist{};
    reset_user_presets(ulist);
    const char* p1_toml =
        "name = \"Clean Meadow\"\n"
        "description = \"Clean test\"\n"
        "[visual_overhaul]\n"
        "vehicles = \"clean\"\n"
        "grass = \"tileable\"\n"
        "gtao = \"fast\"\n";
    UserPreset up{};
    EXPECT_TRUE(parse_user_preset(p1_toml, std::strlen(p1_toml), "clean-meadow", up));
    EXPECT_TRUE(str_eq(up.id, "clean-meadow"));
    EXPECT_TRUE(str_eq(up.name, "Clean Meadow"));
    EXPECT_EQ(up.cfg.vehicles, veh_clean);
    EXPECT_EQ(up.cfg.grass, grass_tileable);
    EXPECT_EQ(up.cfg.gtao_mode, gtao_fast);
    EXPECT_TRUE(add_user_preset(ulist, up));
    EXPECT_EQ(find_user_preset_by_id(ulist, "CLEAN-MEADOW"), 0);
    EXPECT_EQ(find_matching_user_preset(ulist, up.cfg), 0);

    VisualConfig env_cfg{};
    default_config(env_cfg);
    EXPECT_TRUE(parse_visual_env_token("performance", 11u, env_cfg, &ulist));
    EXPECT_EQ(detect_preset(env_cfg), preset_performance_no_grass);
    EXPECT_TRUE(parse_visual_env_token("clean-meadow", 12u, env_cfg, &ulist));
    EXPECT_TRUE(configs_equal(env_cfg, up.cfg));
    EXPECT_TRUE(parse_visual_env_token("procedural", 10u, env_cfg, &ulist));
    EXPECT_EQ(detect_preset(env_cfg), preset_procedural);
    EXPECT_TRUE(parse_visual_env_token("clean_1k", 8u, env_cfg, &ulist));
    EXPECT_EQ(detect_preset(env_cfg), preset_clean_1k);
    EXPECT_TRUE(!parse_visual_env_token("bogus_preset", 12u, env_cfg, &ulist));

    // 3. One-way migration from dt_heavy_shaders.toml (including legacy world-without-grass)
    const char* legacy_heavy =
        "[heavy_shaders]\n"
        "master = true\n"
        "pbr_relight = true\n"
        "wear = \"heavy\"\n"
        "glass = true\n"
        "gtao = \"high\"\n"
        "world = \"ground_only\"\n"
        "outline = \"editorial\"\n"
        "ao_strength = 1.25\n";
    VisualConfig migrated{};
    EXPECT_TRUE(import_heavy_shaders_config(legacy_heavy, std::strlen(legacy_heavy), migrated));
    EXPECT_EQ(migrated.master_enable, 1u);
    EXPECT_EQ(migrated.vehicles, veh_heavy);
    EXPECT_EQ(migrated.ground, ground_pbr);
    EXPECT_EQ(migrated.particles, part_pbr);
    EXPECT_EQ(migrated.foliage, foliage_stock);
    EXPECT_EQ(migrated.grass, grass_stock); // legacy world=ground_only without grass -> stock!
    EXPECT_EQ(migrated.wear_mode, wear_heavy);
    EXPECT_EQ(migrated.gtao_mode, gtao_high);
    EXPECT_NEAR(migrated.ao_strength, 1.25f, 1e-6);

    // Heavy migration with pbr_relight = false but wear/glass still active keeps veh_heavy!
    const char* legacy_heavy_wear_only =
        "[heavy_shaders]\n"
        "master = true\n"
        "pbr_relight = false\n"
        "wear = \"subtle\"\n"
        "glass = false\n";
    EXPECT_TRUE(import_heavy_shaders_config(legacy_heavy_wear_only, std::strlen(legacy_heavy_wear_only), migrated));
    EXPECT_EQ(migrated.vehicles, veh_heavy);
    EXPECT_EQ(migrated.wear_mode, wear_subtle);

    const char* legacy_heavy_veh_off =
        "[heavy_shaders]\n"
        "master = true\n"
        "pbr_relight = false\n"
        "wear = \"off\"\n"
        "glass = false\n";
    EXPECT_TRUE(import_heavy_shaders_config(legacy_heavy_veh_off, std::strlen(legacy_heavy_veh_off), migrated));
    EXPECT_EQ(migrated.vehicles, veh_stock);

    // 4. One-way migration from dt_materials.toml (aliases + [enabled] external pack + legacy foliage->grass)
    const char* legacy_mat =
        "[toggles]\n"
        "terrain = \"shader\"\n"
        "vehicles = \"1k\"\n"
        "foliage = \"on\"\n"
        "particles = \"proc\"\n"
        "quality_scaling = \"ultra\"\n"
        "[enabled]\n"
        "\"materials\" = true\n"
        "\"retro-pack\" = true\n";
    char imported_ext[kMaxNameLen]{};
    EXPECT_TRUE(import_materials_config(legacy_mat, std::strlen(legacy_mat), migrated,
                                        imported_ext, sizeof(imported_ext)));
    EXPECT_EQ(migrated.master_enable, 1u);
    EXPECT_EQ(migrated.vehicles, veh_clean);
    EXPECT_EQ(migrated.ground, ground_procedural);
    EXPECT_EQ(migrated.particles, part_procedural);
    EXPECT_EQ(migrated.foliage, foliage_pbr);
    EXPECT_EQ(migrated.grass, grass_v5_blades); // inherited from foliage=on (1K PBR)
    EXPECT_EQ(migrated.gtao_mode, gtao_off);
    EXPECT_EQ(migrated.quality_scaling, qs_ultra);
    EXPECT_TRUE(str_eq(imported_ext, "retro-pack"));

    const char* legacy_mat_off =
        "[toggles]\n"
        "terrain = \"off\"\nvehicles = \"off\"\nfoliage = \"off\"\ngrass = \"off\"\nparticles = \"off\"\n";
    EXPECT_TRUE(import_materials_config(legacy_mat_off, std::strlen(legacy_mat_off), migrated));
    EXPECT_EQ(migrated.master_enable, 0u);
    EXPECT_EQ(detect_preset(migrated), preset_off);

    // 5. Resource status line formatting
    char status[160];
    format_resource_status_line({1u, 1u, 1u, 0u, 1u, grass_v5_blades}, status, sizeof(status));
    EXPECT_TRUE(str_eq(status, "Atlas: 1K BC7 | GTAO: Active | Grass: v5"));
    format_resource_status_line({1u, 0u, 0u, 0u, 0u, grass_hidden}, status, sizeof(status));
    EXPECT_TRUE(str_eq(status, "Atlas: Unloaded | GTAO: Off | Grass: Hidden"));
    format_resource_status_line({1u, 1u, 0u, 0u, 0u, grass_tileable}, status, sizeof(status));
    EXPECT_TRUE(str_eq(status, "Atlas: 1K RGBA8 | GTAO: Off | Grass: Tileable"));
    format_resource_status_line({0u, 0u, 0u, 0u, 0u, grass_hidden}, status, sizeof(status));
    EXPECT_TRUE(str_eq(status, "Atlas: Unloaded | GTAO: Off | Grass: Stock"));
}

void test_grass_vs_scrub_draw_skip_tracking() {
    // 1. Pending shader stem classification: grass_vs & grass_tuft_fs vs scrub_vs & grass_fs!
    bool uvs = false, ufs = false;
    uint8_t gvs = 0u, gtfs = 0u;

    classify_pending_grass_stem("grass_vs", uvs, gvs, ufs, gtfs);
    EXPECT_TRUE(uvs && gvs == 1u && !ufs);

    // Loading grass_fs right after grass_vs MUST NOT clear pending_grass_vs!
    classify_pending_grass_stem("grass_fs", uvs, gvs, ufs, gtfs);
    EXPECT_TRUE(!uvs && ufs && gtfs == 0u);

    // Loading scrub_vs clears pending_grass_vs to 0 (so scrub_vs + grass_fs is NEVER hidden!).
    classify_pending_grass_stem("scrub_vs", uvs, gvs, ufs, gtfs);
    EXPECT_TRUE(uvs && gvs == 0u && !ufs);

    // Loading grass_tuft_fs sets pending_grass_tuft_fs to 1.
    classify_pending_grass_stem("grass_tuft_fs", uvs, gvs, ufs, gtfs);
    EXPECT_TRUE(!uvs && ufs && gtfs == 1u);

    // Loading terrain_fs_sheet clears pending_grass_tuft_fs to 0.
    classify_pending_grass_stem("terrain_fs_sheet", uvs, gvs, ufs, gtfs);
    EXPECT_TRUE(!uvs && ufs && gtfs == 0u);

    // 2. PassBindTracker grass-vs-scrub draw-skip invariants
    PassBindTracker tracker{};
    tracker.clear();
    HandleMap<kGeoMapCap, MeshGeoBinding> geo_map{};
    geo_map.clear();

    void* pass1 = reinterpret_cast<void*>(0x1000);
    void* pass2 = reinterpret_cast<void*>(0x2000);
    void* dummy_vb = reinterpret_cast<void*>(0x9000);

    tracker.on_begin_render_pass(pass1);
    EXPECT_TRUE(!tracker.is_grass_bound(pass1));

    // Bind tracked grass_vs + grass_fs pipeline -> is_grass_bound == true
    tracker.on_bind_pipeline(pass1, 0u, 0u, 1u, geo_map, dummy_vb);
    EXPECT_TRUE(tracker.is_grass_bound(pass1));

    // Switch to scrub_vs + grass_fs pipeline (is_grass_pipeline == 0) -> is_grass_bound == false!
    tracker.on_bind_pipeline(pass1, 0u, 0u, 0u, geo_map, dummy_vb);
    EXPECT_TRUE(!tracker.is_grass_bound(pass1));

    // Bind grass_tuft_fs pipeline on pass1, vehicle pipeline on pass2 concurrently
    tracker.on_bind_pipeline(pass1, 0u, 0u, 1u, geo_map, dummy_vb);
    tracker.on_begin_render_pass(pass2);
    tracker.on_bind_pipeline(pass2, 2u, 0u, 0u, geo_map, dummy_vb);
    EXPECT_TRUE(tracker.is_grass_bound(pass1));
    EXPECT_TRUE(!tracker.is_grass_bound(pass2));

    // Re-beginning pass1 clears its grass state cleanly
    tracker.on_begin_render_pass(pass1);
    EXPECT_TRUE(!tracker.is_grass_bound(pass1));

    // 3. Multi-pass grass fast-state sync (0 -> 1 -> 2 -> 1 -> 0 + LRU eviction)
    void* fast_single = nullptr;
    uint32_t fast_count = 99u;
    tracker.sync_grass_fast_state(fast_single, fast_count);
    EXPECT_EQ(fast_count, 0u);
    EXPECT_TRUE(fast_single == nullptr);

    tracker.on_bind_pipeline(pass1, 0u, 0u, 1u, geo_map, dummy_vb);
    tracker.sync_grass_fast_state(fast_single, fast_count);
    EXPECT_EQ(fast_count, 1u);
    EXPECT_EQ(fast_single, pass1);

    tracker.on_bind_pipeline(pass2, 0u, 0u, 1u, geo_map, dummy_vb);
    tracker.sync_grass_fast_state(fast_single, fast_count);
    EXPECT_EQ(fast_count, 2u);
    EXPECT_TRUE(fast_single == nullptr);

    // Leaving grass on pass1 while pass2 stays grass MUST repopulate fast_single = pass2!
    tracker.on_bind_pipeline(pass1, 0u, 0u, 0u, geo_map, dummy_vb);
    tracker.sync_grass_fast_state(fast_single, fast_count);
    EXPECT_EQ(fast_count, 1u);
    EXPECT_EQ(fast_single, pass2);

    // Evicting pass2 via >8 newer passes must drop fast_count back to 0!
    for (uintptr_t k = 1; k <= kMaxTrackedPasses + 2u; ++k)
        tracker.on_begin_render_pass(reinterpret_cast<void*>(0x3000 + k * 0x100));
    tracker.sync_grass_fast_state(fast_single, fast_count);
    EXPECT_EQ(fast_count, 0u);
    EXPECT_TRUE(fast_single == nullptr);

    // 4. Slot-1 mesh_prims save/restore when standalone mesh_vs dummy_vopt_slot==1 clobbers slot 1
    void* pass3 = reinterpret_cast<void*>(0x5000);
    void* mesh_vb = reinterpret_cast<void*>(0xA000);
    void* prims_vb = reinterpret_cast<void*>(0xB000);
    tracker.on_begin_render_pass(pass3);
    tracker.on_bind_slot1_vb(pass3, prims_vb, 64u);
    GeoBindDecision d_mesh = tracker.on_bind_pipeline(pass3, 0u, 1u, 0u, geo_map, dummy_vb);
    EXPECT_TRUE(d_mesh.bind_dummy_vopt);
    EXPECT_EQ(d_mesh.dummy_vopt_slot, 1u);
    EXPECT_EQ(d_mesh.dummy_vopt_buffer, dummy_vb);
    EXPECT_TRUE(!d_mesh.restore_slot1);

    GeoBindDecision d_vb0 = tracker.on_bind_slot0_vb(pass3, mesh_vb, 0u, geo_map, dummy_vb);
    EXPECT_TRUE(!d_vb0.bind_geo);
    EXPECT_TRUE(d_vb0.bind_dummy_vopt);
    EXPECT_EQ(d_vb0.dummy_vopt_slot, 1u);

    // Switching to part_vs (dummy_vopt_slot==2) or stock pipeline MUST restore prims_vb on slot 1!
    GeoBindDecision d_part = tracker.on_bind_pipeline(pass3, 0u, 2u, 0u, geo_map, dummy_vb);
    EXPECT_TRUE(d_part.restore_slot1);
    EXPECT_EQ(d_part.restore_slot1_buffer, prims_vb);
    EXPECT_EQ(d_part.restore_slot1_offset, 64u);
    EXPECT_TRUE(d_part.bind_dummy_vopt);
    EXPECT_EQ(d_part.dummy_vopt_slot, 2u);

    // Subsequent bind should NOT spuriously restore slot 1 again
    GeoBindDecision d_next = tracker.on_bind_pipeline(pass3, 0u, 0u, 0u, geo_map, dummy_vb);
    EXPECT_TRUE(!d_next.restore_slot1);
}

void test_psv0_isg1_and_dtmat() {
    // PSV0 reflection
    auto psv_dxbc = make_dxbc_psv0({
        {1u, 2u, 0u, 2u}, // 3 samplers in space2
        {2u, 3u, 0u, 3u}, // 4 cbuffers in space3 (cb0..cb3)
    });
    Psv0Resources psv{};
    EXPECT_TRUE(parse_dxil_psv0_resources(psv_dxbc.data(), psv_dxbc.size(), psv));
    EXPECT_EQ(psv.space2_samplers, 3u);
    EXPECT_EQ(psv.space3_cbuffers, 4u);
    uint32_t extra = 0u;
    EXPECT_TRUE(is_supported_extra_samplers(1u, 3u, extra));
    EXPECT_EQ(extra, 2u);
    EXPECT_TRUE(is_supported_extra_samplers(0u, 3u, extra));
    EXPECT_EQ(extra, 3u);
    EXPECT_TRUE(!is_supported_extra_samplers(0u, 1u, extra));

    // ISG1: Heavy mesh_vs (7 inputs: TEXCOORD0..6) -> geo slot 2 + vopt slot 1
    std::vector<IsgElem> heavy_mesh_elems;
    for (uint32_t i = 0; i <= 6u; ++i)
        heavy_mesh_elems.push_back({"TEXCOORD", i, 0u, 3u});
    auto heavy_mesh_dxbc = make_dxbc_isg(heavy_mesh_elems, true);
    VsGeoLayout layout{};
    EXPECT_TRUE(detect_vs_geo_layout(heavy_mesh_dxbc.data(), heavy_mesh_dxbc.size(), layout));
    EXPECT_EQ(layout.geo_slot, 2u);
    EXPECT_EQ(layout.vopt_slot, 1u);

    // ISG1: Clean 1K mesh_vs (only TEXCOORD0..4 float, NO GeoVert8) -> geo=false, vopt_only=true (slot 1)!
    std::vector<IsgElem> clean_mesh_elems;
    for (uint32_t i = 0; i <= 4u; ++i)
        clean_mesh_elems.push_back({"TEXCOORD", i, 0u, 3u});
    auto clean_mesh_dxbc = make_dxbc_isg(clean_mesh_elems, true);
    EXPECT_TRUE(!detect_vs_geo_layout(clean_mesh_dxbc.data(), clean_mesh_dxbc.size(), layout));
    EXPECT_TRUE(detect_vs_vopt_only_layout(clean_mesh_dxbc.data(), clean_mesh_dxbc.size(), layout));
    EXPECT_EQ(layout.geo_slot, 0u);
    EXPECT_EQ(layout.vopt_slot, 1u);
    EXPECT_EQ(layout.vopt_uv_loc, 3u);
    EXPECT_EQ(layout.vopt_tan_loc, 4u);

    // Extend Clean 1K mesh_vs standalone (no vehicle-optimization) adds slot 1; with vehicle-optimization returns false.
    {
        SdlVertexBufferDesc m_src_vbs[1] = {{0u, 28u, 0u, 0u}};
        SdlVertexAttribute m_src_attrs[3] = {{0u, 0u, 1u, 0u}, {1u, 0u, 1u, 12u}, {2u, 0u, 20u, 24u}};
        SdlVertexBufferDesc m_dst_vbs[kMaxPipelineVbs]{};
        SdlVertexAttribute m_dst_attrs[kMaxPipelineAttrs]{};
        uint32_t m_nvb = 0u, m_nattr = 0u;
        EXPECT_TRUE(!extend_vertex_input_state_geo(m_src_vbs, 1u, m_src_attrs, 3u, layout, false,
                                                   m_dst_vbs, m_nvb, m_dst_attrs, m_nattr));
        EXPECT_TRUE(extend_vertex_input_state_geo(m_src_vbs, 1u, m_src_attrs, 3u, layout, true,
                                                  m_dst_vbs, m_nvb, m_dst_attrs, m_nattr));
        EXPECT_EQ(m_nvb, 2u);
        EXPECT_EQ(m_nattr, 5u);
        EXPECT_EQ(m_dst_vbs[1].slot, 1u);
    }

    // ISG1: Clean 1K part_vs (SV_InstanceID + TEXCOORD0..5, TEXCOORD3=uint, 4/5=float) -> vopt_only slot 2!
    std::vector<IsgElem> clean_part_elems;
    clean_part_elems.push_back({"TEXCOORD", 0u, 0u, 3u});
    clean_part_elems.push_back({"TEXCOORD", 1u, 0u, 3u});
    clean_part_elems.push_back({"TEXCOORD", 2u, 0u, 3u});
    clean_part_elems.push_back({"TEXCOORD", 3u, 0u, 1u});
    clean_part_elems.push_back({"SV_InstanceID", 0u, 8u, 1u});
    clean_part_elems.push_back({"TEXCOORD", 4u, 0u, 3u});
    clean_part_elems.push_back({"TEXCOORD", 5u, 0u, 3u});
    auto clean_part_dxbc = make_dxbc_isg(clean_part_elems, true);
    EXPECT_TRUE(!detect_vs_geo_layout(clean_part_dxbc.data(), clean_part_dxbc.size(), layout));
    EXPECT_TRUE(detect_vs_vopt_only_layout(clean_part_dxbc.data(), clean_part_dxbc.size(), layout));
    EXPECT_EQ(layout.geo_slot, 0u);
    EXPECT_EQ(layout.vopt_slot, 2u);
    EXPECT_EQ(layout.vopt_uv_loc, 4u);
    EXPECT_EQ(layout.vopt_tan_loc, 5u);

    // ISG1: Stock skin_vs (TEXCOORD3=uint, TEXCOORD4=float) MUST NOT false-match Clean 1K mesh_vs!
    std::vector<IsgElem> skin_elems = {
        {"TEXCOORD", 0u, 0u, 3u}, {"TEXCOORD", 1u, 0u, 3u}, {"TEXCOORD", 2u, 0u, 3u},
        {"TEXCOORD", 3u, 0u, 1u}, {"TEXCOORD", 4u, 0u, 3u},
    };
    auto skin_dxbc = make_dxbc_isg(skin_elems, true);
    EXPECT_TRUE(!detect_vs_vopt_only_layout(skin_dxbc.data(), skin_dxbc.size(), layout));
    EXPECT_TRUE(!detect_vs_vopt_only_layout(heavy_mesh_dxbc.data(), heavy_mesh_dxbc.size(), layout));

    // ISG1: Heavy part_vs (SV_InstanceID + TEXCOORD0..7) -> geo slot 3 + vopt slot 2
    std::vector<IsgElem> heavy_part_elems;
    heavy_part_elems.push_back({"SV_InstanceID", 0u, 8u, 1u});
    for (uint32_t i = 0; i <= 7u; ++i)
        heavy_part_elems.push_back({"TEXCOORD", i, 0u, 3u});
    auto heavy_part_dxbc = make_dxbc_isg(heavy_part_elems, true);
    EXPECT_TRUE(detect_vs_geo_layout(heavy_part_dxbc.data(), heavy_part_dxbc.size(), layout));
    EXPECT_EQ(layout.geo_slot, 3u);
    EXPECT_EQ(layout.vopt_slot, 2u);

    SdlVertexBufferDesc src_vbs[2] = {{0u, 28u, 0u, 0u}, {1u, 64u, 1u, 1u}};
    SdlVertexAttribute src_attrs[3] = {{0u, 0u, 1u, 0u}, {1u, 0u, 1u, 12u}, {2u, 0u, 20u, 24u}};
    SdlVertexBufferDesc dst_vbs[kMaxPipelineVbs]{};
    SdlVertexAttribute dst_attrs[kMaxPipelineAttrs]{};
    uint32_t nvb = 0u, nattr = 0u;
    EXPECT_TRUE(extend_vertex_input_state_geo(src_vbs, 2u, src_attrs, 3u, layout, true, dst_vbs, nvb, dst_attrs, nattr));
    EXPECT_EQ(nvb, 4u);
    EXPECT_EQ(nattr, 7u);

    // DtMatHeader v1 (RGBA8) & v2 (BC7)
    DtMatHeader h1{kDtMatMagic, kDtMatVersionRgba8, 16u, 16u, 16u, 5u, 2u, 0u};
    uint32_t one_layer_v1 = (16*16 + 8*8 + 4*4 + 2*2 + 1*1) * 4u;
    h1.data_bytes = one_layer_v1 * 16u * 2u;
    uint32_t arr_b = 0u;
    EXPECT_TRUE(validate_dtmat_header(h1, arr_b));
    EXPECT_EQ(arr_b, one_layer_v1 * 16u);

    DtMatHeader h2{kDtMatMagic, kDtMatVersionBc7, 16u, 16u, 24u, 5u, 2u, 0u};
    uint32_t one_layer_v2 = (4*4 + 2*2 + 1*1 + 1*1 + 1*1) * 16u;
    h2.data_bytes = one_layer_v2 * 24u * 2u;
    EXPECT_TRUE(validate_dtmat_header(h2, arr_b));
    EXPECT_EQ(arr_b, one_layer_v2 * 24u);
    EXPECT_EQ(dtmat_transfer_stride_texels(2u, kDtMatVersionBc7), 4u);
    EXPECT_EQ(dtmat_transfer_stride_texels(2u, kDtMatVersionRgba8), 2u);
}

void test_geo_bake_and_utf8_and_blue_noise() {
    // Simple split-normal unit cube (24 verts, 12 tris) -> verifies 3-face corners + convex ridges + leak-free scratch/cache!
    std::vector<uint8_t> vb;
    std::vector<uint32_t> ib;
    struct FaceDef {
        float n[3];
        float v[4][3];
    };
    const FaceDef faces[6] = {
        {{ 1, 0, 0}, {{1,0,0}, {1,1,0}, {1,1,1}, {1,0,1}}},
        {{-1, 0, 0}, {{0,0,1}, {0,1,1}, {0,1,0}, {0,0,0}}},
        {{ 0, 1, 0}, {{0,1,0}, {0,1,1}, {1,1,1}, {1,1,0}}},
        {{ 0,-1, 0}, {{0,0,1}, {0,0,0}, {1,0,0}, {1,0,1}}},
        {{ 0, 0, 1}, {{0,0,1}, {1,0,1}, {1,1,1}, {0,1,1}}},
        {{ 0, 0,-1}, {{1,0,0}, {0,0,0}, {0,1,0}, {1,1,0}}},
    };
    for (int f = 0; f < 6; ++f) {
        uint32_t base = static_cast<uint32_t>(vb.size() / 28u);
        for (int k = 0; k < 4; ++k) {
            push_digm_vert(vb, faces[f].v[k][0], faces[f].v[k][1], faces[f].v[k][2],
                           faces[f].n[0], faces[f].n[1], faces[f].n[2]);
        }
        ib.push_back(base + 0); ib.push_back(base + 1); ib.push_back(base + 2);
        ib.push_back(base + 0); ib.push_back(base + 2); ib.push_back(base + 3);
    }

    g_alloc_count = 0;
    g_free_count = 0;
    GeoBakeScratch scratch{};
    GeoBakeCache cache{};
    std::vector<GeoVert8> out(24u);
    EXPECT_TRUE(bake_mesh_geometry(vb.data(), 24u, ib.data(), static_cast<uint32_t>(ib.size()),
                                   out.data(), &test_alloc, &test_free, &scratch));
    for (uint32_t i = 0; i < 24u; ++i) {
        EXPECT_EQ(out[i].has_geo, 127);
        EXPECT_TRUE(out[i].convexity_inward > 120u);
        EXPECT_TRUE(out[i].corner_3face > 200u);
    }
    const uint64_t hvb = geo_content_hash64(vb.data(), vb.size());
    const uint64_t hib = geo_content_hash64(ib.data(), ib.size() * 4u);
    EXPECT_TRUE(cache.insert_copy(hvb, hib, 24u, static_cast<uint32_t>(ib.size()),
                                  out.data(), static_cast<uint32_t>(out.size() * sizeof(GeoVert8)),
                                  &test_alloc, &test_free));
    const GeoVert8* hit = cache.lookup(hvb, hib, 24u, static_cast<uint32_t>(ib.size()));
    EXPECT_TRUE(hit != nullptr);
    EXPECT_EQ(std::memcmp(hit, out.data(), out.size() * sizeof(GeoVert8)), 0);
    scratch.release(&test_free);
    cache.clear(&test_free);
    EXPECT_EQ(g_alloc_count, g_free_count);

    // UTF-8 <-> UTF-16 round-trip (ASCII + BMP + 4-byte emoji surrogate pair)
    const char* u8 = "C:/Games/Dirt\xC3\xA9/\xF0\x9F\x9A\x9C/mod.toml";
    char16_t wbuf[128]{};
    char back[128]{};
    EXPECT_TRUE(utf8_to_wide(u8, wbuf, 128u));
    EXPECT_TRUE(wide_to_utf8(wbuf, back, 128u));
    EXPECT_TRUE(str_eq(u8, back));
    // Reject invalid overlong UTF-8
    const char bad_u8[] = "\xC0\xAF";
    EXPECT_TRUE(!utf8_to_wide(bad_u8, wbuf, 128u));

    // Blue noise 64x64 LUT sanity
    std::vector<uint8_t> bn(64u * 64u * 4u, 0u);
    generate_blue_noise_64x64_rgba8(bn.data(), bn.size());
    EXPECT_EQ(bn[3], 255u);
    EXPECT_TRUE(bn[0] != bn[4] || bn[1] != bn[5]);

    // ViewProj extraction
    float vcb[80]{};
    // Identity view (cols 0..3 at vcb[48..63]), simple perspective VP at vcb[0..15]
    vcb[0] = 1.5f; vcb[5] = 2.0f; vcb[10] = -1.0f; vcb[11] = -1.0f;
    vcb[48] = 1.0f; vcb[53] = 1.0f; vcb[58] = 1.0f; vcb[63] = 1.0f;
    vcb[72] = 0.0f; vcb[73] = 1.0f; vcb[74] = 0.0f;
    GtaoCameraParams cam = extract_view_proj_params(vcb);
    EXPECT_TRUE(cam.valid);
    EXPECT_NEAR(cam.p00, 1.5f, 1e-5);
    EXPECT_NEAR(cam.p11, 2.0f, 1e-5);
    EXPECT_NEAR(cam.sun_view[1], 1.0f, 1e-5);

    // HandleMap insert/lookup/remove with backward-shift deletion
    HandleMap<16u, uint32_t> hmap{};
    hmap.clear();
    for (uintptr_t i = 1; i <= 12; ++i)
        EXPECT_TRUE(hmap.insert(reinterpret_cast<void*>(i * 16u), static_cast<uint32_t>(i * 10u)));
    for (uintptr_t i = 2; i <= 12; i += 2) {
        uint32_t rem = 0u;
        EXPECT_TRUE(hmap.remove(reinterpret_cast<void*>(i * 16u), &rem));
        EXPECT_EQ(rem, static_cast<uint32_t>(i * 10u));
    }
    for (uintptr_t i = 1; i <= 12; i += 2) {
        uint32_t got = 0u;
        EXPECT_TRUE(hmap.lookup(reinterpret_cast<void*>(i * 16u), got));
        EXPECT_EQ(got, static_cast<uint32_t>(i * 10u));
    }
}

void test_preset_switch_trace() {
    PresetSwitchTrace trace;
    EXPECT_TRUE(!trace.begin(false, 1000u, 1000000u, preset_procedural, preset_full_heavy, true, false));
    EXPECT_TRUE(!trace.begin(true, 1000u, 0u, preset_procedural, preset_full_heavy, true, false));
    EXPECT_EQ(trace.requests, 0u);
    EXPECT_TRUE(trace.begin(true, 1000u, 1000000u, preset_procedural, preset_full_heavy, true, false));
    trace.config_saved(6000u);
    EXPECT_TRUE(!trace.first_scene(10000u)); // A requested reload has not happened yet.
    trace.mark(SwitchPhase::queued, 11000u);
    trace.mark(SwitchPhase::gpu_wait, 31000u);
    trace.mark(SwitchPhase::atlas, 41000u);
    trace.mark(SwitchPhase::geometry, 3041000u); // Keep a three-second cold bake; do not discard it.
    trace.mark(SwitchPhase::shaders, 3241000u);
    trace.mark(SwitchPhase::cleanup, 3241100u);
    trace.reloaded(true, 3241100u);
    EXPECT_TRUE(trace.active && trace.reload_complete);
    EXPECT_TRUE(trace.first_scene(3257766u));
    EXPECT_TRUE(!trace.first_scene(3270000u)); // Exactly one result for this request.
    EXPECT_EQ(trace.outcome, SwitchOutcome::first_scene);
    EXPECT_EQ(trace.config_us, 5000u);
    EXPECT_EQ(trace.scene_us, 16666u);
    EXPECT_EQ(trace.total_us, 3256766u);
    EXPECT_EQ(trace.phases[static_cast<size_t>(SwitchPhase::geometry)], 3000000u);
    SwitchResources resources{33u, 1u, 1u, 12u, 0u, 5u, 3u};
    char line[768];
    format_switch_result(line, trace, resources);
    EXPECT_TRUE(std::strstr(line, "outcome=first_scene") != nullptr);
    EXPECT_TRUE(std::strstr(line, "geometry_us=3000000") != nullptr);
    EXPECT_TRUE(std::strstr(line, "total_us=3256766") != nullptr);
    EXPECT_TRUE(std::strstr(line, "atlas_present=1 atlas_real=1 geo_buffers=12 deferred_bytes=0 gtao_targets=5 quality=3") != nullptr);
    char short_line[8];
    format_switch_result(short_line, trace, resources);
    EXPECT_EQ(short_line[7], '\0');

    // A failed shader reload must never be reported as a successfully applied
    // first scene, even if later scene hooks keep running.
    EXPECT_TRUE(trace.begin(true, 4000000u, 1000000u, preset_full_heavy, preset_clean_1k, true, true));
    trace.mark(SwitchPhase::queued, 4001000u);
    trace.mark(SwitchPhase::gpu_wait, 4003000u);
    trace.reloaded(false, 4010000u);
    EXPECT_EQ(trace.outcome, SwitchOutcome::reload_failed);
    EXPECT_TRUE(!trace.active && !trace.first_scene(4020000u));
    EXPECT_EQ(trace.total_us, 10000u);
    format_switch_result(line, trace, resources);
    EXPECT_TRUE(std::strstr(line, "external=1 reload=1 outcome=reload_failed") != nullptr);

    // Instant cb3/draw-skip changes have no reload phases, but still measure
    // request-to-next-scene latency. Superseded requests get their own outcome.
    EXPECT_TRUE(trace.begin(true, 5000000u, 1000000u, preset_procedural, preset_performance_no_grass, false, false));
    trace.config_saved(5000100u);
    trace.mark(SwitchPhase::shaders, 5001000u);
    EXPECT_TRUE(trace.first_scene(5016000u));
    EXPECT_EQ(trace.total_us, 16000u);
    for (const auto phase : trace.phases) EXPECT_EQ(phase, 0u);
    EXPECT_TRUE(trace.begin(true, 6000000u, 1000000u, preset_full_heavy, preset_off, true, false));
    trace.finish(SwitchOutcome::superseded, 6005000u);
    EXPECT_EQ(trace.outcome, SwitchOutcome::superseded);
    EXPECT_TRUE(!trace.first_scene(6010000u));
    EXPECT_EQ(PresetSwitchTrace::elapsed_us(10u, 9u, 1000u), 0u);
    EXPECT_EQ(PresetSwitchTrace::elapsed_us(0u, 1u, 0u), 0u);
    EXPECT_EQ(PresetSwitchTrace::elapsed_us(0u, UINT64_MAX, 1u), 0xffffffffu);
    for (uint32_t i = trace.requests; i < PresetSwitchTrace::kMaxRequests; ++i) {
        EXPECT_TRUE(trace.begin(true, 7000000u, 1000000u, preset_off, preset_full_heavy, false, false));
        EXPECT_TRUE(trace.first_scene(7000001u));
    }
    EXPECT_TRUE(!trace.begin(true, 8000000u, 1000000u, preset_off, preset_full_heavy, false, false));
    EXPECT_EQ(trace.requests, PresetSwitchTrace::kMaxRequests);
}

} // namespace

int main() {
    test_preset_switch_trace();
    test_presets_and_visual_params();
    test_shader_lanes_atlas_and_reload_logic();
    test_config_presets_and_migration();
    test_grass_vs_scrub_draw_skip_tracking();
    test_psv0_isg1_and_dtmat();
    test_geo_bake_and_utf8_and_blue_noise();

    if (g_failures != 0) {
        std::fprintf(stderr, "FAILED with %d errors\n", g_failures);
        return 1;
    }
    std::printf("ALL VISUAL OVERHAUL C++ UNIT TESTS PASSED!\n");
    return 0;
}
