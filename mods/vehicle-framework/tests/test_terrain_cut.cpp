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

static void check_station(const VehicleFrameworkBuildTable& build, uint32_t shop, uint32_t paint) {
    uint8_t state[0xD9]{};
    state[paint == 0xD8 ? 0xD0 : 0xD8] = 1; // Poison the other layout.
    assert(station_section(build, state) == StationSection::Vehicles);
    state[4] = 1;
    assert(station_section(build, state) == StationSection::OwnedAttachments);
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
    *reinterpret_cast<void**>(world + chains + 8) = lines + sizeof(lines);
    *reinterpret_cast<void**>(solver + 0xB8) = entries;
    *reinterpret_cast<void**>(solver + 0xC0) = entries + stride * 2;

    // Only the second entry is live. Looking up index zero would conceal stride drift.
    auto* entry = entries + stride;
    *reinterpret_cast<float*>(entry + 4) = 2.f;
    *reinterpret_cast<void**>(entry + 0x100) = nodes;
    *reinterpret_cast<void**>(entry + 0x108) = nodes + sizeof(nodes);
    *reinterpret_cast<double**>(entry + 0x1C0) = lengths;
    *reinterpret_cast<double**>(entry + 0x1C8) = lengths + 2;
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

int main() {
    assert(select_vehicle_build(nullptr) == nullptr);
    assert(select_vehicle_build("unknown") == nullptr);
    assert(select_vehicle_build(kBuild27489676Sha) == &kBuild27489676);
    assert(select_vehicle_build(kBuild27427751Sha) == &kBuild27427751);
    assert(select_vehicle_build(kBuild27397682Sha) == &kBuild27397682);
    assert(select_vehicle_build(kBuild27366926Sha) == &kBuild27366926);
    assert(select_vehicle_build(kBuild27314317Sha) == &kBuild27314317);
    assert(select_vehicle_build(kBuild27290801Sha) == &kBuild27290801);
    assert(select_vehicle_build(kBuild27267753Sha) == &kBuild27267753);
    assert(select_vehicle_build(kBuild27184849Sha) == &kBuild27184849);
    assert(select_vehicle_build(kBuild27140130Sha) == &kBuild27140130);
    check_station(kBuild27489676, 0x88, 0xD8);
    check_station(kBuild27427751, 0x88, 0xD8);
    check_station(kBuild27397682, 0x88, 0xD8);
    check_station(kBuild27366926, 0x80, 0xD0);
    check_station(kBuild27314317, 0x80, 0xD0);

    check_chain(kBuild27489676, 0x4AB0, 0x10CB0, 0x5E0);
    check_chain(kBuild27427751, 0x4A90, 0x10C70, 0x5E0);
    check_chain(kBuild27397682, 0x4A90, 0x10B50, 0x5E0);
    check_chain(kBuild27366926, 0x4A20, 0x10A90, 0x5C0);
    g_vf.active_dig_max_cut_m = 0.05f;
    g_ground_read_cell = read_cell;
    g_ground_write_cell = write_cell;
    g_world_on_ground_modified = modified;
    soil.layer_h[0] = 1.f;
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
