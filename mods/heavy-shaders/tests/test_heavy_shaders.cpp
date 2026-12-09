// Host ASan+UBSan unit tests for Dirt Town Heavy Shaders & Materials (heavy_core + geo_bake).

#include "geo_bake.h"
#include "heavy_core.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace dt_heavy;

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
    push_u32(dxbc, 1u); // version
    const uint32_t part_off = 36u;
    const uint32_t total = part_off + 8u + static_cast<uint32_t>(psv.size());
    push_u32(dxbc, total);
    push_u32(dxbc, 1u); // part_count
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
        if (isg1) push_u32(part, 0u); // stream
        push_u32(part, name_offs[i]);
        push_u32(part, e.sem_idx);
        push_u32(part, e.sys_val);
        push_u32(part, e.comp_type);
        push_u32(part, static_cast<uint32_t>(i)); // register
        push_u32(part, 0x0F0Fu); // mask/rw
        if (isg1) push_u32(part, 0u); // min_precision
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
                    float nx, float ny, float nz, uint8_t r = 200, uint8_t g = 180, uint8_t b = 40, uint8_t a = 255) {
    auto emit_f = [&](float f) {
        uint8_t raw[4];
        std::memcpy(raw, &f, 4);
        vb.insert(vb.end(), raw, raw + 4);
    };
    emit_f(px); emit_f(py); emit_f(pz);
    emit_f(nx); emit_f(ny); emit_f(nz);
    vb.push_back(r); vb.push_back(g); vb.push_back(b); vb.push_back(a);
}

void test_config_and_presets() {
    HeavyConfig cfg{};
    default_config(cfg);
    EXPECT_EQ(detect_preset(cfg), preset_full_heavy);
    HeavyParams hp = build_heavy_params(cfg);
    EXPECT_NEAR(hp.master_enable, 1.0f, 1e-6);
    EXPECT_NEAR(hp.wear_strength, 1.0f, 1e-6);
    EXPECT_NEAR(hp.glass_strength, 1.0f, 1e-6);
    EXPECT_NEAR(hp.pbr_relight, 1.0f, 1e-6);
    EXPECT_NEAR(hp.world_strength, 1.0f, 1e-6);
    EXPECT_NEAR(hp.outline_interior, 0.45f, 1e-6);
    EXPECT_NEAR(hp.spec_strength, 1.0f, 1e-6);
    EXPECT_NEAR(hp.grass_strength, 1.0f, 1e-6);
    EXPECT_EQ(cfg.grass_enable, 1u);

    apply_preset(cfg, preset_target_look);
    EXPECT_EQ(detect_preset(cfg), preset_target_look);
    EXPECT_EQ(cfg.world_mode, world_stock);
    EXPECT_EQ(cfg.grass_enable, 0u);
    EXPECT_EQ(cfg.gtao_mode, gtao_auto);
    hp = build_heavy_params(cfg);
    EXPECT_NEAR(hp.world_strength, 0.0f, 1e-6);
    EXPECT_NEAR(hp.grass_strength, 0.0f, 1e-6);
    EXPECT_NEAR(hp.outline_interior, 0.45f, 1e-6);

    apply_preset(cfg, preset_vehicles_ao);
    EXPECT_EQ(detect_preset(cfg), preset_vehicles_ao);
    EXPECT_EQ(cfg.world_mode, world_ground_only);
    EXPECT_EQ(cfg.grass_enable, 0u);
    EXPECT_EQ(cfg.gtao_mode, gtao_auto);

    apply_preset(cfg, preset_vehicles_only);
    EXPECT_EQ(detect_preset(cfg), preset_vehicles_only);
    EXPECT_EQ(cfg.gtao_mode, gtao_off);
    EXPECT_EQ(cfg.grass_enable, 0u);
    EXPECT_EQ(cfg.outline_mode, outline_stock);
    hp = build_heavy_params(cfg);
    EXPECT_NEAR(hp.outline_interior, 1.0f, 1e-6);

    apply_preset(cfg, preset_off);
    EXPECT_EQ(detect_preset(cfg), preset_off);
    hp = build_heavy_params(cfg);
    EXPECT_NEAR(hp.master_enable, 0.0f, 1e-6);
    EXPECT_NEAR(hp.wear_strength, 0.0f, 1e-6);
    EXPECT_NEAR(hp.pbr_relight, 0.0f, 1e-6);
    EXPECT_NEAR(hp.grass_strength, 0.0f, 1e-6);
    EXPECT_NEAR(hp.outline_interior, 1.0f, 1e-6);

    // Custom wear levels + grass off + tuning strengths + TOML round-trip
    apply_preset(cfg, preset_full_heavy);
    cfg.grass_enable = 0u;
    EXPECT_EQ(detect_preset(cfg), preset_custom);
    hp = build_heavy_params(cfg);
    EXPECT_NEAR(hp.world_strength, 1.0f, 1e-6);
    EXPECT_NEAR(hp.grass_strength, 0.0f, 1e-6);
    cfg.wear_mode = wear_heavy;
    cfg.gtao_mode = gtao_ultra;
    cfg.spec_strength = 0.75f;
    cfg.ao_strength = 1.25f;
    cfg.contact_strength = 0.50f;
    cfg.bounce_strength = 1.50f;
    EXPECT_EQ(detect_preset(cfg), preset_custom);
    hp = build_heavy_params(cfg);
    EXPECT_NEAR(hp.wear_strength, 1.45f, 1e-6);
    EXPECT_NEAR(hp.spec_strength, 0.75f, 1e-6);
    cfg.wear_mode = wear_subtle;
    hp = build_heavy_params(cfg);
    EXPECT_NEAR(hp.wear_strength, 0.55f, 1e-6);

    PostApplyStrengths ps = build_post_apply_strengths(cfg);
    EXPECT_NEAR(ps.ao_strength, 1.25f, 1e-6);
    EXPECT_NEAR(ps.contact_strength, 0.50f, 1e-6);
    EXPECT_NEAR(ps.bounce_strength, 1.50f, 1e-6);
    EXPECT_TRUE(any_post_apply_strength_active(ps));

    // Only tweaking a strength field still marks preset as custom, and resetting preset restores 1.0.
    HeavyConfig tuned{};
    default_config(tuned);
    EXPECT_EQ(detect_preset(tuned), preset_full_heavy);
    tuned.bounce_strength = 0.50f;
    EXPECT_EQ(detect_preset(tuned), preset_custom);
    apply_preset(tuned, preset_full_heavy);
    EXPECT_EQ(detect_preset(tuned), preset_full_heavy);
    EXPECT_NEAR(tuned.bounce_strength, 1.0f, 1e-6);

    // Zeroed Pass D strengths report inactive; out-of-range/NaN values clamp safely to [0.0, 1.5].
    tuned.ao_strength = 0.0f;
    tuned.contact_strength = 0.0f;
    tuned.bounce_strength = 0.0f;
    EXPECT_TRUE(!any_post_apply_strength_active(build_post_apply_strengths(tuned)));
    EXPECT_NEAR(clamp_strength(-0.5f), 0.0f, 1e-6);
    EXPECT_NEAR(clamp_strength(2.5f), 1.5f, 1e-6);
    EXPECT_NEAR(clamp_strength(std::nanf("")), 0.0f, 1e-6);

    // Strength label formatting for standard and custom TOML values
    char slbl[32]{};
    format_strength_label(0.0f, slbl, sizeof(slbl));
    EXPECT_TRUE(str_eq(slbl, "Off (0%)"));
    format_strength_label(0.50f, slbl, sizeof(slbl));
    EXPECT_TRUE(str_eq(slbl, "Low (50%)"));
    format_strength_label(1.00f, slbl, sizeof(slbl));
    EXPECT_TRUE(str_eq(slbl, "Standard (100%)"));
    format_strength_label(1.50f, slbl, sizeof(slbl));
    EXPECT_TRUE(str_eq(slbl, "Strong (150%)"));
    format_strength_label(0.75f, slbl, sizeof(slbl));
    EXPECT_TRUE(str_eq(slbl, "Custom (75%)"));

    char toml[1024];
    cfg.quality_scaling = qs_ultra;
    const size_t n = serialize_heavy_config(cfg, toml, sizeof(toml));
    EXPECT_TRUE(n > 40);
    HeavyConfig parsed{};
    default_config(parsed);
    EXPECT_TRUE(parse_heavy_config(toml, n, parsed));
    EXPECT_EQ(parsed.master_enable, cfg.master_enable);
    EXPECT_EQ(parsed.pbr_relight, cfg.pbr_relight);
    EXPECT_EQ(parsed.wear_mode, cfg.wear_mode);
    EXPECT_EQ(parsed.glass_enable, cfg.glass_enable);
    EXPECT_EQ(parsed.gtao_mode, cfg.gtao_mode);
    EXPECT_EQ(parsed.world_mode, cfg.world_mode);
    EXPECT_EQ(parsed.grass_enable, cfg.grass_enable);
    EXPECT_EQ(parsed.outline_mode, cfg.outline_mode);
    EXPECT_EQ(parsed.quality_scaling, qs_ultra);
    EXPECT_NEAR(parsed.spec_strength, 0.75f, 1e-5);
    EXPECT_NEAR(parsed.ao_strength, 1.25f, 1e-5);
    EXPECT_NEAR(parsed.contact_strength, 0.50f, 1e-5);
    EXPECT_NEAR(parsed.bounce_strength, 1.50f, 1e-5);

    // Clamping on out-of-range TOML floats & invalid float rejection
    const char* clamp_toml =
        "[heavy_shaders]\n"
        "spec_strength = 9.9\n"
        "ao_strength = -1.0\n"
        "contact_strength = 0.65\n"
        "bounce_strength = bogus\n";
    HeavyConfig clamped_cfg{};
    default_config(clamped_cfg);
    EXPECT_TRUE(parse_heavy_config(clamp_toml, std::strlen(clamp_toml), clamped_cfg));
    EXPECT_NEAR(clamped_cfg.spec_strength, 1.5f, 1e-6);
    EXPECT_NEAR(clamped_cfg.ao_strength, 0.0f, 1e-6);
    EXPECT_NEAR(clamped_cfg.contact_strength, 0.65f, 1e-5);
    EXPECT_NEAR(clamped_cfg.bounce_strength, 1.0f, 1e-6); // unchanged on invalid token

    // Outline polish live status predicate ("dt.heavy_shaders" v1 service)
    apply_preset(cfg, preset_full_heavy);
    EXPECT_TRUE(is_outline_polish_active(cfg));
    cfg.outline_mode = outline_stock;
    EXPECT_TRUE(!is_outline_polish_active(cfg));
    cfg.outline_mode = outline_editorial;
    cfg.master_enable = 0u;
    EXPECT_TRUE(!is_outline_polish_active(cfg));

    // Backward compatibility: older TOML without `grass` derives grass_enable from world_mode
    const char* legacy_toml = "[heavy_shaders]\nmaster = true\nworld = \"stock\"\n";
    HeavyConfig legacy{};
    default_config(legacy);
    EXPECT_TRUE(parse_heavy_config(legacy_toml, std::strlen(legacy_toml), legacy));
    EXPECT_EQ(legacy.world_mode, world_stock);
    EXPECT_EQ(legacy.grass_enable, 0u);

    // Environment override tokens
    HeavyConfig env_cfg{};
    EXPECT_TRUE(parse_heavy_env_token("target", 6, env_cfg));
    EXPECT_EQ(detect_preset(env_cfg), preset_target_look);
    EXPECT_TRUE(parse_heavy_env_token("vehicles_ao", 11, env_cfg));
    EXPECT_EQ(detect_preset(env_cfg), preset_vehicles_ao);
    EXPECT_TRUE(parse_heavy_env_token("vehicles", 8, env_cfg));
    EXPECT_EQ(detect_preset(env_cfg), preset_vehicles_only);
    EXPECT_TRUE(parse_heavy_env_token("off", 3, env_cfg));
    EXPECT_EQ(detect_preset(env_cfg), preset_off);
    EXPECT_TRUE(parse_heavy_env_token("full", 4, env_cfg));
    EXPECT_EQ(detect_preset(env_cfg), preset_full_heavy);
    EXPECT_TRUE(!parse_heavy_env_token("bogus_preset", 12, env_cfg));
}

void test_shader_classification_and_routing() {
    EXPECT_EQ(classify_shader_stem("mesh_vs"), hgrp_vehicle);
    EXPECT_EQ(classify_shader_stem("part_vs"), hgrp_vehicle);
    EXPECT_EQ(classify_shader_stem("mesh_glass_paint_fs"), hgrp_vehicle);
    EXPECT_EQ(classify_shader_stem("outline_fs"), hgrp_outline);
    EXPECT_EQ(classify_shader_stem("terrain_fs"), hgrp_ground);
    EXPECT_EQ(classify_shader_stem("grain_fs"), hgrp_ground);
    EXPECT_EQ(classify_shader_stem("tree_fs"), hgrp_foliage);
    EXPECT_EQ(classify_shader_stem("log_fs"), hgrp_foliage);
    EXPECT_EQ(classify_shader_stem("grass_vs"), hgrp_grass);
    EXPECT_EQ(classify_shader_stem("grass_fs"), hgrp_grass);
    EXPECT_EQ(classify_shader_stem("grass_tuft_fs"), hgrp_grass);
    EXPECT_EQ(classify_shader_stem("sky_fs"), hgrp_none);

    HeavyConfig cfg{};
    apply_preset(cfg, preset_target_look); // Stock world, Grass Off
    EXPECT_TRUE(should_override_shader_stem(cfg, "mesh_vs"));
    EXPECT_TRUE(should_override_shader_stem(cfg, "mesh_fs"));
    EXPECT_TRUE(should_override_shader_stem(cfg, "outline_fs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "terrain_fs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "tree_fs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "grass_vs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "grass_fs"));

    // Independent grass toggle: Stock world + Grass On still overrides grass shaders!
    cfg.grass_enable = 1u;
    EXPECT_TRUE(!should_override_shader_stem(cfg, "terrain_fs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "tree_fs"));
    EXPECT_TRUE(should_override_shader_stem(cfg, "grass_vs"));
    EXPECT_TRUE(should_override_shader_stem(cfg, "grass_fs"));
    EXPECT_TRUE(should_override_shader_stem(cfg, "grass_tuft_fs"));
    // Master Enable Off disables grass vertex/fragment override even if grass_enable=1
    cfg.master_enable = 0u;
    EXPECT_TRUE(!should_override_shader_stem(cfg, "grass_vs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "grass_fs"));

    apply_preset(cfg, preset_vehicles_ao); // Ground only, Grass Off
    EXPECT_TRUE(should_override_shader_stem(cfg, "terrain_fs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "tree_fs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "grass_vs"));

    apply_preset(cfg, preset_full_heavy); // Cohesive 1K + Grass On
    EXPECT_TRUE(should_override_shader_stem(cfg, "terrain_fs"));
    EXPECT_TRUE(should_override_shader_stem(cfg, "tree_fs"));
    EXPECT_TRUE(should_override_shader_stem(cfg, "grass_vs"));
    // Independent grass toggle: Cohesive 1K + Grass Off keeps trees/terrain on and disables grass
    cfg.grass_enable = 0u;
    EXPECT_TRUE(should_override_shader_stem(cfg, "terrain_fs"));
    EXPECT_TRUE(should_override_shader_stem(cfg, "tree_fs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "grass_vs"));
    EXPECT_TRUE(!should_override_shader_stem(cfg, "grass_fs"));
    cfg.grass_enable = 1u;

    auto always_exists = [](const char*, void*) -> bool { return true; };
    char out_path[kMaxPathLen];
    EXPECT_TRUE(resolve_heavy_shader_override(cfg, "C:/game/mods/heavy-shaders", "shaders/mesh_fs.dxil",
                                              out_path, sizeof(out_path), always_exists, nullptr));
    EXPECT_TRUE(str_eq(out_path, "C:/game/mods/heavy-shaders/shaders/mesh_fs.dxil"));
    EXPECT_TRUE(!resolve_heavy_shader_override(cfg, "C:/game/mods/heavy-shaders", "shaders/sky_fs.dxil",
                                               out_path, sizeof(out_path), always_exists, nullptr));
}

void test_dxbc_psv0_and_isg1() {
    // 1. PSV0: 5 space2 samplers (0..4) + 4 space3 cbuffers (cb0, cb3)
    auto dxbc = make_dxbc_psv0({
        {2u, 3u, 0u, 0u}, // cb0, space3
        {2u, 3u, 3u, 3u}, // cb3, space3
        {1u, 2u, 0u, 1u}, // s0..s1, space2
        {1u, 2u, 2u, 4u}, // s2..s4, space2 (+3 samplers)
    });
    Psv0Resources psv{};
    EXPECT_TRUE(parse_dxil_psv0_resources(dxbc.data(), dxbc.size(), psv));
    EXPECT_EQ(psv.space2_samplers, 5u);
    EXPECT_EQ(psv.space3_cbuffers, 4u);

    uint32_t extra = 0u;
    EXPECT_TRUE(is_supported_extra_samplers(2u, psv.space2_samplers, extra));
    EXPECT_EQ(extra, 3u);
    EXPECT_TRUE(is_supported_extra_samplers(3u, psv.space2_samplers, extra));
    EXPECT_EQ(extra, 2u);
    EXPECT_TRUE(!is_supported_extra_samplers(4u, psv.space2_samplers, extra));

    // 2. ISG1: patched mesh_vs with TEXCOORD0..6 (both vopt 3,4 and geo 5,6)
    auto mesh_vs = make_dxbc_isg({
        {"TEXCOORD", 0, 0, 3}, {"TEXCOORD", 1, 0, 3}, {"TEXCOORD", 2, 0, 3},
        {"TEXCOORD", 3, 0, 3}, {"TEXCOORD", 4, 0, 3},
        {"TEXCOORD", 5, 0, 3}, {"TEXCOORD", 6, 0, 3},
    }, true);
    VsGeoLayout layout{};
    EXPECT_TRUE(detect_vs_geo_layout(mesh_vs.data(), mesh_vs.size(), layout));
    EXPECT_EQ(layout.geo_slot, 2u);
    EXPECT_EQ(layout.geo_attr0_loc, 5u);
    EXPECT_EQ(layout.geo_attr1_loc, 6u);
    EXPECT_EQ(layout.vopt_slot, 1u);
    EXPECT_EQ(layout.vopt_uv_loc, 3u);
    EXPECT_EQ(layout.vopt_tan_loc, 4u);

    // Extend pipeline: coexistence mode (only adds slot 2)
    SdlVertexBufferDesc src_vbs[1] = {{0u, 28u, 0u, 0u}};
    SdlVertexAttribute src_attrs[3] = {
        {0u, 0u, 11u, 0u}, {1u, 0u, 11u, 12u}, {2u, 0u, 20u, 24u},
    };
    SdlVertexBufferDesc dst_vbs[kMaxPipelineVbs]{};
    SdlVertexAttribute dst_attrs[kMaxPipelineAttrs]{};
    uint32_t n_vb = 0u, n_attr = 0u;
    EXPECT_TRUE(extend_vertex_input_state_geo(src_vbs, 1u, src_attrs, 3u, layout, false,
                                              dst_vbs, n_vb, dst_attrs, n_attr));
    EXPECT_EQ(n_vb, 2u);
    EXPECT_EQ(n_attr, 5u);
    EXPECT_EQ(dst_vbs[1].slot, 2u);
    EXPECT_EQ(dst_vbs[1].pitch, 8u);
    EXPECT_EQ(dst_attrs[3].location, 5u);
    EXPECT_EQ(dst_attrs[3].format, kSdlVertexFmtUbyte4Norm);
    EXPECT_EQ(dst_attrs[4].location, 6u);
    EXPECT_EQ(dst_attrs[4].format, kSdlVertexFmtByte4Norm);

    // Extend pipeline: standalone mode (adds BOTH dummy slot 1 with USHORT2_NORM=27 + slot 2!)
    EXPECT_TRUE(extend_vertex_input_state_geo(src_vbs, 1u, src_attrs, 3u, layout, true,
                                              dst_vbs, n_vb, dst_attrs, n_attr));
    EXPECT_EQ(n_vb, 3u);
    EXPECT_EQ(n_attr, 7u);
    EXPECT_EQ(dst_vbs[1].slot, 1u);
    EXPECT_EQ(dst_attrs[3].location, 3u);
    EXPECT_EQ(dst_attrs[3].format, kSdlVertexFmtUshort2Norm);
    EXPECT_EQ(dst_attrs[4].location, 4u);
    EXPECT_EQ(dst_attrs[4].format, kSdlVertexFmtByte4Norm);
    EXPECT_EQ(dst_vbs[2].slot, 2u);
    EXPECT_EQ(dst_attrs[5].location, 5u);
    EXPECT_EQ(dst_attrs[5].format, kSdlVertexFmtUbyte4Norm);

    // 3. ISGN: patched part_vs with SV_InstanceID + TEXCOORD0..7
    auto part_vs = make_dxbc_isg({
        {"TEXCOORD", 0, 0, 3}, {"TEXCOORD", 1, 0, 3}, {"TEXCOORD", 2, 0, 3},
        {"TEXCOORD", 3, 0, 1}, {"SV_InstanceID", 0, 8, 1},
        {"TEXCOORD", 4, 0, 3}, {"TEXCOORD", 5, 0, 3},
        {"TEXCOORD", 6, 0, 3}, {"TEXCOORD", 7, 0, 3},
    }, false);
    EXPECT_TRUE(detect_vs_geo_layout(part_vs.data(), part_vs.size(), layout));
    EXPECT_EQ(layout.geo_slot, 3u);
    EXPECT_EQ(layout.geo_attr0_loc, 6u);
    EXPECT_EQ(layout.geo_attr1_loc, 7u);
    EXPECT_EQ(layout.vopt_slot, 2u);

    // 4. Stock skin_vs (TEXCOORD0..4, UINT32 joints) MUST be rejected!
    auto skin_vs = make_dxbc_isg({
        {"TEXCOORD", 0, 0, 3}, {"TEXCOORD", 1, 0, 3}, {"TEXCOORD", 2, 0, 3},
        {"TEXCOORD", 3, 0, 1}, {"TEXCOORD", 4, 0, 3},
    }, true);
    EXPECT_TRUE(!detect_vs_geo_layout(skin_vs.data(), skin_vs.size(), layout));
}

void test_dtmat_v1_v2_and_camera_and_bluenoise() {
    // Valid .dtmat v2 BC7 (1024x1024 x 20 layers x 11 mips x 2 arrays = 55,925,120 B payload + 32 B hdr)
    DtMatHeader h2{kDtMatMagic, kDtMatVersionBc7, 1024u, 1024u, 20u, 11u, 2u, 55925120u};
    uint32_t arr_bytes = 0u;
    EXPECT_TRUE(validate_dtmat_header(h2, arr_bytes));
    EXPECT_EQ(arr_bytes, 27962560u);
    EXPECT_EQ(dtmat_transfer_stride_texels(2u, kDtMatVersionBc7), 4u);
    EXPECT_EQ(dtmat_transfer_stride_texels(1u, kDtMatVersionBc7), 4u);
    EXPECT_EQ(dtmat_mip_bytes(1u, 1u, kDtMatVersionBc7), 16u);

    // Valid .dtmat v1 RGBA8 (64x64 x 16 layers x 7 mips x 2 arrays)
    // 64^2 + 32^2 + 16^2 + 8^2 + 4^2 + 2^2 + 1^2 = 5461 texels * 4 = 21844 B/layer
    DtMatHeader h1{kDtMatMagic, kDtMatVersionRgba8, 64u, 64u, 16u, 7u, 2u, 21844u * 16u * 2u};
    EXPECT_TRUE(validate_dtmat_header(h1, arr_bytes));
    EXPECT_EQ(arr_bytes, 21844u * 16u);

    // Invalid headers
    DtMatHeader bad = h2;
    bad.version = 3u;
    EXPECT_TRUE(!validate_dtmat_header(bad, arr_bytes));
    bad = h2;
    bad.data_bytes += 16u;
    EXPECT_TRUE(!validate_dtmat_header(bad, arr_bytes));

    // Camera viewProj/view extraction with rotation + Halton jitter
    float view_cb[80]{};
    // Build orthonormal view rotation around Y by 30 deg: R * p_world
    const float c = std::cos(0.5235988f), s = std::sin(0.5235988f);
    // Column-major V (4*col + row): col0=(c,0,s), col1=(0,1,0), col2=(-s,0,c), col3=(0,0,0,1)
    float V[16] = {
        c, 0, s, 0,
        0, 1, 0, 0,
        -s, 0, c, 0,
        0, 0, 0, 1
    };
    // Perspective P with p00=1.2, p11=2.1, jitter p02=0.003, p12=-0.002, RH (-1 in row 3 col 2)
    float P[16] = {
        1.2f, 0, 0, 0,
        0, 2.1f, 0, 0,
        0.003f, -0.002f, -1.001f, -1.0f,
        0, 0, -0.1f, 0
    };
    // VP = P * V (column-major)
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
                sum += P[4 * k + row] * V[4 * col + k];
            view_cb[4 * col + row] = sum;
        }
    }
    std::memcpy(view_cb + 48, V, sizeof(V));
    view_cb[72] = 0.0f; view_cb[73] = 0.6f; view_cb[74] = 0.8f; // world sun dir

    GtaoCameraParams cam = extract_view_proj_params(view_cb);
    EXPECT_TRUE(cam.valid);
    EXPECT_NEAR(cam.p00, 1.2f, 1e-4);
    EXPECT_NEAR(cam.p11, 2.1f, 1e-4);
    EXPECT_NEAR(cam.p02, 0.003f, 1e-4);
    EXPECT_NEAR(cam.p12, -0.002f, 1e-4);
    const float sun_len = std::sqrt(cam.sun_view[0] * cam.sun_view[0]
                                  + cam.sun_view[1] * cam.sun_view[1]
                                  + cam.sun_view[2] * cam.sun_view[2]);
    EXPECT_NEAR(sun_len, 1.0f, 1e-5);
    EXPECT_NEAR(cam.sun_view[1], 0.6f, 1e-4);

    // Exact project -> unproject round-trip check!
    const float qx = 1.75f, qy = -0.92f, qz = -6.4f;
    const float linZ = -qz;
    const float ndcX = (cam.p00 * qx + cam.p02 * qz) / linZ;
    const float ndcY = (cam.p11 * qy + cam.p12 * qz) / linZ;
    const float rx = (ndcX * cam.inv_p00 + cam.p02_over_p00) * linZ;
    const float ry = (ndcY * cam.inv_p11 + cam.p12_over_p11) * linZ;
    EXPECT_NEAR(rx, qx, 1e-4);
    EXPECT_NEAR(ry, qy, 1e-4);

    // 64x64 blue-noise LUT statistics
    std::vector<uint8_t> bn(64u * 64u * 4u, 0u);
    generate_blue_noise_64x64_rgba8(bn.data(), bn.size());
    double mean_r = 0.0, mean_g = 0.0, diff_x = 0.0;
    for (uint32_t y = 0; y < 64u; ++y) {
        for (uint32_t x = 0; x < 64u; ++x) {
            const float r = bn[(y * 64u + x) * 4u + 0u] / 255.0f;
            const float g = bn[(y * 64u + x) * 4u + 1u] / 255.0f;
            const float rn = bn[(y * 64u + ((x + 1u) & 63u)) * 4u + 0u] / 255.0f;
            mean_r += r;
            mean_g += g;
            diff_x += std::fabs(r - rn);
        }
    }
    mean_r /= 4096.0;
    mean_g /= 4096.0;
    diff_x /= 4096.0;
    EXPECT_NEAR(mean_r, 0.5, 0.03);
    EXPECT_NEAR(mean_g, 0.5, 0.03);
    EXPECT_TRUE(diff_x > 0.34); // High-pass blue-noise anti-correlation exceeds white noise (0.333)
}

void test_handle_map_and_pass_tracker() {
    HandleMap<kGeoMapCap, MeshGeoBinding> map{};
    map.clear();
    for (uintptr_t i = 1; i <= 80; ++i) {
        void* k = reinterpret_cast<void*>(i * 0x100u);
        void* v = reinterpret_cast<void*>(i * 0x200u);
        EXPECT_TRUE(map.insert(k, {v, static_cast<uint32_t>(i * 10u)}));
    }
    EXPECT_EQ(map.count, 80u);
    for (uintptr_t i = 1; i <= 80; i += 2) {
        void* k = reinterpret_cast<void*>(i * 0x100u);
        MeshGeoBinding rm{};
        EXPECT_TRUE(map.remove(k, &rm));
        EXPECT_EQ(rm.vertex_count, static_cast<uint32_t>(i * 10u));
    }
    EXPECT_EQ(map.count, 40u);
    for (uintptr_t i = 2; i <= 80; i += 2) {
        void* k = reinterpret_cast<void*>(i * 0x100u);
        MeshGeoBinding got{};
        EXPECT_TRUE(map.lookup(k, got));
        EXPECT_EQ(got.vertex_count, static_cast<uint32_t>(i * 10u));
    }

    PassBindTracker tr{};
    tr.clear();
    void* pass = reinterpret_cast<void*>(0xABC0u);
    void* vb2 = reinterpret_cast<void*>(0x200u);
    void* dummy = reinterpret_cast<void*>(0xDEADu);
    tr.on_begin_render_pass(pass);

    // Order A: VB bound BEFORE pipeline, with non-zero vertex offset (5 verts * 28 = 140 B)
    auto d0 = tr.on_bind_slot0_vb(pass, vb2, 5u * 28u, map, dummy);
    EXPECT_TRUE(!d0.bind_geo);
    auto d1 = tr.on_bind_pipeline(pass, 2u, 1u, map, dummy);
    EXPECT_TRUE(d1.bind_geo);
    EXPECT_EQ(d1.geo_slot, 2u);
    EXPECT_EQ(d1.geo_buffer, reinterpret_cast<void*>(0x400u));
    EXPECT_EQ(d1.geo_offset, 5u * 8u);
    EXPECT_TRUE(d1.bind_dummy_vopt);
    EXPECT_EQ(d1.dummy_vopt_slot, 1u);
    EXPECT_EQ(d1.dummy_vopt_buffer, dummy);

    // Order B: Unbaked VB falls back cleanly to dummy VB
    auto d2 = tr.on_bind_slot0_vb(pass, reinterpret_cast<void*>(0x99999u), 0u, map, dummy);
    EXPECT_TRUE(d2.bind_geo);
    EXPECT_EQ(d2.geo_buffer, dummy);
    EXPECT_EQ(d2.geo_offset, 0u);
}

void test_geo_bake_subdivided_unit_cube() {
    // Build a [0, 1]^3 cube with HARD-EDGED SPLIT vertices per face, where each face is a 5x5 grid
    // with coordinates {0.0, 0.04, 0.09, 0.50, 0.91, 0.96, 1.0} (7x7 vertices per face):
    //   - Corners (0,0,0)..(1,1,1): 3 orthogonal faces meeting -> corner_3face > 0.7, bent normal diagonal!
    //   - 4 cm inward ring (u=0.04 or 0.96): flat face locally, 1 edge hop from ridge -> convexity_inward > 0.20!
    //   - 9 cm inward ring (u=0.09 or 0.91): 2 edge hops from ridge -> smaller positive convexity_inward!
    //   - Center (0.5, 0.5): 0.41 m away -> near-zero convexity!
    const float coords[7] = {0.0f, 0.04f, 0.09f, 0.50f, 0.91f, 0.96f, 1.0f};
    std::vector<uint8_t> vb;
    std::vector<uint32_t> ib;

    auto add_face = [&](int axis, float sign) {
        const uint32_t base = static_cast<uint32_t>(vb.size() / 28u);
        float nx = 0, ny = 0, nz = 0;
        if (axis == 0) nx = sign;
        if (axis == 1) ny = sign;
        if (axis == 2) nz = sign;

        for (int iv = 0; iv < 7; ++iv) {
            for (int iu = 0; iu < 7; ++iu) {
                const float u = coords[iu];
                const float v = coords[iv];
                float x = 0, y = 0, z = 0;
                // Choose (u, v) orientation so (du x dv) == +normal (outward CCW winding!).
                if (axis == 0 && sign > 0)      { x = 1.0f; y = v; z = 1.0f - u; }
                else if (axis == 0 && sign < 0) { x = 0.0f; y = v; z = u; }
                else if (axis == 1 && sign > 0) { x = u; y = 1.0f; z = 1.0f - v; }
                else if (axis == 1 && sign < 0) { x = u; y = 0.0f; z = v; }
                else if (axis == 2 && sign > 0) { x = u; y = v; z = 1.0f; }
                else                            { x = 1.0f - u; y = v; z = 0.0f; }
                push_digm_vert(vb, x, y, z, nx, ny, nz);
            }
        }
        for (int iv = 0; iv < 6; ++iv) {
            for (int iu = 0; iu < 6; ++iu) {
                const uint32_t i00 = base + iv * 7 + iu;
                const uint32_t i10 = base + iv * 7 + (iu + 1);
                const uint32_t i01 = base + (iv + 1) * 7 + iu;
                const uint32_t i11 = base + (iv + 1) * 7 + (iu + 1);
                ib.push_back(i00); ib.push_back(i10); ib.push_back(i11);
                ib.push_back(i00); ib.push_back(i11); ib.push_back(i01);
            }
        }
    };

    add_face(0, +1.0f); add_face(0, -1.0f);
    add_face(1, +1.0f); add_face(1, -1.0f);
    add_face(2, +1.0f); add_face(2, -1.0f);

    // Duplicate the entire IB once to verify triangle deduplication handles concatenated passes cleanly!
    const size_t orig_ib = ib.size();
    ib.insert(ib.end(), ib.begin(), ib.begin() + static_cast<ptrdiff_t>(orig_ib));

    const uint32_t vcount = static_cast<uint32_t>(vb.size() / 28u);
    std::vector<GeoVert8> out(vcount);
    g_alloc_count = 0;
    g_free_count = 0;
    EXPECT_TRUE(bake_mesh_geometry(vb.data(), vcount, ib.data(), static_cast<uint32_t>(ib.size()),
                                   out.data(), &test_alloc, &test_free));
    EXPECT_EQ(g_alloc_count, g_free_count);

    // Inspect top face (axis=1, sign=+1 -> face index 2, base vertex = 2 * 49 = 98):
    //   (iu=6, iv=0) => (1.0, 1.0, 1.0) 3-face corner!
    //   (iu=3, iv=0) => (0.5, 1.0, 1.0) 2-face ridge!
    //   (iu=3, iv=1) => (0.5, 1.0, 0.96) 1-ring inward (4 cm from ridge)!
    //   (iu=3, iv=2) => (0.5, 1.0, 0.91) 2-ring inward (9 cm from ridge)!
    //   (iu=3, iv=3) => (0.5, 1.0, 0.50) center of flat top face!
    const uint32_t top_base = 2u * 49u;
    const GeoVert8& corner = out[top_base + 0u * 7u + 6u];
    const GeoVert8& ridge  = out[top_base + 0u * 7u + 3u];
    const GeoVert8& ring1  = out[top_base + 1u * 7u + 3u];
    const GeoVert8& ring2  = out[top_base + 2u * 7u + 3u];
    const GeoVert8& center = out[top_base + 3u * 7u + 3u];

    EXPECT_EQ(corner.has_geo, 127);
    EXPECT_EQ(corner.local_height, 255u);
    EXPECT_TRUE(corner.corner_3face / 255.0f > 0.70f);
    EXPECT_TRUE(corner.convexity_inward / 255.0f > 0.85f);

    // Welded smooth bent normal at (1, 1, 1) must point diagonally ~(0.577, 0.577, 0.577)!
    const float bnx = corner.bent_nx / 127.0f;
    const float bny = corner.bent_ny / 127.0f;
    const float bnz = corner.bent_nz / 127.0f;
    EXPECT_NEAR(bnx, 0.57735f, 0.05);
    EXPECT_NEAR(bny, 0.57735f, 0.05);
    EXPECT_NEAR(bnz, 0.57735f, 0.05);

    // 2-face ridge: high convexity, zero 3-face corner
    EXPECT_TRUE(ridge.convexity_inward / 255.0f > 0.80f);
    EXPECT_EQ(ridge.corner_3face, 0u);

    // 2-ring inward geodesic propagation: ring1 > ring2 > 0, and center near 0
    EXPECT_TRUE(ring1.convexity_inward > 50u);
    EXPECT_TRUE(ring2.convexity_inward > 10u);
    EXPECT_TRUE(ring1.convexity_inward > ring2.convexity_inward);
    EXPECT_TRUE(center.convexity_inward < 5u);
    EXPECT_EQ(ring1.corner_3face, 0u);

    // Bottom face (axis=1, sign=-1 -> face index 3) has local_height == 0
    const uint32_t bot_base = 3u * 49u;
    EXPECT_EQ(out[bot_base + 3u * 7u + 3u].local_height, 0u);
    // Mid-height on +X face (iv=3 => y=0.5) has local_height ~= 128
    const GeoVert8& mid = out[0u * 49u + 3u * 7u + 3u];
    EXPECT_TRUE(mid.local_height >= 126u && mid.local_height <= 129u);
}

void test_geo_bake_concave_l_bracket() {
    // Concave 90-degree L-bracket:
    //   Floor: y=0, x in [0,1], z in [0,1], normal=(0, +1, 0)
    //   Back wall: z=0, x in [0,1], y in [0,1], normal=(0, 0, +1)
    //   Crease runs along y=0, z=0, x in [0,1].
    std::vector<uint8_t> vb;
    std::vector<uint32_t> ib;

    // Floor (split hard vertices, CCW for +Y normal: (x0,0,z0)->(x0,0,z1)->(x1,0,z1))
    push_digm_vert(vb, 0, 0, 0, 0, 1, 0); // 0: crease
    push_digm_vert(vb, 1, 0, 0, 0, 1, 0); // 1: crease
    push_digm_vert(vb, 1, 0, 1, 0, 1, 0); // 2: open outer floor edge
    push_digm_vert(vb, 0, 0, 1, 0, 1, 0); // 3: open outer floor edge
    ib.insert(ib.end(), {0, 3, 2, 0, 2, 1});

    // Back wall (split hard vertices, CCW for +Z normal: (0,0,0)->(1,0,0)->(1,1,0))
    push_digm_vert(vb, 0, 0, 0, 0, 0, 1); // 4: crease (welds with 0)
    push_digm_vert(vb, 1, 0, 0, 0, 0, 1); // 5: crease (welds with 1)
    push_digm_vert(vb, 1, 1, 0, 0, 0, 1); // 6: open top wall edge
    push_digm_vert(vb, 0, 1, 0, 0, 0, 1); // 7: open top wall edge
    ib.insert(ib.end(), {4, 5, 6, 4, 6, 7});

    std::vector<GeoVert8> out(8);
    g_alloc_count = 0;
    g_free_count = 0;
    EXPECT_TRUE(bake_mesh_geometry(vb.data(), 8u, ib.data(), static_cast<uint32_t>(ib.size()),
                                   out.data(), &test_alloc, &test_free));
    EXPECT_EQ(g_alloc_count, g_free_count);

    // Crease vertices (0, 1, 4, 5) MUST be darkened by cavity_ao and have zero convex wear!
    for (uint32_t idx : {0u, 1u, 4u, 5u}) {
        EXPECT_TRUE(out[idx].cavity_ao / 255.0f < 0.55f);
        EXPECT_EQ(out[idx].convexity_inward, 0u);
        EXPECT_EQ(out[idx].corner_3face, 0u);
        EXPECT_EQ(out[idx].local_height, 0u);
        // Smooth bent normal along the 90-deg concave crease points (0, +0.707, +0.707)
        EXPECT_NEAR(out[idx].bent_ny / 127.0f, 0.7071f, 0.05);
        EXPECT_NEAR(out[idx].bent_nz / 127.0f, 0.7071f, 0.05);
    }
    // Open top wall vertices (6, 7) MUST have high open cavity_ao and local_height == 255
    for (uint32_t idx : {6u, 7u}) {
        EXPECT_TRUE(out[idx].cavity_ao / 255.0f > 0.90f);
        EXPECT_TRUE(out[idx].cavity_ao > out[0].cavity_ao + 90u);
        EXPECT_EQ(out[idx].local_height, 255u);
    }
}

void test_cb3_dirty_cache_and_utf8() {
    // 1. Scene render pass filter: shadow passes (num_color == 0) & post/UI passes (depth == null) skip cb3.
    int dummy_depth = 1;
    EXPECT_TRUE(!is_scene_render_pass(0u, &dummy_depth));
    EXPECT_TRUE(!is_scene_render_pass(1u, nullptr));
    EXPECT_TRUE(!is_scene_render_pass(0u, nullptr));
    EXPECT_TRUE(is_scene_render_pass(1u, &dummy_depth));
    EXPECT_TRUE(is_scene_render_pass(2u, &dummy_depth));

    // 2. Per-command-buffer cb3 dirty tracking (ParamsPushCache).
    ParamsPushCache cache{};
    cache.reset();
    void* cmd1 = reinterpret_cast<void*>(0x1000u);
    void* cmd2 = reinterpret_cast<void*>(0x2000u);

    EXPECT_TRUE(!cache.should_push(nullptr, 1u));
    // First push on cmd1 seq=1 succeeds
    EXPECT_TRUE(cache.should_push(cmd1, 1u));
    // Redundant push on same cmd1 seq=1 skips!
    EXPECT_TRUE(!cache.should_push(cmd1, 1u));
    // Parameter update (seq=2) forces re-push on same cmd1
    EXPECT_TRUE(cache.should_push(cmd1, 2u));
    EXPECT_TRUE(!cache.should_push(cmd1, 2u));
    // Different command buffer cmd2 pushes even with same seq=2
    EXPECT_TRUE(cache.should_push(cmd2, 2u));
    EXPECT_TRUE(!cache.should_push(cmd2, 2u));
    // Explicit force=true always pushes
    EXPECT_TRUE(cache.should_push(cmd2, 2u, true));
    // End-of-frame reset invalidates cache so pooled cmd2 pointer re-pushes next frame!
    cache.reset();
    EXPECT_TRUE(cache.should_push(cmd2, 2u));

    // 3. UTF-8 <-> UTF-16 conversion for non-ASCII Windows/Steam paths
    char16_t wide[128]{};
    char back[256]{};
    const char* path = "D:/Spiele/M\xC3\xBCller/\xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0/\xF0\x9F\x9A\x9B/Dirt Town";
    EXPECT_TRUE(utf8_to_wide(path, wide, sizeof(wide) / sizeof(wide[0])));
    EXPECT_TRUE(wide_to_utf8(wide, back, sizeof(back)));
    EXPECT_TRUE(str_eq(back, path));
    EXPECT_TRUE(!utf8_to_wide("\xC0\x80", wide, 16));
    EXPECT_TRUE(!utf8_to_wide("\xF4\x90\x80\x80", wide, 16));
}

void test_geo_bake_double_sided_thin_bucket() {
    // Regression test for double-sided back-to-back zero-thickness loader buckets / fenders:
    // Every triangle of an L-shaped bucket floor+wall is emitted TWICE at identical 3D positions
    // (front/inner side with CCW winding +N, and back/outer twin with reversed winding -N).
    // Side-separated half-edge welding MUST:
    //   1. Keep inner (+Y/+Z) and outer (-Y/-Z) shells strictly disjoint (0 flipped bent normals!).
    //   2. Mark the inner 90-deg crease as CONCAVE (low cavity_ao, zero convexity_inward).
    //   3. Mark the outer 90-deg ridge as CONVEX (high convexity_inward, high open cavity_ao).
    std::vector<uint8_t> vb;
    std::vector<uint32_t> ib;

    // Inner shell (indices 0..7): concave L-cavity (+Y floor, +Z back wall)
    push_digm_vert(vb, 0, 0, 0, 0,  1, 0); // 0: inner floor crease
    push_digm_vert(vb, 1, 0, 0, 0,  1, 0); // 1: inner floor crease
    push_digm_vert(vb, 1, 0, 1, 0,  1, 0); // 2: inner floor lip
    push_digm_vert(vb, 0, 0, 1, 0,  1, 0); // 3: inner floor lip
    ib.insert(ib.end(), {0, 3, 2, 0, 2, 1});

    push_digm_vert(vb, 0, 0, 0, 0, 0,  1); // 4: inner wall crease
    push_digm_vert(vb, 1, 0, 0, 0, 0,  1); // 5: inner wall crease
    push_digm_vert(vb, 1, 1, 0, 0, 0,  1); // 6: inner wall top
    push_digm_vert(vb, 0, 1, 0, 0, 0,  1); // 7: inner wall top
    ib.insert(ib.end(), {4, 5, 6, 4, 6, 7});

    // Exact reversed-winding back-to-back outer shell (indices 8..15): convex outer corner (-Y bottom, -Z rear)
    push_digm_vert(vb, 0, 0, 0, 0, -1, 0); // 8: outer bottom ridge
    push_digm_vert(vb, 1, 0, 0, 0, -1, 0); // 9: outer bottom ridge
    push_digm_vert(vb, 1, 0, 1, 0, -1, 0); // 10: outer bottom lip
    push_digm_vert(vb, 0, 0, 1, 0, -1, 0); // 11: outer bottom lip
    ib.insert(ib.end(), {8, 10, 11, 8, 9, 10});

    push_digm_vert(vb, 0, 0, 0, 0, 0, -1); // 12: outer rear ridge
    push_digm_vert(vb, 1, 0, 0, 0, 0, -1); // 13: outer rear ridge
    push_digm_vert(vb, 1, 1, 0, 0, 0, -1); // 14: outer rear top
    push_digm_vert(vb, 0, 1, 0, 0, 0, -1); // 15: outer rear top
    ib.insert(ib.end(), {12, 14, 13, 12, 15, 14});

    std::vector<GeoVert8> out(16);
    g_alloc_count = 0;
    g_free_count = 0;
    EXPECT_TRUE(bake_mesh_geometry(vb.data(), 16u, ib.data(), static_cast<uint32_t>(ib.size()),
                                   out.data(), &test_alloc, &test_free));
    EXPECT_EQ(g_alloc_count, g_free_count);

    // Inner crease (0, 1, 4, 5): concave AO, zero convexity, inward bent normal (0, +0.707, +0.707)
    for (uint32_t idx : {0u, 1u, 4u, 5u}) {
        EXPECT_TRUE(out[idx].cavity_ao / 255.0f < 0.60f);
        EXPECT_EQ(out[idx].convexity_inward, 0u);
        EXPECT_NEAR(out[idx].bent_ny / 127.0f, 0.7071f, 0.05);
        EXPECT_NEAR(out[idx].bent_nz / 127.0f, 0.7071f, 0.05);
    }
    // Outer ridge (8, 9, 12, 13): convex ridge, outward bent normal (0, -0.707, -0.707)
    for (uint32_t idx : {8u, 9u, 12u, 13u}) {
        EXPECT_TRUE(out[idx].convexity_inward / 255.0f > 0.85f);
        EXPECT_NEAR(out[idx].bent_ny / 127.0f, -0.7071f, 0.05);
        EXPECT_NEAR(out[idx].bent_nz / 127.0f, -0.7071f, 0.05);
    }
    // Every single vertex across both sides must stay strictly aligned with its own face normal (dot > 0.5)
    for (uint32_t v = 0; v < 16u; ++v) {
        float onx = 0, ony = 0, onz = 0;
        std::memcpy(&onx, vb.data() + v * 28u + 12u, 4);
        std::memcpy(&ony, vb.data() + v * 28u + 16u, 4);
        std::memcpy(&onz, vb.data() + v * 28u + 20u, 4);
        const float dot = onx * (out[v].bent_nx / 127.0f)
                        + ony * (out[v].bent_ny / 127.0f)
                        + onz * (out[v].bent_nz / 127.0f);
        EXPECT_TRUE(dot > 0.50f);
    }
}

void test_quality_scaling_and_64b_params() {
    static_assert(sizeof(HeavyParams) == 64);
    HeavyConfig cfg{};
    default_config(cfg);
    EXPECT_EQ(cfg.quality_scaling, qs_auto);
    EXPECT_EQ(cfg.gtao_mode, gtao_auto);

    // 1. Auto quality scaling across Low (0) / Medium (1) / High (2) / Ultra (3)
    EXPECT_EQ(resolve_gtao_mode(cfg, 0u), gtao_off);
    EXPECT_EQ(resolve_gtao_mode(cfg, 1u), gtao_fast);
    EXPECT_EQ(resolve_gtao_mode(cfg, 2u), gtao_fast);
    EXPECT_EQ(resolve_gtao_mode(cfg, 3u), gtao_high);

    EXPECT_NEAR(resolve_contact_max_z(cfg, 0u), 0.0f, 1e-5);
    EXPECT_NEAR(resolve_contact_max_z(cfg, 1u), 32.0f, 1e-5);
    EXPECT_NEAR(resolve_contact_max_z(cfg, 2u), 56.0f, 1e-5);
    EXPECT_NEAR(resolve_contact_max_z(cfg, 3u), 72.0f, 1e-5);

    EXPECT_EQ(effective_aniso_index(cfg, 0u), 0u);
    EXPECT_EQ(effective_aniso_index(cfg, 1u), 1u);
    EXPECT_EQ(effective_aniso_index(cfg, 2u), 2u);
    EXPECT_EQ(effective_aniso_index(cfg, 3u), 3u);

    // Outline polish service disables on Low + Auto (letting outlines.dll fast Path 2/3 run!)
    EXPECT_TRUE(!is_outline_polish_active(cfg, 0u));
    EXPECT_TRUE(is_outline_polish_active(cfg, 1u));
    EXPECT_TRUE(is_outline_polish_active(cfg, 2u));
    EXPECT_TRUE(is_outline_polish_active(cfg, 3u));

    // Low tier cb3 HeavyParams check
    HeavyParams p_low = build_heavy_params(cfg, 0u, default_look_distances(0u));
    EXPECT_NEAR(p_low.outline_interior, 1.0f, 1e-6); // Stock on Low!
    EXPECT_NEAR(p_low.world_fade_near, 45.0f, 1e-5);
    EXPECT_NEAR(p_low.world_fade_far, 110.0f, 1e-5);
    EXPECT_NEAR(p_low.hex_lod_near, 0.0f, 1e-5);
    EXPECT_NEAR(p_low.hex_lod_far, 0.0f, 1e-5); // <= 1.0 => 1-tap planar on Low
    EXPECT_NEAR(p_low.grass_fade_near, 25.0f, 1e-5);
    EXPECT_NEAR(p_low.grass_fade_far, 60.0f, 1e-5);
    EXPECT_NEAR(p_low.wear_fade_far, 36.0f, 1e-5);
    EXPECT_NEAR(p_low.particle_fade_far, 35.0f, 1e-5);

    // Ultra tier cb3 HeavyParams check
    HeavyParams p_ult = build_heavy_params(cfg, 3u, default_look_distances(3u));
    EXPECT_NEAR(p_ult.outline_interior, 0.45f, 1e-6);
    EXPECT_NEAR(p_ult.world_fade_near, 105.0f, 1e-5);
    EXPECT_NEAR(p_ult.world_fade_far, 260.0f, 1e-5);
    EXPECT_NEAR(p_ult.hex_lod_near, 95.0f, 1e-5);
    EXPECT_NEAR(p_ult.hex_lod_far, 140.0f, 1e-5);
    EXPECT_NEAR(p_ult.grass_fade_near, 60.0f, 1e-5);
    EXPECT_NEAR(p_ult.grass_fade_far, 135.0f, 1e-5);
    EXPECT_NEAR(p_ult.wear_fade_far, 88.0f, 1e-5);
    EXPECT_NEAR(p_ult.particle_fade_far, 140.0f, 1e-5);

    // Live LookConfig sanitization (corrupted/NaN values fall back cleanly; custom modded distances preserved)
    LookDistances custom_look{50.0f, 150.0f, 2.0f, 2.5f};
    HeavyParams p_mod = build_heavy_params(cfg, 2u, custom_look);
    EXPECT_NEAR(p_mod.grass_fade_near, 50.0f, 1e-5);
    EXPECT_NEAR(p_mod.grass_fade_far, 150.0f, 1e-5);
    EXPECT_NEAR(p_mod.particle_fade_far, 175.0f, 1e-5); // 2.5 * 40 * 1.75 = 175 <= 180

    LookDistances corrupt_look{std::nanf(""), -10.0f, 0.0f, 999.0f};
    HeavyParams p_bad = build_heavy_params(cfg, 1u, corrupt_look);
    EXPECT_NEAR(p_bad.grass_fade_near, 40.0f, 1e-5);
    EXPECT_NEAR(p_bad.grass_fade_far, 90.0f, 1e-5);
    EXPECT_NEAR(p_bad.particle_fade_far, 70.0f, 1e-5);

    // 2. Full (Ultra) override ignores Low live_quality
    cfg.quality_scaling = qs_ultra;
    EXPECT_EQ(resolve_gtao_mode(cfg, 0u), gtao_high);
    EXPECT_NEAR(resolve_contact_max_z(cfg, 0u), 72.0f, 1e-5);
    EXPECT_EQ(effective_aniso_index(cfg, 0u), 3u);
    EXPECT_TRUE(is_outline_polish_active(cfg, 0u));

    // 3. Explicit manual GTAO overrides always respected even on Auto + Low
    cfg.quality_scaling = qs_auto;
    cfg.gtao_mode = gtao_fast;
    EXPECT_EQ(resolve_gtao_mode(cfg, 0u), gtao_fast);
    EXPECT_NEAR(resolve_contact_max_z(cfg, 0u), 32.0f, 1e-5);
    cfg.gtao_mode = gtao_ultra;
    EXPECT_EQ(resolve_gtao_mode(cfg, 0u), gtao_ultra);
    EXPECT_NEAR(resolve_contact_max_z(cfg, 0u), 72.0f, 1e-5);
    cfg.gtao_mode = gtao_off;
    EXPECT_EQ(resolve_gtao_mode(cfg, 3u), gtao_off);
    EXPECT_NEAR(resolve_contact_max_z(cfg, 3u), 0.0f, 1e-5);
    EXPECT_TRUE(!any_post_apply_strength_active(build_post_apply_strengths(cfg, 3u)));
}

void test_geo_bake_scratch_reuse_and_cache() {
    // Verify GeoBakeScratch reuses allocations with 0 extra allocs across repeated bakes,
    // handles generation rollover cleanly, produces bit-identical output, and leaks 0 bytes.
    std::vector<uint8_t> vb;
    std::vector<uint32_t> ib;
    push_digm_vert(vb, 0, 0, 0, 0, 1, 0);
    push_digm_vert(vb, 1, 0, 0, 0, 1, 0);
    push_digm_vert(vb, 1, 0, 1, 0, 1, 0);
    push_digm_vert(vb, 0, 0, 1, 0, 1, 0);
    push_digm_vert(vb, 0, 0, 0, 0, 0, 1);
    push_digm_vert(vb, 1, 0, 0, 0, 0, 1);
    push_digm_vert(vb, 1, 1, 0, 0, 0, 1);
    push_digm_vert(vb, 0, 1, 0, 0, 0, 1);
    ib = {0, 3, 2, 0, 2, 1, 4, 5, 6, 4, 6, 7};

    std::vector<GeoVert8> ref(8), out1(8), out2(8);
    EXPECT_TRUE(bake_mesh_geometry(vb.data(), 8u, ib.data(), 12u, ref.data(), &test_alloc, &test_free));

    g_alloc_count = 0;
    g_free_count = 0;
    GeoBakeScratch sc{};
    EXPECT_TRUE(bake_mesh_geometry(vb.data(), 8u, ib.data(), 12u, out1.data(), &test_alloc, &test_free, &sc));
    const int allocs_after_first = g_alloc_count;
    EXPECT_TRUE(allocs_after_first > 0);
    EXPECT_EQ(std::memcmp(ref.data(), out1.data(), ref.size() * sizeof(GeoVert8)), 0);

    // Second bake with same persistent scratch: ZERO new allocations!
    EXPECT_TRUE(bake_mesh_geometry(vb.data(), 8u, ib.data(), 12u, out2.data(), &test_alloc, &test_free, &sc));
    EXPECT_EQ(g_alloc_count, allocs_after_first);
    EXPECT_EQ(std::memcmp(ref.data(), out2.data(), ref.size() * sizeof(GeoVert8)), 0);

    // Force uint32 generation wraparound and verify bit-identical output!
    sc.gen = 0xFFFFFFFFu;
    std::memset(out2.data(), 0xAA, out2.size() * sizeof(GeoVert8));
    EXPECT_TRUE(bake_mesh_geometry(vb.data(), 8u, ib.data(), 12u, out2.data(), &test_alloc, &test_free, &sc));
    EXPECT_EQ(sc.gen, 1u);
    EXPECT_EQ(std::memcmp(ref.data(), out2.data(), ref.size() * sizeof(GeoVert8)), 0);

    sc.release(&test_free);
    EXPECT_EQ(g_alloc_count, g_free_count);

    // GeoBakeCache: lookup hit/miss, entry-count LRU eviction (cap=64), and zero leaks on clear()
    g_alloc_count = 0;
    g_free_count = 0;
    GeoBakeCache cache{};
    for (uint32_t i = 0; i < GeoBakeCache::kMaxEntries + 8u; ++i) {
        const uint64_t vh = geo_content_hash64(&i, sizeof(i), 1u);
        const uint64_t ih = geo_content_hash64(&i, sizeof(i), 2u);
        EXPECT_TRUE(cache.insert_copy(vh, ih, 8u, 12u, ref.data(),
                                      static_cast<uint32_t>(ref.size() * sizeof(GeoVert8)),
                                      &test_alloc, &test_free));
    }
    EXPECT_EQ(cache.count, GeoBakeCache::kMaxEntries);
    // Oldest entry (0) must have been evicted; newest (71) must hit!
    uint32_t k0 = 0u, k71 = 71u;
    EXPECT_TRUE(cache.lookup(geo_content_hash64(&k0, 4u, 1u), geo_content_hash64(&k0, 4u, 2u), 8u, 12u) == nullptr);
    const GeoVert8* hit = cache.lookup(geo_content_hash64(&k71, 4u, 1u), geo_content_hash64(&k71, 4u, 2u), 8u, 12u);
    EXPECT_TRUE(hit != nullptr);
    if (hit)
        EXPECT_EQ(std::memcmp(hit, ref.data(), ref.size() * sizeof(GeoVert8)), 0);
    cache.clear(&test_free);
    EXPECT_EQ(cache.count, 0u);
    EXPECT_EQ(cache.total_bytes, 0u);
    EXPECT_EQ(g_alloc_count, g_free_count);
}

} // namespace

int main() {
    test_config_and_presets();
    test_quality_scaling_and_64b_params();
    test_shader_classification_and_routing();
    test_dxbc_psv0_and_isg1();
    test_dtmat_v1_v2_and_camera_and_bluenoise();
    test_handle_map_and_pass_tracker();
    test_geo_bake_subdivided_unit_cube();
    test_geo_bake_concave_l_bracket();
    test_cb3_dirty_cache_and_utf8();
    test_geo_bake_double_sided_thin_bucket();
    test_geo_bake_scratch_reuse_and_cache();

    if (g_failures != 0) {
        std::fprintf(stderr, "FAILED %d assertions\n", g_failures);
        return 1;
    }
    std::printf("ALL HEAVY SHADERS & GEO_BAKE ASAN+UBSAN TESTS PASSED!\n");
    return 0;
}
