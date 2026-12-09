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

} // namespace

int main() {
    test_painted_glass_classification();
    test_external_pack_fallthrough_and_atlas();
    test_utf8_wide_roundtrip();

    if (g_failures != 0) {
        std::fprintf(stderr, "FAILED %d assertions\n", g_failures);
        return 1;
    }
    std::printf("ALL MATERIALS CORE ASAN+UBSAN TESTS PASSED!\n");
    return 0;
}
