#include "vehicle_opt_core.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

using namespace dt_vopt;

namespace {

void push_u32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void push_u64(std::vector<uint8_t>& out, uint64_t v) {
    push_u32(out, static_cast<uint32_t>(v & 0xFFFFFFFFull));
    push_u32(out, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFull));
}

void push_fcc(std::vector<uint8_t>& out, const char fcc[4]) {
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<uint8_t>(fcc[i]));
}

struct SigElemSpec {
    const char* name;
    uint32_t sem_idx;
    uint32_t sys_val;
    uint32_t comp_type;
    uint32_t reg;
    uint8_t mask;
};

std::vector<uint8_t> make_dxbc_with_sig(const char fcc[4], const std::vector<SigElemSpec>& elems) {
    const bool is_isg1 = (fcc[3] == '1');
    const uint32_t stride = is_isg1 ? 32u : 24u;
    std::vector<uint8_t> chunk;
    push_u32(chunk, static_cast<uint32_t>(elems.size()));
    push_u32(chunk, 8u);

    std::vector<uint8_t> strtab;
    std::vector<uint32_t> name_offs;
    const uint32_t str_base = 8u + static_cast<uint32_t>(elems.size()) * stride;
    for (const auto& e : elems) {
        name_offs.push_back(str_base + static_cast<uint32_t>(strtab.size()));
        for (size_t i = 0; e.name[i] != '\0'; ++i)
            strtab.push_back(static_cast<uint8_t>(e.name[i]));
        strtab.push_back(0u);
    }
    for (size_t i = 0; i < elems.size(); ++i) {
        const auto& e = elems[i];
        if (is_isg1)
            push_u32(chunk, 0u); // stream
        push_u32(chunk, name_offs[i]);
        push_u32(chunk, e.sem_idx);
        push_u32(chunk, e.sys_val);
        push_u32(chunk, e.comp_type);
        push_u32(chunk, e.reg);
        chunk.push_back(e.mask);
        chunk.push_back(e.mask);
        chunk.push_back(0u);
        chunk.push_back(0u);
        if (is_isg1)
            push_u32(chunk, 0u); // min_precision
    }
    chunk.insert(chunk.end(), strtab.begin(), strtab.end());

    std::vector<uint8_t> dxbc;
    push_fcc(dxbc, "DXBC");
    for (int i = 0; i < 4; ++i) push_u32(dxbc, 0u); // hash
    push_u32(dxbc, 1u); // version
    push_u32(dxbc, 36u + 8u + static_cast<uint32_t>(chunk.size())); // total size
    push_u32(dxbc, 1u); // part count
    push_u32(dxbc, 36u); // part offset
    push_fcc(dxbc, fcc);
    push_u32(dxbc, static_cast<uint32_t>(chunk.size()));
    dxbc.insert(dxbc.end(), chunk.begin(), chunk.end());
    return dxbc;
}

struct PsvResSpec {
    uint32_t rtype;
    uint32_t space;
    uint32_t lo;
    uint32_t hi;
};

std::vector<uint8_t> make_dxbc_with_psv0(const std::vector<PsvResSpec>& resources) {
    std::vector<uint8_t> psv;
    const uint32_t info_size = 24u;
    push_u32(psv, info_size);
    for (uint32_t i = 0; i < info_size; ++i)
        psv.push_back(0u);
    push_u32(psv, static_cast<uint32_t>(resources.size()));
    push_u32(psv, 16u);
    for (const auto& r : resources) {
        push_u32(psv, r.rtype);
        push_u32(psv, r.space);
        push_u32(psv, r.lo);
        push_u32(psv, r.hi);
    }

    std::vector<uint8_t> dxbc;
    push_fcc(dxbc, "DXBC");
    for (int i = 0; i < 4; ++i) push_u32(dxbc, 0u);
    push_u32(dxbc, 1u);
    push_u32(dxbc, 36u + 8u + static_cast<uint32_t>(psv.size()));
    push_u32(dxbc, 1u);
    push_u32(dxbc, 36u);
    push_fcc(dxbc, "PSV0");
    push_u32(dxbc, static_cast<uint32_t>(psv.size()));
    dxbc.insert(dxbc.end(), psv.begin(), psv.end());
    return dxbc;
}

bool match_expected_path(const char* path, void* ctx) {
    return str_eq(path, static_cast<const char*>(ctx));
}

bool always_exists(const char*, void*) {
    return true;
}

void write_u32_le(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

void write_u16_le(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void test_fnv1a_and_dtuv_v1_and_concatenated_multilod() {
    assert(fnv1a_64(nullptr, 0) == 0xCBF29CE484222325ull);
    const char* fb = "foobar";
    assert(fnv1a_64(reinterpret_cast<const uint8_t*>(fb), 6) == 0x85944171F73967E8ull);

    // Exact packed <4sIIIIQI wire format (head_fnv64 at byte offset 20, 32 bytes total).
    std::vector<uint8_t> hdr_bytes;
    push_fcc(hdr_bytes, "DTUV");
    push_u32(hdr_bytes, 1u);
    push_u32(hdr_bytes, 247u); // Max valid layer_id (kMaxLayers - 1)
    push_u32(hdr_bytes, 385000u); // Concatenated excavator size (> old 327k limit)
    push_u32(hdr_bytes, 385000u * 28u);
    push_u64(hdr_bytes, 0xB8EDE2B6CAC14059ull);
    push_u32(hdr_bytes, 0u);
    assert(hdr_bytes.size() == 32u);

    DtUvHeader hdr{};
    assert(parse_dtuv_header(hdr_bytes.data(), hdr_bytes.size(), hdr));
    assert(hdr.layer_id == 247u);
    assert(hdr.vertex_count == 385000u);
    assert(hdr.mesh_vb_bytes == 385000u * 28u);
    assert(hdr.head_fnv64 == 0xB8EDE2B6CAC14059ull);
    assert(validate_dtuv_file_size(hdr, 32ull + 385000ull * 8ull));
    assert(!validate_dtuv_file_size(hdr, 31ull + 385000ull * 8ull));

    // Also accept DTUV version 2 with same 32-byte header.
    auto hdr_v2 = hdr_bytes;
    hdr_v2[4] = 2u;
    assert(parse_dtuv_header(hdr_v2.data(), hdr_v2.size(), hdr));
    assert(hdr.version == 2u);

    // Reject invalid version, layer_id >= 248, vertex_count > 1M, vb_bytes mismatch, truncated buffer.
    auto bad = hdr_bytes;
    bad[4] = 3u;
    assert(!parse_dtuv_header(bad.data(), bad.size(), hdr));
    bad = hdr_bytes;
    bad[8] = 248u; // layer_id == kMaxLayers (out of bounds)
    assert(!parse_dtuv_header(bad.data(), bad.size(), hdr));
    bad = hdr_bytes;
    bad[16] ^= 1u; // mesh_vb_bytes mismatch
    assert(!parse_dtuv_header(bad.data(), bad.size(), hdr));
    assert(!parse_dtuv_header(hdr_bytes.data(), 31u, hdr));

    // 1) Legacy v1 VB (vertex[0].color.a == layer_id < 32).
    std::vector<uint8_t> legacy_vb(200u * 28u, 0x33u);
    legacy_vb[27] = 5u;
    const uint64_t h_legacy = hash_vb_head(legacy_vb.data(), legacy_vb.size());

    // 2) CRITICAL: Concatenated Multi-LOD VB where vertex[0] is Stock LOD0 (color.a == 0xFF)
    //    and baked LOD1/LOD2 vertices appear later with color.a == layer_id.
    std::vector<uint8_t> concat_vb(350u * 28u, 0x44u);
    concat_vb[27] = 0xFFu;           // Stock LOD0 vertex[0]
    concat_vb[200u * 28u + 27] = 12u; // Baked LOD1 vertex
    const uint64_t h_concat = hash_vb_head(concat_vb.data(), concat_vb.size());

    // Mutating beyond byte 4096 keeps head hash identical; mutating byte 4095 changes it.
    auto vb_tail_mod = concat_vb;
    vb_tail_mod[4096] ^= 0xFFu;
    assert(hash_vb_head(vb_tail_mod.data(), vb_tail_mod.size()) == h_concat);
    auto vb_head_mod = concat_vb;
    vb_head_mod[4095] ^= 0x01u;
    assert(hash_vb_head(vb_head_mod.data(), vb_head_mod.size()) != h_concat);

    DtUvCatalog cat{};
    reset_catalog(cat);
    DtUvHeader e_legacy{kDtUvMagic, 1u, 5u, 200u, 200u * 28u, h_legacy, 0u};
    DtUvHeader e_concat{kDtUvMagic, 2u, 12u, 350u, 350u * 28u, h_concat, 0u};
    assert(catalog_add(cat, e_legacy, "C:\\Game\\mods\\vehicle-optimization\\assets\\machines\\dozer.dtuv"));
    assert(!catalog_add(cat, e_legacy, "duplicate.dtuv")); // deduplicated by (vb_bytes, head_fnv64)
    assert(catalog_add(cat, e_concat, "C:\\Game\\mods\\vehicle-optimization\\assets\\machines\\excavator.dtuv"));
    assert(cat.count == 2u);
    assert(catalog_has_path(cat, "c:\\game\\mods\\vehicle-optimization\\assets\\machines\\EXCAVATOR.dtuv"));
    assert(!catalog_has_path(cat, "C:\\Game\\mods\\vehicle-optimization\\assets\\machines\\unknown.dtuv"));

    // Both legacy v1 (byte 27 == 5) AND concatenated multi-LOD (byte 27 == 0xFF) MUST match!
    const DtUvCatalogEntry* hit_legacy = catalog_match_vb(cat, legacy_vb.data(), legacy_vb.size());
    assert(hit_legacy != nullptr && hit_legacy->layer_id == 5u && hit_legacy->vertex_count == 200u);

    const DtUvCatalogEntry* hit_concat = catalog_match_vb(cat, concat_vb.data(), concat_vb.size());
    assert(hit_concat != nullptr && hit_concat->layer_id == 12u && hit_concat->vertex_count == 350u);

    // Unmatched stock mesh with byte 27 == 0xFF and different content/size MUST NOT match.
    std::vector<uint8_t> stock_prop(350u * 28u, 0x99u);
    stock_prop[27] = 0xFFu;
    assert(catalog_match_vb(cat, stock_prop.data(), stock_prop.size()) == nullptr);
    assert(catalog_match_vb(cat, concat_vb.data(), concat_vb.size() - 28u) == nullptr);
    assert(catalog_match_vb(cat, vb_head_mod.data(), vb_head_mod.size()) == nullptr);
}

void test_dtbak_v1_rgba8_and_v2_bc7() {
    // 1) DTBK v1 RGBA8: 2048x2048 x 23 layers x 12 mips.
    std::vector<uint8_t> raw;
    push_fcc(raw, "DTBK");
    push_u32(raw, 1u);
    push_u32(raw, 2048u);
    push_u32(raw, 2048u);
    push_u32(raw, 23u);
    push_u32(raw, 12u);
    push_u32(raw, 4u);
    push_u32(raw, 0u);
    assert(raw.size() == 32u);

    DtBakHeader hdr{};
    uint32_t layer_bytes = 0u;
    uint64_t total_bytes = 0u;
    assert(parse_dtbak_header(raw.data(), raw.size(), hdr, layer_bytes, total_bytes));
    assert(!is_dtbak_bc7(hdr.version, hdr.format));
    assert(layer_bytes == 22369620u);
    assert(total_bytes == 22369620ull * 23ull);
    assert(compute_dtbak_chunk_layers(23u, layer_bytes) == 3u); // 3 * 22,369,620 = 67,108,860 <= 64 MiB

    // 2) DTBK v2 BC7: 2048x2048 x 24 layers x 12 mips (exact 4x4 block alignment including 2x2 and 1x1 mips!).
    raw.clear();
    push_fcc(raw, "DTBK");
    push_u32(raw, 2u);
    push_u32(raw, 2048u);
    push_u32(raw, 2048u);
    push_u32(raw, 24u);
    push_u32(raw, 12u);
    push_u32(raw, 18u); // SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM
    push_u32(raw, 0u);
    assert(parse_dtbak_header(raw.data(), raw.size(), hdr, layer_bytes, total_bytes));
    assert(is_dtbak_bc7(hdr.version, hdr.format));
    // Sum of 4x4 block sizes from 2048..4 plus 16B for 2x2 and 16B for 1x1:
    // (512^2 + 256^2 + 128^2 + 64^2 + 32^2 + 16^2 + 8^2 + 4^2 + 2^2 + 1^2 + 1 + 1) * 16 = 349527 * 16 = 5,592,432 B
    assert(layer_bytes == 5592432u);
    assert(total_bytes == 5592432ull * 24ull);
    assert(compute_dtbak_chunk_layers(24u, layer_bytes) == 11u); // 11 * 5.59 MiB = 61.5 MiB <= 64 MiB

    // 3) DTBK v2 BC7 1024x1024 x 24 layers x 11 mips fits in ONE single 64 MiB chunk (0 stalls!).
    raw.clear();
    push_fcc(raw, "DTBK");
    push_u32(raw, 2u);
    push_u32(raw, 1024u);
    push_u32(raw, 1024u);
    push_u32(raw, 24u);
    push_u32(raw, 11u);
    push_u32(raw, 18u);
    push_u32(raw, 0u);
    assert(parse_dtbak_header(raw.data(), raw.size(), hdr, layer_bytes, total_bytes));
    assert(layer_bytes == 1398128u);
    assert(compute_dtbak_chunk_layers(24u, layer_bytes) == 24u);

    // 4) Non-square BC7 512x256 x 10 mips & max 248 layers.
    raw.clear();
    push_fcc(raw, "DTBK");
    push_u32(raw, 2u);
    push_u32(raw, 512u);
    push_u32(raw, 256u);
    push_u32(raw, 248u);
    push_u32(raw, 10u);
    push_u32(raw, 18u);
    push_u32(raw, 0u);
    assert(parse_dtbak_header(raw.data(), raw.size(), hdr, layer_bytes, total_bytes));
    // Expected: (128*64 + 64*32 + 32*16 + 16*8 + 8*4 + 4*2 + 2*1 + 1*1 + 1*1 + 1*1) * 16 = 10925 * 16 = 174800
    assert(layer_bytes == 174800u);
    assert(total_bytes == 174800ull * 248ull);

    // 5) Transfer stride alignment for BC7 vs RGBA8.
    assert(dtbak_transfer_stride_texels(1u, true) == 4u);
    assert(dtbak_transfer_stride_texels(2u, true) == 4u);
    assert(dtbak_transfer_stride_texels(3u, true) == 4u);
    assert(dtbak_transfer_stride_texels(4u, true) == 4u);
    assert(dtbak_transfer_stride_texels(5u, true) == 8u);
    assert(dtbak_transfer_stride_texels(2048u, true) == 2048u);
    assert(dtbak_transfer_stride_texels(1u, false) == 1u);
    assert(dtbak_transfer_stride_texels(2u, false) == 2u);

    // 6) Reject mismatched version/format, non-4x4 BC7 dimensions, mip overflow, layer count > 248.
    auto bad = raw;
    bad[4] = 1u; // v1 with format=18
    assert(!parse_dtbak_header(bad.data(), bad.size(), hdr, layer_bytes, total_bytes));
    bad = raw;
    bad[24] = 4u; // v2 with format=4
    assert(!parse_dtbak_header(bad.data(), bad.size(), hdr, layer_bytes, total_bytes));
    bad = raw;
    bad[8] = 2u; // width=514 (not multiple of 4 for BC7)
    assert(!parse_dtbak_header(bad.data(), bad.size(), hdr, layer_bytes, total_bytes));
    bad = raw;
    bad[20] = 11u; // max for 512x256 is 10
    assert(!parse_dtbak_header(bad.data(), bad.size(), hdr, layer_bytes, total_bytes));
    bad = raw;
    bad[16] = 249u; // layers > 248
    assert(!parse_dtbak_header(bad.data(), bad.size(), hdr, layer_bytes, total_bytes));
}

void test_dummy_vb_grow_and_paths() {
    // Auto-grow dummy VB calculation.
    assert(compute_required_dummy_verts(327680u, 100000u) == 327680u);
    assert(compute_required_dummy_verts(327680u, 327680u) == 327680u);
    assert(compute_required_dummy_verts(327680u, 385000u) == 393216u);
    assert(compute_required_dummy_verts(393216u, 524288u) == 524288u);
    assert(compute_required_dummy_verts(327680u, 1048576u) == 1048576u);
    assert(compute_required_dummy_verts(327680u, 2000000u) == 1048576u);

    char name[kMaxNameLen];
    assert(extract_machine_asset_name("machines/truck.mesh", name, sizeof(name)));
    assert(str_eq(name, "truck.mesh"));
    assert(extract_machine_asset_name("C:\\Game\\data\\machines\\excavator.coarse", name, sizeof(name)));
    assert(str_eq(name, "excavator.coarse"));
    assert(extract_machine_asset_name("assets/MACHINES/dozer.MESH", name, sizeof(name)));
    assert(str_eq(name, "dozer.MESH"));

    // Sibling .dtuv derivation for dynamic mid-session loads.
    char dtuv_path[kMaxPathLen];
    assert(derive_sibling_dtuv_path("C:\\Game\\mods\\vehicle-optimization\\assets\\machines\\excavator.mesh",
                                    dtuv_path, sizeof(dtuv_path)));
    assert(str_eq(dtuv_path, "C:\\Game\\mods\\vehicle-optimization\\assets\\machines\\excavator.dtuv"));
    assert(derive_sibling_dtuv_path("assets/machines/DOZER.MESH", dtuv_path, sizeof(dtuv_path)));
    assert(str_eq(dtuv_path, "assets/machines/DOZER.dtuv"));
    assert(!derive_sibling_dtuv_path("assets/machines/dozer.coarse", dtuv_path, sizeof(dtuv_path)));

    // Non-machine paths & traversal attempts rejected.
    assert(!extract_machine_asset_name("props/pipes.mesh", name, sizeof(name)));
    assert(!extract_machine_asset_name("trees/pines.mesh", name, sizeof(name)));
    assert(!extract_machine_asset_name("truck.mesh", name, sizeof(name)));
    assert(!extract_machine_asset_name("machines/truck.toml", name, sizeof(name)));
    assert(!extract_machine_asset_name("machines/..evil.mesh", name, sizeof(name)));
    assert(!extract_machine_asset_name("machines/../truck.mesh", name, sizeof(name)));

    char resolved[kMaxPathLen];
    const char* primary = "C:\\Game\\mods\\vehicle-optimization\\assets\\machines\\truck.mesh";
    assert(resolve_machine_asset_override("C:\\Game\\mods\\vehicle-optimization", "machines/truck.mesh",
                                          resolved, sizeof(resolved), match_expected_path, const_cast<char*>(primary)));
    assert(str_eq(resolved, primary));

    const char* fallback = "C:\\Game\\mods\\vehicle-optimization\\machines\\truck.coarse";
    assert(resolve_machine_asset_override("C:\\Game\\mods\\vehicle-optimization", "machines/truck.coarse",
                                          resolved, sizeof(resolved), match_expected_path, const_cast<char*>(fallback)));
    assert(str_eq(resolved, fallback));

    const char* atlas_mod = "C:\\Game\\mods\\vehicle-optimization\\assets\\vehicles_baked.dtbak";
    assert(resolve_baked_atlas_path("C:\\Game\\mods\\vehicle-optimization", "C:\\Game",
                                    resolved, sizeof(resolved), match_expected_path, const_cast<char*>(atlas_mod)));
    assert(str_eq(resolved, atlas_mod));

    const char* atlas_game = "C:\\Game\\vehicles_baked.dtbak";
    assert(resolve_baked_atlas_path("C:\\Game\\mods\\vehicle-optimization", "C:\\Game",
                                    resolved, sizeof(resolved), match_expected_path, const_cast<char*>(atlas_game)));
    assert(str_eq(resolved, atlas_game));

    // ReadShader priority-independent cooperation with materials.dll AND heavy-shaders.dll.
    assert(is_materials_shader_path("C:\\Game\\mods\\materials\\shaders\\mesh_fs.dxil"));
    assert(is_materials_shader_path("mods/materials/shaders/mesh_vs.dxil"));
    assert(is_materials_shader_path("D:/Games/DirtTown/MODS/MATERIALS/shaders/part_fs.dxil"));
    assert(!is_materials_shader_path("shaders/mesh_fs.dxil"));
    assert(!is_materials_shader_path("C:\\Game\\mods\\vehicle-optimization\\shaders\\mesh_fs.dxil"));
    assert(!is_materials_shader_path("xmods/materials/shaders/mesh_fs.dxil"));

    assert(is_heavy_shaders_path("C:\\Game\\mods\\heavy-shaders\\shaders\\mesh_fs.dxil"));
    assert(is_heavy_shaders_path("mods/heavy-shaders/shaders/part_vs.dxil"));
    assert(is_heavy_shaders_path("D:/Games/DirtTown/MODS/HEAVY-SHADERS/shaders/mesh_vs.dxil"));
    assert(!is_heavy_shaders_path("shaders/mesh_fs.dxil"));
    assert(!is_heavy_shaders_path("C:\\Game\\mods\\vehicle-optimization\\shaders\\mesh_fs.dxil"));
    assert(!is_heavy_shaders_path("xmods/heavy-shaders/shaders/mesh_fs.dxil"));

    assert(is_visual_overhaul_path("C:\\Game\\mods\\visual-overhaul\\shaders\\mesh_fs.dxil"));
    assert(is_visual_overhaul_path("C:\\Game\\mods\\visual-overhaul\\shaders_clean\\mesh_vs.dxil"));
    assert(is_visual_overhaul_path("mods/visual-overhaul/shaders/part_vs.dxil"));
    assert(is_visual_overhaul_path("D:/Games/DirtTown/MODS/VISUAL-OVERHAUL/shaders_clean/part_fs.dxil"));
    assert(!is_visual_overhaul_path("shaders/mesh_fs.dxil"));
    assert(!is_visual_overhaul_path("C:\\Game\\mods\\vehicle-optimization\\shaders\\mesh_fs.dxil"));
    assert(!is_visual_overhaul_path("xmods/visual-overhaul/shaders/mesh_fs.dxil"));
    assert(is_external_shader_mod_path("mods/visual-overhaul/shaders/mesh_vs.dxil"));
    assert(is_external_shader_mod_path("C:\\Game\\mods\\visual-overhaul\\shaders_clean\\mesh_fs.dxil"));
    // dt_mods/ precedence root and third-party external shader packs must also be preserved!
    assert(is_visual_overhaul_path("C:\\Game\\dt_mods\\visual-overhaul\\shaders\\mesh_fs.dxil"));
    assert(is_heavy_shaders_path("dt_mods/heavy-shaders/shaders/part_fs.dxil"));
    assert(is_materials_shader_path("dt_mods/materials/shaders/mesh_fs.dxil"));
    assert(is_external_shader_mod_path("C:\\Game\\dt_mods\\visual-overhaul\\shaders\\mesh_fs.dxil"));
    assert(is_external_shader_mod_path("C:\\Game\\mods\\my-custom-pack\\shaders\\mesh_fs.dxil"));
    assert(!is_external_shader_mod_path("C:\\Game\\dt_mods\\vehicle-optimization\\shaders\\mesh_fs.dxil"));

    // Must pass through materials.dll, heavy-shaders.dll & visual_overhaul.dll paths WITHOUT rewriting them!
    assert(!resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization",
                                               "C:\\Game\\mods\\materials\\shaders\\mesh_fs.dxil",
                                               resolved, sizeof(resolved), always_exists, nullptr));
    assert(!resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization",
                                               "mods/materials/shaders/part_vs.dxil",
                                               resolved, sizeof(resolved), always_exists, nullptr));
    assert(!resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization",
                                               "C:\\Game\\mods\\heavy-shaders\\shaders\\mesh_fs.dxil",
                                               resolved, sizeof(resolved), always_exists, nullptr));
    assert(!resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization",
                                               "mods/heavy-shaders/shaders/part_vs.dxil",
                                               resolved, sizeof(resolved), always_exists, nullptr));
    assert(!resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization",
                                               "C:\\Game\\mods\\visual-overhaul\\shaders\\mesh_fs.dxil",
                                               resolved, sizeof(resolved), always_exists, nullptr));
    assert(!resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization",
                                               "mods/visual-overhaul/shaders_clean/part_vs.dxil",
                                               resolved, sizeof(resolved), always_exists, nullptr));

    const char* sh_vs = "C:\\Game\\mods\\vehicle-optimization\\shaders\\mesh_vs.dxil";
    assert(resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization", "shaders/mesh_vs.dxil",
                                              resolved, sizeof(resolved), match_expected_path, const_cast<char*>(sh_vs)));
    assert(str_eq(resolved, sh_vs));
    assert(!resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization", "shaders/terrain_fs.dxil",
                                               resolved, sizeof(resolved), always_exists, nullptr));
}

void test_draw_count_and_adaptive_lod_controller() {
    // Safety on null, inverted, or misaligned spans.
    uint8_t dummy_buf[kDrawRecStride * 2u]{};
    assert(count_active_vehicles_in_draws(nullptr, nullptr) == 0u);
    assert(count_active_vehicles_in_draws(dummy_buf + kDrawRecStride, dummy_buf) == 0u);
    assert(count_active_vehicles_in_draws(dummy_buf, dummy_buf + kDrawRecStride + 4u) == 0u);

    // Synthesize 24 DrawRec entries:
    //  - 4 non-mesh records (type != 3) with non-zero group_id (must be ignored)
    //  - 4 static prop mesh records (type == 3, group_id == 0) (must be ignored)
    //  - 16 mesh records spanning 6 unique vehicle group_ids (duplicates collapsed)
    std::vector<uint8_t> draws(24u * kDrawRecStride, 0u);
    auto set_rec = [&](size_t idx, uint32_t type, uint16_t group_id) {
        uint8_t* rec = draws.data() + idx * kDrawRecStride;
        write_u32_le(rec + kDrawRecTypeOff, type);
        write_u16_le(rec + kDrawRecGroupIdOff, group_id);
    };
    for (size_t i = 0; i < 4; ++i) set_rec(i, 2u, static_cast<uint16_t>(100u + i)); // non-mesh
    for (size_t i = 4; i < 8; ++i) set_rec(i, 3u, 0u); // static props
    const uint16_t gids[16] = {1, 1, 1, 2, 2, 5, 5, 5, 5, 10, 10, 12, 42, 42, 42, 12};
    for (size_t i = 0; i < 16; ++i) set_rec(8u + i, 3u, gids[i]);
    assert(count_active_vehicles_in_draws(draws.data(), draws.data() + draws.size()) == 6u);

    // AdaptiveLodController tests.
    AdaptiveLodController ctrl{};
    ctrl.reset();
    const LodTableValues stock_custom = {
        {4.0f, 6.0f, 8.0f, 12.0f},
        {80.0f, 120.0f, 160.0f, 240.0f},
        {2, 2, 2, 1},
    };
    ctrl.capture_stock(stock_custom);
    assert(ctrl.stock_saved == 1u);

    // Solo Tier 0 (<= 4 vehicles) MUST preserve 100% stock far distances & Ultra shadow LOD1!
    AdaptiveLodController solo_ctrl{};
    solo_ctrl.reset();
    solo_ctrl.capture_stock(stock_custom);
    LodTableValues solo_out{};
    solo_ctrl.update(2u, 3, DT_VOPT_LOD_AUTO, true, true, true, solo_out);
    assert(solo_ctrl.current_tier == 0u);
    assert(fabsf(solo_out.coarse_m[0] - 6.0f) < 1e-4f && fabsf(solo_out.coarse_m[3] - 14.0f) < 1e-4f);
    assert(fabsf(solo_out.coarse_far_m[0] - 80.0f) < 1e-4f);
    assert(fabsf(solo_out.coarse_far_m[1] - 120.0f) < 1e-4f);
    assert(fabsf(solo_out.coarse_far_m[2] - 160.0f) < 1e-4f);
    assert(fabsf(solo_out.coarse_far_m[3] - 240.0f) < 1e-4f);
    assert(solo_out.coarse_shadow[0] == 2 && solo_out.coarse_shadow[1] == 2
           && solo_out.coarse_shadow[2] == 2 && solo_out.coarse_shadow[3] == 1);

    // First sample snaps immediately to raw tier (12 vehicles -> Tier 2).
    LodTableValues out{};
    ctrl.update(12u, 3, DT_VOPT_LOD_AUTO, true, true, true, out);
    assert(ctrl.current_tier == 2u);
    assert(fabsf(out.coarse_m[3] - 6.5f) < 1e-4f);
    assert(fabsf(out.coarse_far_m[3] - 52.0f) < 1e-4f);
    assert(out.coarse_shadow[3] == 2);

    // Shadow pass (advance_frame == false) must NOT advance timers or change tier.
    for (int i = 0; i < 100; ++i)
        ctrl.update(1u, 3, DT_VOPT_LOD_AUTO, true, true, false, out);
    assert(ctrl.current_tier == 2u);

    // Hysteresis deadband: dropping from 12 to 10 or 9 stays in Tier 2 forever!
    for (int i = 0; i < 120; ++i)
        ctrl.update((i & 1) ? 9u : 10u, 3, DT_VOPT_LOD_AUTO, true, true, true, out);
    assert(ctrl.current_tier == 2u);

    // Dropping to 8 vehicles (below deadband) requires kLodMinHoldFrames (30) consecutive frames.
    for (uint32_t f = 0; f < kLodMinHoldFrames - 1u; ++f) {
        ctrl.update(8u, 2, DT_VOPT_LOD_AUTO, true, true, true, out);
        assert(ctrl.current_tier == 2u);
    }
    ctrl.update(8u, 2, DT_VOPT_LOD_AUTO, true, true, true, out);
    assert(ctrl.current_tier == 1u);
    assert(fabsf(out.coarse_m[2] - 7.5f) < 1e-4f);
    assert(fabsf(out.coarse_far_m[2] - 95.0f) < 1e-4f);
    assert(fabsf(out.coarse_m[3] - 10.0f) < 1e-4f && fabsf(out.coarse_far_m[3] - 130.0f) < 1e-4f);

    // Immediately spiking to 20 vehicles respects cooldown/dwell (must hold for 30 frames before switching).
    for (uint32_t f = 0; f < kLodMinHoldFrames - 1u; ++f) {
        ctrl.update(20u, 3, DT_VOPT_LOD_AUTO, true, true, true, out);
        assert(ctrl.current_tier == 1u);
    }
    ctrl.update(20u, 3, DT_VOPT_LOD_AUTO, true, true, true, out);
    assert(ctrl.current_tier == 3u);
    assert(fabsf(out.coarse_m[3] - 5.0f) < 1e-4f);
    assert(fabsf(out.coarse_far_m[3] - 28.0f) < 1e-4f);

    // Deadband at Tier 3: 15 or 16 vehicles stays Tier 3.
    for (int i = 0; i < 60; ++i)
        ctrl.update((i & 1) ? 15u : 16u, 3, DT_VOPT_LOD_AUTO, true, true, true, out);
    assert(ctrl.current_tier == 3u);

    // Balanced & Performance fixed modes.
    ctrl.update(16u, 3, DT_VOPT_LOD_BALANCED, true, true, false, out);
    assert(fabsf(out.coarse_m[3] - 10.0f) < 1e-4f && fabsf(out.coarse_far_m[3] - 80.0f) < 1e-4f);
    ctrl.update(2u, 0, DT_VOPT_LOD_PERFORMANCE, true, true, false, out);
    assert(fabsf(out.coarse_m[0] - 3.5f) < 1e-4f && fabsf(out.coarse_far_m[0] - 16.0f) < 1e-4f);

    // CRITICAL safeguard: Enabled = Off (or Stock mode) while concatenated mod meshes are loaded
    // MUST force Stock LOD0 (10000m / 20000m / shadow 0) so unbaked low-poly never appears!
    ctrl.update(12u, 3, DT_VOPT_LOD_AUTO, false, true, false, out);
    assert(fabsf(out.coarse_m[3] - 10000.0f) < 1e-2f);
    assert(fabsf(out.coarse_far_m[3] - 20000.0f) < 1e-2f);
    assert(out.coarse_shadow[3] == 0);

    ctrl.update(12u, 3, DT_VOPT_LOD_STOCK, true, true, false, out);
    assert(fabsf(out.coarse_m[3] - 10000.0f) < 1e-2f && out.coarse_shadow[3] == 0);

    // When NO mod meshes are loaded, Enabled = Off / Stock restores exact saved stock distances!
    ctrl.update(12u, 3, DT_VOPT_LOD_AUTO, false, false, false, out);
    assert(fabsf(out.coarse_m[3] - 12.0f) < 1e-4f);
    assert(fabsf(out.coarse_far_m[3] - 240.0f) < 1e-4f);
    assert(out.coarse_shadow[3] == 1);

    // Adaptive-LOD sampling gate: immune to merged upstream site0/site1 hooks and excludes mirrors.
    assert(!should_advance_lod_sample(0u, 1u, 0u)); // normal shadow pass
    assert(should_advance_lod_sample(1u, 0u, 0u));  // normal main pass
    assert(should_advance_lod_sample(0u, 0u, 0u));  // main pass even if upstream merged site1 -> site0!
    assert(!should_advance_lod_sample(1u, 0u, 1u)); // cab-mirror pass never advances frame hysteresis
    assert(!should_advance_lod_sample(0u, 0u, 1u)); // cab-mirror pass with site 0

    // Cab-mirror Stock-LOD0 safeguard (Renderer::debug_flags bit 19).
    assert(!should_force_mirror_lod0(true, DT_VOPT_LOD_AUTO, true));
    assert(!should_force_mirror_lod0(true, DT_VOPT_LOD_BALANCED, true));
    assert(!should_force_mirror_lod0(true, DT_VOPT_LOD_PERFORMANCE, true));
    assert(should_force_mirror_lod0(false, DT_VOPT_LOD_AUTO, true));
    assert(should_force_mirror_lod0(true, DT_VOPT_LOD_STOCK, true));
    assert(!should_force_mirror_lod0(false, DT_VOPT_LOD_AUTO, false)); // vanilla meshes keep stock mirror LOD
    assert(!should_force_mirror_lod0(true, DT_VOPT_LOD_STOCK, false));

    // Bit-19 guard sets/restores cleanly while preserving unrelated debug_flags bits and existing bit 19.
    uint32_t flags = 0x12340005u;
    assert(begin_mirror_lod0_guard(&flags, false) == 0u);
    assert(flags == 0x12340005u);
    const uint8_t tok = begin_mirror_lod0_guard(&flags, true);
    assert(tok == 1u);
    assert(flags == (0x12340005u | kRendererDebugForceLod0Bit));
    end_mirror_lod0_guard(&flags, tok);
    assert(flags == 0x12340005u);

    // If bit 19 was already set by the engine/debug menu, guard is a no-op and must NOT clear it on exit.
    uint32_t preset_flags = 0x000000A5u | kRendererDebugForceLod0Bit;
    const uint8_t noop_tok = begin_mirror_lod0_guard(&preset_flags, true);
    assert(noop_tok == 0u);
    assert(preset_flags == (0x000000A5u | kRendererDebugForceLod0Bit));
    end_mirror_lod0_guard(&preset_flags, noop_tok);
    assert(preset_flags == (0x000000A5u | kRendererDebugForceLod0Bit));
    assert(begin_mirror_lod0_guard(nullptr, true) == 0u);
    end_mirror_lod0_guard(nullptr, 1u);
}

void test_dxbc_vs_and_psv0_parsers() {
    VsCompanionLayout layout{};

    // Stock mesh_vs (TEXCOORD0..2) -> NOT detected.
    auto stock_mesh_vs = make_dxbc_with_sig("ISG1", {
        {"TEXCOORD", 0, 0, 3, 0, 0x7},
        {"TEXCOORD", 1, 0, 3, 1, 0x7},
        {"TEXCOORD", 2, 0, 3, 2, 0xF},
    });
    assert(!detect_vs_companion_layout(stock_mesh_vs.data(), stock_mesh_vs.size(), layout));

    // Patched mesh_vs (ISG1 and ISGN): TEXCOORD0..4, float32 UV+tangent -> slot=1, uv=3, tan=4.
    for (const char* fcc : {"ISG1", "ISGN"}) {
        auto patched_mesh_vs = make_dxbc_with_sig(fcc, {
            {"TEXCOORD", 0, 0, 3, 0, 0x7},
            {"TEXCOORD", 1, 0, 3, 1, 0x7},
            {"TEXCOORD", 2, 0, 3, 2, 0xF},
            {"TEXCOORD", 3, 0, 3, 3, 0x3},
            {"TEXCOORD", 4, 0, 3, 4, 0xF},
        });
        assert(detect_vs_companion_layout(patched_mesh_vs.data(), patched_mesh_vs.size(), layout));
        assert(layout.companion_slot == 1u && layout.uv_location == 3u && layout.tan_location == 4u);
    }

    // Stock part_vs (TEXCOORD0..3 + SV_InstanceID) -> NOT detected.
    auto stock_part_vs = make_dxbc_with_sig("ISG1", {
        {"TEXCOORD", 0, 0, 3, 0, 0x7},
        {"TEXCOORD", 1, 0, 3, 1, 0x7},
        {"TEXCOORD", 2, 0, 3, 2, 0xF},
        {"TEXCOORD", 3, 0, 1, 3, 0x1},
        {"SV_InstanceID", 0, 8, 1, 4, 0x1},
    });
    assert(!detect_vs_companion_layout(stock_part_vs.data(), stock_part_vs.size(), layout));

    // Patched part_vs (ISG1 and ISGN): TEXCOORD0..5 + SV_InstanceID -> slot=2, uv=4, tan=5.
    for (const char* fcc : {"ISG1", "ISGN"}) {
        auto patched_part_vs = make_dxbc_with_sig(fcc, {
            {"TEXCOORD", 0, 0, 3, 0, 0x7},
            {"TEXCOORD", 1, 0, 3, 1, 0x7},
            {"TEXCOORD", 2, 0, 3, 2, 0xF},
            {"TEXCOORD", 3, 0, 1, 3, 0x1},
            {"TEXCOORD", 4, 0, 3, 4, 0x3},
            {"TEXCOORD", 5, 0, 3, 5, 0xF},
            {"SV_InstanceID", 0, 8, 1, 6, 0x1},
        });
        assert(detect_vs_companion_layout(patched_part_vs.data(), patched_part_vs.size(), layout));
        assert(layout.companion_slot == 2u && layout.uv_location == 4u && layout.tan_location == 5u);
    }

    // Heavy-shaders combined 7-input mesh_vs (TEXCOORD0..6, FLOAT32 on 3..6) -> slot=1, uv=3, tan=4.
    for (const char* fcc : {"ISG1", "ISGN"}) {
        auto heavy_mesh_vs = make_dxbc_with_sig(fcc, {
            {"TEXCOORD", 0, 0, 3, 0, 0x7},
            {"TEXCOORD", 1, 0, 3, 1, 0x7},
            {"TEXCOORD", 2, 0, 3, 2, 0xF},
            {"TEXCOORD", 3, 0, 3, 3, 0x3},
            {"TEXCOORD", 4, 0, 3, 4, 0xF},
            {"TEXCOORD", 5, 0, 3, 5, 0xF},
            {"TEXCOORD", 6, 0, 3, 6, 0xF},
        });
        assert(detect_vs_companion_layout(heavy_mesh_vs.data(), heavy_mesh_vs.size(), layout));
        assert(layout.companion_slot == 1u && layout.uv_location == 3u && layout.tan_location == 4u);
    }

    // Heavy-shaders combined 8-input part_vs (TEXCOORD0..7 + SV_InstanceID, FLOAT32 on 4..7) -> slot=2, uv=4, tan=5.
    for (const char* fcc : {"ISG1", "ISGN"}) {
        auto heavy_part_vs = make_dxbc_with_sig(fcc, {
            {"TEXCOORD", 0, 0, 3, 0, 0x7},
            {"TEXCOORD", 1, 0, 3, 1, 0x7},
            {"TEXCOORD", 2, 0, 3, 2, 0xF},
            {"TEXCOORD", 3, 0, 1, 3, 0x1},
            {"TEXCOORD", 4, 0, 3, 4, 0x3},
            {"TEXCOORD", 5, 0, 3, 5, 0xF},
            {"TEXCOORD", 6, 0, 3, 6, 0xF},
            {"TEXCOORD", 7, 0, 3, 7, 0xF},
            {"SV_InstanceID", 0, 8, 1, 8, 0x1},
        });
        assert(detect_vs_companion_layout(heavy_part_vs.data(), heavy_part_vs.size(), layout));
        assert(layout.companion_slot == 2u && layout.uv_location == 4u && layout.tan_location == 5u);
    }

    // Hypothetical 7-input skinned VS with UINT32 TEXCOORD3 joints MUST still be rejected!
    auto skin7_vs = make_dxbc_with_sig("ISG1", {
        {"TEXCOORD", 0, 0, 3, 0, 0x7},
        {"TEXCOORD", 1, 0, 3, 1, 0x7},
        {"TEXCOORD", 2, 0, 3, 2, 0xF},
        {"TEXCOORD", 3, 0, 1, 3, 0xF},
        {"TEXCOORD", 4, 0, 3, 4, 0xF},
        {"TEXCOORD", 5, 0, 3, 5, 0xF},
        {"TEXCOORD", 6, 0, 3, 6, 0xF},
    });
    assert(!detect_vs_companion_layout(skin7_vs.data(), skin7_vs.size(), layout));

    // CRITICAL: Stock skin_vs / skin_shadow_vs (TEXCOORD0..4 where TEXCOORD3 is UINT32 joints) MUST NOT match!
    auto stock_skin_vs = make_dxbc_with_sig("ISG1", {
        {"TEXCOORD", 0, 0, 3, 0, 0x7},
        {"TEXCOORD", 1, 0, 3, 1, 0x7},
        {"TEXCOORD", 2, 0, 3, 2, 0xF},
        {"TEXCOORD", 3, 0, 1, 3, 0xF},
        {"TEXCOORD", 4, 0, 3, 4, 0xF},
    });
    assert(!detect_vs_companion_layout(stock_skin_vs.data(), stock_skin_vs.size(), layout));

    // Stock skin_tex_vs (TEXCOORD0..5 without SV_InstanceID) MUST NOT match!
    auto stock_skin_tex_vs = make_dxbc_with_sig("ISG1", {
        {"TEXCOORD", 0, 0, 3, 0, 0x7},
        {"TEXCOORD", 1, 0, 3, 1, 0x7},
        {"TEXCOORD", 2, 0, 3, 2, 0xF},
        {"TEXCOORD", 3, 0, 1, 3, 0xF},
        {"TEXCOORD", 4, 0, 3, 4, 0xF},
        {"TEXCOORD", 5, 0, 3, 5, 0x3},
    });
    assert(!detect_vs_companion_layout(stock_skin_tex_vs.data(), stock_skin_tex_vs.size(), layout));

    // Truncated / fuzzed DXBC must fail cleanly without UB or OOB reads.
    for (size_t cut = 0; cut < stock_mesh_vs.size(); ++cut) {
        assert(!detect_vs_companion_layout(stock_mesh_vs.data(), cut, layout));
    }

    // PSV0 space2 sampler counter.
    auto psv_1 = make_dxbc_with_psv0({
        {0u, 3u, 0u, 1u}, // cbuffer space3 (ignored)
        {1u, 2u, 0u, 0u}, // sampler t0 space2
        {1u, 2u, 1u, 1u}, // sampler t1 space2 -> total 2
    });
    uint32_t smp = 0u;
    assert(parse_dxil_space2_samplers(psv_1.data(), psv_1.size(), smp));
    assert(smp == 2u);

    auto psv_3 = make_dxbc_with_psv0({
        {1u, 2u, 0u, 2u}, // samplers 0..2
        {1u, 2u, 3u, 5u}, // +3 samplers (3,4,5) -> total 6
    });
    assert(parse_dxil_space2_samplers(psv_3.data(), psv_3.size(), smp));
    assert(smp == 6u);
}

void test_vertex_input_extension() {
    SdlVertexBufferDesc mesh_vbs[1] = {{0u, 28u, 0u, 0u}};
    SdlVertexAttribute mesh_attrs[3] = {
        {0u, 0u, 11u, 0u},
        {1u, 0u, 11u, 12u},
        {2u, 0u, 20u, 24u},
    };
    SdlVertexBufferDesc out_vbs[kMaxPipelineVbs]{};
    SdlVertexAttribute out_attrs[kMaxPipelineAttrs]{};
    uint32_t out_vb_n = 0u, out_attr_n = 0u;

    assert(extend_vertex_input_state(mesh_vbs, 1u, mesh_attrs, 3u, {1u, 3u, 4u},
                                     out_vbs, out_vb_n, out_attrs, out_attr_n));
    assert(out_vb_n == 2u && out_attr_n == 5u);
    assert(out_vbs[1].slot == 1u && out_vbs[1].pitch == 8u && out_vbs[1].input_rate == 0u && out_vbs[1].instance_step_rate == 0u);
    assert(out_attrs[3].location == 3u && out_attrs[3].buffer_slot == 1u && out_attrs[3].format == 27u && out_attrs[3].offset == 0u);
    assert(out_attrs[4].location == 4u && out_attrs[4].buffer_slot == 1u && out_attrs[4].format == 18u && out_attrs[4].offset == 4u);

    // Part VS extension (2 VBs -> 3 VBs, 4 attrs -> 6 attrs).
    SdlVertexBufferDesc part_vbs[2] = {{0u, 28u, 0u, 0u}, {1u, 4u, 1u, 0u}};
    SdlVertexAttribute part_attrs[4] = {
        {0u, 0u, 11u, 0u}, {1u, 0u, 11u, 12u}, {2u, 0u, 20u, 24u}, {3u, 1u, 5u, 0u},
    };
    assert(extend_vertex_input_state(part_vbs, 2u, part_attrs, 4u, {2u, 4u, 5u},
                                     out_vbs, out_vb_n, out_attrs, out_attr_n));
    assert(out_vb_n == 3u && out_attr_n == 6u);
    assert(out_vbs[2].slot == 2u && out_vbs[2].pitch == 8u);
    assert(out_attrs[4].location == 4u && out_attrs[4].buffer_slot == 2u && out_attrs[4].format == 27u && out_attrs[4].offset == 0u);
    assert(out_attrs[5].location == 5u && out_attrs[5].buffer_slot == 2u && out_attrs[5].format == 18u && out_attrs[5].offset == 4u);

    // Heavy-shaders + vehicle-optimization combined pipeline extension:
    //   1) mesh_vs after heavy-shaders added geo slot 2 (locs 5, 6) -> vopt adds slot 1 (locs 3, 4) -> 3 VBs, 7 attrs.
    SdlVertexBufferDesc heavy_mesh_vbs[2] = {{0u, 28u, 0u, 0u}, {2u, 8u, 0u, 0u}};
    SdlVertexAttribute heavy_mesh_attrs[5] = {
        {0u, 0u, 11u, 0u}, {1u, 0u, 11u, 12u}, {2u, 0u, 20u, 24u},
        {5u, 2u, 20u, 0u}, {6u, 2u, 18u, 4u},
    };
    assert(extend_vertex_input_state(heavy_mesh_vbs, 2u, heavy_mesh_attrs, 5u, {1u, 3u, 4u},
                                     out_vbs, out_vb_n, out_attrs, out_attr_n));
    assert(out_vb_n == 3u && out_attr_n == 7u && out_vbs[2].slot == 1u);

    //   2) part_vs after heavy-shaders added geo slot 3 (locs 6, 7) -> vopt adds slot 2 (locs 4, 5) -> 4 VBs, 8 attrs.
    SdlVertexBufferDesc heavy_part_vbs[3] = {{0u, 28u, 0u, 0u}, {1u, 4u, 1u, 0u}, {3u, 8u, 0u, 0u}};
    SdlVertexAttribute heavy_part_attrs[6] = {
        {0u, 0u, 11u, 0u}, {1u, 0u, 11u, 12u}, {2u, 0u, 20u, 24u}, {3u, 1u, 5u, 0u},
        {6u, 3u, 20u, 0u}, {7u, 3u, 18u, 4u},
    };
    assert(extend_vertex_input_state(heavy_part_vbs, 3u, heavy_part_attrs, 6u, {2u, 4u, 5u},
                                     out_vbs, out_vb_n, out_attrs, out_attr_n));
    assert(out_vb_n == 4u && out_attr_n == 8u && out_vbs[3].slot == 2u);

    // Reject duplicate slot or duplicate attribute location (defense-in-depth).
    assert(!extend_vertex_input_state(part_vbs, 2u, part_attrs, 4u, {1u, 3u, 4u},
                                      out_vbs, out_vb_n, out_attrs, out_attr_n));
    SdlVertexAttribute skin_attrs[5] = {
        {0u, 0u, 11u, 0u}, {1u, 0u, 11u, 12u}, {2u, 0u, 20u, 24u}, {3u, 0u, 8u, 28u}, {4u, 0u, 12u, 44u},
    };
    assert(!extend_vertex_input_state(mesh_vbs, 1u, skin_attrs, 5u, {1u, 3u, 4u},
                                      out_vbs, out_vb_n, out_attrs, out_attr_n));
}

void test_pass_binding_and_handle_map() {
    HandleMap<kMeshUvMapCap, MeshUvBinding> uv_map{};
    uv_map.clear();
    PassBindTracker passes{};
    passes.clear();

    void* const pass1 = reinterpret_cast<void*>(0x1001u);
    void* const truck_vb = reinterpret_cast<void*>(0x2001u);
    void* const truck_uv = reinterpret_cast<void*>(0x3001u);
    void* const prop_vb = reinterpret_cast<void*>(0x2002u);
    void* const dummy_uv = reinterpret_cast<void*>(0x9999u);

    assert(uv_map.insert(truck_vb, {truck_uv, 1000u, 1u, {0u, 0u, 0u}}));

    // Order A: bind pipeline first, then slot0 VB (optimized -> truck_uv, unoptimized -> dummy_uv).
    passes.on_begin_render_pass(pass1);
    auto d = passes.on_bind_pipeline(pass1, 1u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 1u && d.buffer == dummy_uv && d.offset == 0u);

    d = passes.on_bind_slot0_vb(pass1, truck_vb, 0u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 1u && d.buffer == truck_uv && d.offset == 0u);

    // Non-zero 28-byte aligned offset scales cleanly to 8-byte UV offset.
    d = passes.on_bind_slot0_vb(pass1, truck_vb, 10u * 28u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 1u && d.buffer == truck_uv && d.offset == 10u * 8u);

    // Out-of-bounds offset falls back safely to dummy_uv.
    d = passes.on_bind_slot0_vb(pass1, truck_vb, 1000u * 28u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.buffer == dummy_uv && d.offset == 0u);

    // Unoptimized prop VB falls back to dummy_uv.
    d = passes.on_bind_slot0_vb(pass1, prop_vb, 0u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 1u && d.buffer == dummy_uv && d.offset == 0u);

    // Order B: new pass reuses SAME pass1 pointer; bind slot0 VB FIRST, then part_vs pipeline (slot 2).
    passes.on_begin_render_pass(pass1);
    d = passes.on_bind_slot0_vb(pass1, truck_vb, 0u, uv_map, dummy_uv, true);
    assert(!d.should_bind); // pipeline not yet bound
    d = passes.on_bind_pipeline(pass1, 2u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 2u && d.buffer == truck_uv && d.offset == 0u);

    // Disabled / bevels-off mode binds dummy_uv even for tracked mesh_vb.
    d = passes.on_bind_pipeline(pass1, 2u, uv_map, dummy_uv, false);
    assert(d.should_bind && d.companion_slot == 2u && d.buffer == dummy_uv && d.offset == 0u);

    // Non-tracked pipeline clears companion binding.
    d = passes.on_bind_pipeline(pass1, 0u, uv_map, dummy_uv, true);
    assert(!d.should_bind);
    d = passes.on_bind_slot0_vb(pass1, truck_vb, 0u, uv_map, dummy_uv, true);
    assert(!d.should_bind);

    // Dynamic caller-owned UV binding preserves owned_by_vopt == 0 on removal/unregister.
    void* const custom_vb = reinterpret_cast<void*>(0x2005u);
    void* const custom_uv = reinterpret_cast<void*>(0x3005u);
    assert(uv_map.insert(custom_vb, {custom_uv, 2048u, 0u, {0u, 0u, 0u}}));
    MeshUvBinding removed{};
    assert(uv_map.remove(custom_vb, &removed) && removed.uv_vb == custom_uv && removed.owned_by_vopt == 0u);

    // Releasing truck_vb removes entry and clears cached pass slot0_vb.
    assert(uv_map.remove(truck_vb, &removed) && removed.uv_vb == truck_uv && removed.owned_by_vopt == 1u);
    passes.on_release_buffer(truck_vb);
    d = passes.on_bind_pipeline(pass1, 1u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.buffer == dummy_uv);

    // Slot-1 mesh_prims save/restore across part_vs -> mesh_vs -> part_vs and non-vopt switches!
    void* const loader_vb = reinterpret_cast<void*>(0x2101u);
    void* const loader_uv = reinterpret_cast<void*>(0x3101u);
    void* const loader_prims = reinterpret_cast<void*>(0x4101u);
    assert(uv_map.insert(loader_vb, {loader_uv, 4096u, 1u, {0u, 0u, 0u}}));

    // Scenario 1: part_vs binds slot0=loader_vb & slot1=loader_prims -> switches to mesh_vs
    // (clobbers slot 1 with companion VB) -> switches back to part_vs WITHOUT re-binding slot 1.
    passes.on_begin_render_pass(pass1);
    d = passes.on_bind_pipeline(pass1, 2u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 2u && !d.restore_slot1.should_restore);
    d = passes.on_bind_slot0_vb(pass1, loader_vb, 0u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 2u && d.buffer == loader_uv && d.offset == 0u);
    passes.on_bind_slot1_vb(pass1, loader_prims, 64u);

    // Switch to mesh_vs -> clobbers slot 1 with loader_uv (or dummy_uv on another mesh).
    d = passes.on_bind_pipeline(pass1, 1u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 1u && d.buffer == loader_uv && !d.restore_slot1.should_restore);
    d = passes.on_bind_slot0_vb(pass1, prop_vb, 0u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 1u && d.buffer == dummy_uv);

    // Switch back to part_vs -> MUST restore slot 1 = {loader_prims, 64u} AND bind slot 2 = dummy_uv!
    d = passes.on_bind_pipeline(pass1, 2u, uv_map, dummy_uv, true);
    assert(d.restore_slot1.should_restore && d.restore_slot1.buffer == loader_prims && d.restore_slot1.offset == 64u);
    assert(d.should_bind && d.companion_slot == 2u && d.buffer == dummy_uv && d.offset == 0u);
    d = passes.on_bind_slot0_vb(pass1, loader_vb, 0u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 2u && d.buffer == loader_uv && d.offset == 0u);
    // Subsequent switch to part_vs again does NOT re-restore (clobber flag already cleared).
    d = passes.on_bind_pipeline(pass1, 2u, uv_map, dummy_uv, true);
    assert(!d.restore_slot1.should_restore && d.should_bind && d.companion_slot == 2u && d.buffer == loader_uv);

    // Scenario 2: part_vs -> mesh_vs -> non-vopt pipeline (companion_slot == 0) MUST also restore slot 1!
    d = passes.on_bind_pipeline(pass1, 1u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 1u);
    d = passes.on_bind_pipeline(pass1, 0u, uv_map, dummy_uv, true);
    assert(d.restore_slot1.should_restore && d.restore_slot1.buffer == loader_prims && d.restore_slot1.offset == 64u);
    assert(!d.should_bind);

    // Scenario 3: Combined BindVertexBuffers(0, 2, [loader_vb, loader_prims]) while mesh_vs is active:
    // on_bind_slot1_vb records loader_prims, then on_bind_slot0_vb clobbers slot 1; switching to part_vs restores!
    d = passes.on_bind_pipeline(pass1, 1u, uv_map, dummy_uv, true);
    passes.on_bind_slot1_vb(pass1, loader_prims, 128u);
    d = passes.on_bind_slot0_vb(pass1, loader_vb, 0u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 1u && d.buffer == loader_uv);
    d = passes.on_bind_pipeline(pass1, 2u, uv_map, dummy_uv, true);
    assert(d.restore_slot1.should_restore && d.restore_slot1.buffer == loader_prims && d.restore_slot1.offset == 128u);
    assert(d.should_bind && d.companion_slot == 2u && d.buffer == loader_uv);

    // Scenario 4: on_release_buffer(loader_prims) clears slot1_vb so a freed buffer is NEVER rebound!
    d = passes.on_bind_pipeline(pass1, 1u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.companion_slot == 1u);
    passes.on_release_buffer(loader_prims);
    d = passes.on_bind_pipeline(pass1, 2u, uv_map, dummy_uv, true);
    assert(!d.restore_slot1.should_restore);

    // 10,000-step randomized stress test of HandleMap<256, MeshUvBinding>.
    uv_map.clear();
    void* ref_uv[200]{};
    uint32_t ref_vc[200]{};
    uint8_t ref_own[200]{};
    uint8_t ref_used[200]{};
    uint64_t rng = 0xCAFEBABE12345678ull;
    auto next_u32 = [&]() -> uint32_t {
        rng ^= rng >> 12;
        rng ^= rng << 25;
        rng ^= rng >> 27;
        return static_cast<uint32_t>((rng * 0x2545F4914F6CDD1Dull) >> 32);
    };
    for (int step = 0; step < 10000; ++step) {
        const uint32_t id = next_u32() % 200u;
        void* const key = reinterpret_cast<void*>(0x400000u + static_cast<uintptr_t>(id) * 64u);
        const uint32_t op = next_u32() % 3u;
        if (op == 0u) {
            void* const uv = reinterpret_cast<void*>(0x800000u + static_cast<uintptr_t>(next_u32() & 0xFFFFu));
            const uint32_t vc = (next_u32() % 500000u) + 1u;
            const uint8_t own = static_cast<uint8_t>(next_u32() & 1u);
            MeshUvBinding prev{};
            bool had_prev = false;
            assert(uv_map.insert(key, {uv, vc, own, {0u, 0u, 0u}}, &prev, &had_prev));
            assert(had_prev == (ref_used[id] != 0u));
            if (had_prev)
                assert(prev.uv_vb == ref_uv[id] && prev.vertex_count == ref_vc[id] && prev.owned_by_vopt == ref_own[id]);
            ref_uv[id] = uv;
            ref_vc[id] = vc;
            ref_own[id] = own;
            ref_used[id] = 1u;
        } else if (op == 1u) {
            MeshUvBinding got{};
            const bool found = uv_map.lookup(key, got);
            assert(found == (ref_used[id] != 0u));
            if (found)
                assert(got.uv_vb == ref_uv[id] && got.vertex_count == ref_vc[id] && got.owned_by_vopt == ref_own[id]);
        } else {
            MeshUvBinding rem{};
            const bool erased = uv_map.remove(key, &rem);
            assert(erased == (ref_used[id] != 0u));
            if (erased)
                assert(rem.uv_vb == ref_uv[id] && rem.vertex_count == ref_vc[id] && rem.owned_by_vopt == ref_own[id]);
            ref_used[id] = 0u;
        }
    }
    for (uint32_t id = 0; id < 200u; ++id) {
        void* const key = reinterpret_cast<void*>(0x400000u + static_cast<uintptr_t>(id) * 64u);
        MeshUvBinding got{};
        const bool found = uv_map.lookup(key, got);
        assert(found == (ref_used[id] != 0u));
        if (found)
            assert(got.uv_vb == ref_uv[id] && got.vertex_count == ref_vc[id] && got.owned_by_vopt == ref_own[id]);
    }

    // Lifecycle check for remove_entries_by_uv_vb (caller-owned uv_vb release must NOT leave zombie entries!).
    uv_map.clear();
    void* const shared_uv = reinterpret_cast<void*>(0x770001u);
    void* const keep_uv = reinterpret_cast<void*>(0x770002u);
    for (uint32_t i = 0; i < 40u; ++i) {
        void* const k = reinterpret_cast<void*>(0x500000u + static_cast<uintptr_t>(i) * 32u);
        void* const v = ((i % 3u) == 0u) ? shared_uv : keep_uv;
        assert(uv_map.insert(k, {v, 100u + i, 0u, {0u, 0u, 0u}}));
    }
    assert(uv_map.count == 40u);
    const uint32_t evicted = remove_entries_by_uv_vb(uv_map, shared_uv);
    assert(evicted == 14u); // indices 0, 3, 6, ..., 39 -> 14 entries
    assert(uv_map.count == 26u);
    // Repeated eviction is a clean no-op and all surviving keys remain findable after backward shifts.
    assert(remove_entries_by_uv_vb(uv_map, shared_uv) == 0u);
    for (uint32_t i = 0; i < 40u; ++i) {
        void* const k = reinterpret_cast<void*>(0x500000u + static_cast<uintptr_t>(i) * 32u);
        MeshUvBinding got{};
        const bool found = uv_map.lookup(k, got);
        assert(found == ((i % 3u) != 0u));
        if (found)
            assert(got.uv_vb == keep_uv && got.vertex_count == 100u + i);
    }
    // Verify no zombie active slots with uv_vb == nullptr remain in the backing array.
    uint32_t active_slots = 0u;
    for (uint32_t i = 0; i < kMeshUvMapCap; ++i) {
        if (uv_map.entries[i].active) {
            assert(uv_map.entries[i].value.uv_vb != nullptr);
            ++active_slots;
        }
    }
    assert(active_slots == uv_map.count);
}

void test_config_env_status_and_utf() {
    bool en = false;
    assert(parse_bool_env("on", 2, en) && en);
    assert(parse_bool_env("TRUE", 4, en) && en);
    assert(parse_bool_env("  off \n", 7, en) && !en);
    assert(parse_bool_env("0", 1, en) && !en);
    assert(!parse_bool_env("maybe", 5, en));

    DtVehicleLodMode mode = DT_VOPT_LOD_STOCK;
    assert(parse_lod_mode_token("auto", 4, mode) && mode == DT_VOPT_LOD_AUTO);
    assert(parse_lod_mode_token(" \"Balanced\" ", 12, mode) && mode == DT_VOPT_LOD_BALANCED);
    assert(parse_lod_mode_token("PERFORMANCE", 11, mode) && mode == DT_VOPT_LOD_PERFORMANCE);
    assert(parse_lod_mode_token("stock", 5, mode) && mode == DT_VOPT_LOD_STOCK);
    assert(!parse_lod_mode_token("ultra_mega", 10, mode));

    // Legacy v1 TOML file (enabled only) remains 100% backwards-compatible.
    VehicleOptConfig cfg{};
    default_vehicle_opt_config(cfg);
    const char* legacy_toml = "# Dirt Town Stock Vehicle Optimization\nenabled = false\n";
    assert(parse_vehicle_opt_config(legacy_toml, strlen(legacy_toml), cfg));
    assert(!cfg.enabled && cfg.lod_mode == DT_VOPT_LOD_AUTO && cfg.baked_bevels);

    // Full v2 TOML round-trip across modes & flags.
    char buf[256];
    VehicleOptConfig want{true, DT_VOPT_LOD_PERFORMANCE, false};
    size_t n = serialize_vehicle_opt_config(want, buf, sizeof(buf));
    assert(n > 0);
    VehicleOptConfig parsed{};
    default_vehicle_opt_config(parsed);
    assert(parse_vehicle_opt_config(buf, n, parsed));
    assert(parsed.enabled == want.enabled && parsed.lod_mode == want.lod_mode && parsed.baked_bevels == want.baked_bevels);

    const char* commented = "# header\n  enabled = on # comment\n  lod_mode = \"balanced\" # mode\n  baked_bevels = off\n";
    default_vehicle_opt_config(parsed);
    assert(parse_vehicle_opt_config(commented, strlen(commented), parsed));
    assert(parsed.enabled && parsed.lod_mode == DT_VOPT_LOD_BALANCED && !parsed.baked_bevels);

    // Live UI status line formatting (compact single-line <= 43 chars so it never wraps).
    DtVehicleOptStats stats{};
    stats.enabled = 1u;
    stats.lod_mode = DT_VOPT_LOD_AUTO;
    stats.baked_bevels = 1u;
    stats.active_vehicles = 1u;
    stats.adaptive_tier = 0u;
    stats.atlas_format = kDtBakFormatBc7Unorm;
    stats.coarse_m = 8.0f;
    stats.coarse_far_m = 75.0f;
    char status[160];
    format_lod_status_line(stats, status, sizeof(status));
    assert(str_eq(status, "Vehicles: 1 | T0 | L1: 8m L2: 75m | BC7"));
    assert(str_len(status) < 44u);

    stats.active_vehicles = 12u;
    stats.adaptive_tier = 2u;
    stats.coarse_m = 6.5f;
    stats.coarse_far_m = 40.0f;
    format_lod_status_line(stats, status, sizeof(status));
    assert(str_eq(status, "Vehicles: 12 | T2 | L1: 6.5m L2: 40m | BC7"));
    assert(str_len(status) < 44u);

    stats.atlas_format = kDtBakFormatRgba8Unorm;
    format_lod_status_line(stats, status, sizeof(status));
    assert(str_eq(status, "Vehicles: 12 | T2 | L1: 6.5m L2: 40m | RGBA8"));

    stats.baked_bevels = 0u;
    format_lod_status_line(stats, status, sizeof(status));
    assert(str_eq(status, "Vehicles: 12 | T2 | L1: 6.5m L2: 40m | Off"));
    assert(str_len(status) < 44u);

    stats.enabled = 0u;
    format_lod_status_line(stats, status, sizeof(status));
    assert(str_eq(status, "Vehicles: 12 | T2 | Stock LOD0 | Off"));
    assert(str_len(status) < 44u);

    // UTF-8 <-> UTF-16 round-trip (ASCII + 2-byte + 3-byte + 4-byte surrogate pair).
    const char* u8_samples[] = {
        "C:\\Games\\DirtTown\\dt_vehicle_opt.toml",
        "C:\\Games\\Jos\xC3\xA9\\DirtTown",
        "C:\\Games\\\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\\mods",
        "C:\\Games\\\xF0\x9F\x9A\x9C\\machines",
    };
    for (const char* s : u8_samples) {
        char16_t wbuf[128];
        char back[128];
        assert(utf8_to_utf16(s, wbuf, 128));
        assert(utf16_to_utf8(wbuf, back, 128));
        assert(str_eq(s, back));
    }
    char16_t wbad[16];
    assert(!utf8_to_utf16("\xFF\xFE", wbad, 16));
}

void test_vec_abi_draw_count_adapter() {
    // Two synthetic mesh DrawRec entries with distinct group_ids.
    std::vector<uint8_t> draws(kDrawRecStride * 3u, 0u);
    auto write_rec = [&](size_t idx, uint32_t type, uint16_t group_id) {
        uint8_t* r = draws.data() + idx * kDrawRecStride;
        memcpy(r + kDrawRecTypeOff, &type, sizeof(type));
        memcpy(r + kDrawRecGroupIdOff, &group_id, sizeof(group_id));
    };
    write_rec(0u, kDrawTypeMesh, 11u);
    write_rec(1u, kDrawTypeMesh, 11u);
    write_rec(2u, kDrawTypeMesh, 22u);

    // Legacy {begin, end, cap} ABI (<= 27535554).
    const uint8_t* legacy_end = resolve_vec_end_bytes(
        draws.data(), reinterpret_cast<uintptr_t>(draws.data() + draws.size()),
        kDrawRecStride, kMaxDrawRecordsScan, false);
    assert(legacy_end == draws.data() + draws.size());
    assert(count_active_vehicles_in_draws(draws.data(), legacy_end) == 2u);

    // Staging 4 {data, size, cap} ABI (27601761).
    const uint8_t* size_end = resolve_vec_end_bytes(
        draws.data(), 3u, kDrawRecStride, kMaxDrawRecordsScan, true);
    assert(size_end == draws.data() + draws.size());
    assert(count_active_vehicles_in_draws(draws.data(), size_end) == 2u);

    // Fail-closed bounds: oversized count, zero data, empty vector.
    assert(resolve_vec_end_bytes(draws.data(), kMaxDrawRecordsScan + 1u, kDrawRecStride, kMaxDrawRecordsScan, true) == draws.data());
    assert(resolve_vec_end_bytes(nullptr, 3u, kDrawRecStride, kMaxDrawRecordsScan, true) == nullptr);
    assert(resolve_vec_end_bytes(draws.data(), 0u, kDrawRecStride, kMaxDrawRecordsScan, true) == draws.data());
}

} // namespace

int main() {
    test_fnv1a_and_dtuv_v1_and_concatenated_multilod();
    test_dtbak_v1_rgba8_and_v2_bc7();
    test_dummy_vb_grow_and_paths();
    test_draw_count_and_adaptive_lod_controller();
    test_vec_abi_draw_count_adapter();
    test_dxbc_vs_and_psv0_parsers();
    test_vertex_input_extension();
    test_pass_binding_and_handle_map();
    test_config_env_status_and_utf();
    puts("ALL VEHICLE OPTIMIZATION UNIT TESTS PASSED!");
    return 0;
}
