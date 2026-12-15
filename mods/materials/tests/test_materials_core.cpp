// Host ASan+UBSan unit tests for Dirt Town Materials & Shaders (material_core).

#include "material_core.h"

#include <cstdio>
#include <cstring>

using namespace dt_mat;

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

bool always_exists(const char*, void*) { return true; }

struct AllowList {
    const char* const* paths;
    size_t count;
};

bool list_exists(const char* path, void* ctx) {
    const auto* al = static_cast<const AllowList*>(ctx);
    for (size_t i = 0; i < al->count; ++i) {
        if (str_eq(path, al->paths[i]))
            return true;
    }
    return false;
}

void test_painted_glass_classification() {
    EXPECT_EQ(classify_shader_stem("mesh_glass_paint_fs"), scat_vehicles);
    EXPECT_EQ(classify_shader_stem("mesh_glass_paint_over_fs"), scat_vehicles);
    EXPECT_EQ(classify_shader_stem("MESH_GLASS_PAINT_FS"), scat_vehicles);
    EXPECT_EQ(classify_shader_stem("mesh_paint_fs"), scat_vehicles);
    EXPECT_EQ(classify_shader_stem("terrain_fs"), scat_terrain);
    EXPECT_EQ(classify_shader_stem("tree_fs"), scat_foliage);
    EXPECT_EQ(classify_shader_stem("grass_tuft_fs"), scat_grass);
    EXPECT_EQ(classify_shader_stem("clod_vs"), scat_particles);
    EXPECT_EQ(classify_shader_stem("sky_fs"), scat_none);
}

void test_vehicle_vertex_layout_selection() {
    MaterialState st{};
    reset_state(st);
    str_copy(st.mod_dir, sizeof(st.mod_dir), "materials");
    st.has_unified_pbr = 1u;
    const char* paths[] = {
        "materials/shaders/mesh_vs.dxil", "materials/shaders/part_vs.dxil",
        "materials/shaders/skin_vs.dxil", "materials/shaders/tube_vs.dxil",
        "materials/shaders/mesh_glass_paint_over_fs.dxil", "materials/shaders/tree_fs.dxil",
        "materials/shaders_clean/mesh_vs.dxil", "materials/shaders_clean/part_vs.dxil",
    };
    AllowList files{paths, sizeof(paths) / sizeof(paths[0])};
    char out[kMaxPathLen];
    auto resolves = [&](const char* path, const char* expected) {
        const bool ok = resolve_shader_override(st, path, out, sizeof(out), list_exists, &files);
        EXPECT_TRUE(expected ? ok && str_eq(out, expected) : !ok && out[0] == '\0');
    };
    st.vehicle_inputs = select_vehicle_inputs(st.mod_dir, false, list_exists, &files);
    EXPECT_EQ(st.vehicle_inputs, vehicle_standalone);
    resolves("shaders/mesh_vs.dxil", paths[6]);
    resolves("shaders/part_vs.dxil", paths[7]);
    resolves("shaders/skin_vs.dxil", paths[2]);
    resolves("shaders/tube_vs.dxil", paths[3]);
    resolves("shaders/mesh_glass_paint_over_fs.dxil", paths[4]);
    st.toggles.vehicles = mode_off;
    resolves("shaders/mesh_vs.dxil", nullptr);
    st.toggles.vehicles = mode_pbr;
    --files.count;
    st.vehicle_inputs = select_vehicle_inputs(st.mod_dir, false, list_exists, &files);
    EXPECT_EQ(st.vehicle_inputs, vehicle_unavailable);
    resolves("shaders/mesh_vs.dxil", nullptr);
    resolves("shaders/mesh_glass_paint_over_fs.dxil", nullptr);
    resolves("shaders/tree_fs.dxil", paths[5]);
    st.vehicle_inputs = select_vehicle_inputs(st.mod_dir, true, list_exists, &files);
    EXPECT_EQ(st.vehicle_inputs, vehicle_companion);
    resolves("shaders/mesh_vs.dxil", paths[0]);
    resolves("shaders/part_vs.dxil", paths[1]);
    resolves("shaders/mesh_glass_paint_over_fs.dxil", paths[4]);
}

void test_external_pack_fallthrough_and_atlas() {
    MaterialState st{};
    reset_state(st);
    str_copy(st.game_dir, sizeof(st.game_dir), "C:/Games/Dirt Town");
    str_copy(st.mod_dir, sizeof(st.mod_dir), "C:/Games/Dirt Town/mods/materials");
    st.has_unified_pbr = 1;
    st.has_unified_procedural = 1;
    st.has_unified_atlas = 1;

    PackEntry ext{};
    const char* manifest = "id = \"custom-look\"\nname = \"Custom Look\"\npriority = 90\nenabled = true\n";
    EXPECT_TRUE(parse_pack_manifest(manifest, std::strlen(manifest), "custom-look", ext));
    ext.has_shaders = 1;
    ext.shader_count = 4;
    ext.has_atlas = 1;
    EXPECT_TRUE(add_discovered_pack(st, ext));

    const char* existing_files[] = {
        "C:/Games/Dirt Town/mods/materials/shaders/terrain_fs.dxil",
        "C:/Games/Dirt Town/mods/materials/shaders/mesh_glass_paint_fs.dxil",
        "C:/Games/Dirt Town/mods/materials/shaders_procedural/terrain_fs.dxil",
        "C:/Games/Dirt Town/mods/materials/materials.dtmat",
        "C:/Games/Dirt Town/mods/custom-look/shaders/terrain_fs.dxil",
        "C:/Games/Dirt Town/mods/custom-look/shaders/tree_fs.dxil",
        "C:/Games/Dirt Town/mods/custom-look/shaders/sky_fs.dxil",
        "C:/Games/Dirt Town/mods/custom-look/materials.dtmat",
    };
    AllowList al{existing_files, sizeof(existing_files) / sizeof(existing_files[0])};

    char out[kMaxPathLen];

    // 1. Unified PBR takes priority for enabled categories, including Build 27184849 painted glass.
    EXPECT_TRUE(resolve_shader_override(st, "shaders/terrain_fs.dxil", out, sizeof(out), list_exists, &al));
    EXPECT_TRUE(str_eq(out, "C:/Games/Dirt Town/mods/materials/shaders/terrain_fs.dxil"));
    EXPECT_TRUE(resolve_shader_override(st, "shaders/mesh_glass_paint_fs.dxil", out, sizeof(out), list_exists, &al));
    EXPECT_TRUE(str_eq(out, "C:/Games/Dirt Town/mods/materials/shaders/mesh_glass_paint_fs.dxil"));

    // 2. Unmatched stem (sky_fs -> scat_none) falls through to active external pack.
    EXPECT_TRUE(resolve_shader_override(st, "shaders/sky_fs.dxil", out, sizeof(out), list_exists, &al));
    EXPECT_TRUE(str_eq(out, "C:/Games/Dirt Town/mods/custom-look/shaders/sky_fs.dxil"));

    // 3. Unified category missing a file (tree_fs not in unified list) falls through to active external pack.
    EXPECT_TRUE(resolve_shader_override(st, "shaders/tree_fs.dxil", out, sizeof(out), list_exists, &al));
    EXPECT_TRUE(str_eq(out, "C:/Games/Dirt Town/mods/custom-look/shaders/tree_fs.dxil"));

    // 4. Disabling unified terrain (mode_off) falls through cleanly to active external pack!
    st.toggles.terrain = mode_off;
    EXPECT_TRUE(resolve_shader_override(st, "shaders/terrain_fs.dxil", out, sizeof(out), list_exists, &al));
    EXPECT_TRUE(str_eq(out, "C:/Games/Dirt Town/mods/custom-look/shaders/terrain_fs.dxil"));

    // 5. Atlas resolution: unified PBR on -> unified atlas; all unified PBR off -> external pack atlas!
    EXPECT_TRUE(resolve_pack_atlas_path(st, out, sizeof(out), list_exists, &al));
    EXPECT_TRUE(str_eq(out, "C:/Games/Dirt Town/mods/materials/materials.dtmat"));

    apply_preset(st.toggles, preset_off);
    EXPECT_TRUE(resolve_pack_atlas_path(st, out, sizeof(out), list_exists, &al));
    EXPECT_TRUE(str_eq(out, "C:/Games/Dirt Town/mods/custom-look/materials.dtmat"));

    // 6. Disabling external pack too -> pure stock (no shader override, no atlas even with always_exists).
    EXPECT_TRUE(select_active_pack(st, "off"));
    EXPECT_TRUE(!resolve_shader_override(st, "shaders/terrain_fs.dxil", out, sizeof(out), always_exists, nullptr));
    EXPECT_TRUE(!resolve_shader_override(st, "shaders/sky_fs.dxil", out, sizeof(out), always_exists, nullptr));
    EXPECT_TRUE(!resolve_pack_atlas_path(st, out, sizeof(out), always_exists, nullptr));
}

void test_utf8_wide_roundtrip() {
    char16_t wide[128]{};
    char back[256]{};

    // ASCII + Latin-1 (2-byte UTF-8) + CJK (3-byte UTF-8) + Emoji (4-byte UTF-8 -> UTF-16 surrogate pair)
    const char* path = "C:/Steam/J\xC3\xA9r\xC3\xB4me/\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E/\xF0\x9F\x9A\x9C/dirttown";
    EXPECT_TRUE(utf8_to_wide(path, wide, sizeof(wide) / sizeof(wide[0])));
    EXPECT_TRUE(wide_to_utf8(wide, back, sizeof(back)));
    EXPECT_TRUE(str_eq(back, path));

    // Verify specific UTF-16 code units: 'é' = U+00E9, '日' = U+65E5, tractor U+1F69C = 0xD83D 0xDE9C
    EXPECT_EQ(wide[10], static_cast<char16_t>(0x00E9));
    EXPECT_EQ(wide[16], static_cast<char16_t>(0x65E5));
    EXPECT_EQ(wide[20], static_cast<char16_t>(0xD83D));
    EXPECT_EQ(wide[21], static_cast<char16_t>(0xDE9C));

    // Reject malformed UTF-8 (overlong 2-byte ASCII, lone continuation, truncated 3-byte, surrogate in UTF-8)
    EXPECT_TRUE(!utf8_to_wide("\xC0\xAF", wide, 16));
    EXPECT_TRUE(!utf8_to_wide("\x80", wide, 16));
    EXPECT_TRUE(!utf8_to_wide("\xE6\x97", wide, 16));
    EXPECT_TRUE(!utf8_to_wide("\xED\xA0\x80", wide, 16));

    // Reject buffer too small
    char16_t tiny[4]{};
    EXPECT_TRUE(!utf8_to_wide("abcdef", tiny, 4));

    // Reject lone UTF-16 surrogates
    const char16_t bad_hi[2] = {0xD800, 0};
    const char16_t bad_lo[2] = {0xDC00, 0};
    EXPECT_TRUE(!wide_to_utf8(bad_hi, back, sizeof(back)));
    EXPECT_TRUE(!wide_to_utf8(bad_lo, back, sizeof(back)));
}

void write_u32_le(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
}

void test_quality_scaling_and_material_params() {
    EXPECT_EQ(sizeof(MaterialParams), 32u);
    EXPECT_EQ(clamp_quality_preset(-5), 0u);
    EXPECT_EQ(clamp_quality_preset(0), 0u);
    EXPECT_EQ(clamp_quality_preset(2), 2u);
    EXPECT_EQ(clamp_quality_preset(99), 3u);

    EXPECT_EQ(effective_quality_tier(qs_auto, 0u), 0u);
    EXPECT_EQ(effective_quality_tier(qs_auto, 1u), 1u);
    EXPECT_EQ(effective_quality_tier(qs_auto, 2u), 2u);
    EXPECT_EQ(effective_quality_tier(qs_auto, 3u), 3u);
    EXPECT_EQ(effective_quality_tier(qs_ultra, 0u), 3u);
    EXPECT_EQ(effective_quality_tier(qs_ultra, 1u), 3u);

    const LookDistances def_low = default_look_distances(0u);
    const LookDistances def_med = default_look_distances(1u);
    const LookDistances def_high = default_look_distances(2u);
    const LookDistances def_ultra = default_look_distances(3u);

    // Low (auto): 1-tap planar (hex_lod_far == 0), tight world/grass/wear/particle fades.
    const MaterialParams p_low = build_material_params(qs_auto, 0u, def_low);
    EXPECT_TRUE(p_low.world_fade_near == 45.0f && p_low.world_fade_far == 110.0f);
    EXPECT_TRUE(p_low.hex_lod_near == 0.0f && p_low.hex_lod_far == 0.0f);
    EXPECT_TRUE(p_low.grass_fade_near == 25.0f && p_low.grass_fade_far == 60.0f);
    EXPECT_TRUE(p_low.wear_fade_far == 36.0f);
    EXPECT_TRUE(p_low.particle_fade_far == 35.0f);

    // Medium (auto): hex enabled with smooth fade, 90 m grass, 70 m particles.
    const MaterialParams p_med = build_material_params(qs_auto, 1u, def_med);
    EXPECT_TRUE(p_med.world_fade_near == 65.0f && p_med.world_fade_far == 160.0f);
    EXPECT_TRUE(p_med.hex_lod_near == 35.0f && p_med.hex_lod_far == 55.0f);
    EXPECT_TRUE(p_med.grass_fade_near == 40.0f && p_med.grass_fade_far == 90.0f);
    EXPECT_TRUE(p_med.wear_fade_far == 52.0f);
    EXPECT_TRUE(p_med.particle_fade_far == 70.0f);

    // High (auto) vs Ultra (auto)
    const MaterialParams p_high = build_material_params(qs_auto, 2u, def_high);
    const MaterialParams p_ultra = build_material_params(qs_auto, 3u, def_ultra);
    EXPECT_TRUE(p_high.world_fade_far == 210.0f && p_high.hex_lod_far == 95.0f);
    EXPECT_TRUE(p_ultra.world_fade_near == 105.0f && p_ultra.world_fade_far == 260.0f);
    EXPECT_TRUE(p_ultra.hex_lod_near == 95.0f && p_ultra.hex_lod_far == 140.0f);
    EXPECT_TRUE(p_ultra.grass_fade_near == 60.0f && p_ultra.grass_fade_far == 135.0f);
    EXPECT_TRUE(p_ultra.wear_fade_far == 88.0f && p_ultra.particle_fade_far == 140.0f);

    // Full (Ultra) override on Low preset still yields Ultra ranges!
    const MaterialParams p_forced = build_material_params(qs_ultra, 0u, def_low);
    EXPECT_TRUE(p_forced.world_fade_far == 260.0f && p_forced.hex_lod_far == 140.0f);
    EXPECT_TRUE(p_forced.grass_fade_far == 135.0f && p_forced.wear_fade_far == 88.0f);

    // Sanitizer catches garbage LookDistances cleanly.
    const LookDistances bad{0.0f, -5.0f, 1e9f, 0.0f};
    const LookDistances clean = sanitize_look_distances(bad, 1u);
    EXPECT_TRUE(clean.grass_near == 40.0f && clean.grass_radius == 90.0f);
    EXPECT_TRUE(clean.terrain_lod_scale == 1.0f && clean.clods_reach == 1.0f);

    // Scene pass & ParamsPushCache dirty tracking.
    int dummy_depth = 0;
    EXPECT_TRUE(!is_scene_render_pass(0u, &dummy_depth));
    EXPECT_TRUE(!is_scene_render_pass(1u, nullptr));
    EXPECT_TRUE(is_scene_render_pass(1u, &dummy_depth));

    ParamsPushCache cache{};
    cache.reset();
    int cmd_a = 0, cmd_b = 0;
    EXPECT_TRUE(!cache.should_push(nullptr, 1u));
    EXPECT_TRUE(cache.should_push(&cmd_a, 1u));
    EXPECT_TRUE(!cache.should_push(&cmd_a, 1u));
    EXPECT_TRUE(cache.should_push(&cmd_a, 2u));
    EXPECT_TRUE(cache.should_push(&cmd_b, 2u));
    EXPECT_TRUE(cache.should_push(&cmd_b, 2u, true));
}

void test_quality_scaling_toml_roundtrip() {
    MaterialState st{};
    reset_state(st);
    EXPECT_EQ(st.quality_scaling, qs_auto);

    st.quality_scaling = qs_ultra;
    char toml[2048]{};
    const size_t n = serialize_materials_config(st, toml, sizeof(toml));
    EXPECT_TRUE(n > 0u);
    EXPECT_TRUE(std::strstr(toml, "quality_scaling = \"ultra\"") != nullptr);

    MaterialState parsed{};
    reset_state(parsed);
    EXPECT_TRUE(parse_materials_config(toml, n, parsed));
    EXPECT_EQ(parsed.quality_scaling, qs_ultra);

    const char* auto_toml = "quality_scaling = \"auto\"\nterrain = \"pbr\"\n";
    EXPECT_TRUE(parse_materials_config(auto_toml, std::strlen(auto_toml), parsed));
    EXPECT_EQ(parsed.quality_scaling, qs_auto);
}

void test_psv0_resource_parser() {
    // Minimal synthetic DXBC with a single PSV0 chunk containing 4 resource bindings
    // (PSVResourceType: 1 = Sampler, 2 = CBV):
    //   1) cb0, space3 (res_type=2)
    //   2) cb3, space3 (res_type=2) -> space3_cbuffers must be 4 (cb3+1)
    //   3) s0..s3, space2 (res_type=1, count=4) -> space2_samplers = 4
    //   4) s4..s5, space2 (res_type=1, count=2) -> space2_samplers = 6
    uint8_t buf[256]{};
    buf[0] = 'D'; buf[1] = 'X'; buf[2] = 'B'; buf[3] = 'C';
    const uint32_t chunk_off = 36u;
    const uint32_t psv_info_sz = 24u;
    const uint32_t res_count = 4u;
    const uint32_t res_size = 16u;
    const uint32_t psv_payload = 4u + psv_info_sz + 8u + res_count * res_size;
    const uint32_t total_size = chunk_off + 8u + psv_payload;

    write_u32_le(buf + 24u, total_size);
    write_u32_le(buf + 28u, 1u);         // part_count = 1
    write_u32_le(buf + 32u, chunk_off);  // part_offset[0]

    buf[chunk_off + 0u] = 'P'; buf[chunk_off + 1u] = 'S'; buf[chunk_off + 2u] = 'V'; buf[chunk_off + 3u] = '0';
    write_u32_le(buf + chunk_off + 4u, psv_payload);

    size_t pos = chunk_off + 8u;
    write_u32_le(buf + pos, psv_info_sz);
    pos += 4u + psv_info_sz;
    write_u32_le(buf + pos, res_count);
    write_u32_le(buf + pos + 4u, res_size);
    pos += 8u;

    auto write_bind = [&](uint32_t rtype, uint32_t space, uint32_t lo, uint32_t hi) {
        write_u32_le(buf + pos + 0u, rtype);
        write_u32_le(buf + pos + 4u, space);
        write_u32_le(buf + pos + 8u, lo);
        write_u32_le(buf + pos + 12u, hi);
        pos += res_size;
    };
    write_bind(2u, 3u, 0u, 0u);
    write_bind(2u, 3u, 3u, 3u);
    write_bind(1u, 2u, 0u, 3u);
    write_bind(1u, 2u, 4u, 5u);

    Psv0Resources r{};
    EXPECT_TRUE(parse_dxil_psv0_resources(buf, total_size, r));
    EXPECT_EQ(r.space2_samplers, 6u);
    EXPECT_EQ(r.space3_cbuffers, 4u);

    uint32_t smp_only = 0u;
    EXPECT_TRUE(parse_dxil_space2_samplers(buf, total_size, smp_only));
    EXPECT_EQ(smp_only, 6u);
}

} // namespace

int main() {
    test_painted_glass_classification();
    test_vehicle_vertex_layout_selection();
    test_external_pack_fallthrough_and_atlas();
    test_utf8_wide_roundtrip();
    test_quality_scaling_and_material_params();
    test_quality_scaling_toml_roundtrip();
    test_psv0_resource_parser();

    if (g_failures != 0) {
        std::fprintf(stderr, "FAILED %d assertions\n", g_failures);
        return 1;
    }
    std::printf("ALL MATERIALS CORE ASAN+UBSAN TESTS PASSED!\n");
    return 0;
}
