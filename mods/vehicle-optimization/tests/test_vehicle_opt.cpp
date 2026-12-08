#include "vehicle_opt_core.h"

#include <assert.h>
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

void test_fnv1a_and_dtuv() {
    assert(fnv1a_64(nullptr, 0) == 0xCBF29CE484222325ull);
    const char* fb = "foobar";
    assert(fnv1a_64(reinterpret_cast<const uint8_t*>(fb), 6) == 0x85944171F73967E8ull);

    // Exact packed <4sIIIIQI wire format (head_fnv64 at byte offset 20, 32 bytes total).
    std::vector<uint8_t> hdr_bytes;
    push_fcc(hdr_bytes, "DTUV");
    push_u32(hdr_bytes, 1u);
    push_u32(hdr_bytes, 0u);
    push_u32(hdr_bytes, 84837u);
    push_u32(hdr_bytes, 84837u * 28u);
    push_u64(hdr_bytes, 0xB8EDE2B6CAC14059ull);
    push_u32(hdr_bytes, 0u);
    assert(hdr_bytes.size() == 32u);

    DtUvHeader hdr{};
    assert(parse_dtuv_header(hdr_bytes.data(), hdr_bytes.size(), hdr));
    assert(hdr.layer_id == 0u);
    assert(hdr.vertex_count == 84837u);
    assert(hdr.mesh_vb_bytes == 2375436u);
    assert(hdr.head_fnv64 == 0xB8EDE2B6CAC14059ull);
    assert(validate_dtuv_file_size(hdr, 678728ull));
    assert(!validate_dtuv_file_size(hdr, 678727ull));

    // Reject invalid layer_id, vb_bytes mismatch, bad magic, truncated buffer.
    auto bad = hdr_bytes;
    bad[8] = 32u; // layer_id == 32 (out of bounds)
    assert(!parse_dtuv_header(bad.data(), bad.size(), hdr));
    bad = hdr_bytes;
    bad[16] ^= 1u; // mesh_vb_bytes mismatch
    assert(!parse_dtuv_header(bad.data(), bad.size(), hdr));
    assert(!parse_dtuv_header(hdr_bytes.data(), 31u, hdr));

    // Catalog matching against 28-byte vertex buffers with byte 27 == layer_id.
    std::vector<uint8_t> vb(200u * 28u, 0x33u);
    vb[27] = 5u; // layer_id = 5
    const uint64_t h = hash_vb_head(vb.data(), vb.size());

    // Mutating beyond byte 4096 must keep head hash identical; mutating byte 4095 must change it.
    auto vb_tail_mod = vb;
    vb_tail_mod[4096] ^= 0xFFu;
    assert(hash_vb_head(vb_tail_mod.data(), vb_tail_mod.size()) == h);
    auto vb_head_mod = vb;
    vb_head_mod[4095] ^= 0x01u;
    assert(hash_vb_head(vb_head_mod.data(), vb_head_mod.size()) != h);

    DtUvCatalog cat{};
    reset_catalog(cat);
    DtUvHeader e_hdr{kDtUvMagic, 1u, 5u, 200u, 200u * 28u, h, 0u};
    assert(catalog_add(cat, e_hdr, "C:\\Game\\mods\\vehicle-optimization\\assets\\machines\\dozer.dtuv"));
    assert(!catalog_add(cat, e_hdr, "duplicate.dtuv")); // deduplicated
    assert(cat.count == 1u);

    const DtUvCatalogEntry* hit = catalog_match_vb(cat, vb.data(), vb.size());
    assert(hit != nullptr && hit->layer_id == 5u && hit->vertex_count == 200u);

    // Unoptimized stock mesh (byte 27 == 0xFF) fast-rejected.
    auto stock_vb = vb;
    stock_vb[27] = 0xFFu;
    assert(catalog_match_vb(cat, stock_vb.data(), stock_vb.size()) == nullptr);
    // Mismatched byte size or head hash rejected.
    assert(catalog_match_vb(cat, vb.data(), vb.size() - 28u) == nullptr);
    assert(catalog_match_vb(cat, vb_head_mod.data(), vb_head_mod.size()) == nullptr);
}

void test_dtbak_header() {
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
    assert(layer_bytes == 22369620u);
    assert(total_bytes == 22369620ull * 23ull);

    // Non-square partial mip chain: 512x256, 3 mips -> 512*256*4 + 256*128*4 + 128*64*4
    raw.clear();
    push_fcc(raw, "DTBK");
    push_u32(raw, 1u);
    push_u32(raw, 512u);
    push_u32(raw, 256u);
    push_u32(raw, 4u);
    push_u32(raw, 3u);
    push_u32(raw, 4u);
    push_u32(raw, 0u);
    assert(parse_dtbak_header(raw.data(), raw.size(), hdr, layer_bytes, total_bytes));
    assert(layer_bytes == (512u * 256u + 256u * 128u + 128u * 64u) * 4u);
    assert(total_bytes == static_cast<uint64_t>(layer_bytes) * 4ull);

    // Reject bad format, mip overflow, layer count > 32.
    auto bad = raw;
    bad[24] = 52u; // wrong format
    assert(!parse_dtbak_header(bad.data(), bad.size(), hdr, layer_bytes, total_bytes));
    bad = raw;
    bad[20] = 11u; // max for 512x256 is 10
    assert(!parse_dtbak_header(bad.data(), bad.size(), hdr, layer_bytes, total_bytes));
    bad = raw;
    bad[16] = 33u; // layers > 32
    assert(!parse_dtbak_header(bad.data(), bad.size(), hdr, layer_bytes, total_bytes));
}

void test_path_resolution() {
    char name[kMaxNameLen];
    assert(extract_machine_asset_name("machines/truck.mesh", name, sizeof(name)));
    assert(str_eq(name, "truck.mesh"));
    assert(extract_machine_asset_name("C:\\Game\\data\\machines\\excavator.coarse", name, sizeof(name)));
    assert(str_eq(name, "excavator.coarse"));
    assert(extract_machine_asset_name("assets/MACHINES/dozer.MESH", name, sizeof(name)));
    assert(str_eq(name, "dozer.MESH"));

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

    const char* sh_vs = "C:\\Game\\mods\\vehicle-optimization\\shaders\\mesh_vs.dxil";
    assert(resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization", "shaders/mesh_vs.dxil",
                                              resolved, sizeof(resolved), match_expected_path, const_cast<char*>(sh_vs)));
    assert(str_eq(resolved, sh_vs));
    assert(!resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization", "shaders/terrain_fs.dxil",
                                               resolved, sizeof(resolved), match_expected_path, const_cast<char*>(sh_vs)));
    assert(!resolve_standalone_shader_override("C:\\Game\\mods\\vehicle-optimization", "shaders/skin_vs.dxil",
                                               resolved, sizeof(resolved), match_expected_path, const_cast<char*>(sh_vs)));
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

    assert(uv_map.insert(truck_vb, {truck_uv, 1000u}));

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

    // Disabled mode binds dummy_uv even for tracked mesh_vb.
    d = passes.on_bind_pipeline(pass1, 2u, uv_map, dummy_uv, false);
    assert(d.should_bind && d.companion_slot == 2u && d.buffer == dummy_uv && d.offset == 0u);

    // Non-tracked pipeline clears companion binding.
    d = passes.on_bind_pipeline(pass1, 0u, uv_map, dummy_uv, true);
    assert(!d.should_bind);
    d = passes.on_bind_slot0_vb(pass1, truck_vb, 0u, uv_map, dummy_uv, true);
    assert(!d.should_bind);

    // Releasing truck_vb removes entry and clears cached pass slot0_vb.
    MeshUvBinding removed{};
    assert(uv_map.remove(truck_vb, &removed) && removed.uv_vb == truck_uv);
    passes.on_release_buffer(truck_vb);
    d = passes.on_bind_pipeline(pass1, 1u, uv_map, dummy_uv, true);
    assert(d.should_bind && d.buffer == dummy_uv);

    // 10,000-step randomized stress test of HandleMap<64, MeshUvBinding>.
    uv_map.clear();
    void* ref_uv[48]{};
    uint32_t ref_vc[48]{};
    uint8_t ref_used[48]{};
    uint64_t rng = 0xCAFEBABE12345678ull;
    auto next_u32 = [&]() -> uint32_t {
        rng ^= rng >> 12;
        rng ^= rng << 25;
        rng ^= rng >> 27;
        return static_cast<uint32_t>((rng * 0x2545F4914F6CDD1Dull) >> 32);
    };
    for (int step = 0; step < 10000; ++step) {
        const uint32_t id = next_u32() % 48u;
        void* const key = reinterpret_cast<void*>(0x400000u + static_cast<uintptr_t>(id) * 64u);
        const uint32_t op = next_u32() % 3u;
        if (op == 0u) {
            void* const uv = reinterpret_cast<void*>(0x800000u + static_cast<uintptr_t>(next_u32() & 0xFFFFu));
            const uint32_t vc = (next_u32() % 50000u) + 1u;
            MeshUvBinding prev{};
            bool had_prev = false;
            assert(uv_map.insert(key, {uv, vc}, &prev, &had_prev));
            assert(had_prev == (ref_used[id] != 0u));
            if (had_prev)
                assert(prev.uv_vb == ref_uv[id] && prev.vertex_count == ref_vc[id]);
            ref_uv[id] = uv;
            ref_vc[id] = vc;
            ref_used[id] = 1u;
        } else if (op == 1u) {
            MeshUvBinding got{};
            const bool found = uv_map.lookup(key, got);
            assert(found == (ref_used[id] != 0u));
            if (found)
                assert(got.uv_vb == ref_uv[id] && got.vertex_count == ref_vc[id]);
        } else {
            MeshUvBinding rem{};
            const bool erased = uv_map.remove(key, &rem);
            assert(erased == (ref_used[id] != 0u));
            if (erased)
                assert(rem.uv_vb == ref_uv[id] && rem.vertex_count == ref_vc[id]);
            ref_used[id] = 0u;
        }
    }
    for (uint32_t id = 0; id < 48u; ++id) {
        void* const key = reinterpret_cast<void*>(0x400000u + static_cast<uintptr_t>(id) * 64u);
        MeshUvBinding got{};
        const bool found = uv_map.lookup(key, got);
        assert(found == (ref_used[id] != 0u));
        if (found)
            assert(got.uv_vb == ref_uv[id] && got.vertex_count == ref_vc[id]);
    }
}

void test_config_and_env() {
    bool en = false;
    assert(parse_bool_env("on", 2, en) && en);
    assert(parse_bool_env("TRUE", 4, en) && en);
    assert(parse_bool_env("  off \n", 7, en) && !en);
    assert(parse_bool_env("0", 1, en) && !en);
    assert(!parse_bool_env("maybe", 5, en));

    char buf[128];
    size_t n = serialize_vehicle_opt_config(false, buf, sizeof(buf));
    assert(n > 0);
    en = true;
    assert(parse_vehicle_opt_config(buf, n, en) && !en);

    n = serialize_vehicle_opt_config(true, buf, sizeof(buf));
    assert(n > 0);
    en = false;
    assert(parse_vehicle_opt_config(buf, n, en) && en);

    const char* commented = "# header\n  enabled = off # inline comment\n";
    en = true;
    assert(parse_vehicle_opt_config(commented, strlen(commented), en) && !en);
}

} // namespace

int main() {
    test_fnv1a_and_dtuv();
    test_dtbak_header();
    test_path_resolution();
    test_dxbc_vs_and_psv0_parsers();
    test_vertex_input_extension();
    test_pass_binding_and_handle_map();
    test_config_and_env();
    puts("ALL VEHICLE OPTIMIZATION UNIT TESTS PASSED!");
    return 0;
}
