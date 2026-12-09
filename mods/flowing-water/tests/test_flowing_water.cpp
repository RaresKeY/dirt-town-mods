// Clean-room host unit tests for Dirt Town Flowing Water core & 2D texture synthesis.
// Compiled & run under AddressSanitizer + UndefinedBehaviorSanitizer.

#include "../src/fw_core.h"
#include "../src/fw_texture.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                   \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (0)

bool fake_exists_true(const char*, void*) { return true; }
bool fake_exists_false(const char*, void*) { return false; }

struct SyntheticPsvResource {
    uint32_t res_type;
    uint32_t space;
    uint32_t lower;
    uint32_t upper;
};

constexpr uint32_t kResSampler = 1u;
constexpr uint32_t kResCBuffer = 2u;
constexpr uint32_t kResSrvRaw  = 5u;

std::vector<uint8_t> make_synthetic_dxbc_psv0(const std::vector<SyntheticPsvResource>& binds) {
    std::vector<uint8_t> psv;
    auto push_u32 = [&](uint32_t v) {
        const size_t o = psv.size();
        psv.resize(o + 4u);
        std::memcpy(psv.data() + o, &v, 4u);
    };
    push_u32(24u);
    psv.resize(psv.size() + 24u, 0u);
    push_u32(static_cast<uint32_t>(binds.size()));
    if (!binds.empty()) {
        push_u32(24u);
        for (const auto& b : binds) {
            push_u32(b.res_type);
            push_u32(b.space);
            push_u32(b.lower);
            push_u32(b.upper);
            push_u32(0u);
            push_u32(0u);
        }
    }

    const uint32_t header_bytes = 32u + 4u;
    const uint32_t total_bytes = header_bytes + 8u + static_cast<uint32_t>(psv.size());
    std::vector<uint8_t> out(total_bytes, 0u);
    std::memcpy(out.data(), "DXBC", 4u);
    auto write_u32 = [&](size_t off, uint32_t v) { std::memcpy(out.data() + off, &v, 4u); };
    write_u32(20u, 1u);
    write_u32(24u, total_bytes);
    write_u32(28u, 1u);
    write_u32(32u, header_bytes);
    std::memcpy(out.data() + header_bytes, "PSV0", 4u);
    write_u32(header_bytes + 4u, static_cast<uint32_t>(psv.size()));
    std::memcpy(out.data() + header_bytes + 8u, psv.data(), psv.size());
    return out;
}

void test_presets_and_toml_roundtrip() {
    using namespace dt_fw;
    const WaterPreset presets[5] = {
        preset_classic_2d, preset_crisp_stream, preset_calm_glass, preset_stylized_2d, preset_stock
    };
    for (WaterPreset p : presets) {
        const WaterConfig cfg = make_preset_config(p);
        CHECK(detect_preset(cfg) == p);
        CHECK(preset_toml_name(p) != nullptr && preset_toml_name(p)[0] != '\0');
        CHECK(preset_label(p) != nullptr && preset_label(p)[0] != '\0');

        WaterPreset parsed_tok = preset_custom;
        CHECK(parse_preset_token(preset_toml_name(p), parsed_tok));
        CHECK(parsed_tok == p);

        char buf[1024]{};
        const size_t n = format_config_toml(cfg, buf, sizeof(buf));
        CHECK(n > 32u && n < sizeof(buf));

        WaterConfig round{};
        CHECK(parse_config_toml(buf, n, round));
        CHECK(round.master_enable == cfg.master_enable);
        CHECK(std::fabs(round.ripple_strength - cfg.ripple_strength) < 0.015f);
        CHECK(std::fabs(round.flow_speed_scale - cfg.flow_speed_scale) < 0.015f);
        CHECK(std::fabs(round.foam_strength - cfg.foam_strength) < 0.015f);
        CHECK(std::fabs(round.caustics_strength - cfg.caustics_strength) < 0.015f);
        CHECK(std::fabs(round.sparkle_strength - cfg.sparkle_strength) < 0.015f);
        CHECK(std::fabs(round.retro_stylized - cfg.retro_stylized) < 0.015f);
        CHECK(detect_preset(round) == p);
    }

    // Aliases
    WaterPreset tok = preset_custom;
    CHECK(parse_preset_token("off", tok) && tok == preset_stock);
    CHECK(parse_preset_token("0", tok) && tok == preset_stock);
    CHECK(parse_preset_token("classic", tok) && tok == preset_classic_2d);
    CHECK(parse_preset_token("retro", tok) && tok == preset_stylized_2d);
    CHECK(parse_preset_token("crisp", tok) && tok == preset_crisp_stream);
    CHECK(parse_preset_token("calm", tok) && tok == preset_calm_glass);
    CHECK(!parse_preset_token("nonsense_preset", tok));

    // Custom combination detection
    WaterConfig custom = make_preset_config(preset_classic_2d);
    custom.foam_strength = 1.65f;
    custom.caustics_strength = 0.25f;
    CHECK(detect_preset(custom) == preset_custom);

    char buf[1024]{};
    const size_t n = format_config_toml(custom, buf, sizeof(buf));
    WaterConfig custom_rt{};
    CHECK(parse_config_toml(buf, n, custom_rt));
    CHECK(detect_preset(custom_rt) == preset_custom);
    CHECK(std::fabs(custom_rt.foam_strength - 1.65f) < 0.02f);
    CHECK(std::fabs(custom_rt.caustics_strength - 0.25f) < 0.02f);
}

void test_water_params_layout() {
    using namespace dt_fw;
    static_assert(sizeof(WaterParams) == 64u, "WaterParams must match 64-byte cb2");

    const WaterParams p_stock = build_water_params(make_preset_config(preset_stock), 12.5f);
    CHECK(p_stock.wp_weights[0] == 0.0f);
    CHECK(p_stock.wp_flow[0] == 12.5f);

    const WaterParams p_classic = build_water_params(make_preset_config(preset_classic_2d), 42.25f);
    CHECK(p_classic.wp_weights[0] > 0.5f);
    CHECK(p_classic.wp_weights[1] > 0.5f);
    CHECK(p_classic.wp_weights[2] > 0.5f);
    CHECK(p_classic.wp_weights[3] > 0.5f);
    CHECK(p_classic.wp_flow[0] == 42.25f);
    CHECK(p_classic.wp_style[3] < 0.1f);

    const WaterParams p_styl = build_water_params(make_preset_config(preset_stylized_2d), 5.0f);
    CHECK(p_styl.wp_weights[0] > 0.5f);
    CHECK(p_styl.wp_style[3] > 0.9f);

    const WaterParams p_calm = build_water_params(make_preset_config(preset_calm_glass), 1.0f);
    const WaterParams p_crisp = build_water_params(make_preset_config(preset_crisp_stream), 1.0f);
    CHECK(p_calm.wp_weights[1] < p_crisp.wp_weights[1]);
    CHECK(p_calm.wp_flow[1] < p_crisp.wp_flow[1]);
}

void test_stem_filter_and_override() {
    using namespace dt_fw;
    CHECK(is_water_shader_stem("water_patch_fs"));
    CHECK(is_water_shader_stem("water_patch_culvert_fs"));
    CHECK(is_water_shader_stem("water_fs"));
    CHECK(is_water_shader_stem("WATER_PATCH_FS"));
    CHECK(!is_water_shader_stem("water_vs"));
    CHECK(!is_water_shader_stem("water_pipe_vs"));
    CHECK(!is_water_shader_stem("water_flow_fs"));
    CHECK(!is_water_shader_stem("terrain_fs"));
    CHECK(!is_water_shader_stem("truck_fs"));
    CHECK(!is_water_shader_stem(""));

    char out[512]{};
    CHECK(resolve_water_shader_override("C:\\Game\\mods\\flowing-water", "shaders/water_patch_fs.dxil",
                                        out, sizeof(out), &fake_exists_true, nullptr));
    CHECK(std::strcmp(out, "C:\\Game\\mods\\flowing-water\\shaders\\water_patch_fs.dxil") == 0);

    CHECK(resolve_water_shader_override("C:\\Game\\mods\\flowing-water", "shaders\\water_fs.dxil",
                                        out, sizeof(out), &fake_exists_true, nullptr));
    CHECK(std::strcmp(out, "C:\\Game\\mods\\flowing-water\\shaders\\water_fs.dxil") == 0);

    CHECK(!resolve_water_shader_override("C:\\Game\\mods\\flowing-water", "shaders/terrain_fs.dxil",
                                         out, sizeof(out), &fake_exists_true, nullptr));
    CHECK(!resolve_water_shader_override("C:\\Game\\mods\\flowing-water", "shaders/water_flow_fs.dxil",
                                         out, sizeof(out), &fake_exists_true, nullptr));
    CHECK(!resolve_water_shader_override("C:\\Game\\mods\\flowing-water", "shaders/water_patch_fs.dxil",
                                         out, sizeof(out), &fake_exists_false, nullptr));
}

void test_psv0_and_sampler_gate() {
    using namespace dt_fw;
    auto dxbc = make_synthetic_dxbc_psv0({
        {kResCBuffer, 3u, 0u, 0u},
        {kResCBuffer, 3u, 1u, 1u},
        {kResCBuffer, 3u, 2u, 2u},
        {kResSampler, 2u, 0u, 0u},
        {kResSampler, 2u, 1u, 1u},
        {kResSrvRaw,  2u, 2u, 2u},
        {kResSrvRaw,  2u, 3u, 3u},
    });
    Psv0Resources r{};
    CHECK(parse_dxil_psv0_resources(dxbc.data(), dxbc.size(), r));
    CHECK(r.space2_samplers == 2u);
    CHECK(r.space3_cbuffers == 3u);
    CHECK(is_water_extra_sampler(1u, r.space2_samplers, r.space3_cbuffers));
    CHECK(is_water_extra_sampler(1u, 2u, r.space2_samplers, r.space3_cbuffers));
    // Must strictly REJECT standalone vehicle-optimization mesh_fs/part_fs (+1 Texture2DArray, stock_cbuffers == 3)!
    CHECK(!is_water_extra_sampler(1u, 3u, 2u, 3u));
    CHECK(!is_water_extra_sampler(1u, 1u, 2u, 3u));
    CHECK(!is_water_extra_sampler(1u, 4u, 2u, 3u));

    CHECK(!is_water_extra_sampler(1u, 1u, 2u));
    CHECK(!is_water_extra_sampler(1u, 3u, 4u));
    CHECK(!is_water_extra_sampler(1u, 4u, 4u));
    CHECK(!is_water_extra_sampler(1u, 2u, 2u));
    CHECK(!is_water_extra_sampler(1u, 2u, 4u));
}

void test_handle_map() {
    using namespace dt_fw;
    HandleMap<16u, uint32_t> m{};
    m.clear();
    void* k1 = reinterpret_cast<void*>(0x1000u);
    void* k2 = reinterpret_cast<void*>(0x2000u);
    void* k3 = reinterpret_cast<void*>(0x3000u);
    CHECK(m.insert(k1, 11u));
    CHECK(m.insert(k2, 22u));
    CHECK(m.insert(k3, 33u));
    uint32_t v = 0u;
    CHECK(m.lookup(k1, v) && v == 11u);
    CHECK(m.lookup(k2, v) && v == 22u);
    CHECK(m.insert(k2, 99u));
    CHECK(m.lookup(k2, v) && v == 99u);
    m.remove(k2);
    CHECK(!m.lookup(k2, v));
    CHECK(m.lookup(k3, v) && v == 33u);
}

void test_2d_water_texture_quality() {
    using namespace dt_fw;
    CHECK(kWaterTexSize == 512u);
    CHECK(kWaterTexMips == 10u);
    CHECK(kWaterTexTotalBytes == 1398100u);

    std::vector<uint8_t> buf(kWaterTexTotalBytes, 0u);
    CHECK(!generate_water_2d_mips(nullptr, kWaterTexTotalBytes));
    CHECK(!generate_water_2d_mips(buf.data(), kWaterTexTotalBytes - 1u));
    CHECK(generate_water_2d_mips(buf.data(), buf.size()));

    constexpr uint32_t W = kWaterTexSize;
    double mean_r = 0.0, mean_g = 0.0;
    uint8_t min_b = 255u, max_b = 0u, min_a = 255u, max_a = 0u;
    for (uint32_t i = 0u; i < W * W; ++i) {
        const uint8_t* px = buf.data() + i * 4u;
        mean_r += px[0];
        mean_g += px[1];
        if (px[2] < min_b) min_b = px[2];
        if (px[2] > max_b) max_b = px[2];
        if (px[3] < min_a) min_a = px[3];
        if (px[3] > max_a) max_a = px[3];
    }
    mean_r /= static_cast<double>(W * W);
    mean_g /= static_cast<double>(W * W);
    CHECK(std::fabs(mean_r - 127.5) < 4.0);
    CHECK(std::fabs(mean_g - 127.5) < 4.0);
    CHECK(min_b < 20u && max_b > 200u);
    CHECK(min_a < 20u && max_a > 200u);

    double var_r = 0.0, var_g = 0.0;
    for (uint32_t i = 0u; i < W * W; ++i) {
        const uint8_t* px = buf.data() + i * 4u;
        const double dr = px[0] - mean_r;
        const double dg = px[1] - mean_g;
        var_r += dr * dr;
        var_g += dg * dg;
    }
    const double std_r = std::sqrt(var_r / static_cast<double>(W * W));
    const double std_g = std::sqrt(var_g / static_cast<double>(W * W));
    CHECK(std_r > 12.0 && std_r < 85.0);
    CHECK(std_g > 12.0 && std_g < 85.0);

    double seam_x = 0.0, seam_y = 0.0, interior_x = 0.0;
    for (uint32_t y = 0u; y < W; ++y) {
        const uint8_t* p0 = buf.data() + (y * W + 0u) * 4u;
        const uint8_t* p1 = buf.data() + (y * W + (W - 1u)) * 4u;
        const uint8_t* p_mid0 = buf.data() + (y * W + 255u) * 4u;
        const uint8_t* p_mid1 = buf.data() + (y * W + 256u) * 4u;
        for (int c = 0; c < 4; ++c) {
            seam_x += std::fabs(double(p0[c]) - double(p1[c]));
            interior_x += std::fabs(double(p_mid0[c]) - double(p_mid1[c]));
        }
    }
    for (uint32_t x = 0u; x < W; ++x) {
        const uint8_t* p0 = buf.data() + (0u * W + x) * 4u;
        const uint8_t* p1 = buf.data() + ((W - 1u) * W + x) * 4u;
        for (int c = 0; c < 4; ++c)
            seam_y += std::fabs(double(p0[c]) - double(p1[c]));
    }
    seam_x /= static_cast<double>(W * 4u);
    seam_y /= static_cast<double>(W * 4u);
    interior_x /= static_cast<double>(W * 4u);
    CHECK(seam_x < interior_x * 1.5 + 1.0);
    CHECK(seam_y < interior_x * 1.5 + 1.0);

    // Toksvig mip damping: mip 9 (1x1) normal should converge cleanly near flat (127..128)
    const uint8_t* mip9 = buf.data() + (kWaterTexTotalBytes - 4u);
    CHECK(std::abs(int(mip9[0]) - 128) <= 3);
    CHECK(std::abs(int(mip9[1]) - 128) <= 3);
}

} // namespace

int main() {
    test_presets_and_toml_roundtrip();
    test_water_params_layout();
    test_stem_filter_and_override();
    test_psv0_and_sampler_gate();
    test_handle_map();
    test_2d_water_texture_quality();
    if (g_failures == 0) {
        std::printf("ALL flowing-water C++ tests PASSED!\n");
        return 0;
    }
    std::fprintf(stderr, "flowing-water C++ tests FAILED (%d failures)\n", g_failures);
    return 1;
}
