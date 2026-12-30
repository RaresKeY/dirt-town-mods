#include <cassert>
#include <initializer_list>
#include <stdint.h>

// Exercise the DLL callbacks directly. The host linker discards unrelated Windows code.
namespace dt_control_settings {
bool file_missing(const char*);
uint64_t clock_ms();
}
#define VF_NO_EMBEDDED_SHADERS 1
#define memcpy vf_test_memcpy
#define memset vf_test_memset
#define memmove vf_test_memmove
#include "../src/plugin_main.cpp"
#undef memmove
#undef memset
#undef memcpy

extern "C" size_t VirtualQuery(const void*, DtVfMemoryRegion*, size_t) { return 0; }

static GroundCell soil{};
static uint32_t writes, notifications, expected_cell;

static void* expected_ground;
static void* expected_world;

static const GroundCell* WIN_ABI read_cell(void* ground, uint32_t) {
    assert(ground == expected_ground);
    return &soil;
}

static void WIN_ABI write_cell(void* ground, uint32_t idx, const GroundCell* cell) {
    assert(ground == expected_ground);
    assert(idx == expected_cell && cell->layer_h[0] < 1.0f);
    ++writes;
}

static void WIN_ABI modified(void* world, uint32_t idx) {
    assert(world == expected_world);
    assert(idx == expected_cell);
    ++notifications;
}

// Seed the stock layout independently so a wrong build offset cannot validate itself.
struct TerrainLayout {
    uint32_t ground, width, lock, table, stride, flag;
};

static void check(const VehicleFrameworkBuildTable& build, TerrainLayout layout) {
    alignas(16) uint8_t world[0x20000]{};
    uint8_t metadata[4 * 72]{};
    expected_ground = world + layout.ground;
    expected_world = world;
    *reinterpret_cast<uint8_t**>(world + layout.table) = metadata;
    auto* grid = world + layout.ground + layout.width;
    reinterpret_cast<uint32_t*>(grid)[0] = 64;
    reinterpret_cast<uint32_t*>(grid)[1] = 64;
    reinterpret_cast<uint32_t*>(grid)[2] = 2;
    *reinterpret_cast<float*>(grid + 0x10) = 1.0f;
    g_build = &build;
    g_active_world = world;
    LiveTerrainCutScope scope(world);
    scope.material_rows_read = true;
    scope.cuts.count = 1;

    // The cut overlaps exactly two cells in the second row of chunks.
    for (auto cut : {live_terrain_trench_cb, live_terrain_dig_cb}) {
        for (bool locked : {false, true}) {
            world[layout.lock] = locked;
            for (uint32_t side : {0u, 1u}) {
                for (auto& byte : metadata) byte = 0xFF;
                metadata[(2 + side) * layout.stride + layout.flag] = 0;
                expected_cell = 32 * 64 + 31 + side;
                writes = notifications = 0;
                uint32_t material = 99;
                const float volume = cut(32., 32.5, 0.f, 0.7f, &material, &scope);
                assert(writes == (locked ? 0u : 1u) && notifications == writes);
                assert(volume == (locked ? 0.f : 0.05f));
                assert(material == (locked ? 99u : 0u));
            }
        }
    }
    g_active_world = nullptr;
}

static void check_station(const VehicleFrameworkBuildTable& build, uint32_t shop, uint32_t paint,
                          bool has_on_site = false) {
    uint8_t state[0x291]{};
    state[paint == 0xD8 ? 0xD0 : 0xD8] = 1; // Poison the other layout.
    assert(station_section(build, state) == StationSection::Vehicles);
    state[4] = 1;
    assert(station_section(build, state) == StationSection::OwnedAttachments);
    if (has_on_site) {
        state[0x290] = 1;
        state[4] = 0;
        assert(station_section(build, state) == StationSection::None);
        state[4] = 1;
        assert(station_section(build, state) == StationSection::None);
        state[paint] = 1;
        assert(station_section(build, state) == StationSection::Paint);
        state[paint] = 0;
        state[0x290] = 0;
    } else {
        state[0x290] = 1; // Earlier builds have no ON SITE flag at +0x290.
        assert(station_section(build, state) == StationSection::OwnedAttachments);
        state[0x290] = 0;
    }
    state[4] = 2;
    assert(station_section(build, state) == StationSection::None);
    state[shop] = 1;
    assert(station_section(build, state) == StationSection::ShopAttachments);
    state[shop + 1] = 1;
    assert(station_section(build, state) == StationSection::Machines);
    state[shop + 1] = 2;
    assert(station_section(build, state) == StationSection::None);
    state[paint] = 1;
    assert(station_section(build, state) == StationSection::Paint);
}

static void* expected_physics;
static const void* chain_solver;

static const void* WIN_ABI read_solver(void* physics) {
    assert(physics == expected_physics);
    return chain_solver;
}

static void check_chain(const VehicleFrameworkBuildTable& build, uint32_t physics, uint32_t chains,
                        uint32_t stride) {
    alignas(16) uint8_t world[0x12000]{}, impl[0x40]{}, solver[0xD0]{};
    alignas(16) uint8_t lines[0x420]{}, entries[2 * 0x5E0]{}, nodes[2 * 0x40]{};
    double lengths[] = {1.5, 1.0};

    expected_physics = world + physics;
    chain_solver = solver;
    *reinterpret_cast<void**>(world + physics + 0x28) = impl;
    *reinterpret_cast<void**>(impl + 0x38) = impl;
    *reinterpret_cast<void**>(world + chains) = lines;
    *reinterpret_cast<uintptr_t*>(world + chains + 8) = build.vec_size_abi
        ? 1u : reinterpret_cast<uintptr_t>(lines + sizeof(lines));
    *reinterpret_cast<void**>(solver + 0xB8) = entries;
    *reinterpret_cast<uintptr_t*>(solver + 0xC0) = build.vec_size_abi
        ? 2u : reinterpret_cast<uintptr_t>(entries + stride * 2);

    // Only the second entry is live. Looking up index zero would conceal stride drift.
    auto* entry = entries + stride;
    *reinterpret_cast<float*>(entry + 4) = 2.f;
    *reinterpret_cast<void**>(entry + 0x100) = nodes;
    *reinterpret_cast<uintptr_t*>(entry + 0x108) = build.vec_size_abi
        ? 2u : reinterpret_cast<uintptr_t>(nodes + sizeof(nodes));
    *reinterpret_cast<double**>(entry + 0x1C0) = lengths;
    *reinterpret_cast<uintptr_t*>(entry + 0x1C8) = build.vec_size_abi
        ? 2u : reinterpret_cast<uintptr_t>(lengths + 2);
    *reinterpret_cast<double*>(nodes + 0x40) = 1.;
    lines[0] = 2;
    lines[8] = 3;
    *reinterpret_cast<uint32_t*>(lines + 0x30) = 77;
    *reinterpret_cast<int32_t*>(lines + 0xCC) = 1;

    g_build = &build;
    g_phys_get_chain_solver = read_solver;
    auto& vehicle = g_vf.vehicles[0];
    vehicle.active = true;
    vehicle.jolt_solid_body_id = 77;
    vehicle.jolt_dynamic_active = 1;
    apply_live_chain_solver_forces(world);
    assert(vehicle.chain.last_tension_n == 21000.f);
    assert(vehicle.chain.ext_force_world.x == 0.f);
    vehicle.jolt_dynamic_active = 0;
    apply_live_chain_solver_forces(world);
    assert(vehicle.chain.ext_force_world.x == 21000.f);
    *reinterpret_cast<int32_t*>(lines + 0xCC) = 2;
    apply_live_chain_solver_forces(world);
    assert(vehicle.chain.last_tension_n == 0.f);
    vehicle.chain.ext_force_world = {};
    vehicle.active = false;
    g_phys_get_chain_solver = nullptr;
    chain_solver = nullptr;
}

static bool always_readable(uintptr_t, size_t) { return true; }

static uint64_t WIN_ABI mock_site_signature(void*) { return 0x12034ABCu; }

static void check_site_identity() {
    alignas(16) uint8_t world[0x6000]{}, save[0x28]{};
    const char path[] = "sites/quarry";
    const char bounded[] = "sites/quarry_extra";
    const size_t length = sizeof(path) - 1;
    *reinterpret_cast<const char**>(save) = path;
    *reinterpret_cast<size_t*>(save + 8) = length;
    *reinterpret_cast<uint64_t*>(save + 0x20) = mock_site_signature(world);
    g_world_compute_site_sig = &mock_site_signature;

    // Counted vectors arrived before the site directory switched to a C string.
    g_build = &kBuild27535554;
    *reinterpret_cast<const char**>(world + 0x5D20) = bounded;
    *reinterpret_cast<size_t*>(world + 0x5D28) = length;
    const uint32_t saved_hash = extract_save_site_hash(save);
    assert(compute_world_site_hash(world) == saved_hash);
    *reinterpret_cast<size_t*>(world + 0x5D28) = length + 1;
    assert(compute_world_site_hash(world) != saved_hash);

    g_build = &kBuild27601761;
    *reinterpret_cast<const char**>(world + 0x5548) = path;
    assert(compute_world_site_hash(world) == saved_hash);
    g_world_compute_site_sig = nullptr;
}

static void check_counted_vectors(const VehicleFrameworkBuildTable& build, bool public_layout) {
    // TerrainMaterialRow stride 0x178, cut_offset 0xE0, {data, size, cap}.
    alignas(16) uint8_t rows[2 * 0x178u]{};
    const char name0[] = "sand";
    const char name1[] = "asphalt";
    auto init_row = [&](size_t idx, const char* s, uint8_t hard, float cut_pa) {
        uint8_t* r = rows + idx * 0x178u;
        size_t len = 0;
        while (s[len]) ++len;
        const char* p = reinterpret_cast<const char*>(r + 0x10u);
        for (size_t i = 0; i <= len; ++i) r[0x10u + i] = static_cast<uint8_t>(s[i]);
        *reinterpret_cast<const char**>(r + 0x00u) = p;
        *reinterpret_cast<size_t*>(r + 0x08u) = len;
        r[0x40u] = hard;
        *reinterpret_cast<float*>(r + 0xE0u) = cut_pa;
    };
    init_row(0, name0, 0u, 123456.0f);
    init_row(1, name1, 1u, 500000.0f);
    const uintptr_t vec_size[3] = {reinterpret_cast<uintptr_t>(rows), 2u, 4u};
    const auto table = dt_vf::read_terrain_material_cuts(
        vec_size, always_readable, dt_vf::kStockTerrainMaterialCount, build.vec_size_abi,
        build.material_row_stride, build.material_row_cut_offset);
    assert(table.count == 2u);
    assert(table.pressure(0) == 123456.0f);
    assert(table.pressure(1) == dt_vf::kProtectedTerrainCutPa);

    // Seed the second tree using the stock record size and placement for each layout.
    alignas(16) uint8_t world[0x11000]{};
    alignas(16) uint8_t trees[2 * 0x300u]{};
    alignas(16) uint8_t species[0x138u]{};
    *reinterpret_cast<float*>(species + 0x20u) = 0.25f;
    *reinterpret_cast<float*>(species + 0x24u) = 12.0f;
    const size_t tree_offset = public_layout ? 0x10960u : 0xF0A0u;
    const size_t species_offset = public_layout ? 0x10828u : 0xEF68u;
    const size_t shift = public_layout ? 0u : 0x20u;
    uint8_t* t1 = trees + 0x2E0u + shift;
    *reinterpret_cast<int32_t*>(t1 + 0x00u) = 0;
    *reinterpret_cast<float*>(t1 + 0x04u) = 1.0f;
    *reinterpret_cast<double*>(t1 + shift + 0xC0u) = 10.0;
    *reinterpret_cast<double*>(t1 + shift + 0xC8u) = 2.0;
    *reinterpret_cast<double*>(t1 + shift + 0xD0u) = -4.0;
    t1[shift + 0xE0u] = 1u;
    *reinterpret_cast<float*>(t1 + shift + 0xF4u) = 0.5f;
    t1[shift + 0x144u] = 1u;
    *reinterpret_cast<uint32_t*>(t1 + shift + 0x2C4u) = 99u;
    *reinterpret_cast<uintptr_t*>(world + tree_offset) = reinterpret_cast<uintptr_t>(trees);
    *reinterpret_cast<uintptr_t*>(world + tree_offset + 8u) = 2u;
    *reinterpret_cast<uintptr_t*>(world + tree_offset + 16u) = 2u;
    *reinterpret_cast<uintptr_t*>(world + species_offset) = reinterpret_cast<uintptr_t>(species);

    dt_vf::DtTreeMemoryLayout tlay{};
    tlay.off_world_trees = build.off_world_trees;
    tlay.off_world_species = build.off_world_species;
    tlay.vec_size_abi = build.vec_size_abi;
    tlay.tree_stride = build.tree_stride;
    tlay.off_root_world_pos = build.tree_off_root_pos;
    tlay.off_standing = build.tree_off_standing;
    tlay.off_is_log = build.tree_off_is_log;
    tlay.off_log_t0 = build.tree_off_log_t0;
    tlay.off_log_t1 = build.tree_off_log_t1;
    tlay.off_crush_progress = build.tree_off_crush;
    tlay.off_torn = build.tree_off_torn;
    tlay.off_awake_on_roots = build.tree_off_awake;
    tlay.off_local_pushed = build.tree_off_pushed;
    tlay.off_root_owner_slot = build.tree_off_owner;
    tlay.off_jolt_body_id = build.tree_off_body_id;
    assert(dt_vf::get_live_tree_count(world, tlay) == 2u);
    dt_vf::TreeSnapshot snap{};
    assert(dt_vf::read_live_tree_snapshot(world, tlay, 1u, &snap));
    assert(snap.root_pos.x == 10.0 && snap.root_pos.y == 2.0 && snap.root_pos.z == -4.0);
    assert(snap.standing == 1u && snap.awake_on_roots == 1u && snap.torn == 0.5f && snap.jolt_body_id == 99u);

    // GradeGrid {data, size, cap} adapter.
    dt_vf::DtGradeStick sticks[2]{};
    sticks[0] = {5.0f, 6.0f, 12.0f, 11.0f, 0, 1u};
    sticks[1] = {7.0f, 8.0f, 12.5f, 11.5f, 0, 2u};
    auto* area = reinterpret_cast<uint8_t*>(world + (public_layout ? 0x1650u : 0xF08u));
    *reinterpret_cast<uintptr_t*>(area + 0x08u) = reinterpret_cast<uintptr_t>(sticks);
    *reinterpret_cast<uintptr_t*>(area + 0x10u) = 2u;
    *reinterpret_cast<uintptr_t*>(area + 0x18u) = 4u;
    dt_vf::GradeLookupOffsets goff{};
    goff.off_world_grade_areas = build.off_world_grade_areas;
    goff.vec_size_abi = build.vec_size_abi;
    uint32_t sid = 0u;
    assert(dt_vf::safe_find_nearest_grade_area(world, goff, 7.1f, 8.1f, 50.0f, &sid) == 0);
    assert(sid == 2u);
}

static uint32_t g_jolt_order_log[8]{};
static uint32_t g_jolt_order_n = 0u;
static void* g_expected_jolt_phys = nullptr;
static void WIN_ABI mock_jolt_set_active_order(void* phys, uint32_t body_id, uint8_t active) {
    assert(phys == g_expected_jolt_phys);
    assert(g_jolt_order_n < 8u);
    g_jolt_order_log[g_jolt_order_n++] = (active ? 0x2000u : 0x1000u) | (body_id & 0x0FFFu);
}
static void WIN_ABI mock_phys_destroy_order(void* phys, uint32_t body_id) {
    assert(phys == g_expected_jolt_phys);
    assert(g_jolt_order_n < 8u);
    g_jolt_order_log[g_jolt_order_n++] = 0x3000u | (body_id & 0x0FFFu);
}

static uint32_t g_saved_sidecar_calls = 0u;
static uint32_t g_saved_sidecar_vehicles = 0u;
static const StockPath kMockProfileDir{"/tmp/dt_vf_test", 15u};
static const StockPath* WIN_ABI mock_settings_dir() { return &kMockProfileDir; }
static bool WIN_ABI mock_sdl_save_file(const char*, const void* data, size_t size) {
    ++g_saved_sidecar_calls;
    dt_vf::VfSaveSnapshot snap{};
    if (dt_vf::deserialize_vf_save(static_cast<const uint8_t*>(data), size, 0x12345678u, snap)) {
        g_saved_sidecar_vehicles = snap.vehicle_count;
    }
    return true;
}
static bool WIN_ABI mock_sdl_rename_path(const char*, const char*) { return true; }
static SdlSaveFileFn g_mock_save_slot = &mock_sdl_save_file;
static SdlRenamePathFn g_mock_rename_slot = &mock_sdl_rename_path;

static void check_jolt_destroy_and_clear_hold_pairs() {
    alignas(16) uint8_t world[0x6000]{}, impl[0x40]{};
    void* phys = world + kBuild27601761.off_world_physics;
    *reinterpret_cast<void**>(static_cast<uint8_t*>(phys) + 0x28u) = impl;
    *reinterpret_cast<void**>(impl + 0x38u) = impl;

    // 1) destroy_live_jolt_body must deactivate (broadphase remove) BEFORE Physics::destroyBody.
    g_expected_jolt_phys = phys;
    g_jolt_order_n = 0u;
    g_jolt_set_active = &mock_jolt_set_active_order;
    g_phys_destroy_body = &mock_phys_destroy_order;
    destroy_live_jolt_body(phys, 0x42u);
    destroy_live_jolt_body(phys, 0xFFFFFFFFu);
    assert(g_jolt_order_n == 2u);
    assert(g_jolt_order_log[0] == 0x1042u);
    assert(g_jolt_order_log[1] == 0x3042u);

    // 2) hook_clear_hold_pairs(world, -1) must save sidecar BEFORE wiping vehicles, clear
    //    g_active_site_hash so Main Menu never writes an empty sidecar, and restore avatar Jolt.
    g_build = &kBuild27601761;
    g_vf.init_defaults();
    g_vf.local_player_slot = 0;
    g_active_world = world;
    g_active_site_hash = 0x12345678u;
    g_settings_dir = &mock_settings_dir;
    g_sdl_save_file_slot = &g_mock_save_slot;
    g_sdl_rename_path_slot = &g_mock_rename_slot;
    g_saved_sidecar_calls = 0u;
    g_saved_sidecar_vehicles = 0u;
    const uint32_t uid = g_vf.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 2.0, 0.0}, 0.0f);
    assert(uid != 0u && g_vf.count_active_vehicles() == 1u);
    g_local_driving_vf_builtin = true;
    g_local_avatar_jolt_id = 0x77u;
    g_jolt_order_n = 0u;

    hook_clear_hold_pairs<0>(world, -1);
    assert(g_saved_sidecar_calls == 1u);
    assert(g_saved_sidecar_vehicles == 1u);
    assert(g_active_site_hash == 0u);
    assert(!g_local_driving_vf_builtin);
    assert(g_vf.count_active_vehicles() == 0u);
    assert(g_jolt_order_n == 1u && g_jolt_order_log[0] == 0x2077u);

    // Clear g_active_world like Main Menu teardown; g_active_site_hash == 0 prevents empty overwrite.
    g_active_world = nullptr;
    g_jolt_set_active = nullptr;
    g_phys_destroy_body = nullptr;
    g_settings_dir = nullptr;
    g_sdl_save_file_slot = nullptr;
    g_sdl_rename_path_slot = nullptr;
}

int main() {
    assert(select_vehicle_build(nullptr) == nullptr);
    assert(select_vehicle_build("unknown") == nullptr);
    static_assert(kBuild27489676.phys_destroy_body == 0x49F760u);
    static_assert(kBuild27634278.phys_set_body_xform == 0x4BD010u);
    static_assert(kBuild27700264.phys_set_body_xform == 0x4E1080u);
    static_assert(kBuild27535554.phys_set_body_xform == 0x4AE1A0u);
    static_assert(kBuild27535554.phys_destroy_body == 0x4C7400u);
    static_assert(kBuild27535554.tool_owner_stride == 0x18u);
    assert(select_vehicle_build(kBuild27535554Sha) == &kBuild27535554);
    assert(select_vehicle_build(kBuild27601761Sha) == &kBuild27601761);
    assert(select_vehicle_build(kBuild27489676Sha) == &kBuild27489676);
    assert(select_vehicle_build(kBuild27427751Sha) == &kBuild27427751);
    assert(select_vehicle_build(kBuild27397682Sha) == &kBuild27397682);
    assert(select_vehicle_build(kBuild27366926Sha) == &kBuild27366926);
    assert(select_vehicle_build(kBuild27314317Sha) == &kBuild27314317);
    assert(select_vehicle_build(kBuild27290801Sha) == &kBuild27290801);
    assert(select_vehicle_build(kBuild27267753Sha) == &kBuild27267753);
    assert(select_vehicle_build(kBuild27184849Sha) == &kBuild27184849);
    assert(select_vehicle_build(kBuild27140130Sha) == &kBuild27140130);
    check_site_identity();
    check_station(kBuild27535554, 0x88, 0xD8, true);
    check_station(kBuild27601761, 0x88, 0xD8, true);
    check_station(kBuild27489676, 0x88, 0xD8);
    check_station(kBuild27427751, 0x88, 0xD8);
    check_station(kBuild27397682, 0x88, 0xD8);
    check_station(kBuild27366926, 0x80, 0xD0);
    check_station(kBuild27314317, 0x80, 0xD0);
    check_jolt_destroy_and_clear_hold_pairs();

    check_chain(kBuild27535554, 0x4A40, 0x10F70, 0x5E0);
    check_chain(kBuild27601761, 0x4260, 0xF6B0, 0x5E0);
    check_chain(kBuild27489676, 0x4AB0, 0x10CB0, 0x5E0);
    check_chain(kBuild27427751, 0x4A90, 0x10C70, 0x5E0);
    check_chain(kBuild27397682, 0x4A90, 0x10B50, 0x5E0);
    check_chain(kBuild27366926, 0x4A20, 0x10A90, 0x5C0);
    check_counted_vectors(kBuild27535554, true);
    check_counted_vectors(kBuild27601761, false);
    g_vf.active_dig_max_cut_m = 0.05f;
    g_ground_read_cell = read_cell;
    g_ground_write_cell = write_cell;
    g_world_on_ground_modified = modified;
    soil.layer_h[0] = 1.f;
    check(kBuild27535554, {0x3978, 0x9C, 0x163BA, 0x16498, 72, 48});
    check(kBuild27601761, {0x3198, 0x9C, 0x14172, 0x14250, 72, 48});
    check(kBuild27489676, {0x39F0, 0x9C, 0x160FA, 0x161D8, 72, 48});
    check(kBuild27427751, {0x39D0, 0x9C, 0x1605A, 0x16138, 72, 48});
    check(kBuild27397682, {0x39D0, 0x9C, 0x15E9A, 0x15F78, 72, 48});
    check(kBuild27366926, {0x3990, 0xB4, 0x15CAA, 0x15D88, 72, 48});
    check(kBuild27314317, {0x3990, 0xB4, 0x1632A, 0x16408, 72, 48});
    check(kBuild27290801, {0x3990, 0x9C, 0x1630A, 0x163E8, 72, 48});
    check(kBuild27267753, {0x3970, 0x9C, 0x162EA, 0x163C8, 72, 48});
    check(kBuild27184849, {0x3850, 0x9C, 0x15A8A, 0x15B68, 64, 44});
    check(kBuild27140130, {0x3830, 0x9C, 0x157EA, 0x158C8, 64, 44});
}
