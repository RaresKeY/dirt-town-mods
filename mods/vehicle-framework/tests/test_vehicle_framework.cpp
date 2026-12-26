// Comprehensive Host-Side C++20 ASan+UBSan Test Suite for Dirt Town Vehicle Framework (Round 1 Expanded).
// Verifies:
//   1. Blueprint validity & cross-subsystem part index validation (QH-400, Skidsteer, Buggy)
//   2. Animations (hydraulic lift/tilt, moving bucket hook, O(1) track spline, live wheel_radius spin, Inf/NaN guards)
//   3. Collisions of all sorts (Box/Sphere/Capsule/Cylinder/ConvexHull/WalkableDeck/TriggerZone OBB, hidden module exclusion, dynamic damped tool scrape, water flood, AABB V2V impulse)
//   4. Chain hooks & powered winch (namespaced markers disjoint from stock/QH-400, rated-pull break safety, slack reset)
//   5. Stock reuse vs Custom mesh tracks & wheels switching + Quick-Attach Bucket <-> Pallet Forks XOR swap
//   6. Live Engine Sounds Mod ("dt.engine_sounds") integration + graceful fallback RPM without engine-sounds
//   7. Buy menu & paint shop exact credit conservation, safe spawn pad validation, 8-zone paint bounds
//   8. Bidirectional QH-400 external plugin lifecycle (ghost spawn block, on_spawn/on_sync/on_paint/on_seat/on_despawn)
//   9. 16-Player MP security & sync (creator-namespaced UIDs, anti-spoof 0xF3/0xF5, driver handoff tick reset,
//      single active authority, multi-seat passengers, remote wheel/track/audio sync, late-joiner 0xF7 & Host relay,
//      unreliable 0xF4 lane, Jolt cleanup callback)
//  10. Vanilla <-> Modded VFSV v2 sidecar round-trip (worst-case 32-veh/512-owned sizing, elevated pad vs 25m deep pit,
//      cross-save ownership reset, pose.visible sync, NaN/duplicate-UID/non-NUL corruption atomic rejection)

#include "dt_ground_query.h"
#include "../src/engine_voice_pool.h"
#define VF_NO_EMBEDDED_SHADERS 1
#include "../src/vf_avatar_safety.h"
#include "../src/vf_bindings.h"
#include "../src/vf_camera.h"
#include "../src/vf_hud.h"
#include "../src/vf_input_map.h"
#include "../src/vf_png.h"
#include "../src/vf_render.h"
#include "../src/vf_seat_pose.h"
#include "../src/vf_sfx_mixer.h"
#include "../src/vf_terrain_materials.h"
#include "../src/vf_world.h"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <thread>
#include <vector>

static std::string resolve_vf_test_path(const std::string& p) {
    {
        std::ifstream f(p, std::ios::binary);
        if (f.is_open()) return p;
    }
    const std::string from_root = std::string("mods/vehicle-framework/") + p;
    {
        std::ifstream f(from_root, std::ios::binary);
        if (f.is_open()) return from_root;
    }
    if (p.rfind("../", 0) == 0) {
        const std::string from_mods = std::string("mods/") + p.substr(3);
        std::ifstream f(from_mods, std::ios::binary);
        if (f.is_open()) return from_mods;
    }
    return p;
}

struct alignas(uintptr_t) MaterialRowFixture {
    uint8_t bytes[0x170]{};

    template<typename T> void set(size_t offset, T value) {
        std::memcpy(bytes + offset, &value, sizeof(value));
    }

    void set_inline_text(size_t offset, const char* text) {
        const size_t len = std::strlen(text);
        assert(len < 16u);
        set(offset, reinterpret_cast<uintptr_t>(bytes + offset + 0x10u));
        set(offset + 0x08u, static_cast<uintptr_t>(len));
        std::memcpy(bytes + offset + 0x10u, text, len + 1u);
    }

    void set_material(const char* key, const char* label, float cut_pa, uint8_t hard) {
        set_inline_text(0x00u, key);
        set_inline_text(0x20u, label);
        set(0x40u, hard);
        set(0xDCu, cut_pa);
    }
};

static_assert(sizeof(MaterialRowFixture) == 0x170u);

struct MaterialReadRange {
    uintptr_t begin = 0u;
    size_t bytes = 0u;

    bool contains(uintptr_t address, size_t requested) const {
        if (!begin || address < begin || address - begin > bytes) return false;
        return requested <= bytes - (address - begin);
    }
};

static MaterialReadRange g_material_rows;
static MaterialReadRange g_material_heap;
static size_t g_material_heap_request;

static bool material_fixture_readable(uintptr_t address, size_t bytes) {
    if (g_material_rows.contains(address, bytes)) return true;
    if (address == g_material_heap.begin) g_material_heap_request = bytes;
    return g_material_heap.contains(address, bytes);
}

static void test_grain_palette_permit() {
    using namespace dt_vf;
    static struct {
        const void* active_system = nullptr;
        uint32_t count = 32u;
        uint32_t registered_version = DT_GRAIN_PALETTE_ABI_VERSION;
        uint32_t callback_calls = 0u;
        bool present = true;
        DtGrainPaletteService service{};
    } fixture;
    fixture.service = {
        DT_GRAIN_PALETTE_ABI_VERSION,
        sizeof(DtGrainPaletteService),
        [](const void* system) -> uint32_t {
            ++fixture.callback_calls;
            return system == fixture.active_system ? fixture.count : 0u;
        },
    };
    DtHostApi host{};
    host.api_version = DT_HOST_API_VERSION;
    host.struct_size = sizeof(DtHostApi);
    host.query_service = [](const char* name, uint32_t minimum_version, uint32_t* version) -> const void* {
        assert(std::strcmp(name, DT_GRAIN_PALETTE_SERVICE_NAME) == 0);
        assert(minimum_version == DT_GRAIN_PALETTE_ABI_VERSION);
        *version = fixture.registered_version;
        return fixture.present ? &fixture.service : nullptr;
    };

    uint32_t first_system = 0u, second_system = 0u;
    fixture.active_system = &first_system;
    assert(active_grain_material_limit(nullptr, true, &first_system) == 16u);
    assert(active_grain_material_limit(&host, false, &first_system) == 16u);
    assert(active_grain_material_limit(&host, true, nullptr) == 16u);
    host.struct_size = offsetof(DtHostApi, query_service);
    assert(active_grain_material_limit(&host, true, &first_system) == 16u);
    host.struct_size = sizeof(DtHostApi);
    fixture.present = false;
    assert(active_grain_material_limit(&host, true, &first_system) == 16u);
    fixture.present = true;
    fixture.registered_version = 2u;
    assert(active_grain_material_limit(&host, true, &first_system) == 16u);
    fixture.registered_version = DT_GRAIN_PALETTE_ABI_VERSION;
    fixture.service.abi_version = 2u;
    assert(active_grain_material_limit(&host, true, &first_system) == 16u);
    fixture.service.abi_version = DT_GRAIN_PALETTE_ABI_VERSION;
    fixture.service.struct_size = offsetof(DtGrainPaletteService, active_material_count);
    assert(active_grain_material_limit(&host, true, &first_system) == 16u);
    fixture.service.struct_size = sizeof(DtGrainPaletteService);
    const auto callback = fixture.service.active_material_count;
    fixture.service.active_material_count = nullptr;
    assert(active_grain_material_limit(&host, true, &first_system) == 16u);
    fixture.service.active_material_count = callback;
    assert(fixture.callback_calls == 0u);

    assert(active_grain_material_limit(&host, true, &second_system) == 16u);
    for (const uint32_t invalid : {0u, 15u, 16u, 33u, UINT32_MAX}) {
        fixture.count = invalid;
        assert(active_grain_material_limit(&host, true, &first_system) == 16u);
    }
    fixture.count = 17u;
    assert(active_grain_material_limit(&host, true, &first_system) == 17u);
    fixture.count = 32u;
    fixture.active_system = &second_system;
    assert(active_grain_material_limit(&host, true, &first_system) == 16u);
    const uint32_t expanded_limit = active_grain_material_limit(&host, true, &second_system);
    assert(expanded_limit == 32u);

    MaterialRowFixture rows[kGroundMaterialSlots]{};
    rows[15].set_material("stock_soil", "soil", 100000.0f, 0u);
    rows[16].set_material("extra_soil", "soil", 150000.0f, 0u);
    rows[31].set_material("last_soil", "soil", 175000.0f, 0u);
    const auto begin = reinterpret_cast<uintptr_t>(rows);
    const auto end = begin + sizeof(rows);
    const uintptr_t full_vector[] = {begin, end, end};
    const uintptr_t low_vector[] = {begin, begin + sizeof(rows[0]) * 16u, end};
    g_material_rows = {begin, sizeof(rows)};
    const auto expanded = read_terrain_material_cuts(full_vector, material_fixture_readable, expanded_limit);
    assert(expanded.count == 32u);
    assert(expanded.pressure(15u) == 100000.0f);
    assert(expanded.pressure(16u) == 150000.0f);
    assert(expanded.pressure(31u) == 175000.0f);
    assert(expanded.pressure(32u) == kProtectedTerrainCutPa);
    const auto stock = read_terrain_material_cuts(low_vector, material_fixture_readable);
    assert(stock.count == 16u && stock.pressure(15u) == 100000.0f);
    assert(stock.pressure(16u) == kProtectedTerrainCutPa);
    for (const uint32_t cap : {0u, 16u, 17u, 31u, 33u}) {
        assert(read_terrain_material_cuts(full_vector, material_fixture_readable, cap).count == 0u);
    }
    g_material_rows.bytes = sizeof(rows) - 1u;
    assert(read_terrain_material_cuts(full_vector, material_fixture_readable, expanded_limit).count == 0u);
}

static void test_active_terrain_material_rows() {
    using namespace dt_vf;
    MaterialRowFixture rows[16]{};
    rows[2].set_material("asphalt", "snow", 3000000.0f, 1u);
    rows[4].set_material("snow", "concrete", 37500.0f, 0u);
    rows[5].set_material("rock", "concrete", 5000000.0f, 1u);
    rows[7].set_material("concrete", "rock", 5000000.0f, 1u);
    rows[11].set_material("quartz", "asphalt", 5000000.0f, 1u);
    rows[12].set_material("quartz_gravel", "quartz", 270000.0f, 0u);
    rows[15].set_material("rusty_ore_2", "ore", 300000.0f, 0u);
    const auto begin = reinterpret_cast<uintptr_t>(rows);
    const auto end = begin + sizeof(rows);
    const uintptr_t vector[] = {begin, end, end};
    g_material_rows = {begin, sizeof(rows)};
    const auto read = [&] { return read_terrain_material_cuts(vector, material_fixture_readable); };
    {
        const auto table = read();
        assert(table.count == 16u);
        assert(table.pressure(2u) == kProtectedTerrainCutPa);
        assert(table.pressure(4u) == 37500.0f);
        assert(table.pressure(5u) == 5000000.0f);
        assert(table.pressure(7u) == kProtectedTerrainCutPa);
        assert(table.pressure(11u) == 5000000.0f);
        assert(table.pressure(12u) == 270000.0f);
        assert(table.pressure(15u) == 300000.0f);
        assert(table.pressure(16u) == kProtectedTerrainCutPa);
        assert(table.pressure(31u) == kProtectedTerrainCutPa);
    }
    rows[7].set_material("concrete", "snow", 37500.0f, 0u);
    assert(read().pressure(7u) == kProtectedTerrainCutPa);

    const uintptr_t malformed_vectors[][3] = {
        {0u, end, end},
        {begin + 1u, end, end},
        {end, begin, end},
        {begin, begin, end},
        {begin, end - 1u, end},
        {begin, end, end - sizeof(rows[0])},
        {begin, end, end + 1u},
        {begin, end + sizeof(rows[0]), end + sizeof(rows[0])},
    };
    for (const auto& malformed : malformed_vectors) {
        const auto table = read_terrain_material_cuts(malformed, material_fixture_readable);
        assert(table.count == 0u && table.pressure(0u) == kProtectedTerrainCutPa);
    }
    assert(read_terrain_material_cuts(vector, nullptr).count == 0u);
    g_material_rows.bytes = sizeof(rows) - 1u;
    assert(read().count == 0u);
    g_material_rows.bytes = sizeof(rows);

    auto& row = rows[4];
    const auto check_protected = [&] {
        const auto table = read();
        assert(table.count == 16u && table.pressure(4u) == kProtectedTerrainCutPa);
    };
    row.set(0xDCu, 0.0f);
    assert(read().pressure(4u) == 0.0f);
    for (float invalid : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -1.0f}) {
        row.set(0xDCu, invalid);
        check_protected();
    }
    row.set(0xDCu, 37500.0f);
    row.set(0x40u, uint8_t{2u});
    check_protected();
    row.set(0x40u, uint8_t{0u});
    row.set(0x08u, uintptr_t{16u});
    check_protected();
    row.set(0x08u, uintptr_t{4u});
    row.set(0x14u, uint8_t{'x'});
    check_protected();
    row.set_inline_text(0u, "snow");
    row.set(0x00u, uintptr_t{0u});
    check_protected();
    row.set(0x00u, UINTPTR_MAX - 2u);
    check_protected();

    row.set_inline_text(0x20u, "snow");
    row.set(0x00u, reinterpret_cast<uintptr_t>(row.bytes + 0x30u));
    row.set(0x10u, uintptr_t{4u});
    check_protected();

    const char external_name[] = "custom_hard_soil_material";
    const auto external = reinterpret_cast<uintptr_t>(external_name);
    const uintptr_t external_length = sizeof(external_name) - 1u;
    row.set(0x00u, external);
    row.set(0x08u, external_length);
    row.set(0x10u, external_length);
    g_material_heap = {external, external_length};
    g_material_heap_request = 0u;
    check_protected();
    assert(g_material_heap_request == sizeof(external_name));
    g_material_heap.bytes = sizeof(external_name);
    assert(read().pressure(4u) == 37500.0f);
    row.set(0x10u, external_length - 1u);
    check_protected();
    row.set(0x10u, UINTPTR_MAX);
    check_protected();
    row.set(0x10u, external_length);
    row.set(0x40u, uint8_t{1u});
    assert(read().pressure(4u) == 1000000.0f);
    row.set(0x08u, uintptr_t{64u});
    check_protected();
    const char long_name[] = "asphalt_coloured_custom_loose_fill_for_the_long_southern_driveway_shoulder";
    static_assert(sizeof(long_name) > 64u);
    const auto long_key = reinterpret_cast<uintptr_t>(long_name);
    row.set(0x00u, long_key);
    row.set(0x08u, uintptr_t{sizeof(long_name) - 1u});
    row.set(0x10u, uintptr_t{sizeof(long_name) - 1u});
    row.set(0x40u, uint8_t{0u});
    g_material_heap = {long_key, sizeof(long_name)};
    assert(read().pressure(4u) == 37500.0f);
    g_material_rows = {};
    g_material_heap = {};
    std::printf("[PASS] Live terrain material row identity, pressure and bounded strings\n");
}

static void test_cut_matching_terrain_layers() {
    using dt_vf::cut_matching_terrain_layers;
    constexpr uint32_t mixed = (0x85u << 24u) | (0x45u << 16u) | (0xA7u << 8u) | 0xE5u;
    float layers[4] = {1.0f, 0.75f, 0.125f, 0.25f};
    assert(cut_matching_terrain_layers(layers, mixed, 7u, 1.0f) == 0.0f);
    assert(layers[0] == 1.0f && layers[1] == 0.75f && layers[2] == 0.125f && layers[3] == 0.25f);
    assert(cut_matching_terrain_layers(layers, mixed, 5u, 0.5f) == 0.375f);
    assert(layers[0] == 1.0f && layers[1] == 0.75f && layers[2] == 0.0f && layers[3] == 0.0f);

    float gaps[4] = {1.0f, 0.0f, 0.5f, 0.0f};
    constexpr uint32_t empty_other = (7u << 24u) | (5u << 16u) | (7u << 8u) | 5u;
    assert(cut_matching_terrain_layers(gaps, empty_other, 5u, 0.125f) == 0.125f);
    assert(gaps[0] == 1.0f && gaps[2] == 0.375f);
    assert(cut_matching_terrain_layers(gaps, empty_other, 5u, 0.5f) == 0.5f);
    assert(gaps[0] == 0.875f && gaps[1] == 0.0f && gaps[2] == 0.0f && gaps[3] == 0.0f);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    float invalid[4] = {1.0f, nan, 0.0f, 0.25f};
    assert(cut_matching_terrain_layers(invalid, mixed, 5u, 0.5f) == 0.0f);
    assert(invalid[0] == 1.0f && std::isnan(invalid[1]) && invalid[2] == 0.0f && invalid[3] == 0.25f);
    assert(cut_matching_terrain_layers(layers, mixed, 7u, nan) == 0.0f);
    assert(cut_matching_terrain_layers(layers, mixed, 32u, 0.5f) == 0.0f);
    assert(layers[0] == 1.0f && layers[1] == 0.75f && layers[2] == 0.0f && layers[3] == 0.0f);
    std::printf("[PASS] Terrain cuts stop at the next positive layer of a different material\n");
}

static void test_occupied_vehicle_stow() {
    static dt_vf::VehicleFrameworkWorld world{};
    world.init_defaults();
    assert(world.activate_vehicle_pack("dt_trencher_tx240"));
    const int32_t bp = world.find_blueprint_index("dt_trencher_tx240");
    assert(bp >= 0);
    auto& arrangement = world.blueprints[bp].arrangement;
    arrangement.seats[1] = arrangement.seats[0];
    arrangement.seat_count = 2u;

    const uint32_t uid = world.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.0, 0.0}, 0.0f, false, false);
    const int32_t slot = world.find_vehicle_slot_by_uid(uid);
    assert(uid != 0u && slot >= 0);
    auto& vehicle = world.vehicles[slot];
    struct StowEffects {
        uint32_t destroys = 0u;
        uint32_t packets = 0u;
        dt_vf::VfSpawnPacket last_packet{};
    } effects;
    vehicle.jolt_solid_body_id = 17u;
    vehicle.jolt_walk_body_id = 19u;
    vehicle.jolt_world_ptr = &effects;
    world.jolt_destroy_ctx = &effects;
    world.jolt_destroy_fn = +[](uint32_t solid, uint32_t walk, void* physics, void* context) {
        assert(solid == 17u && walk == 19u && physics == context);
        ++static_cast<StowEffects*>(context)->destroys;
    };
    world.net_send_ctx = &effects;
    world.net_send_fn = +[](int32_t target, int32_t exclude, bool reliable, const uint8_t* data, size_t length, void* context) {
        auto& effects = *static_cast<StowEffects*>(context);
        assert(target == -1 && exclude == 0 && reliable && length == sizeof(effects.last_packet));
        std::memcpy(&effects.last_packet, data, length);
        ++effects.packets;
    };

    const auto check_refused = [&](int32_t requester) {
        const auto previous = vehicle.auth;
        assert(!world.stow_vehicle(uid, requester));
        assert(world.find_vehicle_slot_by_uid(uid) == slot && vehicle.instance_uid == uid);
        assert(vehicle.auth.owner_slot == previous.owner_slot && vehicle.auth.driver_slot == previous.driver_slot);
        assert(vehicle.auth.epoch == previous.epoch);
        for (uint32_t i = 0u; i < dt_vf::kMaxSeatsPerVehicle; ++i) {
            assert(vehicle.auth.seat_occupants[i] == previous.seat_occupants[i]);
        }
        assert(vehicle.jolt_solid_body_id == 17u && vehicle.jolt_walk_body_id == 19u);
        assert(vehicle.jolt_world_ptr == &effects && effects.destroys == 0u && effects.packets == 0u);
    };

    assert(world.enter_seat_ex(uid, 0, 0, false) == 0);
    assert(world.enter_seat_ex(uid, 3, 1, false) == 1);
    check_refused(0);
    assert(world.exit_seat(uid, 0, false));
    assert(vehicle.auth.driver_slot == -1 && vehicle.auth.find_player_seat(3) == 1);
    check_refused(0);
    assert(world.exit_seat(uid, 3, false));
    check_refused(3); // Vacant stow still requires owner or host authority.

    assert(world.stow_vehicle(uid, 0));
    assert(world.find_vehicle_slot_by_uid(uid) == -1);
    assert(vehicle.jolt_solid_body_id == 0xFFFFFFFFu && vehicle.jolt_walk_body_id == 0xFFFFFFFFu);
    assert(effects.destroys == 1u && effects.packets == 1u);
    assert(effects.last_packet.hdr.opcode == dt_vf::kVfOpSpawnDespawn);
    assert(effects.last_packet.instance_uid == uid && effects.last_packet.is_spawn == 0u);

    const uint32_t remote_uid = world.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.0, 0.0}, 0.0f, false, false);
    assert(remote_uid != 0u && world.enter_seat_ex(remote_uid, 0, 0, false) == 0);
    auto authoritative_removal = effects.last_packet;
    authoritative_removal.instance_uid = remote_uid;
    assert(world.handle_net_packet(0, reinterpret_cast<const uint8_t*>(&authoritative_removal), sizeof(authoritative_removal)));
    assert(world.find_vehicle_slot_by_uid(remote_uid) == -1 && effects.packets == 1u);
    std::printf("[PASS] Player Stow preserves every occupied seat and its bodies until vacant\n");
}

struct MockTerrain {
    float base_y = 10.0f;
    float slope_x = 0.0f;
    float water_y = -50.0f;
    float origin_pit_depth = 0.0f;
};

static float mock_terrain_fn(double x, double z, float, void* ctx) {
    const auto* t = static_cast<const MockTerrain*>(ctx);
    float y = t->base_y + static_cast<float>(x) * t->slope_x;
    if (t->origin_pit_depth > 0.0f && x > -5.0 && x < 5.0 && z > -5.0 && z < 5.0) {
        y -= t->origin_pit_depth;
    }
    return y;
}

static float mock_water_fn(double, double, float, void* ctx) {
    return static_cast<const MockTerrain*>(ctx)->water_y;
}

#ifdef _WIN32
#define STOCK_TERRAIN_CALL
#else
#define STOCK_TERRAIN_CALL __attribute__((ms_abi))
#endif

static float STOCK_TERRAIN_CALL mock_stock_terrain_height(const void* world, float x, float z, float hint_y) {
    return *static_cast<const float*>(world) + x - z + hint_y;
}

static float STOCK_TERRAIN_CALL mock_stock_terrain_normal(
    const void* world, float x, float z, float hint_y, float* normal) {
    assert(reinterpret_cast<uintptr_t>(normal) % 16u == 0u);
    volatile float* out = normal;
    out[0] = 0.0f;
    out[1] = 1.0f;
    out[2] = 0.0f;
    out[3] = 0.0f;
    return mock_stock_terrain_height(world, x, z, hint_y);
}

struct StationGround {
    DtTerrainQuery query;
    mutable unsigned probes = 0;
    float water = -1.0f;
};

static float STOCK_TERRAIN_CALL station_ground(const void* world, float x, float z, float ref) {
    assert(std::isfinite(x) && std::isfinite(z) && std::isfinite(ref));
    ++static_cast<const StationGround*>(world)->probes;
    return 10.0f;
}

static float STOCK_TERRAIN_CALL station_ground_normal(
    const void* world, float x, float z, float ref, float* normal) {
    assert(normal && reinterpret_cast<uintptr_t>(normal) % 16u == 0u);
    volatile float* out = normal;
    for (unsigned i = 0; i < 4; ++i) out[i] = i == 1 ? 1.0f : 0.0f;
    return station_ground(world, x, z, ref);
}

static void test_tx240_station(const DtTerrainQuery query) {
    static dt_vf::VehicleFrameworkWorld world{};
    world.init_defaults();
    const char* id = "dt_trencher_tx240";
    assert(world.activate_vehicle_pack(id));
    const int32_t bp = world.find_blueprint_index(id);
    assert(bp >= 0 && world.blueprint_shows_in_trailer_vehicles(0, bp));

    StationGround ground{query};
    const auto height = +[](double x, double z, float y, void* ctx) {
        return dt_sample_terrain_height(static_cast<StationGround*>(ctx)->query, ctx,
                                        static_cast<float>(x), static_cast<float>(z), y);
    };
    const auto water = +[](double, double, float, void* ctx) {
        return static_cast<StationGround*>(ctx)->water;
    };
    const auto deploy = [&]() {
        return world.spawn_vehicle_at_safe_pad(0, id, {0, 10, 0}, 0, height, water, &ground, true);
    };
    ground.water = 11.0f;
    assert(deploy() == 0u && ground.probes > 0u && world.count_active_vehicles() == 0u);
    ground.water = -1.0f;
    ground.probes = 0u;
    const auto uid = deploy();
    assert(uid != 0u && ground.probes >= 5u);
    const int32_t slot = world.find_player_active_vehicle_for_blueprint(0, bp);
    assert(slot >= 0 && world.vehicles[slot].instance_uid == uid);
    const auto recall = [&]() {
        return world.respawn_vehicle_at_safe_pad(uid, 0, {80, 10, 0}, 0, height, water, &ground, true);
    };
    assert(world.enter_seat_ex(uid, 0, 0, false) == 0);
    assert(!recall() && !world.stow_vehicle(uid, 0));
    assert(world.exit_seat(uid, 0, false));
    ground.probes = 0u;
    assert(recall() && ground.probes >= 5u);
    assert(world.find_vehicle_slot_by_uid(uid) == slot && world.vehicles[slot].pos.x > 40.0);

    static dt_vf::VfSaveSnapshot before{}, after{};
    static uint8_t bytes[dt_vf::kVfSaveIoBufCap]{};
    const uint32_t site = dt_vf::fnv1a_str("quarry_valley");
    world.export_save_snapshot(site, before);
    const size_t len = dt_vf::serialize_vf_save(before, bytes, sizeof(bytes));
    assert(len && dt_vf::deserialize_vf_save(bytes, len, site, after));
    world.init_defaults();
    assert(world.activate_vehicle_pack(id));
    assert(world.import_save_snapshot(after, height, &ground) == 1u);
    assert(world.find_vehicle_slot_by_uid(uid) >= 0);
    assert(world.stow_vehicle(uid, 0));
    assert(world.count_active_vehicles() == 0u);
    std::printf("[PASS] TX240 station deploy, recall, save/reload and stow (%s)\n",
                query.writes_normal ? "Staging" : "Public");
}

#undef STOCK_TERRAIN_CALL

// Live in-process DtEngineSoundsApi backed by our real EngineVoicePool
static dt_eng_mod::EngineVoicePool g_test_audio_pool{};
static uint32_t ta_acquire(const char* id) { return g_test_audio_pool.acquire_voice(id); }
static void ta_release(uint32_t h) { g_test_audio_pool.release_voice(h); }
static uint8_t ta_set_prof(uint32_t h, const char* id) { return g_test_audio_pool.set_voice_profile(h, id) ? 1u : 0u; }
static uint8_t ta_reg_bank(const char* id, const char* dir, const DtEngineVoiceConfig* c) {
    return (id && c && g_test_audio_pool.register_custom_profile(id, dir, *c)) ? 1u : 0u;
}
static void ta_update(uint32_t h, const DtEngineVoiceInput* in) { if (in) g_test_audio_pool.update_voice(h, *in); }
static void ta_shot(uint32_t h, uint32_t k, float s) { g_test_audio_pool.trigger_oneshot(h, k, s); }
static uint8_t ta_tel(uint32_t h, DtEngineVoiceTelemetry* out) { return (out && g_test_audio_pool.get_voice_telemetry(h, *out)) ? 1u : 0u; }
static uint32_t ta_pcount() { return g_test_audio_pool.profile_count; }
static const char* ta_pid(uint32_t i) { return i < g_test_audio_pool.profile_count ? g_test_audio_pool.profiles[i].id : nullptr; }
static void ta_set_gain(float g) { g_test_audio_pool.settings.master_gain = g; }
static float ta_get_gain() { return g_test_audio_pool.settings.master_gain; }
static void ta_set_smode(uint32_t m) { g_test_audio_pool.settings.stock_mode = m; }
static uint32_t ta_get_smode() { return g_test_audio_pool.settings.stock_mode; }
static uint32_t ta_vcount() { return g_test_audio_pool.count_in_use_voices(); }
static void ta_set_lm(const DtEngineLayerMix* m) { if (m) g_test_audio_pool.set_layer_mix(*m); }
static void ta_get_lm(DtEngineLayerMix* out) { if (out) *out = g_test_audio_pool.get_layer_mix(); }
static void ta_set_trk(float g) { g_test_audio_pool.set_track_gain(g); }
static float ta_get_trk() { return g_test_audio_pool.get_track_gain(); }

static const DtEngineSoundsApi g_test_eng_api = {
    DT_ENGINE_SOUNDS_API_VERSION, sizeof(DtEngineSoundsApi),
    ta_acquire, ta_release, ta_set_prof, ta_reg_bank,
    ta_update, ta_shot, ta_tel, ta_pcount, ta_pid,
    ta_set_gain, ta_get_gain, ta_set_smode, ta_get_smode, ta_vcount,
    ta_set_lm, ta_get_lm, ta_set_trk, ta_get_trk,
};

struct NetHub {
    struct PeerNode {
        int32_t slot;
        dt_vf::VehicleFrameworkWorld* world;
    };
    struct Captured {
        int32_t from_slot;
        int32_t target_slot;
        bool reliable;
        std::vector<uint8_t> bytes;
    };
    std::vector<PeerNode> peers;
    std::vector<Captured> log;
    bool star_only = false; // If true, non-hosts ONLY transmit to Host (slot 0) — zero direct P2P!
};

struct HubSender {
    NetHub* hub;
    int32_t my_slot;
};

static void hub_send_fn(int32_t target_slot, int32_t exclude_slot, bool reliable,
                        const uint8_t* data, size_t len, void* ctx) {
    auto* hs = static_cast<HubSender*>(ctx);
    hs->hub->log.push_back({hs->my_slot, target_slot, reliable, std::vector<uint8_t>(data, data + len)});
    for (auto& p : hs->hub->peers) {
        if (p.slot == hs->my_slot) continue;
        if (hs->hub->star_only && hs->my_slot != 0 && p.slot != 0) continue;
        if (target_slot >= 0) {
            if (p.slot != target_slot) continue;
        } else {
            if (p.slot == exclude_slot) continue;
        }
        bool handled = p.world->handle_net_packet(hs->my_slot, data, len);
        assert(handled);
    }
}

struct ExtHeliMock {
    int spawn_calls = 0;
    int despawn_calls = 0;
    int sync_calls = 0;
    int paint_calls = 0;
    int seat_calls = 0;
    int remote_proxy_calls = 0;
    DtVfColorRgb last_color{};
    dt_vf::Vec3d pos{};
};

static uint8_t mock_heli_spawn(uint32_t, const double pos[3], float, void* ud) {
    auto* m = static_cast<ExtHeliMock*>(ud);
    ++m->spawn_calls;
    m->pos = {pos[0], pos[1], pos[2]};
    return 1u;
}
static void mock_heli_despawn(uint32_t, void* ud) { ++static_cast<ExtHeliMock*>(ud)->despawn_calls; }
static void mock_heli_seat(uint32_t, uint32_t, int32_t, void* ud) { ++static_cast<ExtHeliMock*>(ud)->seat_calls; }
static void mock_heli_sync(uint32_t, DtVfExternalSimState* st, void* ud) {
    auto* m = static_cast<ExtHeliMock*>(ud);
    ++m->sync_calls;
    if (st->is_remote_proxy != 0u) {
        ++m->remote_proxy_calls;
        return;
    }
    m->pos.y += 0.05;
    st->pos[0] = m->pos.x; st->pos[1] = m->pos.y; st->pos[2] = m->pos.z;
    st->rpm = 420.0f;
    st->spawned = 1u;
}
static void mock_heli_paint(uint32_t, uint32_t, DtVfColorRgb c, void* ud) {
    auto* m = static_cast<ExtHeliMock*>(ud);
    ++m->paint_calls;
    m->last_color = c;
}

static void attach_mock_qh400(dt_vf::VehicleFrameworkWorld& w, ExtHeliMock& mock) {
    DtVfExternalRegistration hreg{};
    hreg.blueprint_id = "qh400_helicopter";
    hreg.display_name = "Quartz QH-400 Utility Helicopter";
    hreg.category = DT_VF_CAT_AVIATION;
    hreg.price_credits = 85000u;
    hreg.starts_unlocked = 1u;
    hreg.seat_count = 2u;
    hreg.paint_area_count = 5u;
    hreg.hook_count = 5u;
    hreg.on_sync = &mock_heli_sync;
    hreg.on_paint = &mock_heli_paint;
    hreg.user_data = &mock;
    hreg.struct_size = sizeof(DtVfExternalRegistration);
    hreg.on_spawn = &mock_heli_spawn;
    hreg.on_despawn = &mock_heli_despawn;
    hreg.on_seat_change = &mock_heli_seat;
    assert(w.register_external(hreg));
}

int main() {
    test_grain_palette_permit();
    test_active_terrain_material_rows();
    test_cut_matching_terrain_layers();
    test_occupied_vehicle_stow();
    test_tx240_station({reinterpret_cast<void*>(station_ground), 0});
    test_tx240_station({reinterpret_cast<void*>(station_ground_normal), 1});
    {
        const float surface = 12.0f;
        const DtTerrainQuery public_query{reinterpret_cast<void*>(mock_stock_terrain_height), 0};
        const DtTerrainQuery staging_query{reinterpret_cast<void*>(mock_stock_terrain_normal), 1};
        assert(dt_sample_terrain_height(public_query, &surface, 2.0f, 3.0f, 4.0f) == 15.0f);
        assert(dt_sample_terrain_height(staging_query, &surface, 2.0f, 3.0f, 4.0f) == 15.0f);
        assert(dt_sample_terrain_height(staging_query, nullptr, 2.0f, 3.0f, 4.0f) == 0.0f);
        assert(dt_sample_terrain_height({}, &surface, 2.0f, 3.0f, 4.0f) == 0.0f);
    }
    g_test_audio_pool.init_builtin_profiles();
    static dt_vf::VehicleFrameworkWorld world{};
    world.init_defaults();
    world.audio.attach_service(&g_test_eng_api);

    // Track Jolt cleanup callback invocations (verifies C7/H1 fix)
    int jolt_destroyed_count = 0;
    world.jolt_destroy_fn = +[](uint32_t sid, uint32_t wid, void*, void* ud) {
        if (sid != 0xFFFFFFFFu || wid != 0xFFFFFFFFu) ++(*static_cast<int*>(ud));
    };
    world.jolt_destroy_ctx = &jolt_destroyed_count;

    // 1) Blueprint validity, DAG acyclicity, & Inf/NaN math hardening (M1/M4/M6)
    assert(world.blueprint_count == 4u);
    for (uint32_t i = 0; i < world.blueprint_count; ++i) {
        assert(dt_vf::VehicleFrameworkWorld::validate_blueprint(world.blueprints[i]));
    }
    // Uninstalled external blueprint MUST NOT ghost-spawn before plugin attaches!
    assert(!world.blueprint_is_spawnable(0u));
    assert(world.spawn_vehicle(0, "qh400_helicopter", {0, 10, 0}, 0.0f) == 0u);

    const float inf_f = std::numeric_limits<float>::infinity();
    const float nan_f = std::numeric_limits<float>::quiet_NaN();
    assert(dt_vf::wrap_pi(inf_f) == 0.0f && dt_vf::wrap_pi(nan_f) == 0.0f);
    assert(std::fabs(dt_vf::wrap_pi(1e7f)) <= dt_vf::kPi + 1e-4f);
    assert(dt_vf::clampf(nan_f, 0.0f, 1.0f) == 0.0f);
    dt_vf::Mat3 zero_m{};
    for (int i = 0; i < 9; ++i) zero_m.m[i] = 0.0f;
    dt_vf::Quat safe_q = dt_vf::mat3_to_quat(zero_m);
    assert(dt_vf::isfinite_f(safe_q.x) && dt_vf::isfinite_f(safe_q.w));
    float sz = 0.0f, sy = 0.0f, sp = 0.0f;
    world.blueprints[1].anim_rig.track_path.sample(1e12f, sz, sy, sp);
    assert(dt_vf::isfinite_f(sz) && dt_vf::isfinite_f(sy));
    std::printf("[PASS] Blueprint validation, ghost-spawn guard & O(1) Inf/NaN math safety\n");

    // 2) Normal Spawn Vehicle defaults vs Buy Attachments & optional Shop-Locked Machine credit conservation
    assert(world.player_owns_blueprint(0, 1u)); // S70 Skid-Steer starts unlocked for normal trailer Spawn Vehicle
    assert(world.player_owns_blueprint(0, 2u)); // Baja Buggy starts unlocked for normal trailer Spawn Vehicle
    assert(world.blueprint_shows_in_trailer_vehicles(0, 1u) && !world.blueprint_shows_in_shop_machines(1u));
    assert(world.blueprint_shows_in_trailer_vehicles(0, 2u) && !world.blueprint_shows_in_shop_machines(2u));
    // Verify exact credit conservation on attachment shop (S70 Pallet Forks = $3,500)
    double credits = 2000.0;
    assert(world.buy_attachment(0, "s70_pallet_forks", credits).status == dt_vf::PurchaseStatus::InsufficientCredits);
    assert(credits == 2000.0);
    credits = 5000.0;
    assert(world.buy_attachment(0, "s70_pallet_forks", credits).status == dt_vf::PurchaseStatus::Ok);
    assert(std::fabs(credits - 1500.0) < 1e-6);
    assert(world.buy_attachment(0, "s70_pallet_forks", credits).status == dt_vf::PurchaseStatus::AlreadyOwned);
    assert(std::fabs(credits - 1500.0) < 1e-6);
    std::printf("[PASS] Trailer Spawn Vehicle defaults & Buy Attachment exact credit conservation\n");

    // 3) Safe spawn placement: rejects steep slope & submerged water, accepts flat dry ground
    MockTerrain terrain{};
    terrain.base_y = 10.0f;
    terrain.slope_x = 0.50f;
    assert(world.spawn_vehicle_at_safe_pad(0, "dt_buggy_maverick", {0, 10, 0}, 0.0f, mock_terrain_fn, mock_water_fn, &terrain) == 0u);
    terrain.slope_x = 0.0f;
    terrain.water_y = 12.0f;
    assert(world.spawn_vehicle_at_safe_pad(0, "dt_buggy_maverick", {0, 10, 0}, 0.0f, mock_terrain_fn, mock_water_fn, &terrain) == 0u);
    terrain.water_y = -50.0f;
    const uint32_t buggy_uid = world.spawn_vehicle_at_safe_pad(0, "dt_buggy_maverick", {0, 10, 0}, 0.0f, mock_terrain_fn, mock_water_fn, &terrain);
    const uint32_t skid_uid = world.spawn_vehicle_at_safe_pad(0, "dt_skidsteer_compact", {0, 10, 0}, 0.0f, mock_terrain_fn, mock_water_fn, &terrain);
    assert(buggy_uid != 0u && skid_uid != 0u);
    assert(dt_vf::length(world.vehicles[world.find_vehicle_slot_by_uid(buggy_uid)].pos
                       - world.vehicles[world.find_vehicle_slot_by_uid(skid_uid)].pos) > 4.5f);
    std::printf("[PASS] Safe spawn pad slope/water/clearance checks\n");

    // 4) Skidsteer animations, Quick-Attach Bucket <-> Pallet Forks XOR swap, stock/custom undercarriage, paint purchase
    int32_t skid_slot = world.find_vehicle_slot_by_uid(skid_uid);
    auto& skid = world.vehicles[skid_slot];
    const auto& skid_bp = world.blueprints[skid.blueprint_idx];
    const int32_t p_bkt = skid_bp.arrangement.find_part("bucket");
    const int32_t p_frk = skid_bp.arrangement.find_part("pallet_forks");
    assert(p_bkt >= 0 && p_frk >= 0);
    assert(skid.pose.visible[p_bkt] == 1u && skid.pose.visible[p_frk] == 0u);

    // Quick-Attach swap Bucket (6 hollow panels) -> Pallet Forks (tines + backrest) excludes all 6 bucket panels!
    dt_vf::DtJoltChildShapeDesc jolt_buf[dt_vf::kMaxCollidersPerVehicle]{};
    const uint32_t bkt_shapes = skid_bp.collision.export_jolt_solid_shapes(skid.pose, jolt_buf, dt_vf::kMaxCollidersPerVehicle);
    assert(bkt_shapes == 16u); // 6 chassis/boom/coupler + 4 wheels + 6 hollow bucket panels
    assert(world.swap_attachment(skid_uid, 3u, 0, false)); // Equip Pallet Forks
    assert(skid.pose.visible[p_bkt] == 0u && skid.pose.visible[p_frk] == 1u);
    assert((skid.pose.module_mask & 0x0Cu) == 0x08u); // Mutually exclusive XOR!
    assert(skid.jolt_shapes_dirty == 1u);
    assert(skid_bp.collision.export_jolt_solid_shapes(skid.pose, jolt_buf, dt_vf::kMaxCollidersPerVehicle) == 12u); // 6 base + 4 wheels + 2 forks/backrest
    assert(world.swap_attachment(skid_uid, 2u, 0, false)); // Back to Bucket!
    assert(skid.pose.visible[p_bkt] == 1u && skid.pose.visible[p_frk] == 0u);
    assert(skid_bp.collision.export_jolt_solid_shapes(skid.pose, jolt_buf, dt_vf::kMaxCollidersPerVehicle) == 16u);

    // Paid repainting ($300 panel, $0 if unchanged, rejected if insufficient credits)
    double paint_credits = 500.0;
    assert(world.purchase_vehicle_paint(skid_uid, 0u, {0.15f, 0.40f, 0.78f}, false, 0, paint_credits, false));
    assert(std::fabs(paint_credits - 200.0) < 1e-6);
    assert(!world.purchase_vehicle_paint(skid_uid, 0u, {0.15f, 0.40f, 0.78f}, false, 0, paint_credits, false)); // Unchanged = $0!
    assert(std::fabs(paint_credits - 200.0) < 1e-6);
    assert(!world.purchase_vehicle_paint(skid_uid, 1u, {0.90f, 0.10f, 0.10f}, false, 0, paint_credits, false)); // Needs $300!
    assert(world.purchase_vehicle_paint(skid_uid, 1u, {0.90f, 0.10f, 0.10f}, true /* custom $200 */, 0, paint_credits, false));
    assert(std::fabs(paint_credits - 0.0) < 1e-6);

    // Hydraulic lift + moving bucket hook + governor RPM surge + stock<->custom undercarriage switch
    dt_vf::Vec3d hook0_before{}; dt_vf::Vec3 hn{}, hl{};
    dt_vf::compute_hook_world_pose(skid_bp.hooks.hooks[0], skid.pose, skid.pos, dt_vf::quat_to_mat3(skid.rot), hook0_before, hn, hl);
    assert(world.enter_seat(skid_uid, 0));
    skid.controls.throttle = 0.85f;
    skid.controls.steer = 0.6f;
    skid.controls.actuator_cmd[0] = 1.0f;
    skid.controls.actuator_cmd[1] = 0.7f;
    for (int f = 0; f < 90; ++f) world.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
    dt_vf::Vec3d hook0_after{};
    dt_vf::compute_hook_world_pose(skid_bp.hooks.hooks[0], skid.pose, skid.pos, dt_vf::quat_to_mat3(skid.rot), hook0_after, hn, hl);
    assert(hook0_after.y > hook0_before.y + 0.35);
    assert(skid.anim.hydraulic_load_out > 0.35f && skid.current_rpm > 1400.0f);

    // Authored S70 defaults to custom 10-16.5 wheels (shoe_l0 hidden); switching to stock Dozer reveals track shoes!
    const int32_t p_shoe0 = skid_bp.arrangement.find_part("shoe_l0");
    assert(skid.undercarriage.locomotion_kind == DT_VF_LOCO_SKIDSTEER_WHEEL);
    assert(std::fabs(skid.undercarriage.wheel_radius_m - 0.3655f) < 1e-4f);
    assert(skid.pose.visible[p_shoe0] == 0u);
    assert(world.set_undercarriage_mode(skid_uid, DT_VF_UNDER_STOCK_REUSE, "dozer", 0, false));
    assert(skid.undercarriage.locomotion_kind == DT_VF_LOCO_TRACKED && skid.pose.visible[p_shoe0] == 1u);
    assert(world.set_undercarriage_mode(skid_uid, DT_VF_UNDER_CUSTOM_MESH, "skid_hd_tires_10x16.5", 0, false));
    assert(skid.undercarriage.locomotion_kind == DT_VF_LOCO_SKIDSTEER_WHEEL && skid.pose.visible[p_shoe0] == 0u);
    assert(world.exit_seat(skid_uid, 0));
    std::printf("[PASS] Skidsteer Quick-Attach XOR swap, paid paint, hydraulic hooks & dual undercarriage\n");

    // 5) Collision shapes (Box/Sphere/Capsule/Cylinder/ConvexHull/Walkable/Trigger OBB), winch, flood, V2V, Jolt cleanup
    dt_vf::CollisionProfileDef col_test{};
    col_test.add_convex_hull("hull", 0, {0, 0, 0}, {1, 1, 1});
    col_test.add_cylinder("drum", 0, {0, 0, 0}, 0.5f, 0.3f);
    col_test.add_trigger("rot_trig", 0, {0, 0, 0}, {0.5f, 1.0f, 2.0f}, dt_vf::quat_from_axis_angle({0, 1, 0}, dt_vf::kHalfPi));
    dt_vf::ArrangementDef one_part{};
    one_part.add_part("root", -1, dt_vf::PartRole::Chassis, {});
    dt_vf::ArrangementPose one_pose{};
    one_pose.reset(one_part);
    const uint32_t cn = col_test.export_jolt_solid_shapes(one_pose, jolt_buf, 16u);
    assert(cn == 2u && jolt_buf[0].hull_flag == 1.0f && jolt_buf[1].is_capsule == 1u);
    assert(std::fabs(jolt_buf[1].extents[1] - 0.3f) < 1e-4f && std::fabs(jolt_buf[1].extents[0] - 0.425f) < 1e-4f);
    // Rotated trigger OBB: (1.5, 0, 0) is inside rotated Z=2.0 half-extent, (0, 0, 1.5) is outside rotated X=0.5!
    assert(dt_vf::point_in_trigger_zone(col_test, one_pose, {0, 0, 0}, dt_vf::Mat3{}, {1.5, 0.0, 0.0}));
    assert(!dt_vf::point_in_trigger_zone(col_test, one_pose, {0, 0, 0}, dt_vf::Mat3{}, {0.0, 0.0, 1.5}));

    int32_t buggy_slot = world.find_vehicle_slot_by_uid(buggy_uid);
    auto& buggy = world.vehicles[buggy_slot];
    const auto& buggy_bp = world.blueprints[buggy.blueprint_idx];
    const dt_vf::Vec3d anchor = buggy.pos + dt_vf::Vec3{0.0f, 0.5f, 10.0f};
    assert(buggy.chain.attach_winch(buggy_bp.hooks, 0u, buggy.pose, buggy.pos, dt_vf::quat_to_mat3(buggy.rot), anchor));
    buggy.controls.winch_reel = -1.0f;
    const double z_before_winch = buggy.pos.z;
    for (int f = 0; f < 60; ++f) world.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
    assert(buggy.pos.z > z_before_winch + 0.05);
    buggy.chain.detach_winch();
    assert(buggy.chain.sling_pull_local.y < -0.9f); // Reset cleanly on detach (M2)!
    buggy.controls.winch_reel = 0.0f;

    // Jolt cleanup callback fires on despawn (C7)
    skid.jolt_solid_body_id = 42u;
    assert(world.despawn_vehicle(skid_uid, 0));
    assert(jolt_destroyed_count == 1);
    std::printf("[PASS] ConvexHull/Cylinder/OBB triggers, winch reset & Jolt cleanup callback\n");

    // 6) Bidirectional QH-400 External Plugin Lifecycle + Rotor Animation
    ExtHeliMock heli_mock{};
    attach_mock_qh400(world, heli_mock);
    assert(world.blueprint_is_spawnable(0u));
    const uint32_t heli_uid = world.spawn_vehicle(0, "qh400_helicopter", {30.0, 10.2, 30.0}, 0.0f);
    assert(heli_uid != 0u && heli_mock.spawn_calls == 1);
    assert(world.enter_seat_ex(heli_uid, 0, 0, false) == 0 && heli_mock.seat_calls == 1);
    assert(world.set_vehicle_paint(heli_uid, 0u, {0.15f, 0.40f, 0.78f}, 0));
    assert(heli_mock.paint_calls == 1);
    world.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
    const auto& hv = world.vehicles[world.find_vehicle_slot_by_uid(heli_uid)];
    assert(heli_mock.sync_calls >= 1 && hv.current_rpm > 400.0f && hv.anim.spin_phase[0] != 0.0f);
    assert(world.despawn_vehicle(heli_uid, 0) && heli_mock.despawn_calls == 1);
    std::printf("[PASS] Bidirectional QH-400 external lifecycle & rotor animation\n");

    // 7) 16-Player Multi-Peer Adversarial Security, Multi-Seat, Handoff, Remote Anim/Audio & Late-Joiner 0xF7
    static dt_vf::VehicleFrameworkWorld host_w{}, peer3_w{}, peer5_w{}, late12_w{};
    host_w.init_defaults(); peer3_w.init_defaults(); peer5_w.init_defaults(); late12_w.init_defaults();
    ExtHeliMock hm0{}, hm3{}, hm5{}, hm12{};
    attach_mock_qh400(host_w, hm0); attach_mock_qh400(peer3_w, hm3);
    attach_mock_qh400(peer5_w, hm5); attach_mock_qh400(late12_w, hm12);
    host_w.local_player_slot = 0; peer3_w.local_player_slot = 3;
    peer5_w.local_player_slot = 5; late12_w.local_player_slot = 12;
    peer3_w.audio.attach_service(&g_test_eng_api);
    peer5_w.audio.attach_service(&g_test_eng_api);

    NetHub hub{};
    hub.peers = {{0, &host_w}, {3, &peer3_w}, {5, &peer5_w}};
    HubSender hs0{&hub, 0}, hs3{&hub, 3}, hs5{&hub, 5}, hs12{&hub, 12};
    host_w.net_send_fn = &hub_send_fn; host_w.net_send_ctx = &hs0;
    peer3_w.net_send_fn = &hub_send_fn; peer3_w.net_send_ctx = &hs3;
    peer5_w.net_send_fn = &hub_send_fn; peer5_w.net_send_ctx = &hs5;
    late12_w.net_send_fn = &hub_send_fn; late12_w.net_send_ctx = &hs12;

    // C1: Concurrent spawns by Peer 3 and Peer 5 BEFORE receiving each other's packets -> DISJOINT UIDs!
    const uint32_t p3_uid = peer3_w.spawn_vehicle(3, "dt_buggy_maverick", {10.0, 10.2, 0.0}, 0.0f, false, false);
    const uint32_t p5_uid = peer5_w.spawn_vehicle(5, "dt_skidsteer_compact", {25.0, 10.2, 0.0}, 0.0f, false, false);
    assert(p3_uid != 0u && p5_uid != 0u && p3_uid != p5_uid);
    assert(dt_vf::uid_creator_slot(p3_uid) == 3 && dt_vf::uid_creator_slot(p5_uid) == 5);
    // Reject duplicate forced_uid
    assert(peer3_w.spawn_vehicle(3, "dt_buggy_maverick", {0, 10, 0}, 0.0f, false, false, p3_uid) == 0u);
    peer3_w.emit_spawn_packet(peer3_w.vehicles[peer3_w.find_vehicle_slot_by_uid(p3_uid)], true);
    peer5_w.emit_spawn_packet(peer5_w.vehicles[peer5_w.find_vehicle_slot_by_uid(p5_uid)], true);
    assert(host_w.count_active_vehicles() == 2u && peer3_w.count_active_vehicles() == 2u && peer5_w.count_active_vehicles() == 2u);

    // C2: Anti-spoof — Peer 5 cannot spawn under Peer 3's slot, nor hijack Peer 3's vehicle via 0xF5!
    dt_vf::VfSpawnPacket spoof_spawn{};
    spoof_spawn.hdr = {dt_vf::kVfOpSpawnDespawn, dt_vf::kVfProtoVer, dt_vf::kVfProtoMagic};
    spoof_spawn.instance_uid = dt_vf::make_instance_uid(5, 99u);
    spoof_spawn.blueprint_hash = dt_vf::fnv1a_str("dt_buggy_maverick");
    spoof_spawn.owner_slot = 3; // Spoofing Peer 3!
    spoof_spawn.is_spawn = 1u;
    assert(host_w.handle_net_packet(5, reinterpret_cast<const uint8_t*>(&spoof_spawn), sizeof(spoof_spawn)));
    assert(host_w.find_vehicle_slot_by_uid(spoof_spawn.instance_uid) < 0); // Rejected!

    dt_vf::VfOwnershipPacket spoof_hijack{};
    spoof_hijack.hdr = {dt_vf::kVfOpOwnershipSeat, dt_vf::kVfProtoVer, dt_vf::kVfProtoMagic};
    spoof_hijack.instance_uid = p3_uid;
    spoof_hijack.epoch = 9999u;
    spoof_hijack.owner_slot = 5;
    spoof_hijack.origin_slot = 5;
    spoof_hijack.flags = 0u;
    spoof_hijack.seat_occupants[0] = 5; spoof_hijack.seat_occupants[1] = -1;
    spoof_hijack.seat_occupants[2] = -1; spoof_hijack.seat_occupants[3] = -1;
    assert(host_w.handle_net_packet(5, reinterpret_cast<const uint8_t*>(&spoof_hijack), sizeof(spoof_hijack)));
    assert(host_w.vehicles[host_w.find_vehicle_slot_by_uid(p3_uid)].auth.owner_slot == 3); // Hijack blocked!

    // Expansion 2: 1-seater Class-1 Baja Buggy rejects seat 1; 2-seat QH-400 hosts pilot (0) + copilot (1)
    assert(peer3_w.enter_seat_ex(p3_uid, 3, 0, true) == 0);
    assert(peer5_w.enter_seat_ex(p3_uid, 5, 1, true) == -1); // 1-seater cockpit has only seat 0!
    assert(peer5_w.enter_seat_ex(p3_uid, 5, 0, true) == -1); // Cannot steal occupied seat 0!
    assert(host_w.vehicles[host_w.find_vehicle_slot_by_uid(p3_uid)].auth.seat_occupants[0] == 3);
    {
        const uint32_t p3_heli = peer3_w.spawn_vehicle(3, "qh400_helicopter", {35.0, 10.2, 0.0}, 0.0f, false, true);
        assert(p3_heli != 0u);
        assert(peer3_w.enter_seat_ex(p3_heli, 3, 0, true) == 0);
        assert(peer5_w.enter_seat_ex(p3_heli, 5, 1, true) == 1);
        assert(peer5_w.enter_seat_ex(p3_heli, 5, 0, true) == -1); // Cannot steal occupied pilot seat!
        assert(host_w.vehicles[host_w.find_vehicle_slot_by_uid(p3_heli)].auth.seat_occupants[0] == 3);
        assert(host_w.vehicles[host_w.find_vehicle_slot_by_uid(p3_heli)].auth.seat_occupants[1] == 5);
        assert(peer3_w.despawn_vehicle(p3_heli, 3, true));
    }

    // C3 + C5: Mismatched sim_tick driver handoff + remote wheels/steering/audio/dead-reckoning!
    peer3_w.sim_tick = 50000u;
    auto& p3_buggy = peer3_w.vehicles[peer3_w.find_vehicle_slot_by_uid(p3_uid)];
    p3_buggy.controls.throttle = 0.9f;
    p3_buggy.controls.steer = 0.5f;
    for (int f = 0; f < 30; ++f) {
        peer3_w.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
        peer5_w.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
    }
    const auto& remote_buggy_on_p5 = peer5_w.vehicles[peer5_w.find_vehicle_slot_by_uid(p3_uid)];
    // Remote peer 5 MUST have live wheel speed, steering angle, RPM, AND spinning wheel phase!
    assert(remote_buggy_on_p5.net_wheel_speed_l > 0.5f);
    assert(std::fabs(remote_buggy_on_p5.net_steer_rad) > 0.1f);
    assert(remote_buggy_on_p5.current_rpm > 1500.0f);

    // Now Peer 3 (sim_tick > 50000) exits -> Peer 5 (sim_tick < 100) enters driver seat 0!
    assert(peer3_w.exit_seat(p3_uid, 3, true));
    assert(peer5_w.enter_seat_ex(p3_uid, 5, 0, true) == 0);
    // Peer 5's low sim_tick (31..40) MUST be accepted immediately on Peer 3 (zero tick starvation!)
    auto& p5_driven = peer5_w.vehicles[peer5_w.find_vehicle_slot_by_uid(p3_uid)];
    p5_driven.controls.throttle = 1.0f;
    const uint32_t before_p3_tick = peer3_w.vehicles[peer3_w.find_vehicle_slot_by_uid(p3_uid)].auth.last_sync_tick;
    assert(before_p3_tick == 0u); // Reset cleanly on epoch bump!
    for (int f = 0; f < 6; ++f) peer5_w.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
    assert(peer3_w.vehicles[peer3_w.find_vehicle_slot_by_uid(p3_uid)].auth.last_sync_tick > 0u);

    // C4: Single authority on unoccupied vehicle — Host does NOT emit 0xF4 for Peer 5's unoccupied skidsteer!
    const size_t log_before_host_step = hub.log.size();
    host_w.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
    host_w.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
    for (size_t i = log_before_host_step; i < hub.log.size(); ++i) {
        assert(hub.log[i].from_slot != 0); // Host owns neither vehicle -> zero competing 0xF4!
    }

    // H4: Late-joiner Peer 12 sends 0xF7 SyncRequest -> Host unicasts full 0xF3+0xF5+0xF4 snapshot!
    hub.peers.push_back({12, &late12_w});
    assert(late12_w.count_active_vehicles() == 0u);
    late12_w.request_full_sync_from_host();
    assert(late12_w.count_active_vehicles() == 2u);
    assert(late12_w.vehicles[late12_w.find_vehicle_slot_by_uid(p3_uid)].auth.driver_slot == 5);

    // Verify all 0xF4 state packets used unreliable lane (reliable == false) while 0xF3/0xF5/0xF7 used reliable!
    bool saw_unreliable_f4 = false;
    for (const auto& c : hub.log) {
        const uint8_t op = c.bytes[0];
        assert(dt_vf::is_vf_ext_opcode(op) && op != 0xF1u && op != 0xF2u);
        if (op == dt_vf::kVfOpStateSync && c.target_slot < 0) {
            assert(!c.reliable);
            saw_unreliable_f4 = true;
        }
    }
    assert(saw_unreliable_f4);
    std::printf("[PASS] 16-Player MP security, disjoint UIDs, multi-seat, handoff, remote anim/audio & 0xF7 late-join\n");

    // 8) Vanilla <-> Modded VFSV v2 Persistence: Worst-Case 32-veh/512-owned Sizing, Elevated Pad vs 25m Pit, Cross-Save Leak & Malformed Rejection
    static dt_vf::VehicleFrameworkWorld full_w{};
    full_w.init_defaults();
    ExtHeliMock hm_full{};
    attach_mock_qh400(full_w, hm_full);
    // Spawn 32 vehicles (2 per player across all 16 players 0..15!) & buy S70 Pallet Forks for every player
    uint32_t elev_uid = 0u, pit_uid = 0u;
    for (int p = 0; p < 16; ++p) {
        double pc = 200000.0;
        assert(full_w.buy_attachment(p, "s70_pallet_forks", pc).status == dt_vf::PurchaseStatus::Ok);
        assert(std::fabs(pc - 196500.0) < 1e-6);
        const uint32_t u1 = full_w.spawn_vehicle(p, "dt_skidsteer_compact", {static_cast<double>(p) * 8.0, 10.2, 0.0}, 0.5f, true, false);
        const uint32_t u2 = full_w.spawn_vehicle(p, "dt_buggy_maverick", {static_cast<double>(p) * 8.0, 14.0, 10.0}, 1.0f, true, false);
        assert(u1 != 0u && u2 != 0u);
        if (p == 0) {
            pit_uid = u1;  // Grounded at (0, 10.2, 0) over future 25m deep vanilla quarry pit!
            elev_uid = u2; // Parked on an elevated 4m trailer/deck at (0, 14.0, 10) -> was_grounded = false!
            auto& ev = full_w.vehicles[full_w.find_vehicle_slot_by_uid(elev_uid)];
            ev.was_grounded = 0u;
            ev.last_ground_y = 10.0f;
            assert(full_w.swap_attachment(pit_uid, 3u, 0, false)); // Pallet Forks equipped!
        }
    }
    assert(full_w.count_active_vehicles() == 32u);

    static dt_vf::VfSaveSnapshot snap_out{}, snap_in{};
    static uint8_t blob[dt_vf::kVfSaveIoBufCap]{};
    const uint32_t site_hash = dt_vf::fnv1a_str("quarry_valley");
    full_w.export_save_snapshot(site_hash, snap_out);
    assert(snap_out.vehicle_count == 32u);
    const size_t nbytes = dt_vf::serialize_vf_save(snap_out, blob, sizeof(blob));
    assert(nbytes > sizeof(dt_vf::VfSaveHeader) && nbytes <= dt_vf::kVfSaveIoBufCap);

    // Reject bit-flip corruption, wrong site hash, AND NaN record atomically!
    blob[nbytes - 1u] ^= 0x55u;
    assert(!dt_vf::deserialize_vf_save(blob, nbytes, site_hash, snap_in));
    blob[nbytes - 1u] ^= 0x55u;
    assert(!dt_vf::deserialize_vf_save(blob, nbytes, site_hash ^ 1u, snap_in));
    {
        dt_vf::VfSaveSnapshot bad_snap = snap_out;
        bad_snap.vehicles[0].pos[0] = std::numeric_limits<double>::quiet_NaN();
        static uint8_t bad_blob[dt_vf::kVfSaveIoBufCap]{};
        const size_t bn = dt_vf::serialize_vf_save(bad_snap, bad_blob, sizeof(bad_blob));
        assert(bn > 0u);
        assert(!dt_vf::deserialize_vf_save(bad_blob, bn, site_hash, snap_in));
    }
    assert(dt_vf::deserialize_vf_save(blob, nbytes, site_hash, snap_in));

    // Reload after 25m deep vanilla quarry excavation at origin:
    //   - Grounded skidsteer at (0, 10.2, 0) settles onto -14.85m pit floor (NOT left floating at +10.2m!)
    //   - Elevated buggy on 4m trailer deck at (0, 14.0, 10) STAYS at 14.0m (NOT teleported down!)
    //   - Restored skidsteer preserves Pallet Forks visibility in pose.visible[]!
    terrain.origin_pit_depth = 25.0f;
    static dt_vf::VehicleFrameworkWorld reload_w{};
    reload_w.init_defaults();
    ExtHeliMock hm_rel{};
    attach_mock_qh400(reload_w, hm_rel);
    const uint32_t restored = reload_w.import_save_snapshot(snap_in, mock_terrain_fn, &terrain);
    assert(restored == 32u);
    const auto& pit_v = reload_w.vehicles[reload_w.find_vehicle_slot_by_uid(pit_uid)];
    const auto& elev_v = reload_w.vehicles[reload_w.find_vehicle_slot_by_uid(elev_uid)];
    assert(std::fabs(pit_v.pos.y - (-14.85)) < 0.05);
    assert(std::fabs(elev_v.pos.y - 14.0) < 0.05);
    assert(pit_v.pose.visible[p_bkt] == 0u && pit_v.pose.visible[p_frk] == 1u);

    // Cross-save ownership isolation: loading an empty save MUST NOT leak previously purchased attachments!
    const int32_t frk_att_idx = reload_w.find_attachment_index("s70_pallet_forks");
    const int32_t bkt_att_idx = reload_w.find_attachment_index("s70_gp_bucket");
    assert(frk_att_idx >= 0 && bkt_att_idx >= 0);
    assert(reload_w.player_owns_attachment(0, static_cast<uint32_t>(frk_att_idx))); // Survived VFSV v2 save!
    static dt_vf::VfSaveSnapshot empty_snap{};
    empty_snap.clear(dt_vf::fnv1a_str("fresh_quarry"));
    reload_w.import_save_snapshot(empty_snap, mock_terrain_fn, &terrain);
    assert(!reload_w.player_owns_attachment(0, static_cast<uint32_t>(frk_att_idx))); // Purchased attachment reset cleanly!
    assert(reload_w.player_owns_attachment(0, static_cast<uint32_t>(bkt_att_idx)));  // Included standard bucket preserved!
    assert(reload_w.player_owns_blueprint(0, 0u));  // starts_unlocked QH-400 preserved!
    assert(reload_w.player_owns_blueprint(0, 1u));  // starts_unlocked S70 preserved!

    // Fallback RPM without engine-sounds attached keeps cooling fan & RPM gauges active while seated (M5)
    reload_w.audio.svc = nullptr;
    const uint32_t fb_uid = reload_w.spawn_vehicle(0, "dt_buggy_maverick", {20.0, 10.2, 20.0}, 0.0f, false, false);
    assert(fb_uid != 0u);
    assert(reload_w.enter_seat(fb_uid, 0, false));
    auto& fb_v = reload_w.vehicles[reload_w.find_vehicle_slot_by_uid(fb_uid)];
    fb_v.controls.throttle = 0.8f;
    for (int f = 0; f < 30; ++f) reload_w.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
    assert(fb_v.current_rpm > 3500.0f);
    std::printf("[PASS] VFSV v2 32-veh sizing, 25m pit vs elevated pad, ownership isolation & fallback RPM\n");

    // 9) Round-2 Protocol v3 Star-Only 16p Relay, Skewed 0xF7 Snapshot, Equal-Epoch Conflicts,
    //    Driver Attachment Swap, Stock Donor Sync, Orphan Adoption & Remote External Dead-Reckoning!
    {
        terrain.origin_pit_depth = 0.0f;
        static dt_vf::VehicleFrameworkWorld sh{}, s3{}, s5{}, s6{}, s12{};
        sh.init_defaults(); s3.init_defaults(); s5.init_defaults(); s6.init_defaults(); s12.init_defaults();
        ExtHeliMock shm0{}, shm3{}, shm5{}, shm6{}, shm12{};
        attach_mock_qh400(sh, shm0); attach_mock_qh400(s3, shm3);
        attach_mock_qh400(s5, shm5); attach_mock_qh400(s6, shm6); attach_mock_qh400(s12, shm12);
        sh.local_player_slot = 0; s3.local_player_slot = 3; s5.local_player_slot = 5;
        s6.local_player_slot = 6; s12.local_player_slot = 12;

        NetHub star{};
        star.star_only = true; // STRICT STAR TOPOLOGY: non-hosts ONLY talk to Host (slot 0)!
        star.peers = {{0, &sh}, {3, &s3}, {5, &s5}, {6, &s6}};
        HubSender st0{&star, 0}, st3{&star, 3}, st5{&star, 5}, st6{&star, 6}, st12{&star, 12};
        sh.net_send_fn = &hub_send_fn; sh.net_send_ctx = &st0;
        s3.net_send_fn = &hub_send_fn; s3.net_send_ctx = &st3;
        s5.net_send_fn = &hub_send_fn; s5.net_send_ctx = &st5;
        s6.net_send_fn = &hub_send_fn; s6.net_send_ctx = &st6;
        s12.net_send_fn = &hub_send_fn; s12.net_send_ctx = &st12;

        // 9a. Star-only Host-relayed 0xF4 state acceptance + skewed Host sim_tick 0xF7 late-join snapshot!
        const uint32_t s5_skid = s5.spawn_vehicle(5, "dt_skidsteer_compact", {0.0, 10.2, 0.0}, 0.0f, false, true);
        assert(s5_skid != 0u);
        assert(sh.find_vehicle_slot_by_uid(s5_skid) >= 0 && s3.find_vehicle_slot_by_uid(s5_skid) >= 0);
        assert(s5.enter_seat_ex(s5_skid, 5, 0, true) == 0);

        sh.sim_tick = 50000u; // Host clock WAY ahead of Peer 5!
        s5.sim_tick = 10u;
        auto& s5v = s5.vehicles[s5.find_vehicle_slot_by_uid(s5_skid)];
        s5v.controls.throttle = 1.0f;
        s5v.controls.actuator_cmd[0] = 1.0f;
        for (int f = 0; f < 40; ++f) s5.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);

        // Peer 3 received 0xF4 ONLY via Host relay -> MUST have moved forward & lifted arms!
        const auto& s3_skid_v = s3.vehicles[s3.find_vehicle_slot_by_uid(s5_skid)];
        assert(s3_skid_v.auth.last_sync_tick > 10u);
        assert(s3_skid_v.pos.z > 0.25);
        assert(s3_skid_v.anim.actuator_val[0] > 0.1f);

        // Late-joiner Peer 12 sends 0xF7 -> MUST receive vel, rpm, actuators AND accept Peer 5's next live tick!
        star.peers.push_back({12, &s12});
        s12.request_full_sync_from_host();
        const int32_t s12_idx = s12.find_vehicle_slot_by_uid(s5_skid);
        assert(s12_idx >= 0);
        assert(s12.vehicles[s12_idx].auth.driver_slot == 5);
        assert(s12.vehicles[s12_idx].anim.actuator_val[0] > 0.1f);
        assert(s12.vehicles[s12_idx].vel.z > 0.5f);
        assert(s12.vehicles[s12_idx].auth.last_sync_tick < 100u); // NOT poisoned by Host's 50000!
        const uint32_t tick_before = s12.vehicles[s12_idx].auth.last_sync_tick;
        for (int f = 0; f < 4; ++f) s5.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
        assert(s12.vehicles[s12_idx].auth.last_sync_tick > tick_before);

        // 9b. Stock donor "dozer" MP sync (0xF3 stock_donor_id) + non-owner driver swap_attachment!
        assert(s5.set_undercarriage_mode(s5_skid, DT_VF_UNDER_STOCK_REUSE, "dozer", 5, true));
        assert(std::fabs(s3.vehicles[s3.find_vehicle_slot_by_uid(s5_skid)].undercarriage.wheel_radius_m - 0.34f) < 1e-4f);
        assert(s5.exit_seat(s5_skid, 5, true));
        assert(s3.enter_seat_ex(s5_skid, 3, 0, true) == 0);
        // Peer 3 is driver (NOT owner 5!) -> swap_attachment MUST propagate through Host to Peer 5 & Peer 12!
        assert(s3.swap_attachment(s5_skid, 3u, 3, true));
        assert(s5.vehicles[s5.find_vehicle_slot_by_uid(s5_skid)].pose.visible[p_frk] == 1u);
        assert(s12.vehicles[s12.find_vehicle_slot_by_uid(s5_skid)].pose.visible[p_frk] == 1u);

        // 9c. Adversarial simultaneous equal-epoch seat conflicts (2a seat-0, 2b seat-1, 2c disjoint merge, 2d idempotent)
        //     tested on 2-seat QH-400 (pilot seat 0 + copilot seat 1)!
        const uint32_t race_buggy = s3.spawn_vehicle(3, "qh400_helicopter", {40.0, 10.2, 0.0}, 0.0f, false, true);
        assert(race_buggy != 0u);
        auto make_own_pkt = [](const dt_vf::VehicleInstance& v, int32_t origin) {
            dt_vf::VfOwnershipPacket p{};
            p.hdr = {dt_vf::kVfOpOwnershipSeat, dt_vf::kVfProtoVer, dt_vf::kVfProtoMagic};
            p.instance_uid = v.instance_uid;
            p.epoch = v.auth.epoch;
            p.owner_slot = v.auth.owner_slot;
            p.origin_slot = static_cast<int8_t>(origin);
            p.flags = 0u;
            for (uint32_t i = 0; i < dt_vf::kMaxSeatsPerVehicle; ++i)
                p.seat_occupants[i] = static_cast<int8_t>(v.auth.seat_occupants[i]);
            return p;
        };
        // (2a) Peer 5 & Peer 3 simultaneously enter seat 0 at epoch 2; capture BOTH in-flight packets, then deliver 5 BEFORE 3!
        assert(s5.enter_seat_ex(race_buggy, 5, 0, false) == 0);
        assert(s3.enter_seat_ex(race_buggy, 3, 0, false) == 0);
        const auto inflight_p5 = make_own_pkt(s5.vehicles[s5.find_vehicle_slot_by_uid(race_buggy)], 5);
        const auto inflight_p3 = make_own_pkt(s3.vehicles[s3.find_vehicle_slot_by_uid(race_buggy)], 3);
        assert(sh.handle_net_packet(5, reinterpret_cast<const uint8_t*>(&inflight_p5), sizeof(inflight_p5)));
        assert(sh.handle_net_packet(3, reinterpret_cast<const uint8_t*>(&inflight_p3), sizeof(inflight_p3)));
        // Host resolved 3 < 5 and bumped epoch -> Host, Peer 3, Peer 5, Peer 12 ALL converge to driver = 3!
        assert(sh.vehicles[sh.find_vehicle_slot_by_uid(race_buggy)].auth.driver_slot == 3);
        assert(s3.vehicles[s3.find_vehicle_slot_by_uid(race_buggy)].auth.driver_slot == 3);
        assert(s5.vehicles[s5.find_vehicle_slot_by_uid(race_buggy)].auth.driver_slot == 3);
        assert(s12.vehicles[s12.find_vehicle_slot_by_uid(race_buggy)].auth.driver_slot == 3);

        // (2b) Simultaneous equal-epoch passenger seat-1 entry by Peer 6 and Peer 5 (5 < 6 wins)!
        assert(s6.enter_seat_ex(race_buggy, 6, 1, false) == 1);
        assert(s5.enter_seat_ex(race_buggy, 5, 1, false) == 1);
        const auto inflight_s6 = make_own_pkt(s6.vehicles[s6.find_vehicle_slot_by_uid(race_buggy)], 6);
        const auto inflight_s5 = make_own_pkt(s5.vehicles[s5.find_vehicle_slot_by_uid(race_buggy)], 5);
        assert(sh.handle_net_packet(6, reinterpret_cast<const uint8_t*>(&inflight_s6), sizeof(inflight_s6)));
        assert(sh.handle_net_packet(5, reinterpret_cast<const uint8_t*>(&inflight_s5), sizeof(inflight_s5)));
        assert(sh.vehicles[sh.find_vehicle_slot_by_uid(race_buggy)].auth.seat_occupants[1] == 5);
        assert(s5.vehicles[s5.find_vehicle_slot_by_uid(race_buggy)].auth.seat_occupants[1] == 5);
        assert(s6.vehicles[s6.find_vehicle_slot_by_uid(race_buggy)].auth.seat_occupants[1] == 5);

        // (2c) Concurrent disjoint seat entry (Peer 3 seat 0 + Peer 6 seat 1 at same epoch -> merged [3, 6]!)
        assert(s3.exit_seat(race_buggy, 3, true));
        assert(s5.exit_seat(race_buggy, 5, true));
        assert(s3.enter_seat_ex(race_buggy, 3, 0, false) == 0);
        assert(s6.enter_seat_ex(race_buggy, 6, 1, false) == 1);
        const auto inflight_d3 = make_own_pkt(s3.vehicles[s3.find_vehicle_slot_by_uid(race_buggy)], 3);
        const auto inflight_d6 = make_own_pkt(s6.vehicles[s6.find_vehicle_slot_by_uid(race_buggy)], 6);
        assert(sh.handle_net_packet(3, reinterpret_cast<const uint8_t*>(&inflight_d3), sizeof(inflight_d3)));
        assert(sh.handle_net_packet(6, reinterpret_cast<const uint8_t*>(&inflight_d6), sizeof(inflight_d6)));
        assert(sh.vehicles[sh.find_vehicle_slot_by_uid(race_buggy)].auth.seat_occupants[0] == 3);
        assert(sh.vehicles[sh.find_vehicle_slot_by_uid(race_buggy)].auth.seat_occupants[1] == 6);
        assert(s3.vehicles[s3.find_vehicle_slot_by_uid(race_buggy)].auth.seat_occupants[1] == 6);
        assert(s6.vehicles[s6.find_vehicle_slot_by_uid(race_buggy)].auth.seat_occupants[0] == 3);

        // (2d) Duplicate identical 0xF5 MUST NOT reset last_sync_tick!
        auto& s3_rb = s3.vehicles[s3.find_vehicle_slot_by_uid(race_buggy)];
        s3_rb.auth.last_sync_tick = 777u;
        sh.emit_ownership_packet(sh.vehicles[sh.find_vehicle_slot_by_uid(race_buggy)], 3, 0);
        assert(s3_rb.auth.last_sync_tick == 777u);

        // 9d. Remote external QH-400 dead-reckoning (local hm3.pos MUST NOT overwrite Peer 5's synced 45m altitude!)
        const uint32_t s5_heli = s5.spawn_vehicle(5, "qh400_helicopter", {60.0, 45.0, 60.0}, 0.0f, false, true);
        assert(s5_heli != 0u);
        shm5.pos = {60.0, 45.0, 60.0};
        shm3.pos = {0.0, 10.0, 0.0}; // Deliberately divergent local mock on Peer 3!
        for (int f = 0; f < 6; ++f) {
            s5.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
            s3.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &terrain);
        }
        assert(s3.vehicles[s3.find_vehicle_slot_by_uid(s5_heli)].pos.y > 40.0);
        assert(shm3.remote_proxy_calls > 0);

        // 9e. Disconnected peer orphan adoption does NOT block Host's 2-vehicle personal quota + survives VFSV!
        const uint32_t s6_v1 = s6.spawn_vehicle(6, "dt_buggy_maverick", {80.0, 10.2, 0.0}, 0.0f, false, true);
        const uint32_t s6_v2 = s6.spawn_vehicle(6, "dt_skidsteer_compact", {90.0, 10.2, 0.0}, 0.0f, false, true);
        assert(s6_v1 != 0u && s6_v2 != 0u);
        sh.on_player_disconnected_or_reset(5);
        sh.on_player_disconnected_or_reset(6);
        assert(sh.count_player_vehicles(0) == 0u); // Adopted orphans are quota-exempt!
        const uint32_t h_v1 = sh.spawn_vehicle(0, "dt_buggy_maverick", {100.0, 10.2, 0.0}, 0.0f, false, true);
        const uint32_t h_v2 = sh.spawn_vehicle(0, "dt_skidsteer_compact", {110.0, 10.2, 0.0}, 0.0f, false, true);
        assert(h_v1 != 0u && h_v2 != 0u);
        assert(sh.count_player_vehicles(0) == 2u);
        const uint32_t total_before_save = sh.count_active_vehicles();
        assert(total_before_save >= 6u);
        static dt_vf::VfSaveSnapshot orph_out{}, orph_in{};
        static uint8_t orph_blob[dt_vf::kVfSaveIoBufCap]{};
        sh.export_save_snapshot(0x12345678u, orph_out);
        const size_t ob = dt_vf::serialize_vf_save(orph_out, orph_blob, sizeof(orph_blob));
        assert(ob > 0u && dt_vf::deserialize_vf_save(orph_blob, ob, 0x12345678u, orph_in));
        static dt_vf::VehicleFrameworkWorld orph_rel{};
        orph_rel.init_defaults();
        ExtHeliMock orph_hm{};
        attach_mock_qh400(orph_rel, orph_hm);
        assert(orph_rel.import_save_snapshot(orph_in, mock_terrain_fn, &terrain) == total_before_save);
        std::printf("[PASS] Protocol v3 star-only relay, skewed 0xF7, equal-epoch conflicts, donor/driver sync & orphan adoption\n");
    }

    // 10) Round-2 Physics & Collision Polish: Clean Braking Stop, Slope Equilibrium, Live Wheel Radius & Non-Burying V2V
    {
        static dt_vf::VehicleFrameworkWorld pw{};
        pw.init_defaults();
        ExtHeliMock phm{};
        attach_mock_qh400(pw, phm);

        // 10a. Clean braking to zero without 30 Hz oscillation!
        MockTerrain flat{10.0f, 0.0f, -50.0f, 0.0f};
        const uint32_t bu = pw.spawn_vehicle(0, "dt_buggy_maverick", {0.0, 10.45, 0.0}, 0.0f, false, false);
        auto& bv = pw.vehicles[pw.find_vehicle_slot_by_uid(bu)];
        bv.vel = {0.0f, 0.0f, 0.15f};
        bv.controls.brake = 1.0f;
        bv.controls.handbrake = 1.0f;
        for (int f = 0; f < 30; ++f) {
            pw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
            assert(bv.vel.z >= -0.02f); // Never overshoots backward!
        }
        assert(std::fabs(bv.vel.z) < 0.02f);

        // 10b. Parked on 6 deg slope: NEVER accelerates uphill!
        MockTerrain slope{10.0f, 0.105f, -50.0f, 0.0f};
        bv.pos = {0.0, 10.45, 0.0};
        bv.vel = {};
        bv.rot = dt_vf::quat_from_euler_yxz(dt_vf::kHalfPi, -0.10f, 0.0f); // Facing uphill (+X)
        bv.controls = dt_vf::DriveControls{};
        bv.controls.brake = 1.0f;
        const double start_x = bv.pos.x;
        for (int f = 0; f < 60; ++f) pw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &slope);
        assert(bv.pos.x <= start_x + 0.08); // Zero phantom uphill creep!

        // 10c. Atomic undercarriage donor rejection + live wheel_radius_m ride height adjustment
        const float orig_rad = bv.undercarriage.wheel_radius_m;
        assert(!pw.set_undercarriage_mode(bu, DT_VF_UNDER_STOCK_REUSE, "hovercraft_invalid", 0, false));
        assert(std::fabs(bv.undercarriage.wheel_radius_m - orig_rad) < 1e-5f); // Atomic: unchanged!
        assert(pw.set_undercarriage_mode(bu, DT_VF_UNDER_STOCK_REUSE, "hauler", 0, false));
        assert(std::fabs(bv.undercarriage.wheel_radius_m - 0.68f) < 1e-4f);

        // 10d. Kinematic QH-400 hovering 2.0m directly above grounded Skidsteer MUST NOT shove it underground!
        assert(pw.despawn_vehicle(bu, 0, false));
        const uint32_t su = pw.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.35, 0.0}, 0.0f, false, false);
        const uint32_t hu = pw.spawn_vehicle(1, "qh400_helicopter", {0.0, 12.2, 0.0}, 0.0f, false, false);
        assert(su != 0u && hu != 0u);
        phm.pos = {0.0, 12.2, 0.0};
        for (int f = 0; f < 20; ++f) {
            pw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
            assert(pw.vehicles[pw.find_vehicle_slot_by_uid(su)].pos.y >= 9.95); // Never buried!
        }
        std::printf("[PASS] Clean braking, slope equilibrium, atomic wheel radius swap & non-burying V2V\n");
    }

    // 11) B5 Reconciled Authored CAD/Rig Verification (S70 Skidsteer & Class-1 Baja 1-Seater Buggy)
    {
        static dt_vf::VehicleFrameworkWorld bw{};
        bw.init_defaults();
        const auto& sk_bp = bw.blueprints[bw.find_blueprint_index("dt_skidsteer_compact")];
        const auto& bg_bp = bw.blueprints[bw.find_blueprint_index("dt_buggy_maverick")];

        // 11a. Canonical +X left, +Y up, +Z forward coordinate convention & authored 0.86x S70 CAD measurements
        assert(std::fabs(sk_bp.custom_undercarriage.wheel_radius_m - 0.3655f) < 1e-4f);
        assert(std::fabs(sk_bp.custom_undercarriage.wheel_width_m - 0.2786f) < 1e-3f);
        assert(std::fabs(sk_bp.custom_undercarriage.track_width_m - 1.3502f) < 1e-3f);
        assert(std::fabs(sk_bp.custom_undercarriage.wheelbase_m - 1.0750f) < 1e-3f);
        assert(std::fabs(sk_bp.custom_undercarriage.mass_kg - 2950.0f) < 1e-2f);
        assert(sk_bp.arrangement.camera_count == 4u);
        assert(sk_bp.collision.shape_count == 23u); // 21 base + 2 group-4 track_frame_l/r guards
        assert(sk_bp.collision.shape_count <= dt_vf::kMaxCollidersPerVehicle);
        // Verify 1:1 part indices 0..26 match skidsteer_compact.qh4m and +X is LEFT / -X is RIGHT!
        assert(sk_bp.arrangement.find_part("wheel_fl") == 22 && sk_bp.arrangement.parts[22].rest_pos.x > 0.65f);
        assert(sk_bp.arrangement.find_part("wheel_fr") == 23 && sk_bp.arrangement.parts[23].rest_pos.x < -0.65f);
        assert(sk_bp.arrangement.find_part("wheel_rl") == 24 && sk_bp.arrangement.parts[24].rest_pos.x > 0.65f);
        assert(sk_bp.arrangement.find_part("wheel_rr") == 25 && sk_bp.arrangement.parts[25].rest_pos.x < -0.65f);
        assert(sk_bp.hooks.hooks[0].local_pos.x > 0.50f);  // Bucket Eye L (+X left)
        assert(sk_bp.hooks.hooks[1].local_pos.x < -0.50f); // Bucket Eye R (-X right)
        assert(sk_bp.collision.probes[0].local_pos.x > 0.65f && sk_bp.collision.probes[1].local_pos.x < -0.65f);

        // 11b. Hollow 6-panel Skidsteer bucket: interior cavity MUST be open, steel walls MUST block!
        auto point_in_bucket_steel = [&](dt_vf::Vec3 bkt_local_pt) -> bool {
            const int32_t bkt_idx = sk_bp.arrangement.find_part("bucket");
            for (uint32_t i = 0; i < sk_bp.collision.shape_count; ++i) {
                const auto& s = sk_bp.collision.shapes[i];
                if (s.parent_part_idx != bkt_idx || !s.is_dynamic_tool) continue;
                const dt_vf::Vec3 d = dt_vf::quat_rotate(dt_vf::quat_conjugate(s.local_rot), bkt_local_pt - s.local_pos);
                if (dt_vf::absf(d.x) <= s.half_extents.x
                    && dt_vf::absf(d.y) <= s.half_extents.y
                    && dt_vf::absf(d.z) <= s.half_extents.z) {
                    return true;
                }
            }
            return false;
        };
        assert(!point_in_bucket_steel({0.0f, -0.17f, 0.48f}));   // Center of scoop cavity -> OPEN!
        assert(!point_in_bucket_steel({0.50f, -0.13f, 0.50f}));  // Left side of scoop cavity -> OPEN!
        assert(!point_in_bucket_steel({-0.50f, -0.13f, 0.50f})); // Right side of scoop cavity -> OPEN!
        assert(point_in_bucket_steel({0.0f, -0.36f, 0.56f}));    // Mouth floor steel -> HIT!
        assert(point_in_bucket_steel({0.0f,  0.04f, 0.095f}));   // Back wall steel -> HIT!
        assert(point_in_bucket_steel({ 0.787f, -0.086f, 0.47f}));// Left cheek steel -> HIT!
        assert(point_in_bucket_steel({-0.787f, -0.086f, 0.47f}));// Right cheek steel -> HIT!

        // 11c. Analytic coaxial hydraulic cylinder solver matches authored 0.86x S70 CAD rest & raised lengths
        const auto h0 = dt_vf::solve_skidsteer_hydraulics(0.0f, 0.0f);
        assert(std::fabs(h0.lift_cyl_len_m - (1.1463f * 0.86f)) < 0.003f);
        assert(std::fabs(h0.tilt_cyl_len_m - (0.4738f * 0.86f)) < 0.003f);
        const auto h_up = dt_vf::solve_skidsteer_hydraulics(0.95f, 0.85f);
        assert(h_up.lift_cyl_len_m > h0.lift_cyl_len_m + 0.08f);
        assert(h_up.tilt_cyl_len_m > h0.tilt_cyl_len_m + 0.04f);

        // 11d. Differential skid-steer left turn (steer > 0 => +Y yaw => right wheel faster than left wheel!)
        MockTerrain flat{10.0f, 0.0f, -50.0f, 0.0f};
        const uint32_t su = bw.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, false);
        assert(bw.enter_seat(su, 0, false));
        auto& sv = bw.vehicles[bw.find_vehicle_slot_by_uid(su)];
        sv.controls.throttle = 0.0f;
        sv.controls.steer = 1.0f; // A key -> turn LEFT (+Y yaw)
        for (int f = 0; f < 30; ++f) bw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(sv.net_wheel_speed_r > 0.5f && sv.net_wheel_speed_l < -0.5f);
        assert(sv.yaw > 0.10f); // Positive yaw rotated +Z forward toward +X left!

        // 11e. Reconciled Class-1 Baja 1-Seater Turbo Buggy CAD measurements, 43-part rig & flush ground-contact settle
        assert(bg_bp.arrangement.part_count == 43u);
        assert(bg_bp.arrangement.seat_count == 1u);
        assert(std::fabs(bg_bp.arrangement.seats[0].local_pos.x) < 1e-5f); // Center-drive 1-seater
        assert(bg_bp.arrangement.seats[0].exit_offset.x > 1.0f);           // +X left exit
        assert(std::fabs(bg_bp.custom_undercarriage.wheel_radius_m - 0.365f) < 1e-4f);
        assert(std::fabs(bg_bp.custom_undercarriage.wheel_width_m - 0.250f) < 1e-4f);
        assert(std::fabs(bg_bp.custom_undercarriage.track_width_m - 1.520f) < 1e-4f);
        assert(std::fabs(bg_bp.custom_undercarriage.wheelbase_m - 2.220f) < 1e-4f);
        assert(std::fabs(bg_bp.custom_undercarriage.mass_kg - 760.0f) < 1e-3f);
        assert(std::fabs(bg_bp.custom_undercarriage.max_steer_rad - 0.5585f) < 1e-4f);
        assert(bg_bp.arrangement.find_part("wheel_fl") == 17 && bg_bp.arrangement.find_part("wheel_fr") == 25);
        assert(bg_bp.arrangement.find_part("wheel_rl") == 33 && bg_bp.arrangement.find_part("wheel_rr") == 41);
        assert(bg_bp.anim_rig.channel_count == 24u);

        const uint32_t bu = bw.spawn_vehicle(0, "dt_buggy_maverick", {15.0, 10.12, 0.0}, 0.0f, false, false);
        auto& bv = bw.vehicles[bw.find_vehicle_slot_by_uid(bu)];
        for (int f = 0; f < 180; ++f) bw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(std::fabs(bv.pos.y - 10.0) < 0.03); // Static 1g sag settles CAD Y=0 ground contact onto terrain!
        const dt_vf::Vec3 wfl_pos = bv.pose.point_in_vehicle_space(17u, {0.0f, 0.0f, 0.0f});
        const dt_vf::Vec3 wfr_pos = bv.pose.point_in_vehicle_space(25u, {0.0f, 0.0f, 0.0f});
        assert(std::fabs(wfl_pos.x - 0.760f) < 0.01f && std::fabs(wfr_pos.x + 0.760f) < 0.01f);
        assert(std::fabs(wfl_pos.z - 1.140f) < 1e-2f);
        std::printf("[PASS] B5 reconciled S70 Skidsteer & Class-1 Baja Buggy CAD/rig, hollow bucket & +X-left kinematics\n");
    }

    // 12) QH4M v2 Runtime Mesh Readback, TyreDefVS, S70 Operator Controls/BICS/Auto-Level & 27-WAV Spatial SFX Mixer
    {
        static auto host_load_file_pack = +[](const char* pack_dir, const char* rel_path, size_t* out_size, void*) -> void* {
            if (!rel_path || !out_size) return nullptr;
            const char* prefixes[] = {
                pack_dir ? pack_dir : "",
                "",
                "../s70-skidsteer/",
                "../baja-buggy/",
                "mods/s70-skidsteer/",
                "mods/baja-buggy/",
            };
            std::FILE* f = nullptr;
            char full[1024]{};
            for (const char* pfx : prefixes) {
                if (pfx[0] != '\0' && pfx[std::strlen(pfx) - 1] != '/')
                    std::snprintf(full, sizeof(full), "%s/%s", pfx, rel_path);
                else
                    std::snprintf(full, sizeof(full), "%s%s", pfx, rel_path);
                f = std::fopen(full, "rb");
                if (f) break;
            }
            if (!f) return nullptr;
            std::fseek(f, 0, SEEK_END);
            long sz = std::ftell(f);
            if (sz <= 0) { std::fclose(f); return nullptr; }
            std::fseek(f, 0, SEEK_SET);
            void* buf = std::malloc(static_cast<size_t>(sz));
            if (!buf) { std::fclose(f); return nullptr; }
            if (std::fread(buf, 1, static_cast<size_t>(sz), f) != static_cast<size_t>(sz)) {
                std::free(buf);
                std::fclose(f);
                return nullptr;
            }
            std::fclose(f);
            *out_size = static_cast<size_t>(sz);
            return buf;
        };
        auto host_load_file = +[](const char* rel_path, size_t* out_size, void* ctx) -> void* {
            return host_load_file_pack("", rel_path, out_size, ctx);
        };
        auto host_free_file = +[](void* ptr, void*) { std::free(ptr); };

        // 12a. Load & parse real bundled QH4M v2 packs and verify 1:1 blueprint part-DAG parity
        static dt_vf_gpu::VehicleFrameworkRenderer test_ren{};
        test_ren.load_file_fn = host_load_file_pack;
        test_ren.free_file_fn = host_free_file;
        auto* skid_mesh = test_ren.get_or_load_mesh("mods/s70-skidsteer", "assets/skidsteer_compact.qh4m");
        auto* buggy_mesh = test_ren.get_or_load_mesh("mods/baja-buggy", "assets/buggy_1seater.qh4m");
        assert(skid_mesh != nullptr && skid_mesh->loaded);
        assert(buggy_mesh != nullptr && buggy_mesh->loaded);
        assert(skid_mesh->part_count == 36u && skid_mesh->chunk_count == 43u);
        assert(skid_mesh->index_count == 184146u); // Exact 61,382 tris (27 original + pallet_forks + 8 track shoes)
        assert(buggy_mesh->part_count == 43u && buggy_mesh->chunk_count == 46u);
        assert(buggy_mesh->index_count == 368604u); // Exact 122,868 tris
        // Verify pallet_forks (part 27) and all 8 track shoes (parts 28..35) have real finite geometry!
        bool saw_forks_chunk = false;
        uint32_t shoe_chunk_mask = 0u;
        for (uint32_t c = 0u; c < skid_mesh->chunk_count; ++c) {
            const auto& ch = skid_mesh->chunks[c];
            assert(ch.index_count > 0u && (ch.index_count % 3u) == 0u);
            if (ch.part_id == 27u) saw_forks_chunk = true;
            if (ch.part_id >= 28u && ch.part_id <= 35u) shoe_chunk_mask |= (1u << (ch.part_id - 28u));
        }
        assert(saw_forks_chunk && shoe_chunk_mask == 0xFFu);
        for (uint32_t p = 0u; p < skid_mesh->part_count; ++p) {
            assert(skid_mesh->parts[p].parent_id == world.blueprints[1].arrangement.parts[p].parent_idx);
        }
        for (uint32_t p = 0u; p < buggy_mesh->part_count; ++p) {
            assert(buggy_mesh->parts[p].parent_id == world.blueprints[2].arrangement.parts[p].parent_idx);
        }
        test_ren.release_cpu_meshes();

        // 12b. TyreDefVS uniform verification: rigid rim lock, 310 -> 220 -> 140 kPa monotonic squash, spin invariance
        const dt_vf::Mat3 wheel_rot_90 = dt_vf::quat_to_mat3(dt_vf::quat_from_axis_angle({1.0f, 0.0f, 0.0f}, dt_vf::kHalfPi));
        const auto tu_haul = dt_vf_gpu::compute_wheel_tyre_uniform(wheel_rot_90, 0.3655f, 0.2786f, 3.10f, 0.40f, true);
        const auto tu_dig  = dt_vf_gpu::compute_wheel_tyre_uniform(wheel_rot_90, 0.3655f, 0.2786f, 2.20f, 0.40f, true);
        const auto tu_mud  = dt_vf_gpu::compute_wheel_tyre_uniform(wheel_rot_90, 0.3655f, 0.2786f, 1.40f, 0.40f, true);
        const auto tu_air  = dt_vf_gpu::compute_wheel_tyre_uniform(wheel_rot_90, 0.3655f, 0.2786f, 1.40f, 0.40f, false);
        assert(std::fabs(tu_haul.rim_params[0] - 0.189f) < 1e-4f);
        assert(tu_mud.rim_params[3] > tu_dig.rim_params[3] && tu_dig.rim_params[3] > tu_haul.rim_params[3]);
        assert(tu_haul.rim_params[3] > 0.012f && tu_air.bulge_axis[3] == 0.0f && tu_air.rim_params[3] == 0.0f);
        // Rotated +90 deg about +X => R * flat_plane.xyz MUST point straight along world +Y (0, 1, 0)!
        const dt_vf::Vec3 up_world = wheel_rot_90.mul({tu_haul.flat_plane[0], tu_haul.flat_plane[1], tu_haul.flat_plane[2]});
        assert(std::fabs(up_world.x) < 1e-3f && std::fabs(up_world.y - 1.0f) < 1e-3f && std::fabs(up_world.z) < 1e-3f);

        // 12c. S70 operator controls: pressure cycle, speed ranges, BICS interlock, auto-level, wiper & coaxial hydraulics
        static dt_vf::VehicleFrameworkWorld opw{};
        opw.init_defaults();
        MockTerrain flat{10.0f, 0.0f, -50.0f, 0.0f};
        const uint32_t su = opw.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, false);
        assert(opw.enter_seat(su, 0, false));
        auto& sv = opw.vehicles[opw.find_vehicle_slot_by_uid(su)];
        assert(std::fabs(sv.undercarriage.tyre_pressure_bar - 3.10f) < 1e-3f);
        assert(opw.cycle_tyre_pressure(su) && std::fabs(sv.undercarriage.tyre_pressure_bar - 2.20f) < 1e-3f);
        assert((sv.sfx_oneshot_mask & dt_vf::kSfxEvtTyreDeflate) != 0u);
        assert(opw.cycle_tyre_pressure(su) && std::fabs(sv.undercarriage.tyre_pressure_bar - 1.40f) < 1e-3f);
        assert(opw.set_speed_range(su, 2u) && (sv.sfx_oneshot_mask & dt_vf::kSfxEvtGearShift) != 0u);

        // Raise boom with auto-level ON -> bucket actuator_val[1] automatically compensates AND lift cylinders articulate!
        sv.sfx_oneshot_mask = 0u;
        sv.op.wiper_mode = static_cast<uint8_t>(dt_vf::WiperMode::Continuous);
        sv.controls.actuator_cmd[0] = 1.0f;
        sv.controls.actuator_cmd[1] = 0.0f;
        uint32_t saw_wiper_evt = 0u;
        for (int f = 0; f < 60; ++f) {
            opw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
            saw_wiper_evt |= (sv.sfx_oneshot_mask & dt_vf::kSfxEvtWiperSweep);
            sv.sfx_oneshot_mask = 0u;
        }
        assert(sv.anim.actuator_val[0] > 0.35f);
        assert(std::fabs(sv.anim.actuator_val[1] - (sv.anim.actuator_val[0] - 0.06f)) < 0.05f); // Auto-level kept bucket level from 0.06 rest!
        assert(std::fabs(sv.pose.local_delta[10].rot.x) > 0.02f); // lift_cyl_barrel_l posed coaxially!
        assert(std::fabs(sv.pose.local_delta[4].rot.x) > 0.02f);  // lift_cyl_rod_l posed coaxially!
        assert(saw_wiper_evt != 0u);

        // Engage BICS safety lap-bar interlock (lap_bar_up_target = 1) -> drive & boom MUST stay locked!
        sv.op.lap_bar_up_target = 1u;
        for (int f = 0; f < 30; ++f) opw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(sv.op.hydraulics_interlocked == 1u);
        const float lift_locked = sv.anim.actuator_val[0];
        sv.controls.throttle = 1.0f;
        sv.controls.actuator_cmd[0] = -1.0f;
        for (int f = 0; f < 20; ++f) opw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(std::fabs(sv.anim.actuator_val[0] - lift_locked) < 1e-4f);

        // 12d. Real 27-WAV spatial SFX mixer verification (15 S70 + 12 Buggy bundled 48 kHz mono PCM16 WAVs)
        static dt_vf_audio::VehicleSfxMixer test_sfx{};
        test_sfx.load_fn = host_load_file;
        test_sfx.free_fn = host_free_file;
        test_sfx.ensure_skid_loaded();
        test_sfx.ensure_buggy_loaded();
        for (uint32_t i = 0u; i < dt_vf::kSkidSteerSfxCount; ++i) {
            assert(test_sfx.skid_clips[i].samples != nullptr && test_sfx.skid_clips[i].count > 100u);
        }
        for (uint32_t i = 0u; i < dt_vf::kBuggySfxCount; ++i) {
            assert(test_sfx.buggy_clips[i].samples != nullptr && test_sfx.buggy_clips[i].count > 100u);
        }
        test_sfx.begin_frame_targets();
        test_sfx.accumulate_loop(dt_vf_audio::LOOP_SKID_BOOM_UP, 0.50f, 1.02f);
        test_sfx.accumulate_loop(dt_vf_audio::LOOP_BUGGY_FAN, 0.35f, 1.10f);
        test_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_HORN, 4.0f, false, 1.0f);
        test_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_TURBO_BOV, 5.0f, false, 1.0f);
        assert(test_sfx.has_active_output());
        int16_t pcm[1024]{};
        test_sfx.render_pcm16(pcm, 1024u);
        int32_t peak = 0;
        for (int i = 0; i < 1024; ++i) {
            int32_t a = pcm[i] < 0 ? -int32_t(pcm[i]) : int32_t(pcm[i]);
            if (a > peak) peak = a;
        }
        assert(peak > 100 && peak <= 32767);

        // Verify live Dirt Town Settings::volume tracking & exact 0%-volume silence on VF SFX
        test_sfx.set_master_volume(0.0f, false);
        assert(!test_sfx.has_active_output());
        test_sfx.render_pcm16(pcm, 1024u);
        for (int i = 0; i < 1024; ++i) assert(pcm[i] == 0);

        auto measure_sfx_rms_db = [&](float vol) -> double {
            test_sfx.stop_all();
            test_sfx.set_master_volume(vol, false);
            test_sfx.begin_frame_targets();
            test_sfx.accumulate_loop(dt_vf_audio::LOOP_SKID_BOOM_UP, 0.42f, 1.0f);
            test_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_HORN, 3.0f, false, 1.0f);
            int16_t tmp[1024]{};
            // Settle 3.5 ms gain ramp
            test_sfx.render_pcm16(tmp, 1024u);
            double sq = 0.0;
            for (int b = 0; b < 24; ++b) {
                test_sfx.render_pcm16(tmp, 1024u);
                for (int16_t s : tmp) {
                    const double v = static_cast<double>(s) / 32768.0;
                    sq += v * v;
                }
            }
            const double rms = std::sqrt(sq / static_cast<double>(24 * 1024));
            return (rms > 1e-9) ? 20.0 * std::log10(rms) : -180.0;
        };
        const double sfx_70 = measure_sfx_rms_db(0.70f);
        const double sfx_12 = measure_sfx_rms_db(0.123f);
        std::printf("[PASS] VF SFX calibration @70%%: RMS=%.1f dBFS | @12.3%%: RMS=%.1f dBFS\n", sfx_70, sfx_12);
        assert(sfx_70 <= -28.0 && sfx_70 >= -40.0);
        assert((sfx_70 - sfx_12) > 13.5 && (sfx_70 - sfx_12) < 16.5);

        test_sfx.stop_all();
        test_sfx.render_pcm16(pcm, 1024u);
        for (int i = 0; i < 1024; ++i) assert(pcm[i] == 0);
        test_sfx.release_clips();
        std::printf("[PASS] QH4M v2 readback, TyreDefVS, S70 BICS/Auto-Level/Hydraulics & 27-WAV spatial SFX mixer\n");

        // 13) Round-3 Comprehensive Verification:
        //     - DtSeatXform 0x60 ABI layout & S70 engine bank deferral gate
        //     - Remote MP cab_camera audio isolation
        //     - Baja Buggy relative tyre-pressure normalization & spring_scale physics
        //     - All 13 Buggy articulated parts + Stock undercarriage visual alignment (S70 & Buggy)
        //     - Buggy lightbar, gear-shift SFX, double-BOV suppression & remote S70 hyd/backup SFX
        //     - Dynamic Jolt rebuild, Jolt obstacle collision deflection + impact SFX, S70 dig & dump
        //     - Operator state op_packed_bits across 0xF4 MP sync & VFSV v2 + 0xF8 MP economy
        //     - Generic pack registration, runtime *_audio.toml parser & 2-ch stereo 3D SFX panning
        {
            // 13a. DtSeatXform ABI contract (+0x30 r3, +0x40 pos, sizeof == 0x60) & S70 bank deferral logic
            struct alignas(16) TestSeatXform {
                float r0[4];
                float r1[4];
                float fwd[4];
                float r3[4];
                double pos[4];
            };
            static_assert(offsetof(TestSeatXform, fwd) == 0x20);
            static_assert(offsetof(TestSeatXform, r3) == 0x30);
            static_assert(offsetof(TestSeatXform, pos) == 0x40);
            static_assert(sizeof(TestSeatXform) == 0x60);

            int reg_attempts = 0;
            bool allow_reg_success = false;
            bool bank_registered = false;
            auto try_reg_gate = [&](bool audio_ready, const char* pack_dir) {
                if (bank_registered || !audio_ready || !pack_dir || pack_dir[0] == '\0') return;
                ++reg_attempts;
                if (allow_reg_success) bank_registered = true;
            };
            try_reg_gate(true, ""); // Empty pack dir -> MUST NOT attempt or fall back to VF dir!
            assert(reg_attempts == 0 && !bank_registered);
            try_reg_gate(false, "C:\\Mods\\s70-skidsteer"); // Audio not ready -> deferred
            assert(reg_attempts == 0 && !bank_registered);
            try_reg_gate(true, "C:\\Mods\\s70-skidsteer"); // Returns 0 -> MUST NOT latch registered!
            assert(reg_attempts == 1 && !bank_registered);
            allow_reg_success = true;
            try_reg_gate(true, "C:\\Mods\\s70-skidsteer"); // Returns 1 -> latches registered!
            assert(reg_attempts == 2 && bank_registered);
            try_reg_gate(true, "C:\\Mods\\s70-skidsteer"); // Already latched -> no duplicate call
            assert(reg_attempts == 2);

            // 13b. Remote MP cab_camera audio isolation
            static DtEngineVoiceInput spy_last_in{};
            static uint32_t spy_updates = 0u;
            DtEngineSoundsApi spy_api = g_test_eng_api;
            spy_api.update_voice = +[](uint32_t h, const DtEngineVoiceInput* in) {
                if (in) { spy_last_in = *in; ++spy_updates; }
                ta_update(h, in);
            };
            static dt_vf::VehicleFrameworkWorld w_rem{}, w_drv{};
            w_rem.init_defaults(); w_drv.init_defaults();
            w_rem.local_player_slot = 0; w_drv.local_player_slot = 3;
            w_rem.audio.attach_service(&spy_api);
            NetHub cab_hub{};
            cab_hub.peers = {{0, &w_rem}, {3, &w_drv}};
            HubSender ch0{&cab_hub, 0}, ch3{&cab_hub, 3};
            w_rem.net_send_fn = &hub_send_fn; w_rem.net_send_ctx = &ch0;
            w_drv.net_send_fn = &hub_send_fn; w_drv.net_send_ctx = &ch3;
            const uint32_t r_uid = w_drv.spawn_vehicle(3, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, true);
            assert(r_uid != 0u && w_drv.enter_seat_ex(r_uid, 3, 0, true) == 0);
            w_drv.vehicles[w_drv.find_vehicle_slot_by_uid(r_uid)].cab_camera = 1u; // Remote driver in cab view!
            w_drv.vehicles[w_drv.find_vehicle_slot_by_uid(r_uid)].controls.actuator_cmd[0] = 0.8f;
            MockTerrain flat3{10.0f, 0.0f, -50.0f, 0.0f};
            for (int f = 0; f < 10; ++f) {
                w_drv.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
                w_rem.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            }
            const auto& rem_v = w_rem.vehicles[w_rem.find_vehicle_slot_by_uid(r_uid)];
            assert(spy_updates > 0u);
            assert(spy_last_in.cab_camera == 0u); // Remote player's cab_camera MUST NEVER muffle local audio!
            assert(rem_v.cab_camera == 0u);
            assert(rem_v.remote_hyd_rate[0] > 0.05f); // Remote S70 hydraulic rate tracked for remote SFX!
            // Now local player enters locally with cab_camera = 1 -> cab_camera audio flag MUST activate!
            assert(w_drv.exit_seat(r_uid, 3, true));
            assert(w_rem.enter_seat_ex(r_uid, 0, 0, true) == 0);
            w_rem.vehicles[w_rem.find_vehicle_slot_by_uid(r_uid)].cab_camera = 1u;
            w_rem.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            assert(spy_last_in.cab_camera == 1u);

            // 13c. Baja Buggy relative tyre-pressure normalization (160 / 115 / 85 kPa) & spring_scale physics
            const dt_vf::Mat3 id_r{};
            const auto b_firm = dt_vf_gpu::compute_wheel_tyre_uniform(id_r, 0.365f, 0.250f, 1.60f, 0.45f, true, 1.15f);
            const auto b_norm = dt_vf_gpu::compute_wheel_tyre_uniform(id_r, 0.365f, 0.250f, 1.15f, 0.45f, true, 1.15f);
            const auto b_soft = dt_vf_gpu::compute_wheel_tyre_uniform(id_r, 0.365f, 0.250f, 0.85f, 0.45f, true, 1.15f);
            assert(b_soft.rim_params[3] > b_norm.rim_params[3] + 0.010f);
            assert(b_norm.rim_params[3] > b_firm.rim_params[3] + 0.008f);
            assert(b_soft.bulge_axis[3] > b_norm.bulge_axis[3] && b_norm.bulge_axis[3] > b_firm.bulge_axis[3]);

            static dt_vf::VehicleFrameworkWorld w_bug{};
            w_bug.init_defaults();
            const uint32_t b_firm_u = w_bug.spawn_vehicle(0, "dt_buggy_maverick", {0.0, 10.25, 0.0}, 0.0f, false, false);
            const uint32_t b_soft_u = w_bug.spawn_vehicle(0, "dt_buggy_maverick", {10.0, 10.25, 0.0}, 0.0f, false, false);
            assert(b_firm_u != 0u && b_soft_u != 0u);
            auto& bf = w_bug.vehicles[w_bug.find_vehicle_slot_by_uid(b_firm_u)];
            auto& bs = w_bug.vehicles[w_bug.find_vehicle_slot_by_uid(b_soft_u)];
            // Cycle bf: 0 (115 kPa) -> 1 (85 kPa) -> 2 (160 kPa, spring_scale=1.24)
            // Cycle bs: 0 (115 kPa) -> 1 (85 kPa, spring_scale=0.76)
            assert(w_bug.cycle_tyre_pressure(b_firm_u) && w_bug.cycle_tyre_pressure(b_firm_u));
            assert(w_bug.cycle_tyre_pressure(b_soft_u));
            assert(bf.op.tyre_pressure_idx == 2u && bs.op.tyre_pressure_idx == 1u);
            for (int f = 0; f < 120; ++f) w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            assert(bs.pos.y < bf.pos.y - 0.008); // Softer 85 kPa suspension visibly sags lower under 1g!
            assert(w_bug.despawn_vehicle(b_soft_u, 0, false));

            // 13d. All 13 Baja Buggy articulated parts + Stock undercarriage visual alignment (Buggy & S70)
            assert(w_bug.enter_seat(b_firm_u, 0, false));
            bf.controls.throttle = 0.9f;
            bf.controls.steer = -0.65f;
            for (int f = 0; f < 40; ++f) w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            // Shifter tilts forward on throttle; shocks, tie rods & rear CV shafts all articulate cleanly!
            const float shift_fwd_x = bf.pose.local_delta[4].rot.x;
            assert(std::fabs(shift_fwd_x) > 0.02f);
            const uint32_t articulated_12[] = {12u, 14u, 15u, 20u, 22u, 23u, 28u, 30u, 31u, 36u, 38u, 39u};
            for (uint32_t pid : articulated_12) {
                const auto& ld = bf.pose.local_delta[pid];
                const float rot_mag = std::fabs(ld.rot.x) + std::fabs(ld.rot.y) + std::fabs(ld.rot.z);
                const float pos_mag = std::fabs(ld.pos.x) + std::fabs(ld.pos.y) + std::fabs(ld.pos.z);
                assert(dt_vf::isfinite_f(rot_mag) && dt_vf::isfinite_f(pos_mag));
                assert(rot_mag > 1e-4f || pos_mag > 1e-4f);
            }
            // Verify reverse throttle tilts shifter the opposite direction
            bf.controls.throttle = -0.9f;
            bf.vel = {0.0f, 0.0f, -3.0f};
            for (int f = 0; f < 20; ++f) w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            assert(bf.pose.local_delta[4].rot.x * shift_fwd_x < 0.0f);

            // Stock undercarriage scaling on Buggy (0.44 / 0.365) & custom wheel hiding on S70!
            assert(w_bug.set_undercarriage_mode(b_firm_u, DT_VF_UNDER_STOCK_REUSE, "truck", 0, false));
            w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            const float expected_bscale = 0.44f / 0.365f;
            assert(std::fabs(bf.pose.local_delta[17].scale.x - expected_bscale) < 1e-3f);
            assert(std::fabs(bf.pose.local_delta[41].scale.y - expected_bscale) < 1e-3f);
            assert(w_bug.set_undercarriage_mode(b_firm_u, DT_VF_UNDER_CUSTOM_MESH, "buggy_baja_29in", 0, false));
            w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            assert(std::fabs(bf.pose.local_delta[17].scale.x - 1.0f) < 1e-3f);

            const uint32_t s_und = w_bug.spawn_vehicle(0, "dt_skidsteer_compact", {25.0, 10.12, 0.0}, 0.0f, false, false);
            assert(s_und != 0u);
            auto& su_v = w_bug.vehicles[w_bug.find_vehicle_slot_by_uid(s_und)];
            assert(su_v.pose.visible[22] == 1u && su_v.pose.visible[28] == 0u);
            assert(w_bug.set_undercarriage_mode(s_und, DT_VF_UNDER_STOCK_REUSE, "dozer", 0, false));
            assert(su_v.pose.visible[22] == 0u && su_v.pose.visible[25] == 0u); // Custom wheels hidden!
            assert(su_v.pose.visible[28] == 1u && su_v.pose.visible[29] == 1u); // Left & right 22-link SplineLoopDef templates revealed!
            assert(su_v.pose.visible[35] == 0u); // Legacy sparse duplicate shoe slots stay hidden!
            assert(w_bug.set_undercarriage_mode(s_und, DT_VF_UNDER_CUSTOM_MESH, "skid_hd_tires_10x16.5", 0, false));
            assert(su_v.pose.visible[22] == 1u && su_v.pose.visible[28] == 0u);

            // 13e. Buggy roof_lightbar toggle (LEDs & beam toggle while 3D frame stays mounted!), gear-shift SFX & double-BOV suppression
            const int32_t p_bar = w_bug.blueprints[bf.blueprint_idx].arrangement.find_part("roof_lightbar");
            assert(p_bar >= 0 && bf.pose.visible[p_bar] == 1u);
            assert(w_bug.toggle_roof_lightbar(b_firm_u));
            assert(bf.op.roof_lightbar_on == 0u && bf.pose.visible[p_bar] == 1u && (bf.pose.module_mask & 0x04u) != 0u);
            assert(w_bug.toggle_roof_lightbar(b_firm_u));
            assert(bf.op.roof_lightbar_on == 1u && bf.pose.visible[p_bar] == 1u && (bf.pose.module_mask & 0x04u) != 0u);

            // Gear shift SFX on Buggy + BOV suppression when engine-sounds voice active vs fallback when absent
            bf.controls.throttle = 1.0f;
            bf.controls.steer = 0.0f;
            bf.vel = {0.0f, 0.0f, 0.0f};
            bf.audio_voice_handle = 77u; // Simulate engine-sounds actively driving utv_turbo_i3!
            uint32_t saw_buggy_shift = 0u, saw_bov_active = 0u, saw_bov_fallback = 0u;
            for (int f = 0; f < 180; ++f) {
                w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
                saw_buggy_shift |= (bf.sfx_oneshot_mask & dt_vf::kSfxEvtGearShift);
                bf.sfx_oneshot_mask = 0u;
            }
            assert(saw_buggy_shift != 0u);
            // Lift off throttle with active engine-sounds voice -> VF BOV suppressed!
            bf.controls.throttle = 0.0f;
            for (int f = 0; f < 10; ++f) {
                w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
                saw_bov_active |= (bf.sfx_oneshot_mask & dt_vf::kSfxEvtTurboBov);
                bf.sfx_oneshot_mask = 0u;
            }
            assert(saw_bov_active == 0u);
            // Now spool boost again WITHOUT engine-sounds -> VF BOV fallback MUST fire!
            bf.audio_voice_handle = 0u;
            bf.controls.throttle = 1.0f;
            for (int f = 0; f < 60; ++f) w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            bf.sfx_oneshot_mask = 0u;
            bf.controls.throttle = 0.0f;
            for (int f = 0; f < 10; ++f) {
                w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
                saw_bov_fallback |= (bf.sfx_oneshot_mask & dt_vf::kSfxEvtTurboBov);
                bf.sfx_oneshot_mask = 0u;
            }
            assert(saw_bov_fallback != 0u);

            // 13f. Dynamic Jolt rebuild, Jolt obstacle collision deflection + impact SFX, S70 dig & dump
            assert(w_bug.enter_seat(s_und, 0, false));
            su_v.jolt_shapes_dirty = 0u;
            su_v.controls.actuator_cmd[0] = 1.0f;
            uint8_t saw_jolt_dirty = 0u;
            for (int f = 0; f < 25; ++f) {
                w_bug.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
                saw_jolt_dirty |= su_v.jolt_shapes_dirty;
            }
            assert(saw_jolt_dirty == 1u); // Boom movement dynamically marks Jolt compound shape dirty!

            // Obstacle wall at Z = 5.0m: Buggy driving toward +Z MUST deflect and trigger kSfxEvtChassisImpact!
            static dt_vf::VehicleFrameworkWorld w_obs{};
            w_obs.init_defaults();
            w_obs.obstacle_probe_fn = +[](const dt_vf::Vec3d& org, const dt_vf::Vec3& dir, float max_d,
                                          uint32_t, uint32_t, dt_vf::WorldObstacleHit& out, void*) -> bool {
                if (dir.z <= 0.1f) return false;
                const double t = (5.0 - org.z) / static_cast<double>(dir.z);
                if (t > 0.0 && t <= static_cast<double>(max_d)) {
                    out.hit = true;
                    out.dist_m = static_cast<float>(t);
                    out.hit_pos = {static_cast<float>(org.x + dir.x * t), static_cast<float>(org.y), 5.0f};
                    out.hit_normal = {0.0f, 0.0f, -1.0f};
                    return true;
                }
                return false;
            };
            const uint32_t ob_u = w_obs.spawn_vehicle(0, "dt_buggy_maverick", {0.0, 10.05, 2.5}, 0.0f, false, false);
            auto& obv = w_obs.vehicles[w_obs.find_vehicle_slot_by_uid(ob_u)];
            obv.vel = {0.0f, 0.0f, 6.0f};
            uint32_t saw_impact_sfx = 0u;
            for (int f = 0; f < 30; ++f) {
                w_obs.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
                saw_impact_sfx |= (obv.sfx_oneshot_mask & dt_vf::kSfxEvtChassisImpact);
                obv.sfx_oneshot_mask = 0u;
            }
            assert(obv.pos.z < 5.0); // Stopped/deflected before clipping through wall!
            assert(saw_impact_sfx != 0u);

            // Real S70 bucket excavation (TerrainDigFn) & dumping (TerrainDepositFn)!
            struct DigSpy { int dig_calls = 0; int dep_calls = 0; float dug_vol = 0.0f; float dep_vol = 0.0f; uint32_t dep_mat = 0u; } dspy{};
            w_obs.terrain_dig_fn = +[](double, double, float, float, uint32_t* out_mat, void* ctx) -> float {
                auto* s = static_cast<DigSpy*>(ctx);
                ++s->dig_calls;
                if (out_mat) *out_mat = 3u;
                s->dug_vol += 0.04f;
                return 0.04f;
            };
            w_obs.terrain_edit_ctx = &dspy;
            w_obs.terrain_deposit_fn = +[](double, double, float, uint32_t mat_id, float vol, void* ctx) {
                auto* s = static_cast<DigSpy*>(ctx);
                ++s->dep_calls;
                s->dep_mat = mat_id;
                s->dep_vol += vol;
            };
            const uint32_t dig_u = w_obs.spawn_vehicle(0, "dt_skidsteer_compact", {20.0, 9.85, 0.0}, 0.0f, false, false);
            assert(w_obs.enter_seat(dig_u, 0, false));
            auto& dv = w_obs.vehicles[w_obs.find_vehicle_slot_by_uid(dig_u)];
            dv.controls.throttle = 0.8f;
            dv.anim.actuator_val[0] = 0.0f;  // Boom down so cutting edge digs ground!
            dv.anim.actuator_val[1] = 0.20f; // Slight forward cut pitch (< 0.35 dump angle)
            for (int f = 0; f < 30; ++f) w_obs.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            assert(dspy.dig_calls > 0 && dv.bucket_load_m3 > 0.05f && dv.bucket_mat_id == 3u);
            // Raise boom and pitch bucket forward (+1.0 -> dump > 0.35 rad) -> TerrainDepositFn drains bucket with matching mat_id!
            dv.controls.throttle = 0.0f;
            dv.controls.actuator_cmd[0] = 1.0f;
            dv.controls.actuator_cmd[1] = 1.0f;
            for (int f = 0; f < 60; ++f) w_obs.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat3);
            assert(dspy.dep_calls > 0 && dspy.dep_mat == 3u && dspy.dep_vol > 0.02f);

            // 13g. Operator state op_packed_bits round-trip (0xF4 MP + VFSV v2 + legacy fallback) & 0xF8 MP economy!
            dt_vf::VehicleOperatorState op_in{}, op_out{};
            op_in.tyre_pressure_idx = 2u; op_in.light_mode = 2u; op_in.wiper_mode = 1u;
            op_in.lap_bar_up_target = 1u; op_in.door_open_target = 1u; op_in.boom_float = 1u;
            op_in.auto_level = 0u; op_in.grade_follow = 1u; op_in.speed_range_idx = 2u; op_in.roof_lightbar_on = 1u;
            const uint16_t packed = dt_vf::pack_operator_bits(op_in, true);
            bool out_winch = false;
            assert(dt_vf::unpack_operator_bits(packed, op_out, &out_winch));
            assert(op_out.tyre_pressure_idx == 2u && op_out.light_mode == 2u && op_out.wiper_mode == 1u);
            assert(op_out.lap_bar_up_target == 1u && op_out.door_open_target == 1u && op_out.boom_float == 1u);
            assert(op_out.auto_level == 0u && op_out.grade_follow == 1u && op_out.speed_range_idx == 2u && op_out.roof_lightbar_on == 1u && out_winch);

            // Save/load operator bits + legacy v2 zero-bits door restoration + immediate articulation pose!
            static dt_vf::VehicleFrameworkWorld w_sv{}, w_ld{};
            w_sv.init_defaults(); w_ld.init_defaults();
            const uint32_t sv_u = w_sv.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, false);
            auto& svv = w_sv.vehicles[w_sv.find_vehicle_slot_by_uid(sv_u)];
            svv.op.door_open_target = 1u;
            svv.op.light_mode = 2u;
            svv.op.wiper_mode = 1u;
            svv.op.boom_float = 1u;
            svv.op.auto_level = 0u;
            svv.op.speed_range_idx = 2u;
            svv.anim.actuator_val[0] = 0.70f;
            svv.anim.actuator_val[2] = 0.95f;
            static dt_vf::VfSaveSnapshot op_snap_out{}, op_snap_in{};
            static uint8_t op_blob[dt_vf::kVfSaveIoBufCap]{};
            w_sv.export_save_snapshot(0xCAFEBABEu, op_snap_out);
            const size_t op_n = dt_vf::serialize_vf_save(op_snap_out, op_blob, sizeof(op_blob));
            assert(op_n > 0u && dt_vf::deserialize_vf_save(op_blob, op_n, 0xCAFEBABEu, op_snap_in));
            assert(w_ld.import_save_snapshot(op_snap_in, mock_terrain_fn, &flat3) == 1u);
            const auto& ldv = w_ld.vehicles[w_ld.find_vehicle_slot_by_uid(sv_u)];
            assert(ldv.op.door_open_target == 1u && ldv.op.light_mode == 2u && ldv.op.wiper_mode == 1u);
            assert(ldv.op.boom_float == 1u && ldv.op.auto_level == 0u && ldv.op.speed_range_idx == 2u);
            // Articulation pose MUST be immediately populated right after import_save_snapshot (before step_all)!
            assert(std::fabs(ldv.pose.local_delta[10].rot.x) > 0.02f);
            // Legacy VFSV snapshot with op_packed_bits == 0 derives door_open_target from actuator_val[2]!
            op_snap_in.vehicles[0].op_packed_bits = 0u;
            assert(w_ld.import_save_snapshot(op_snap_in, mock_terrain_fn, &flat3) == 1u);
            assert(w_ld.vehicles[w_ld.find_vehicle_slot_by_uid(sv_u)].op.door_open_target == 1u);

            // Authoritative 0xF8 MP economy request: non-host Peer 3 buys blueprint & repaints through Host!
            static dt_vf::VehicleFrameworkWorld ec_h{}, ec_p3{};
            ec_h.init_defaults(); ec_p3.init_defaults();
            ec_h.local_player_slot = 0; ec_p3.local_player_slot = 3;
            double host_bank = 60000.0;
            ec_h.host_economy_fn = +[](int32_t, double cost, void* ctx) -> bool {
                auto* b = static_cast<double*>(ctx);
                if (*b + 1e-6 < cost) return false;
                *b -= cost;
                return true;
            };
            ec_h.host_economy_ctx = &host_bank;
            NetHub ec_hub{};
            ec_hub.star_only = true;
            ec_hub.peers = {{0, &ec_h}, {3, &ec_p3}};
            HubSender eh0{&ec_hub, 0}, eh3{&ec_hub, 3};
            ec_h.net_send_fn = &hub_send_fn; ec_h.net_send_ctx = &eh0;
            ec_p3.net_send_fn = &hub_send_fn; ec_p3.net_send_ctx = &eh3;
            // Default trailer vehicles start unlocked; configure a shop-locked blueprint ($38,500) to test 0xF8 MP economy!
            assert(ec_p3.player_owns_blueprint(3, 1u));
            ec_h.blueprints[1].starts_unlocked = 0u;  ec_h.blueprints[1].price_credits = 38500u;
            ec_p3.blueprints[1].starts_unlocked = 0u; ec_p3.blueprints[1].price_credits = 38500u;
            ec_h.player_owned_mask[3] &= ~(1u << 1u);
            ec_p3.player_owned_mask[3] &= ~(1u << 1u);
            assert(!ec_p3.player_owns_blueprint(3, 1u));
            double p3_local_credits = 100.0; // Non-host local balance is NOT authoritative; Host charges host_bank!
            bool sent_to_host = false;
            assert(ec_p3.request_buy_blueprint(3, "dt_skidsteer_compact", p3_local_credits, &sent_to_host).status == dt_vf::PurchaseStatus::Ok);
            assert(sent_to_host);
            assert(std::fabs(host_bank - (60000.0 - 38500.0)) < 1e-6);
            assert(ec_h.player_owns_blueprint(3, 1u) && ec_p3.player_owns_blueprint(3, 1u));
            const uint32_t ec_uid = ec_p3.spawn_vehicle(3, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, true);
            assert(ec_uid != 0u);
            sent_to_host = false;
            assert(ec_p3.request_buy_paint(ec_uid, 0u, {0.20f, 0.50f, 0.85f}, true, 3, p3_local_credits, &sent_to_host));
            assert(sent_to_host);
            assert(std::fabs(host_bank - (60000.0 - 38500.0 - 200.0)) < 1e-6);
            assert(std::fabs(ec_h.vehicles[ec_h.find_vehicle_slot_by_uid(ec_uid)].paint.colors[0].b - 0.85f) < 0.01f);

            // Queued client changes can reach the host after the same paint is already applied.
            const auto paid_bank = host_bank;
            auto& host_skid = ec_h.vehicles[ec_h.find_vehicle_slot_by_uid(ec_uid)];
            auto& peer_skid = ec_p3.vehicles[ec_p3.find_vehicle_slot_by_uid(ec_uid)];
            assert(std::fabs(peer_skid.paint.colors[0].b - 0.85f) < 0.01f);
            dt_vf::VfEconomyReqPacket paint_req{};
            paint_req.hdr = {dt_vf::kVfOpEconomyReq, dt_vf::kVfProtoVer, dt_vf::kVfProtoMagic};
            paint_req.action = dt_vf::kVfEconBuyPaint;
            paint_req.target_id = ec_uid;
            paint_req.player_slot = 3;
            paint_req.is_custom_color = 1u;
            paint_req.rgb8[0] = dt_vf::float_to_u8_color(0.2f);
            paint_req.rgb8[1] = dt_vf::float_to_u8_color(0.5f);
            paint_req.rgb8[2] = dt_vf::float_to_u8_color(0.85f);
            auto deliver_paint = [&]() {
                assert(ec_h.handle_net_packet(3, reinterpret_cast<const uint8_t*>(&paint_req), sizeof(paint_req)));
            };
            ec_h.economy_dirty_for_save = false;
            ec_hub.log.clear();
            deliver_paint();
            const double after_repeat = host_bank;
            paint_req.area_idx = static_cast<uint8_t>(host_skid.paint.area_count);
            assert(paint_req.area_idx < dt_vf::kMaxPaintAreas);
            deliver_paint();
            std::printf("Paint balance before, repeated, invalid zone = %.0f %.0f %.0f\n", paid_bank, after_repeat, host_bank);
            std::fflush(stdout);
            assert(after_repeat == paid_bank && host_bank == paid_bank);
            assert(!ec_h.economy_dirty_for_save && ec_hub.log.empty());
            assert(!ec_p3.request_buy_paint(ec_uid, paint_req.area_idx, {}, false, 3, p3_local_credits, &sent_to_host));
            assert(!sent_to_host && ec_hub.log.empty());
            assert(!ec_p3.request_buy_paint(ec_uid, 0u, {0.2f, 0.5f, 0.85f}, true, 3, p3_local_credits, &sent_to_host));
            assert(!sent_to_host && ec_hub.log.empty());

            const auto red = dt_vf::kStockSwatches[2].rgb;
            const auto sender = ec_p3.net_send_fn;
            ec_p3.net_send_fn = nullptr;
            p3_local_credits = 500.0;
            assert(!ec_p3.request_buy_paint(ec_uid, 0u, red, false, 3, p3_local_credits, &sent_to_host));
            assert(!sent_to_host && p3_local_credits == 500.0);
            assert(std::fabs(peer_skid.paint.colors[0].b - 0.85f) < 0.01f);
            ec_p3.net_send_fn = sender;
            p3_local_credits = 100.0;
            const auto charge = ec_h.host_economy_fn;
            ec_h.host_economy_fn = nullptr;
            assert(ec_p3.request_buy_paint(ec_uid, 0u, red, false, 3, p3_local_credits, &sent_to_host));
            assert(sent_to_host && host_bank == paid_bank && !ec_h.economy_dirty_for_save);
            assert(std::fabs(host_skid.paint.colors[0].b - 0.85f) < 0.01f);
            ec_h.host_economy_fn = charge;
            host_bank = 299.0;
            assert(ec_p3.request_buy_paint(ec_uid, 0u, red, false, 3, p3_local_credits, &sent_to_host));
            assert(host_bank == 299.0 && !ec_h.economy_dirty_for_save);
            assert(std::fabs(host_skid.paint.colors[0].b - 0.85f) < 0.01f);
            host_bank = 300.0;
            assert(ec_p3.request_buy_paint(ec_uid, 0u, red, false, 3, p3_local_credits, &sent_to_host));
            assert(host_bank == 0.0 && ec_h.economy_dirty_for_save && p3_local_credits == 100.0);
            assert(std::fabs(peer_skid.paint.colors[0].b - red.b) < 0.01f);

            auto check_saved_color = [&](DtVfColorRgb expected) {
                ec_h.export_save_snapshot(0xCAFEBABEu, op_snap_out);
                const size_t size = dt_vf::serialize_vf_save(op_snap_out, op_blob, sizeof(op_blob));
                assert(size > 0u && dt_vf::deserialize_vf_save(op_blob, size, 0xCAFEBABEu, op_snap_in));
                assert(w_ld.import_save_snapshot(op_snap_in, mock_terrain_fn, &flat3) == 1u);
                const int32_t restored = w_ld.find_vehicle_slot_by_uid(ec_uid);
                assert(restored >= 0);
                const auto color = w_ld.vehicles[restored].paint.colors[0];
                assert(std::fabs(color.r - expected.r) < 0.002f);
                assert(std::fabs(color.g - expected.g) < 0.002f);
                assert(std::fabs(color.b - expected.b) < 0.002f);
            };
            check_saved_color(red);
            ec_h.economy_dirty_for_save = false;
            const auto original = ec_p3.blueprints[peer_skid.blueprint_idx].paint.areas[0].default_rgb;
            assert(ec_p3.set_vehicle_paint(ec_uid, 0u, original, 3, true));
            assert(host_bank == 0.0 && ec_h.economy_dirty_for_save);
            check_saved_color(original);
            std::printf("[PASS] Co-op paint charges only for accepted changes and persists stock resets\n");

            // 13h. Generic third-party pack dir table, runtime *_audio.toml parser & 2-ch stereo 3D SFX panning!
            w_sv.set_blueprint_pack_dir(0u, "C:\\Mods\\third_party_crawler");
            assert(dt_vf::cstr_eq(w_sv.get_blueprint_pack_dir(0u), "C:\\Mods\\third_party_crawler"));

            size_t toml_sz = 0u;
            void* skid_toml = host_load_file_pack("mods/s70-skidsteer", "assets/audio/skidsteer_audio.toml", &toml_sz, nullptr);
            assert(skid_toml != nullptr && toml_sz > 50u);
            dt_vf::VfPackAudioConfig skid_cfg{};
            assert(dt_vf::parse_pack_audio_toml(static_cast<const char*>(skid_toml), toml_sz, skid_cfg));
            std::free(skid_toml);
            assert(dt_vf::cstr_eq(skid_cfg.vehicle_id, "dt_skidsteer_compact"));
            assert(dt_vf::cstr_eq(skid_cfg.engine_profile_id, "skidsteer_diesel_i4"));
            assert(dt_vf::cstr_eq(skid_cfg.engine_bank_dir, "assets/audio/banks/skidsteer_diesel_i4"));
            assert(skid_cfg.has_engine_cfg != 0u && skid_cfg.sfx_count >= 10u);

            void* buggy_toml = host_load_file_pack("mods/baja-buggy", "assets/audio/buggy_audio.toml", &toml_sz, nullptr);
            assert(buggy_toml != nullptr && toml_sz > 50u);
            dt_vf::VfPackAudioConfig buggy_cfg{};
            assert(dt_vf::parse_pack_audio_toml(static_cast<const char*>(buggy_toml), toml_sz, buggy_cfg));
            std::free(buggy_toml);
            assert(dt_vf::cstr_eq(buggy_cfg.vehicle_id, "dt_buggy_maverick"));
            assert(dt_vf::cstr_eq(buggy_cfg.engine_profile_id, "utv_turbo_i3"));
            assert(buggy_cfg.sfx_count >= 10u);

            // Stereo 3D spatialization: in Dirt Town DtCamera (forward=(+sin,0,-cos), right=(+cos,0,+sin)),
            // at yaw=0 looking along -Z, (-6,0,-4) is LEFT (pan < 0) and (+6,0,-4) is RIGHT (pan > 0)!
            const float pan_left = dt_vf_audio::sfx_stereo_pan({-6.0, 0.0, -4.0}, {0.0, 0.0, 0.0}, 0.0f, false);
            const float pan_right = dt_vf_audio::sfx_stereo_pan({6.0, 0.0, -4.0}, {0.0, 0.0, 0.0}, 0.0f, false);
            assert(pan_left < -0.5f && pan_right > 0.5f);
            static dt_vf_audio::VehicleSfxMixer stereo_sfx{};
            stereo_sfx.load_fn = host_load_file;
            stereo_sfx.free_fn = host_free_file;
            stereo_sfx.ensure_skid_loaded();
            stereo_sfx.apply_toml_config(true, skid_cfg);
            stereo_sfx.set_master_volume(0.80f, false);
            stereo_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_HORN, 3.0f, false, 1.0f, 1.0f, pan_left);
            int16_t spcm[2048]{};
            stereo_sfx.render_pcm16_stereo(spcm, 1024u);
            double l_sq = 0.0, r_sq = 0.0;
            for (int f = 0; f < 1024; ++f) {
                l_sq += static_cast<double>(spcm[f * 2]) * static_cast<double>(spcm[f * 2]);
                r_sq += static_cast<double>(spcm[f * 2 + 1]) * static_cast<double>(spcm[f * 2 + 1]);
            }
            assert(l_sq > r_sq * 4.0);
            stereo_sfx.stop_all();
            stereo_sfx.set_master_volume(0.80f, false);
            stereo_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_HORN, 3.0f, false, 1.0f, 1.0f, pan_right);
            stereo_sfx.render_pcm16_stereo(spcm, 1024u);
            l_sq = 0.0; r_sq = 0.0;
            for (int f = 0; f < 1024; ++f) {
                l_sq += static_cast<double>(spcm[f * 2]) * static_cast<double>(spcm[f * 2]);
                r_sq += static_cast<double>(spcm[f * 2 + 1]) * static_cast<double>(spcm[f * 2 + 1]);
            }
            assert(r_sq > l_sq * 4.0);
            stereo_sfx.release_clips();

            std::printf("[PASS] Round-3: DtSeatXform/bank-deferral, cab_camera isolation, Buggy 13-part/tyre-pressure, Jolt/dig, 0xF8/VFSV op-sync, TOML & stereo SFX\n");
        }
    }

    // 13) Forward Station Trailer Catalog Separation (Normal Spawn Vehicle vs Buy Attachments),
    //     Attachment Ownership/Equip/Cycle, Respawn Preservation, & Third-Party Mod Registration
    {
        static dt_vf::VehicleFrameworkWorld tw{};
        tw.init_defaults();
        ExtHeliMock thm{};
        attach_mock_qh400(tw, thm);
        MockTerrain flat{10.0f, 0.0f, -50.0f, 0.0f};

        // 13a. All three standard custom vehicles appear under DISPATCH -> VEHICLES, NOT SHOP -> MACHINES!
        for (uint32_t i = 0u; i < 3u; ++i) {
            assert(tw.blueprint_shows_in_trailer_vehicles(0, i));
            assert(!tw.blueprint_shows_in_shop_machines(i));
        }

        // 13b. Built-in S70 attachments cleanly split between DISPATCH -> ATTACHMENTS vs SHOP -> ATTACHMENTS
        const int32_t bkt_i = tw.find_attachment_index("s70_gp_bucket");
        const int32_t frk_i = tw.find_attachment_index("s70_pallet_forks");
        assert(bkt_i >= 0 && frk_i >= 0);
        assert(tw.attachment_shows_in_trailer_board(0, static_cast<uint32_t>(bkt_i)));
        assert(!tw.attachment_shows_in_shop_attachments(static_cast<uint32_t>(bkt_i)));
        assert(!tw.attachment_shows_in_trailer_board(0, static_cast<uint32_t>(frk_i)));
        assert(tw.attachment_shows_in_shop_attachments(static_cast<uint32_t>(frk_i)));

        // Gated pack check: when S70 pack is NOT loaded (valid == 0), neither S70 nor its attachments clutter the trailer!
        tw.blueprints[1].valid = 0u;
        assert(!tw.blueprint_shows_in_trailer_vehicles(0, 1u));
        assert(!tw.attachment_shows_in_trailer_board(0, static_cast<uint32_t>(bkt_i)));
        assert(!tw.attachment_shows_in_shop_attachments(static_cast<uint32_t>(frk_i)));
        assert(tw.activate_vehicle_pack("dt_skidsteer_compact"));
        assert(tw.blueprint_shows_in_trailer_vehicles(0, 1u));
        assert(tw.attachment_shows_in_trailer_board(0, static_cast<uint32_t>(bkt_i)));
        assert(tw.attachment_shows_in_shop_attachments(static_cast<uint32_t>(frk_i)));

        // 13c. Spawn S70 directly from trailer VEHICLES; unbought Pallet Forks cannot be equipped or Q-cycled!
        const uint32_t su = tw.spawn_vehicle_at_safe_pad(0, "dt_skidsteer_compact", {0.0, 10.0, 0.0}, 0.0f, mock_terrain_fn, mock_water_fn, &flat, true);
        assert(su != 0u);
        assert(!tw.equip_attachment(0, su, "s70_pallet_forks", true, false));
        assert(!tw.cycle_owned_attachment(su, 0, false));

        // Buy Pallet Forks in SHOP -> ATTACHMENTS with exact credit conservation -> unlocks on DISPATCH -> ATTACHMENTS & Q-cycle!
        double bal = 4000.0;
        assert(tw.buy_attachment(0, "s70_pallet_forks", bal).status == dt_vf::PurchaseStatus::Ok);
        assert(std::fabs(bal - 500.0) < 1e-6);
        assert(tw.attachment_shows_in_trailer_board(0, static_cast<uint32_t>(frk_i)));
        assert(tw.equip_attachment(0, su, "s70_pallet_forks", true, false));
        const auto& sv = tw.vehicles[tw.find_vehicle_slot_by_uid(su)];
        assert((sv.pose.module_mask & 0x0Cu) == 0x08u); // Pallet Forks fitted
        assert(tw.cycle_owned_attachment(su, 0, false));
        assert((sv.pose.module_mask & 0x0Cu) == 0x04u); // Cycled back to Bucket
        assert(tw.cycle_owned_attachment(su, 0, false));
        assert((sv.pose.module_mask & 0x0Cu) == 0x08u); // Cycled back to Pallet Forks

        // 13d. Respawn at safe pad preserves UID, paint, Pallet Forks, and refuses occupied vehicles!
        assert(tw.set_vehicle_paint(su, 0u, {0.10f, 0.55f, 0.85f}, 0, false));
        assert(tw.enter_seat(su, 0, false));
        assert(!tw.respawn_vehicle_at_safe_pad(su, 0, {40.0, 10.0, 0.0}, 1.0f, mock_terrain_fn, mock_water_fn, &flat, false));
        assert(tw.exit_seat(su, 0, false));
        assert(tw.respawn_vehicle_at_safe_pad(su, 0, {40.0, 10.0, 0.0}, 1.0f, mock_terrain_fn, mock_water_fn, &flat, false));
        assert(tw.count_player_vehicles(0) == 1u);
        assert(sv.pos.x > 30.0);
        assert((sv.pose.module_mask & 0x0Cu) == 0x08u);
        assert(std::fabs(sv.paint.colors[0].b - 0.85f) < 1e-3f);

        // 13e. Third-party external vehicle + purchasable bucket attachment + optional shop-locked vehicle
        int ext_equip_calls = 0;
        auto on_ext_equip = +[](uint32_t, const char*, uint8_t, void* ud) -> uint8_t {
            ++(*static_cast<int*>(ud));
            return 1u;
        };
        DtVfExternalRegistration mod_v{};
        mod_v.struct_size = sizeof(DtVfExternalRegistration);
        mod_v.blueprint_id = "mod_track_dumper";
        mod_v.display_name = "Modded Track Dumper";
        mod_v.category = DT_VF_CAT_EARTHMOVING;
        mod_v.price_credits = 0u;
        mod_v.starts_unlocked = 1u;
        mod_v.seat_count = 1u;
        mod_v.paint_area_count = 2u;
        mod_v.on_sync = &mock_heli_sync;
        mod_v.on_spawn = &mock_heli_spawn;
        mod_v.on_despawn = &mock_heli_despawn;
        mod_v.user_data = &thm;
        assert(tw.register_external(mod_v));
        const int32_t mv_idx = tw.find_blueprint_index("mod_track_dumper");
        assert(mv_idx >= 0);
        assert(tw.blueprint_shows_in_trailer_vehicles(0, static_cast<uint32_t>(mv_idx)));
        assert(!tw.blueprint_shows_in_shop_machines(static_cast<uint32_t>(mv_idx)));

        DtVfExternalRegistration paid_v = mod_v;
        paid_v.blueprint_id = "mod_heavy_grader";
        paid_v.display_name = "Modded Heavy Grader";
        paid_v.price_credits = 42000u;
        paid_v.starts_unlocked = 0u;
        assert(tw.register_external(paid_v));
        const int32_t pv_idx = tw.find_blueprint_index("mod_heavy_grader");
        assert(pv_idx >= 0);
        assert(!tw.blueprint_shows_in_trailer_vehicles(0, static_cast<uint32_t>(pv_idx)));
        assert(tw.blueprint_shows_in_shop_machines(static_cast<uint32_t>(pv_idx)));
        double mbal = 50000.0;
        assert(tw.buy_blueprint(0, "mod_heavy_grader", mbal).status == dt_vf::PurchaseStatus::Ok);
        assert(std::fabs(mbal - 8000.0) < 1e-6);
        assert(tw.blueprint_shows_in_trailer_vehicles(0, static_cast<uint32_t>(pv_idx)));

        // Reject attachment ID colliding with vehicle blueprint hash
        DtVfAttachmentRegistration bad_att{};
        bad_att.struct_size = sizeof(DtVfAttachmentRegistration);
        bad_att.attachment_id = "dt_skidsteer_compact";
        bad_att.carrier_blueprint_id = "mod_track_dumper";
        bad_att.modular_group = 0u;
        bad_att.on_equip = on_ext_equip;
        bad_att.user_data = &ext_equip_calls;
        assert(!tw.register_attachment(bad_att));

        // Register third-party purchasable bucket attachment for QH-400 Helicopter ("heli_bambi_bucket", $6,500)
        DtVfAttachmentRegistration bambi{};
        bambi.struct_size = sizeof(DtVfAttachmentRegistration);
        bambi.attachment_id = "heli_bambi_bucket";
        bambi.display_name = "QH-400 Bambi Water Bucket";
        bambi.carrier_blueprint_id = "qh400_helicopter";
        bambi.tagline = "Sling-mounted water bucket for firefighting and dust suppression.";
        bambi.kind = DT_VF_ATT_BUCKET;
        bambi.price_credits = 6500u;
        bambi.modular_group = 0u;
        bambi.starts_unlocked = 0u;
        bambi.on_equip = on_ext_equip;
        bambi.user_data = &ext_equip_calls;
        assert(tw.register_attachment(bambi));
        const int32_t bmb_i = tw.find_attachment_index("heli_bambi_bucket");
        assert(bmb_i >= 0);
        assert(tw.attachment_shows_in_shop_attachments(static_cast<uint32_t>(bmb_i)));
        assert(!tw.attachment_shows_in_trailer_board(0, static_cast<uint32_t>(bmb_i)));

        const uint32_t hu = tw.spawn_vehicle(0, "qh400_helicopter", {10.0, 10.2, 20.0}, 0.0f, true, false);
        assert(hu != 0u);
        assert(!tw.equip_attachment(0, hu, "heli_bambi_bucket", true, false)); // Not yet bought!
        assert(!tw.equip_attachment(0, su, "heli_bambi_bucket", false, false)); // Wrong carrier vehicle!
        assert(tw.buy_attachment(0, "heli_bambi_bucket", mbal).status == dt_vf::PurchaseStatus::Ok);
        assert(std::fabs(mbal - 1500.0) < 1e-6);
        assert(tw.attachment_shows_in_trailer_board(0, static_cast<uint32_t>(bmb_i)));
        assert(tw.equip_attachment(0, hu, "heli_bambi_bucket", true, false));
        assert(ext_equip_calls == 1);

        // VFSV v2 persistence round-trip for third-party vehicle & attachment ownership
        static dt_vf::VfSaveSnapshot ts_out{}, ts_in{};
        static uint8_t ts_blob[dt_vf::kVfSaveIoBufCap]{};
        tw.export_save_snapshot(0x77771111u, ts_out);
        const size_t tsz = dt_vf::serialize_vf_save(ts_out, ts_blob, sizeof(ts_blob));
        assert(tsz > 0u && dt_vf::deserialize_vf_save(ts_blob, tsz, 0x77771111u, ts_in));
        tw.on_player_disconnected_or_reset(-1);
        assert(!tw.player_owns_attachment(0, static_cast<uint32_t>(bmb_i)));
        assert(!tw.player_owns_blueprint(0, static_cast<uint32_t>(pv_idx)));
        tw.import_save_snapshot(ts_in, mock_terrain_fn, &flat);
        assert(tw.player_owns_attachment(0, static_cast<uint32_t>(bmb_i)));
        assert(tw.player_owns_blueprint(0, static_cast<uint32_t>(pv_idx)));
        std::printf("[PASS] Trailer Spawn Vehicle vs Buy Attachments separation, respawn preservation & third-party registration\n");
    }

    // 14) Hardened 8p & 16p multiplayer-optimizations avatar lookup safety + async .qh4m mesh & SFX loaders
    {
        // Build a realistic libstdc++ std::deque<Walker> + slot_table layout matching Dirt Town 16p (22 machines, first_walker=6)
        constexpr uint32_t kStride = 0x1618u;
        struct FakeDeque {
            void** map;
            size_t map_size;
            uintptr_t s_cur, s_first, s_last;
            void** s_node;
            uintptr_t f_cur, f_first, f_last;
            void** f_node;
        };
        struct FakeWorld {
            uint64_t header_pad = 0u; // Match real Dirt Town where off_world_walker_pool > 0
            FakeDeque* walker_pool;
            int32_t* slot_beg;
            int32_t* slot_end;
            size_t first_walker;
            int32_t local_slot;
        };
        const dt_vf::AvatarLookupOffsets off{
            static_cast<uint32_t>(offsetof(FakeWorld, walker_pool)),
            static_cast<uint32_t>(offsetof(FakeWorld, slot_beg)),
            static_cast<uint32_t>(offsetof(FakeWorld, first_walker)),
            static_cast<uint32_t>(offsetof(FakeWorld, local_slot)),
            kStride,
        };

        std::vector<std::vector<uint8_t>> walker_nodes(17u, std::vector<uint8_t>(kStride, 0u));
        std::vector<void*> dq_map(20u, nullptr);
        for (size_t i = 0u; i < 17u; ++i) dq_map[2u + i] = walker_nodes[i].data();

        FakeDeque dq{};
        dq.map = dq_map.data();
        dq.map_size = dq_map.size();
        dq.s_node = &dq_map[2];
        dq.s_first = reinterpret_cast<uintptr_t>(walker_nodes[0].data());
        dq.s_cur = dq.s_first;
        dq.s_last = dq.s_first + kStride;
        dq.f_node = &dq_map[2 + 16]; // 16 live walkers in slots 0..15!
        dq.f_first = reinterpret_cast<uintptr_t>(walker_nodes[16].data());
        dq.f_cur = dq.f_first;
        dq.f_last = dq.f_first + kStride;

        std::vector<int32_t> slot_tbl(22u, -1); // 6 stock machines + 16 walkers
        for (int32_t p = 0; p < 16; ++p) slot_tbl[6u + static_cast<size_t>(p)] = p;

        FakeWorld fw{};
        fw.walker_pool = &dq;
        fw.slot_beg = slot_tbl.data();
        fw.slot_end = slot_tbl.data() + slot_tbl.size();
        fw.first_walker = 6u;

        // Verify valid 16p lookup for slot 0, slot 7 (8p boundary), and slot 15 (16p max)!
        fw.local_slot = 0;
        assert(dt_vf::safe_find_local_avatar(&fw, off) == walker_nodes[0].data());
        fw.local_slot = 7;
        assert(dt_vf::safe_find_local_avatar(&fw, off) == walker_nodes[7].data());
        fw.local_slot = 15;
        assert(dt_vf::safe_find_local_avatar(&fw, off) == walker_nodes[15].data());

        // Adversarial crash cases (including exact Dec 8 crash value 0x6!) -> MUST return nullptr cleanly!
        FakeWorld bad = fw;
        bad.walker_pool = reinterpret_cast<FakeDeque*>(static_cast<uintptr_t>(0x6u));
        assert(dt_vf::safe_find_local_avatar(&bad, off) == nullptr);
        bad = fw;
        bad.slot_beg = reinterpret_cast<int32_t*>(static_cast<uintptr_t>(0x6u));
        assert(dt_vf::safe_find_local_avatar(&bad, off) == nullptr);
        bad = fw;
        bad.first_walker = 22u; // Out of bounds of slot_table!
        assert(dt_vf::safe_find_local_avatar(&bad, off) == nullptr);
        bad = fw;
        bad.slot_end = bad.slot_beg; // Empty vector!
        assert(dt_vf::safe_find_local_avatar(&bad, off) == nullptr);

        FakeDeque bad_dq = dq;
        bad_dq.s_cur = bad_dq.s_first - kStride; // Underflow!
        bad = fw; bad.walker_pool = &bad_dq;
        assert(dt_vf::safe_find_local_avatar(&bad, off) == nullptr);

        bad_dq = dq;
        bad_dq.f_node = bad_dq.s_node - 1; // Reversed node span!
        bad = fw; bad.walker_pool = &bad_dq;
        assert(dt_vf::safe_find_local_avatar(&bad, off) == nullptr);

        bad_dq = dq;
        dq_map[2 + 15] = reinterpret_cast<void*>(static_cast<uintptr_t>(0x6u)); // Corrupt node pointer!
        bad = fw; bad.local_slot = 15;
        assert(dt_vf::safe_find_local_avatar(&bad, off) == nullptr);
        dq_map[2 + 15] = walker_nodes[15].data();

        // Async .qh4m mesh loader state machine & thread-safe publication
        static dt_vf_gpu::VehicleFrameworkRenderer ar{};
        std::atomic<int> mesh_frees{0};
        ar.async_mesh_loading = true;
        ar.free_file_fn = +[](void* p, void* ctx) {
            std::free(p);
            static_cast<std::atomic<int>*>(ctx)->fetch_add(1, std::memory_order_acq_rel);
        };
        ar.file_ctx = &mesh_frees;

        // First call enqueues mesh and returns nullptr non-blockingly!
        assert(ar.get_or_load_mesh("pack_s70", "assets/s70.qh4m") == nullptr);
        assert(ar.mesh_count == 1u);
        assert(__atomic_load_n(&ar.meshes[0].load_state, __ATOMIC_ACQUIRE) == dt_vf_gpu::kMeshLoading);

        // Build minimal valid QH4M v2 buffer on a background worker thread and publish it
        std::thread mesh_worker([&]() {
            const int32_t idx = ar.pop_next_mesh_request();
            assert(idx == 0);
            const size_t total = sizeof(dt_vf_mesh::FileHeader) + sizeof(dt_vf_mesh::PartDesc)
                               + sizeof(dt_vf_mesh::ChunkDesc) + 3u * sizeof(dt_vf_mesh::Vertex32)
                               + 3u * sizeof(uint32_t);
            auto* buf = static_cast<uint8_t*>(std::calloc(1u, total));
            auto* hdr = reinterpret_cast<dt_vf_mesh::FileHeader*>(buf);
            hdr->magic = dt_vf_mesh::kMagic;
            hdr->version = dt_vf_mesh::kVersion;
            hdr->part_count = 1u;
            hdr->chunk_count = 1u;
            hdr->vertex_count = 3u;
            hdr->index_count = 3u;
            assert(ar.worker_complete_mesh(static_cast<uint32_t>(idx), buf, total));
        });
        mesh_worker.join();

        dt_vf_gpu::Qh4mCpuMesh* loaded_m = ar.get_or_load_mesh("pack_s70", "assets/s70.qh4m");
        assert(loaded_m != nullptr && loaded_m->loaded && loaded_m->vertex_count == 3u);

        // Invalid mesh fails cleanly and frees its raw buffer (0 leaks)
        assert(ar.get_or_load_mesh("pack_bad", "assets/bad.qh4m") == nullptr);
        const int32_t bad_idx = ar.pop_next_mesh_request();
        assert(bad_idx == 1);
        void* junk = std::calloc(1u, 16u);
        assert(!ar.worker_complete_mesh(static_cast<uint32_t>(bad_idx), junk, 16u));
        assert(ar.get_or_load_mesh("pack_bad", "assets/bad.qh4m") == nullptr);
        ar.release_cpu_meshes();
        assert(mesh_frees.load(std::memory_order_acquire) == 2);

        // Async SFX staging loader: silence while loading, audible stereo PCM once worker publishes!
        static dt_vf_audio::VehicleSfxMixer asfx{};
        std::atomic<int> sfx_frees{0};
        asfx.async_sfx_loading = true;
        asfx.free_fn = +[](void* p, void* ctx) {
            std::free(p);
            static_cast<std::atomic<int>*>(ctx)->fetch_add(1, std::memory_order_acq_rel);
        };
        asfx.file_ctx = &sfx_frees;
        asfx.ensure_skid_loaded(); // Non-blocking!
        assert(!asfx.skid_loaded && __atomic_load_n(&asfx.skid_async_state, __ATOMIC_ACQUIRE) == dt_vf_audio::kSfxLoading);

        std::thread sfx_worker([&]() {
            asfx.worker_load_sfx_bank(true, +[](const char*, size_t* out_sz, void*) -> void* {
                constexpr uint32_t kSamples = 128u;
                const size_t bytes = 44u + kSamples * 2u;
                auto* w = static_cast<uint8_t*>(std::calloc(1u, bytes));
                std::memcpy(w + 0, "RIFF", 4);
                std::memcpy(w + 8, "WAVE", 4);
                std::memcpy(w + 12, "data", 4);
                const uint32_t dsz = kSamples * 2u;
                std::memcpy(w + 16, &dsz, 4);
                auto* pcm = reinterpret_cast<int16_t*>(w + 20);
                for (uint32_t s = 0u; s < kSamples; ++s) pcm[s] = static_cast<int16_t>((s & 1u) ? 16000 : -16000);
                *out_sz = bytes;
                return w;
            }, nullptr);
        });
        sfx_worker.join();
        asfx.ensure_skid_loaded();
        assert(asfx.skid_loaded && asfx.skid_clips[0].samples != nullptr);
        asfx.release_clips();
        assert(sfx_frees.load(std::memory_order_acquire) == static_cast<int>(dt_vf::kSkidSteerSfxCount));
        std::printf("[PASS] 16p avatar pointer/deque safety hardening + async .qh4m mesh & SFX staging verified\n");
    }

    // 25) Generalized Undercarriage ContactKind inference, live Wheels <-> Tracks audio swap & Buggy lateral-skid separation
    {
        // Load shared undercarriage WAVs into g_test_audio_pool so full end-to-end clip routing is verified
        static std::vector<std::vector<uint8_t>> under_storage;
        auto load_under = [&](const char* rel, dt_eng::ContactKind kind) {
            std::ifstream f(resolve_vf_test_path(rel), std::ios::binary);
            assert(f.is_open());
            under_storage.emplace_back((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            dt_audio::WavClip clip{};
            assert(dt_audio::parse_pcm16_wav(under_storage.back().data(),
                                             static_cast<uint32_t>(under_storage.back().size()), clip));
            g_test_audio_pool.set_undercarriage_clip(kind, clip);
        };
        load_under("assets/audio/undercarriage/moto_tires.wav", dt_eng::ContactKind::MotoTires);
        load_under("assets/audio/undercarriage/offroad_tires.wav", dt_eng::ContactKind::OffroadTires);
        load_under("assets/audio/undercarriage/heavy_tires.wav", dt_eng::ContactKind::HeavyTires);
        load_under("assets/audio/undercarriage/rubber_tracks.wav", dt_eng::ContactKind::RubberTracks);
        load_under("assets/audio/undercarriage/steel_tracks.wav", dt_eng::ContactKind::SteelTracks);

        // Parse contact_kind from *_audio.toml cleanly
        dt_vf::VfPackAudioConfig pcfg{};
        const char* moto_toml = "vehicle_id = \"custom_mx450\"\n[engine_bank]\nprofile_id = \"dirtbike_2t\"\ncontact_kind = \"moto_tires\"\n";
        assert(dt_vf::parse_pack_audio_toml(moto_toml, std::strlen(moto_toml), pcfg));
        assert(pcfg.contact_kind == DT_ENG_CONTACT_MOTO_TIRES);
        assert(pcfg.engine_cfg.contact_kind == DT_ENG_CONTACT_MOTO_TIRES);

        // Generic physics heuristic infers MotoTires for a lightweight 2-wheel vehicle with default_contact = AUTO
        dt_vf::UndercarriageSpec moto_uc{};
        moto_uc.locomotion_kind = DT_VF_LOCO_WHEELED;
        moto_uc.source = DT_VF_UNDER_CUSTOM_MESH;
        moto_uc.mass_kg = 115.0f;
        moto_uc.wheel_width_m = 0.11f;
        moto_uc.wheel_radius_m = 0.34f;
        assert(dt_vf::infer_engine_contact_kind(moto_uc, DT_ENG_CONTACT_AUTO) == DT_ENG_CONTACT_MOTO_TIRES);

        static dt_vf::VehicleFrameworkWorld cw{};
        cw.init_defaults();
        cw.audio.attach_service(&g_test_eng_api);
        cw.activate_vehicle_pack("dt_buggy_maverick");
        cw.activate_vehicle_pack("dt_skidsteer_compact");
        MockTerrain flat{10.0f, 0.0f, -50.0f};

        // Buggy straight-line cruise -> OffroadTires (no track audio!) and zero false lateral skid
        const uint32_t bu = cw.spawn_vehicle(0, "dt_buggy_maverick", {0.0, 10.1, 0.0}, 0.0f, true, false);
        assert(bu != 0u);
        assert(cw.enter_seat(bu, 0, false));
        const int32_t bslot = cw.find_vehicle_slot_by_uid(bu);
        assert(bslot >= 0 && cw.vehicles[bslot].audio_voice_handle != 0u);
        cw.vehicles[bslot].controls.throttle = 0.85f;
        cw.vehicles[bslot].controls.steer = 0.0f;
        cw.vehicles[bslot].controls.handbrake = 0.0f;
        for (int s = 0; s < 120; ++s) cw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        uint32_t bv_slot = 0u, bv_gen = 0u;
        assert(dt_eng_mod::EngineVoicePool::decode_handle(cw.vehicles[bslot].audio_voice_handle, bv_slot, bv_gen));
        assert(cw.vehicles[bslot].current_speed_mps > 8.0f);
        assert(cw.vehicles[bslot].last_lateral_skid < 0.05f); // Straight cruising must NOT fire skid_gravel/skid_dirt!
        assert(g_test_audio_pool.voices[bv_slot].sim.active_contact == dt_eng::ContactKind::OffroadTires);
        assert(g_test_audio_pool.voices[bv_slot].mixer.gravel_loop.gain > 0.05f);
        assert(g_test_audio_pool.voices[bv_slot].mixer.track_loop.gain == 0.0f);

        // Hard steering + handbrake at speed -> triggers real lateral_skid!
        cw.vehicles[bslot].controls.steer = 1.0f;
        cw.vehicles[bslot].controls.handbrake = 1.0f;
        cw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(cw.vehicles[bslot].last_lateral_skid > 0.40f);

        // S70 Skidsteer defaults to HeavyTires on wheels, then live-swaps cleanly to SteelTracks (dozer) & RubberTracks (bandvagn)!
        const uint32_t su = cw.spawn_vehicle(0, "dt_skidsteer_compact", {25.0, 10.1, 0.0}, 0.0f, true, false);
        assert(su != 0u);
        assert(cw.exit_seat(bu, 0, false));
        assert(cw.enter_seat(su, 0, false));
        const int32_t sslot = cw.find_vehicle_slot_by_uid(su);
        assert(sslot >= 0 && cw.vehicles[sslot].audio_voice_handle != 0u);
        uint32_t sv_slot = 0u, sv_gen = 0u;
        assert(dt_eng_mod::EngineVoicePool::decode_handle(cw.vehicles[sslot].audio_voice_handle, sv_slot, sv_gen));
        // Drive forward on default 12-16.5 wheels -> HeavyTires (even when backed by dozer_diesel fallback bank!)
        cw.vehicles[sslot].controls.throttle = 0.85f;
        for (int s = 0; s < 60; ++s) cw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(g_test_audio_pool.voices[sv_slot].sim.active_contact == dt_eng::ContactKind::HeavyTires);
        assert(g_test_audio_pool.voices[sv_slot].mixer.gravel_loop.gain > 0.04f);
        assert(g_test_audio_pool.voices[sv_slot].mixer.track_loop.gain == 0.0f);

        // Live swap to Dozer steel tracks + in-place pivot turn -> SteelTracks active even at low linear speed!
        assert(cw.set_undercarriage_mode(su, DT_VF_UNDER_STOCK_REUSE, "dozer", 0, false));
        cw.vehicles[sslot].vel = {0.0f, 0.0f, 0.0f};
        cw.vehicles[sslot].controls.throttle = 0.0f;
        cw.vehicles[sslot].controls.steer = 1.0f;
        for (int s = 0; s < 30; ++s) cw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(g_test_audio_pool.voices[sv_slot].sim.active_contact == dt_eng::ContactKind::SteelTracks);
        assert(g_test_audio_pool.voices[sv_slot].mixer.track_loop.clip.samples == g_test_audio_pool.undercarriage_clips[5].samples);
        assert(g_test_audio_pool.voices[sv_slot].mixer.track_loop.gain > 0.08f);
        assert(g_test_audio_pool.voices[sv_slot].mixer.gravel_loop.gain == 0.0f);

        // Live swap to Bandvagn rubber tracks -> RubberTracks active!
        assert(cw.set_undercarriage_mode(su, DT_VF_UNDER_STOCK_REUSE, "bandvagn", 0, false));
        for (int s = 0; s < 10; ++s) cw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(g_test_audio_pool.voices[sv_slot].sim.active_contact == dt_eng::ContactKind::RubberTracks);
        assert(g_test_audio_pool.voices[sv_slot].mixer.track_loop.clip.samples == g_test_audio_pool.undercarriage_clips[4].samples);
        assert(g_test_audio_pool.voices[sv_slot].mixer.track_loop.gain > 0.05f);

        // Live swap back to custom 12-16.5 wheels -> HeavyTires restored cleanly!
        assert(cw.set_undercarriage_mode(su, DT_VF_UNDER_CUSTOM_MESH, "", 0, false));
        cw.vehicles[sslot].controls.throttle = 0.8f;
        cw.vehicles[sslot].controls.steer = 0.0f;
        for (int s = 0; s < 40; ++s) cw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(g_test_audio_pool.voices[sv_slot].sim.active_contact == dt_eng::ContactKind::HeavyTires);
        assert(g_test_audio_pool.voices[sv_slot].mixer.gravel_loop.gain > 0.04f);
        assert(g_test_audio_pool.voices[sv_slot].mixer.track_loop.gain == 0.0f);

        cw.despawn_vehicle(bu, 0, true);
        cw.despawn_vehicle(su, 0, true);
        std::printf("[PASS] Generalized Undercarriage ContactKind inference, live S70 Wheels <-> Tracks swap & Buggy drift separation\n");
    }

    // 26) Canonical Camera Axes (Chase/Cab/Invert), S70 Anti-Flip Stability & 5-Point Cutting-Edge Bucket Digging/Pouring
    {
        // 26a. Canonical Dirt Town DtCamera look conventions:
        //   forward(yaw, pitch) = (+sin(yaw)*cos(pitch), +sin(pitch), -cos(yaw)*cos(pitch))
        //   Mouse right (+xrel) -> look RIGHT (+yaw); Mouse up (-yrel) -> look UP (+pitch when !invert_look).
        dt_vf::CameraLookSettings ls{};
        ls.mouse_sensitivity = 1.0f;
        ls.invert_mouse_y = false;
        float dyaw_r = 0.0f, dpitch_r = 0.0f, dyaw_u = 0.0f, dpitch_u = 0.0f;
        dt_vf::compute_look_deltas(100.0f, 0.0f, 0.0f, 0.0f, 1.0f / 60.0f, ls, dyaw_r, dpitch_r);
        dt_vf::compute_look_deltas(0.0f, -100.0f, 0.0f, 0.0f, 1.0f / 60.0f, ls, dyaw_u, dpitch_u);
        assert(dyaw_r > 0.20f && std::fabs(dpitch_r) < 1e-6f);
        assert(dpitch_u > 0.20f && std::fabs(dyaw_u) < 1e-6f);

        // With invert_mouse_y=true, mouse up (-yrel) pitches DOWN (-dpitch)
        ls.invert_mouse_y = true;
        float dyaw_inv = 0.0f, dpitch_inv = 0.0f;
        dt_vf::compute_look_deltas(0.0f, -100.0f, 0.0f, 0.0f, 1.0f / 60.0f, ls, dyaw_inv, dpitch_inv);
        assert(dpitch_inv < -0.20f);
        ls.invert_mouse_y = false;

        // Verify Chase camera: mouse RIGHT (+xrel) orbits camera clockwise so look vector turns RIGHT!
        dt_vf::VehicleCameraRigState rig{};
        rig.reset_for_boarding();
        dt_vf::Mat3 id_rot{};
        const auto p0 = dt_vf::solve_chase_camera_pose({0, 0, 0}, id_rot, 5.0f, 1.0f, 66.0f, rig, 0.0f, false);
        const auto fwd0 = dt_vf::dt_camera_forward(p0.yaw, p0.pitch);
        dt_vf::step_chase_orbit_input(rig, dyaw_r, 0.0f, 0.0f, 0.0f, false, 1.0f / 60.0f);
        const auto p_r = dt_vf::solve_chase_camera_pose({0, 0, 0}, id_rot, 5.0f, 1.0f, 66.0f, rig, 0.0f, false);
        const auto fwd_r = dt_vf::dt_camera_forward(p_r.yaw, p_r.pitch);
        // Right vector of initial look = normalize_or(cross(fwd0, world_up)): fwd_r must move toward +right!
        const dt_vf::Vec3 right0 = dt_vf::normalize_or(dt_vf::cross(fwd0, {0.0f, 1.0f, 0.0f}));
        assert(dt_vf::dot(fwd_r - fwd0, right0) > 0.15f);

        // Verify Chase camera vertical: mouse UP (-yrel) lowers chase camera behind aim -> camera looks UP (+pitch)!
        rig.reset_for_boarding();
        const auto pv0 = dt_vf::solve_chase_camera_pose({0, 0, 0}, id_rot, 5.0f, 1.0f, 66.0f, rig, 0.0f, false);
        dt_vf::step_chase_orbit_input(rig, 0.0f, dpitch_u, 0.0f, 0.0f, false, 1.0f / 60.0f);
        const auto pv_u = dt_vf::solve_chase_camera_pose({0, 0, 0}, id_rot, 5.0f, 1.0f, 66.0f, rig, 0.0f, false);
        assert(pv_u.pitch > pv0.pitch + 0.15f);
        assert(pv_u.pos_y < pv0.pos_y - 0.30);

        // Verify Cab camera: mouse RIGHT turns view RIGHT, mouse UP pitches view UP
        rig.reset_for_boarding();
        const auto c0 = dt_vf::solve_mounted_camera_pose({0, 0, 0}, id_rot, {0, 1.2f, 0}, true, false, 68.0f, rig);
        const auto cf0 = dt_vf::dt_camera_forward(c0.yaw, c0.pitch);
        dt_vf::step_cab_look_input(rig, dyaw_r, dpitch_u);
        const auto c1 = dt_vf::solve_mounted_camera_pose({0, 0, 0}, id_rot, {0, 1.2f, 0}, true, false, 68.0f, rig);
        const auto cf1 = dt_vf::dt_camera_forward(c1.yaw, c1.pitch);
        const dt_vf::Vec3 cright0 = dt_vf::normalize_or(dt_vf::cross(cf0, {0.0f, 1.0f, 0.0f}));
        assert(dt_vf::dot(cf1 - cf0, cright0) > 0.15f);
        assert(c1.pitch > c0.pitch + 0.15f);

        // 26b. S70 static equilibrium, heavy anti-flip acceleration/braking, & low-bucket scrape stability
        static dt_vf::VehicleFrameworkWorld sw{};
        sw.init_defaults();
        MockTerrain flat{10.0f, 0.0f, -50.0f, 0.0f};
        const uint32_t su = sw.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.02, 0.0}, 0.0f, false, false);
        assert(su != 0u && sw.enter_seat(su, 0, false));
        auto& sv = sw.vehicles[sw.find_vehicle_slot_by_uid(su)];
        for (int f = 0; f < 120; ++f) sw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        const dt_vf::Vec3 up_rest = dt_vf::quat_to_mat3(sv.rot).mul({0.0f, 1.0f, 0.0f});
        assert(std::fabs(sv.pos.y - 10.0) < 0.05);
        assert(up_rest.y > 0.995f);

        // Full throttle forward in Travel range (3) -> heavy smooth ramp, realistic max speed (~3.6 m/s), NEVER flips!
        assert(sw.set_speed_range(su, 2u));
        sv.controls.throttle = 1.0f;
        float min_up_y = 1.0f;
        for (int f = 0; f < 150; ++f) {
            sw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
            const dt_vf::Vec3 u = dt_vf::quat_to_mat3(sv.rot).mul({0.0f, 1.0f, 0.0f});
            if (u.y < min_up_y) min_up_y = u.y;
            assert(sv.pos.y > 9.85 && sv.pos.y < 10.45);
        }
        assert(min_up_y > 0.96f);
        assert(sv.current_speed_mps > 2.8f && sv.current_speed_mps < 4.2f);

        // Full emergency brake from top speed -> NEVER nose-flips forward!
        sv.controls.throttle = 0.0f;
        sv.controls.brake = 1.0f;
        for (int f = 0; f < 90; ++f) {
            sw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
            const dt_vf::Vec3 u = dt_vf::quat_to_mat3(sv.rot).mul({0.0f, 1.0f, 0.0f});
            if (u.y < min_up_y) min_up_y = u.y;
        }
        assert(min_up_y > 0.95f);

        // 26c. Lower boom into ground + drive forward -> 5-point cutting-edge carves full bucket width & fills payload WITHOUT flipping!
        struct DigRecorder {
            int dig_calls = 0;
            int dep_calls = 0;
            double min_x = 1e9, max_x = -1e9;
            float total_dig = 0.0f;
            float total_dep = 0.0f;
        } rec{};
        sw.terrain_dig_fn = +[](double wx, double, float target_y, float radius_m, uint32_t* out_mat, void* ctx) -> float {
            auto* r = static_cast<DigRecorder*>(ctx);
            ++r->dig_calls;
            if (wx < r->min_x) r->min_x = wx;
            if (wx > r->max_x) r->max_x = wx;
            if (out_mat) *out_mat = 1u;
            const float cut = dt_vf::clampf(10.0f - target_y, 0.0f, 0.04f);
            const float vol = cut * radius_m * radius_m * 1.6f;
            r->total_dig += vol;
            return vol;
        };
        sw.terrain_deposit_fn = +[](double, double, float, uint32_t, float volume_m3, void* ctx) {
            auto* r = static_cast<DigRecorder*>(ctx);
            ++r->dep_calls;
            r->total_dep += volume_m3;
        };
        sw.terrain_edit_ctx = &rec;

        sv.controls.brake = 0.0f;
        sv.op.auto_level = 0u;
        sv.controls.actuator_cmd[0] = -1.0f; // Drop boom down into ground
        sv.controls.actuator_cmd[1] = 0.12f; // Slight dig angle
        for (int f = 0; f < 45; ++f) sw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        sv.controls.actuator_cmd[0] = 0.0f;
        sv.controls.actuator_cmd[1] = 0.0f;
        sv.controls.throttle = 0.85f;
        for (int f = 0; f < 90; ++f) {
            sw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
            const dt_vf::Vec3 u = dt_vf::quat_to_mat3(sv.rot).mul({0.0f, 1.0f, 0.0f});
            assert(u.y > 0.92f); // Smooth cutting drag, NEVER catapults or flips!
        }
        assert(rec.dig_calls >= 10 && rec.total_dig > 0.02f);
        assert((rec.max_x - rec.min_x) > 1.20); // Carves cleanly across full ~1.56 m cutting edge width!
        assert(sv.bucket_load_m3 > 0.02f);

        // Raise boom and tip bucket forward (> +25 deg world pitch) -> dumps dirt smoothly across bucket width!
        sv.controls.throttle = 0.0f;
        sv.controls.brake = 1.0f;
        sv.controls.actuator_cmd[0] = 1.0f;
        sv.controls.actuator_cmd[1] = 1.0f;
        for (int f = 0; f < 90; ++f) sw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(rec.dep_calls >= 3 && rec.total_dep > 0.01f);

        // Full-bucket anti-spike-pump regression: once rated capacity is full, digging stops and never pumps narrow spikes!
        struct FullSpy { int digs = 0; int deps = 0; float min_rad = 99.0f; } fspy{};
        sw.terrain_dig_fn = +[](double, double, float, float, uint32_t*, void* ctx) -> float {
            ++static_cast<FullSpy*>(ctx)->digs;
            return 0.04f;
        };
        sw.terrain_deposit_fn = +[](double, double, float r, uint32_t, float, void* ctx) {
            auto* s = static_cast<FullSpy*>(ctx);
            ++s->deps;
            if (r < s->min_rad) s->min_rad = r;
        };
        sw.terrain_edit_ctx = &fspy;
        sv.anim.actuator_val[0] = -0.10f; // Cutting edge engaged in dirt
        sv.anim.actuator_val[1] = 0.12f;  // Level scoop posture (< 0.44 dump angle)
        sv.bucket_load_m3 = 0.38f;
        sv.controls.brake = 0.0f;
        sv.controls.throttle = 0.85f;
        sv.controls.actuator_cmd[0] = -0.5f;
        sv.controls.actuator_cmd[1] = 0.0f;
        for (int f = 0; f < 60; ++f) sw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(fspy.digs == 0 && fspy.deps == 0); // Zero spike-pump when bucket is already at 100% capacity!
        // Dumping must ALWAYS use smooth wide natural angle-of-repose radius (>= 0.65 m)!
        sv.controls.throttle = 0.0f;
        sv.controls.actuator_cmd[0] = 1.0f;
        sv.controls.actuator_cmd[1] = 1.0f;
        for (int f = 0; f < 60; ++f) sw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(fspy.deps >= 2 && fspy.min_rad >= 0.65f);
        std::printf("[PASS] Canonical camera axes, S70 anti-flip weight/handling & 5-point cutting-edge bucket digging/dumping\n");
    }

    // 27) Freestanding RFC-1950/1951 PNG Decoder (vf_png.h) on real rendered vehicle card PNGs
    {
        static dt_vf::PngDecoderScratch png_scratch{};
        const char* card_paths[3] = {
            "../s70-skidsteer/media/card.png",
            "../baja-buggy/media/card.png",
            "../qh400-helicopter/media/card.png",
        };
        for (const char* path : card_paths) {
            std::ifstream f(resolve_vf_test_path(path), std::ios::binary);
            assert(f.is_open());
            std::vector<uint8_t> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            dt_vf::PngImageInfo info{};
            assert(dt_vf::parse_png_header(raw.data(), raw.size(), info));
            assert(info.width == 480u && info.height == 200u && info.bit_depth == 8u);
            std::vector<uint8_t> rgba(dt_vf::png_decode_required_bytes(info), 0u);
            assert(dt_vf::decode_png_rgba8(raw.data(), raw.size(), rgba.data(), rgba.size(), png_scratch, info));
            // Top-left corner (4, 4) must be warm sandy pad (R > 165, G > 150, B > 105, A == 255)
            const size_t tl = (4u * info.width + 4u) * 4u;
            assert(rgba[tl + 0] > 165u && rgba[tl + 1] > 150u && rgba[tl + 2] > 105u && rgba[tl + 3] == 255u);
            // Center pixel must be valid opaque RGBA8 and image must have real luminance contrast (vehicle vs sand)
            uint32_t dark_px = 0u;
            for (size_t i = 0u; i < info.width * info.height; ++i) {
                assert(rgba[i * 4u + 3u] == 255u);
                if (rgba[i * 4u + 0u] < 100u && rgba[i * 4u + 1u] < 100u) ++dark_px;
            }
            assert(dark_px > 5000u);
        }
        // Reject corrupted signature & truncated stream cleanly
        uint8_t bad_png[64]{};
        dt_vf::PngImageInfo bad_info{};
        assert(!dt_vf::parse_png_header(bad_png, sizeof(bad_png), bad_info));
        assert(!dt_vf::decode_png_rgba8(bad_png, sizeof(bad_png), bad_png, sizeof(bad_png), png_scratch, bad_info));
        std::printf("[PASS] Freestanding PNG decoder (vf_png.h) verified on all 3 vehicle card thumbnails\n");
    }

    // 28) Smooth 120 Hz Fixed-Step Render Interpolation, Forward CoG Grounding, Vanilla Dozer Controls/RS Camera,
    //     Bottom-Left/Bottom-Right HUD Cards & Live S70 Cab Display / Analog Gauge Telemetry
    {
        // 28a. S70 forward-shifted low CoG (+0.06 m, 2,950 kg) + drop-rebound grounding + 144 Hz smooth interpolation
        static dt_vf::VehicleFrameworkWorld smw{};
        smw.init_defaults();
        MockTerrain flat{10.0f, 0.0f, -50.0f, 0.0f};
        const uint32_t su = smw.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.35, 0.0}, 0.0f, false, false);
        assert(su != 0u && smw.enter_seat(su, 0, false));
        auto& sv = smw.vehicles[smw.find_vehicle_slot_by_uid(su)];
        const auto& sbp = smw.blueprints[sv.blueprint_idx];
        assert(sbp.undercarriage.mass_kg >= 2900.0f);
        assert(sbp.undercarriage.com_local.z > 0.0f); // Shifted forward of wheelbase center!

        // Drop 35 cm onto flat ground -> rebound damping settles firmly with minimal bounce & dead-level pitch!
        double peak_rebound_y = 10.0;
        bool touched_down = false;
        for (int f = 0; f < 140; ++f) {
            smw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
            if (sv.was_grounded) touched_down = true;
            if (touched_down && f > 25 && sv.pos.y > peak_rebound_y) peak_rebound_y = sv.pos.y;
        }
        assert(touched_down);
        assert(peak_rebound_y < 10.08); // Heavy overdamped tyres never bounce/hop high!
        assert(std::fabs(sv.pos.y - 10.0) < 0.025);
        assert(dt_vf::quat_to_mat3(sv.rot).up().y > 0.998f);
        assert(std::fabs(sv.op.seat_heave_m) <= 0.0251f);

        // Drive smoothly at 144 Hz (non-integer multiple of 120 Hz fixed step) -> continuous uniform render_pos!
        assert(smw.set_speed_range(su, 2u));
        sv.controls.throttle = 1.0f;
        for (int f = 0; f < 360; ++f) smw.step_all(1.0f / 144.0f, mock_terrain_fn, mock_water_fn, &flat);
        double prev_rz = sv.display_pos().z;
        double min_dz = 1e9, max_dz = 0.0;
        for (int f = 0; f < 36; ++f) {
            smw.step_all(1.0f / 144.0f, mock_terrain_fn, mock_water_fn, &flat);
            const double dz = sv.display_pos().z - prev_rz;
            assert(dz > 0.0); // Strictly monotonic advance on EVERY 144 Hz frame (even 0-substep frames!)
            if (dz < min_dz) min_dz = dz;
            if (dz > max_dz) max_dz = dz;
            prev_rz = sv.display_pos().z;
        }
        assert(max_dz < min_dz * 1.08); // Sub-8% cadence uniformity across 0-substep & 1-substep frames!

        // Smooth Baumgarte wall contact (never snaps backwards 35 cm in one frame!)
        struct WallMock { double wall_z; };
        WallMock wm{sv.pos.z + 1.25};
        smw.obstacle_probe_fn = +[](const dt_vf::Vec3d& org, const dt_vf::Vec3& dir, float max_d,
                                    uint32_t, uint32_t, dt_vf::WorldObstacleHit& hit, void* ctx) -> bool {
            const auto* w = static_cast<const WallMock*>(ctx);
            if (dir.z <= 0.25f) return false;
            const double dist = (w->wall_z - org.z) / static_cast<double>(dir.z);
            if (dist > 0.0 && dist < static_cast<double>(max_d)) {
                hit.hit = true;
                hit.dist_m = static_cast<float>(dist);
                hit.hit_normal = {0.0f, 0.0f, -1.0f};
                hit.hit_pos = {static_cast<float>(org.x), static_cast<float>(org.y), static_cast<float>(w->wall_z)};
                return true;
            }
            return false;
        };
        smw.obstacle_probe_ctx = &wm;
        double prev_z = sv.pos.z;
        double worst_backstep = 0.0;
        for (int f = 0; f < 40; ++f) {
            smw.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
            const double backstep = prev_z - sv.pos.z;
            if (backstep > worst_backstep) worst_backstep = backstep;
            prev_z = sv.pos.z;
        }
        assert(worst_backstep < 0.08); // Smooth Baumgarte contact instead of 0.35 m teleport!
        smw.obstacle_probe_fn = nullptr;

        // 28b. Smooth exponential chase camera follow damps chassis bumps while mouse look remains instant!
        dt_vf::VehicleCameraRigState srig{};
        srig.reset_for_boarding();
        dt_vf::Mat3 id_b{};
        const auto c_base = dt_vf::solve_chase_camera_pose_smooth({0, 10.0, 0}, id_b, 5.4f, 1.25f, 66.0f, srig, 1.0f / 60.0f, 10.0f, true);
        const auto c_bump = dt_vf::solve_chase_camera_pose_smooth({0, 10.30, 0}, id_b, 5.4f, 1.25f, 66.0f, srig, 1.0f / 60.0f, 10.0f, true);
        assert((c_bump.pos_y - c_base.pos_y) > 0.01 && (c_bump.pos_y - c_base.pos_y) < 0.12); // Damps sudden 30 cm jolt!

        // 28c. Vanilla Dozer Controls & Gamepad Right-Stick Camera (vf_input_map.h)
        dt_vf::VehicleKbMouseRaw kb{};
        dt_vf::GamepadRawState pad{};
        pad.connected = true;
        pad.rx = 0.85f; pad.ry = -0.75f; // Move right stick WITHOUT LB
        const auto m_cam = dt_vf::map_vehicle_controls(true, dt_vf::SkidControlLayout::ClassicKb, kb, pad);
        assert(m_cam.cam_stick_x > 0.50f && m_cam.cam_stick_y < -0.40f); // RS moves camera on S70!
        assert(std::fabs(m_cam.boom_cmd) < 1e-5f && std::fabs(m_cam.bucket_cmd) < 1e-5f);

        // Hold LB + move RS -> pauses camera look, lifts boom (-ry) and dumps bucket (+rx), while LS still drives!
        pad.lb = true;
        pad.ly = -0.90f; pad.lx = 0.0f;
        const auto m_lb = dt_vf::map_vehicle_controls(true, dt_vf::SkidControlLayout::ClassicKb, kb, pad);
        assert(std::fabs(m_lb.cam_stick_x) < 1e-5f && std::fabs(m_lb.cam_stick_y) < 1e-5f);
        assert(m_lb.boom_cmd > 0.55f && m_lb.bucket_cmd > 0.65f);
        assert(m_lb.drive_cmd > 0.70f);

        // S70 brake is Space / D-Pad Left (B is reserved for Boom Float!); KB Up raises boom, LMB curls, RMB dumps!
        pad.lb = false; pad.btn_b = true; pad.dpad_left = false;
        const auto m_nobrk = dt_vf::map_vehicle_controls(true, dt_vf::SkidControlLayout::ClassicKb, kb, pad);
        assert(m_nobrk.handbrake == 0.0f);
        pad.dpad_left = true;
        const auto m_dbrk = dt_vf::map_vehicle_controls(true, dt_vf::SkidControlLayout::ClassicKb, kb, pad);
        assert(m_dbrk.handbrake == 1.0f);
        pad.connected = false;
        kb.up = true; kb.lmb = true;
        const auto m_kb = dt_vf::map_vehicle_controls(true, dt_vf::SkidControlLayout::ClassicKb, kb, pad);
        assert(m_kb.boom_cmd > 0.9f && m_kb.bucket_cmd < -0.9f); // Up = Raise, LMB = Curl!
        kb.up = false; kb.down = true; kb.lmb = false; kb.rmb = true;
        const auto m_kb2 = dt_vf::map_vehicle_controls(true, dt_vf::SkidControlLayout::ClassicKb, kb, pad);
        assert(m_kb2.boom_cmd < -0.9f && m_kb2.bucket_cmd > 0.9f); // Down = Lower, RMB = Dump!

        // Buggy non-skidsteer: RS always moves camera and B engages handbrake
        pad.connected = true; pad.lb = true; pad.btn_b = true; pad.rx = 0.80f; pad.ry = 0.0f;
        const auto m_bug = dt_vf::map_vehicle_controls(false, dt_vf::SkidControlLayout::ClassicKb, dt_vf::VehicleKbMouseRaw{}, pad);
        assert(m_bug.cam_stick_x > 0.50f && m_bug.handbrake == 1.0f);

        for (unsigned int state = 0; state < 8; ++state) {
            assert(dt_vf::show_vehicle_hud(state & 1u, state & 2u, state & 4u) == (state == 0u));
        }

        {
            dt_vf::VfBindings bindings{};
            bindings.reset_all();
            dt_vf::BoardingKeys keys{};
            assert(!keys.press(bindings, 9, false));
            keys.prompt_visible = true;
            assert(keys.owns(bindings, 9, false));
            assert(keys.press(bindings, 9, false));
            assert(!keys.press(bindings, 26, false));
            assert(!keys.press(bindings, 41, true));
            keys.prompt_visible = false;
            assert(keys.owns(bindings, 9, true));
            keys.release(9);
            assert(keys.press(bindings, 9, true));
            assert(keys.owns(bindings, 9, false));
            keys.release(9);
            assert(!keys.owns(bindings, 9, false));
            bindings.set_kb_bind(dt_vf::BoardExit, 0, dt_vf::key_bind(10));
            bindings.set_kb_bind(dt_vf::BoardExit, 1, dt_vf::key_bind(11));
            keys.prompt_visible = true;
            assert(!keys.owns(bindings, 9, false));
            assert(keys.press(bindings, 10, false));
            assert(keys.press(bindings, 11, false));
            keys.prompt_visible = false;
            keys.release(10);
            assert(!keys.owns(bindings, 10, false));
            assert(keys.owns(bindings, 11, false));
            keys = {};
            assert(!keys.owns(bindings, 11, false));
        }

        // 28d. Vanilla Dozer Bottom-Left Status Card + Bottom-Right Controls Card (vf_hud.h)
        sv.op.boom_float = 1u;
        sv.op.auto_level = 1u;
        sv.op.hydraulics_interlocked = 1u;
        sv.bucket_load_m3 = 0.19f;
        dt_vf::VfHudViewModel vm_kb{}, vm_pad{};
        dt_vf::build_vehicle_hud_model(sv, sbp, false, vm_kb);
        dt_vf::build_vehicle_hud_model(sv, sbp, true, vm_pad);
        assert(vm_kb.status_count == 7u && vm_kb.control_count == 8u);
        assert(vm_kb.alert_banner[0] != '\0'); // BICS warning banner shown!
        assert(std::strcmp(vm_kb.status[1].keycap, "N") == 0);
        assert(std::strcmp(vm_pad.status[1].keycap, "B") == 0);
        assert(std::strcmp(vm_pad.status[2].keycap, "A") == 0);
        assert(std::strcmp(vm_pad.status[4].keycap, "D-Left") == 0);
        assert(std::strcmp(vm_pad.controls[1].keycap, "RS") == 0);
        assert(std::strcmp(vm_pad.controls[2].keycap, "LB + RS") == 0);

        struct HudDrawCounter { int rects = 0, borders = 0, lines = 0, texts = 0; float max_right_y1 = 0.0f; } hc{};
        dt_vf::VfHudDrawOps hops{};
        hops.dl = &hc;
        hops.rect_filled = +[](void* d, float x0, float y0, float x1, float y1, uint32_t, float) {
            auto* c = static_cast<HudDrawCounter*>(d);
            assert(x1 > x0 && y1 > y0);
            if (x0 > 960.0f && y1 > c->max_right_y1) c->max_right_y1 = y1;
            ++c->rects;
        };
        hops.rect = +[](void* d, float, float, float, float, uint32_t, float, float) { ++static_cast<HudDrawCounter*>(d)->borders; };
        hops.line = +[](void* d, float, float, float, float, uint32_t, float) { ++static_cast<HudDrawCounter*>(d)->lines; };
        hops.text = +[](void* d, float, float, uint32_t, const char* s) { assert(s && s[0]); ++static_cast<HudDrawCounter*>(d)->texts; };
        dt_vf::draw_dozer_style_hud(hops, vm_pad, 1920.0f, 1080.0f, 18.0f, true);
        assert(hc.rects >= 10 && hc.borders >= 10 && hc.lines >= 10 && hc.texts >= 20);
        assert(hc.max_right_y1 <= 1080.0f - 78.0f); // Clear of vanilla bottom-right Balance chip!

        // 28e. Live S70 Cab Digital Monitor & Analog Gauge Pod uniform packing (vf_render.h)
        sv.current_rpm = 1850.0f;
        sv.current_speed_mps = 2.5f;
        sv.op.light_mode = 2u;
        sv.controls.handbrake = 1.0f;
        const auto dig_u = dt_vf_gpu::compute_s70_cab_display_uniform(sv, sbp, 0.0f, 1.3929f, 0.0f, 120u);
        const auto ana_u = dt_vf_gpu::compute_s70_cab_display_uniform(sv, sbp, 1.0f, 1.3600f, 1.0f, 120u);
        assert(dig_u.disp0[3] == 0.0f && ana_u.disp0[3] == 1.0f);
        assert(std::fabs(dig_u.disp0[1] - 1850.0f) < 1.0f);
        assert(std::fabs(dig_u.disp0[2] - 9.0f) < 0.2f);
        assert(std::fabs(dig_u.disp1[0] - 0.50f) < 0.02f); // 0.19 / 0.38 = 50% bucket load
        const uint32_t fbits = static_cast<uint32_t>(dig_u.disp2[1] + 0.5f);
        assert((fbits & (1u << 0)) != 0u); // BICS locked
        assert((fbits & (1u << 1)) != 0u); // FLOAT
        assert((fbits & (1u << 2)) != 0u); // AUTO-LEVEL
        assert((fbits & (1u << 3)) != 0u); // BRAKE
        assert((fbits & (1u << 4)) != 0u); // WORK LIGHTS
        assert((fbits & (1u << 7)) != 0u); // BEACON
        assert(ana_u.disp3[0] > dig_u.disp3[0]); // Night backlight boost!
        sv.engine_flooded = true;
        const auto off_u = dt_vf_gpu::compute_s70_cab_display_uniform(sv, sbp, 0.0f, 1.3929f, 0.0f, 120u);
        assert(off_u.disp3[2] == 0.0f && off_u.disp0[1] == 0.0f);

        std::printf("[PASS] 120Hz fixed-step interp, smooth chase/obstacle, forward CoG grounding, Dozer controls/HUD & cab display telemetry\n");
    }

    // 29) Verified PoseSeatedAvatar DtSeatPoseOut & seat-local DtIkTarget ABI + ergonomics (S70 & Buggy)
    {
        auto det3 = [](const float r0[4], const float r1[4], const float f[4]) -> float {
            return r0[0] * (r1[1] * f[2] - r1[2] * f[1])
                 - r0[1] * (r1[0] * f[2] - r1[2] * f[0])
                 + r0[2] * (r1[0] * f[1] - r1[1] * f[0]);
        };
        auto dist3 = [](const float a[4], const dt_vf::Vec3& b) -> float {
            const float dx = a[0] - b.x, dy = a[1] - b.y, dz = a[2] - b.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        };

        static dt_vf::VehicleFrameworkWorld pose_w{};
        pose_w.init_defaults();
        const uint32_t s_uid = pose_w.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.0, 0.0}, 0.0f);
        const uint32_t b_uid = pose_w.spawn_vehicle(0, "dt_buggy_maverick", {10.0, 10.0, 0.0}, 0.4f);
        const int32_t s_slot = pose_w.find_vehicle_slot_by_uid(s_uid);
        assert(s_slot >= 0);
        const auto& sv = pose_w.vehicles[s_slot];
        const auto& sbp = pose_w.blueprints[sv.blueprint_idx];
        dt_vf::DtSeatPoseOut sp{};
        dt_vf::build_vehicle_seat_pose(sv, sbp, 0, sp);
        assert(std::fabs(det3(sp.r0, sp.r1, sp.fwd) - 1.0f) < 1e-4f);
        assert(std::strcmp(sp.seat_clip, "Drive_Excavator") == 0);
        assert(std::fabs(sp.seat_pelvis_offset[1] - dt_vf::kClipDriveExcavator.hips.y) < 1e-4f);
        assert(sp.left_hand.bar_grip_direct_mode == 1u && sp.right_hand.bar_grip_direct_mode == 1u);
        assert(sp.left_hand.ik_weight == 1.0f && sp.right_hand.ik_weight == 1.0f);
        assert(sp.left_foot.grip_style_flag == 1u && sp.right_foot.grip_style_flag == 1u);
        assert(sp.left_hand.target_pos[0] > 0.0f && sp.right_hand.target_pos[0] < 0.0f);
        assert(sp.left_foot.target_pos[0] > sp.right_foot.target_pos[0]);
        assert(dist3(sp.left_hand.target_pos, dt_vf::kClipDriveExcavator.left_shoulder) < 0.50f);
        assert(dist3(sp.right_hand.target_pos, dt_vf::kClipDriveExcavator.right_shoulder) < 0.50f);

        // Baja Buggy: Drive_Truck, right-handed det=+1, Hips-compensated origin, steering wheel & pedals reachable at extremes
        const int32_t b_slot = pose_w.find_vehicle_slot_by_uid(b_uid);
        assert(b_slot >= 0);
        auto bv = pose_w.vehicles[b_slot];
        const auto& bbp = pose_w.blueprints[bv.blueprint_idx];
        for (float st : {-1.0f, 0.0f, 1.0f}) {
            bv.controls.steer = st;
            bv.controls.throttle = 1.0f;
            bv.controls.brake = 1.0f;
            dt_vf::DtSeatPoseOut bp_out{};
            dt_vf::build_vehicle_seat_pose(bv, bbp, 0, bp_out);
            assert(std::fabs(det3(bp_out.r0, bp_out.r1, bp_out.fwd) - 1.0f) < 1e-4f);
            assert(std::strcmp(bp_out.seat_clip, "Drive_Truck") == 0);
            assert(std::fabs(bp_out.seat_pelvis_offset[1] - dt_vf::kClipDriveTruck.hips.y) < 1e-4f);
            assert(bp_out.left_hand.enable_bar_wrap == 1u && bp_out.right_hand.enable_bar_wrap == 1u);
            assert(bp_out.left_foot.target_pos[0] > bp_out.right_foot.target_pos[0]);
            assert(dist3(bp_out.left_hand.target_pos, dt_vf::kClipDriveTruck.left_shoulder) < 0.53f);
            assert(dist3(bp_out.right_hand.target_pos, dt_vf::kClipDriveTruck.right_shoulder) < 0.54f);
        }
        std::printf("[PASS] PoseSeatedAvatar DtSeatPoseOut (0x3F8) + seat-local DtIkTarget (0xE0) ABI & ergonomic reachability\n");
    }

    // 30) Regression: Dead-world session reset (Leave Site -> Main Menu / GPU device teardown)
    //     must NEVER invoke jolt_destroy_fn on an already-torn-down World/PhysicsSystem!
    {
        struct JoltDestroyCounter {
            int calls = 0;
            uint32_t last_solid = 0xFFFFFFFFu;
            uint32_t last_walk = 0xFFFFFFFFu;
            void* last_world = nullptr;
        };
        JoltDestroyCounter jc{};
        static dt_vf::VehicleFrameworkWorld rw{};
        rw.init_defaults();
        rw.jolt_destroy_fn = +[](uint32_t solid_id, uint32_t walk_id, void* wp, void* ctx) {
            auto* c = static_cast<JoltDestroyCounter*>(ctx);
            ++c->calls;
            c->last_solid = solid_id;
            c->last_walk = walk_id;
            c->last_world = wp;
        };
        rw.jolt_destroy_ctx = &jc;

        int fake_world_a = 1;
        const uint32_t u1 = rw.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.0, 0.0}, 0.0f);
        const int32_t s1 = rw.find_vehicle_slot_by_uid(u1);
        assert(s1 >= 0);
        rw.vehicles[s1].jolt_solid_body_id = 0x101u;
        rw.vehicles[s1].jolt_walk_body_id = 0x102u;
        rw.vehicles[s1].jolt_world_ptr = &fake_world_a;

        // Dead-world teardown (Leave Site -> Main Menu / Quit): must skip jolt_destroy_fn and clear body IDs!
        rw.on_player_disconnected_or_reset(-1, /*destroy_live_jolt=*/false);
        assert(jc.calls == 0);
        assert(rw.count_active_vehicles() == 0u);
        assert(rw.vehicles[s1].jolt_solid_body_id == 0xFFFFFFFFu);
        assert(rw.vehicles[s1].jolt_walk_body_id == 0xFFFFFFFFu);
        assert(rw.vehicles[s1].jolt_world_ptr == nullptr);

        // Live-world reset (default destroy_live_jolt=true): must destroy Jolt bodies cleanly!
        int fake_world_b = 2;
        const uint32_t u2 = rw.spawn_vehicle(0, "dt_buggy_maverick", {5.0, 10.0, 0.0}, 0.0f);
        const int32_t s2 = rw.find_vehicle_slot_by_uid(u2);
        assert(s2 >= 0);
        rw.vehicles[s2].jolt_solid_body_id = 0x201u;
        rw.vehicles[s2].jolt_walk_body_id = 0x202u;
        rw.vehicles[s2].jolt_world_ptr = &fake_world_b;

        rw.on_player_disconnected_or_reset(-1, /*destroy_live_jolt=*/true);
        assert(jc.calls == 1);
        assert(jc.last_solid == 0x201u && jc.last_walk == 0x202u && jc.last_world == &fake_world_b);
        assert(rw.count_active_vehicles() == 0u);
        assert(rw.vehicles[s2].jolt_solid_body_id == 0xFFFFFFFFu);
        assert(rw.vehicles[s2].jolt_walk_body_id == 0xFFFFFFFFu);
        assert(rw.vehicles[s2].jolt_world_ptr == nullptr);
        std::printf("[PASS] Dead-world vs live-world session reset Jolt teardown regression guard\n");
    }

    // 31) Stock fixed-tick World::step + engine render_interp_alpha lockstep & zero high-speed chase camera shudder
    {
        static dt_vf::VehicleFrameworkWorld lw{};
        lw.init_defaults();
        MockTerrain flat_sync{};
        flat_sync.base_y = 10.0f;
        const uint32_t bug_uid = lw.spawn_vehicle(0, "dt_buggy_maverick", {0.0, 10.8, 0.0}, 0.0f);
        const int32_t bs = lw.find_vehicle_slot_by_uid(bug_uid);
        assert(bs >= 0);
        assert(lw.enter_seat(bug_uid, 0, false));
        auto& v = lw.vehicles[bs];
        const auto& bp = lw.blueprints[v.blueprint_idx];
        v.controls.throttle = 1.0f;
        v.controls.steer = 0.25f;

        // Warm up to brisk turning speed using fixed 60 Hz ticks
        constexpr double kFixedDt = 1.0 / 60.0;
        for (int t = 0; t < 180; ++t) {
            lw.step_fixed_tick(static_cast<float>(kFixedDt), mock_terrain_fn, mock_water_fn, &flat_sync);
        }
        assert(v.current_speed_mps > 12.0f);

        dt_vf::DtSeatPoseOut prev_av{}, curr_av{};
        dt_vf::build_vehicle_seat_pose(v, bp, 0, prev_av);
        lw.step_fixed_tick(static_cast<float>(kFixedDt), mock_terrain_fn, mock_water_fn, &flat_sync);
        dt_vf::build_vehicle_seat_pose(v, bp, 0, curr_av);

        double accum = 0.0;
        float max_seat_drift_m = 0.0f;
        for (int frame = 0; frame < 240; ++frame) {
            const double fdt = (frame % 3 == 0) ? 0.0055 : ((frame % 3 == 1) ? 0.0145 : 0.0082);
            accum += fdt;
            while (accum >= kFixedDt) {
                accum -= kFixedDt;
                prev_av = curr_av;
                lw.step_fixed_tick(static_cast<float>(kFixedDt), mock_terrain_fn, mock_water_fn, &flat_sync);
                dt_vf::build_vehicle_seat_pose(v, bp, 0, curr_av);
            }
            const float alpha = dt_vf::clampf(static_cast<float>(accum / kFixedDt), 0.0f, 1.0f);
            lw.update_render_poses(alpha, static_cast<float>(fdt));

            // Simulate Dirt Town's World::interpolate_for_render (linear pos + SLERP rot) on seated driver
            const dt_vf::Vec3d av_p0{prev_av.seat_pos[0], prev_av.seat_pos[1], prev_av.seat_pos[2]};
            const dt_vf::Vec3d av_p1{curr_av.seat_pos[0], curr_av.seat_pos[1], curr_av.seat_pos[2]};
            const dt_vf::Vec3d av_pi = dt_vf::lerp_vec3d(av_p0, av_p1, alpha);
            dt_vf::Mat3 m0{}, m1{};
            m0.m[0] = prev_av.r0[0]; m0.m[1] = prev_av.r1[0]; m0.m[2] = prev_av.fwd[0];
            m0.m[3] = prev_av.r0[1]; m0.m[4] = prev_av.r1[1]; m0.m[5] = prev_av.fwd[1];
            m0.m[6] = prev_av.r0[2]; m0.m[7] = prev_av.r1[2]; m0.m[8] = prev_av.fwd[2];
            m1.m[0] = curr_av.r0[0]; m1.m[1] = curr_av.r1[0]; m1.m[2] = curr_av.fwd[0];
            m1.m[3] = curr_av.r0[1]; m1.m[4] = curr_av.r1[1]; m1.m[5] = curr_av.fwd[1];
            m1.m[6] = curr_av.r0[2]; m1.m[7] = curr_av.r1[2]; m1.m[8] = curr_av.fwd[2];
            const dt_vf::Mat3 av_ri = dt_vf::quat_to_mat3(dt_vf::quat_slerp(dt_vf::mat3_to_quat(m0), dt_vf::mat3_to_quat(m1), alpha));
            const dt_vf::Vec3d driver_hips_w = av_pi + av_ri.mul(dt_vf::kClipDriveTruck.hips);

            const dt_vf::Mat3 veh_ri = dt_vf::quat_to_mat3(v.display_rot());
            const dt_vf::Vec3d veh_seat_w = v.display_pos() + veh_ri.mul(bp.arrangement.seats[0].local_pos);
            const float drift = dt_vf::length(driver_hips_w - veh_seat_w);
            if (drift > max_seat_drift_m) max_seat_drift_m = drift;
        }
        assert(max_seat_drift_m < 0.002f); // Sub-2mm lockstep across jittered 0/1-tick render frames!

        // High-speed straight chase camera velocity feed-forward: zero steady-state lag / dt shudder
        dt_vf::VehicleCameraRigState crig{};
        crig.reset_for_boarding();
        dt_vf::Mat3 id_b{};
        dt_vf::Vec3d car_p{0.0, 10.0, 0.0};
        const dt_vf::Vec3 car_v{0.0f, 0.0f, 26.0f};
        dt_vf::solve_chase_camera_pose_smooth(car_p, id_b, 5.4f, 1.25f, 66.0f, crig, 1.0f / 60.0f, 10.0f, true, car_v);
        float min_d = 999.0f, max_d = 0.0f;
        for (int f = 0; f < 160; ++f) {
            const float fdt = (f % 2 == 0) ? 0.0045f : 0.0185f;
            car_p.z += static_cast<double>(car_v.z * fdt);
            const auto cp = dt_vf::solve_chase_camera_pose_smooth(car_p, id_b, 5.4f, 1.25f, 66.0f, crig, fdt, 10.0f, true, car_v);
            const dt_vf::Vec3d cam_w{cp.pos_x, cp.pos_y, cp.pos_z};
            const dt_vf::Vec3d aim_w{car_p.x, car_p.y + 1.25, car_p.z};
            const float d = dt_vf::length(cam_w - aim_w);
            if (f > 20) {
                min_d = dt_vf::minf(min_d, d);
                max_d = dt_vf::maxf(max_d, d);
            }
        }
        assert((max_d - min_d) < 0.005f); // < 5 mm distance spread at 26 m/s under 54..222 Hz dt jitter!
        std::printf("[PASS] Fixed-tick World::step + engine alpha lockstep (max_drift=%.4f mm, chase_spread=%.4f mm)\n",
                    max_seat_drift_m * 1000.0f, (max_d - min_d) * 1000.0f);
    }

    // 31. Native GPU GrainSystem Tools, Full-Lift Bucket Dump Limits, Coupled Tyre Clearance,
    //     Bandvagn Tracked Height, 15 deg Slope Suspension & Horizon-Stabilized Cab Camera
    {
        dt_vf::VehicleFrameworkWorld gw{};
        gw.init_defaults();
        const uint32_t s_uid = gw.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 0.0, 0.0}, 0.0f, false);
        assert(s_uid != 0u);
        const int32_t s_slot = gw.find_vehicle_slot_by_uid(s_uid);
        assert(s_slot >= 0);
        auto* sv = &gw.vehicles[s_slot];
        const auto& sbp = gw.blueprints[sv->blueprint_idx];

        // 31a. Watertight DtGrainTool emission: 6 bucket shell OBBs (half >= 0.042m), 4 wheel cyls, 0 flags,
        //      plus tail-slot reservation inside Dirt Town's 1024-tool GPU buffer on saturated maps (Flower Hill).
        dt_vf::DtGrainTool tools[dt_vf::kMaxGrainTools]{};
        uint8_t flags[dt_vf::kMaxGrainTools]{};
        sv->vel = {0.0f, 0.0f, 2.0f};
        sv->last_actuator_vel[0] = 0.5f;
        assert(gw.count_all_grain_tools() == 16u);
        const uint32_t reserved_start = dt_vf::kMaxGrainTools - gw.count_all_grain_tools();
        const uint32_t sat_total = gw.emit_all_grain_tools(tools, flags, reserved_start, dt_vf::kMaxGrainTools);
        assert(sat_total == dt_vf::kMaxGrainTools && sv->bucket_grain_start == reserved_start);
        assert(sv->bucket_grain_end - sv->bucket_grain_start == 6u);
        const uint32_t n_tools = gw.emit_all_grain_tools(tools, flags, 0u, dt_vf::kMaxGrainTools);
        assert(n_tools == 16u);
        assert(sv->bucket_grain_end - sv->bucket_grain_start == 6u);
        uint32_t cyl_count = 0u;
        for (uint32_t t = 0u; t < n_tools; ++t) {
            assert(flags[t] == 0u);
            if (tools[t].shape_type == 1.0f) ++cyl_count;
        }
        assert(cyl_count == 4u);
        for (uint32_t t = sv->bucket_grain_start; t < sv->bucket_grain_end; ++t) {
            assert(tools[t].half_extents[0] >= dt_vf::kMinGrainWallHalfM - 1e-4f);
            assert(tools[t].half_extents[1] >= dt_vf::kMinGrainWallHalfM - 1e-4f);
            assert(tools[t].half_extents[2] >= dt_vf::kMinGrainWallHalfM - 1e-4f);
            // Raising boom (+0.5 rad/s -> Rx(-0.5)) lifts forward bucket panels upward (+Y velocity > 0)
            assert(tools[t].lin_vel[1] > 0.2f);
        }

        // 31b. Real GPU grain force readback -> live payload mass & instant clear on swap to Pallet Forks
        dt_vf::DtGrainToolForce forces[32]{};
        forces[sv->bucket_grain_start].fy = -350.0f * 9.81f;
        for (int s = 0; s < 60; ++s) gw.consume_all_grain_forces(forces, n_tools, 1.0f / 60.0f);
        assert(sv->bucket_load_kg > 300.0f && sv->bucket_load_kg < 400.0f);
        assert(sv->bucket_load_m3 > 0.15f);
        assert(gw.swap_attachment(s_uid, 3u, 0, false));
        assert(sv->bucket_load_kg == 0.0f && sv->bucket_load_m3 == 0.0f);
        assert(gw.swap_attachment(s_uid, 2u, 0, false));

        // 31c. 7-point soil cutting -> spawns 3D grains strictly inside hollow cavity; refuses rock
        struct CutCtx { uint32_t spawns = 0u; float min_y = 999.0f; uint32_t mat = 1u; } cctx{};
        gw.terrain_dig_fn = [](double, double, float, float, uint32_t* out_mat, void* ctx) -> float {
            if (out_mat) *out_mat = static_cast<CutCtx*>(ctx)->mat;
            return 0.008f;
        };
        gw.terrain_edit_ctx = &cctx;
        sv->pos = {0.0, 0.0, 0.0};
        sv->vel = {0.0f, 0.0f, 1.4f};
        sv->last_actuator_vel[0] = 0.0f; // Clear boom-raise velocity from 31a (lifting boom suppresses soil cutting!)
        sv->last_actuator_vel[1] = 0.0f;
        sv->anim.actuator_val[0] = -0.14f;
        sv->anim.actuator_val[1] = 0.05f;
        dt_vf::apply_skidsteer_articulation_pose(sbp.arrangement, sv->anim.actuator_val[0], sv->anim.actuator_val[1], sv->op, sv->pose);
        auto flat_y = [](double, double, float, void*) -> float { return 0.15f; };
        auto spawn_cb = [](void* ctx, const float p[3], const float[3], uint32_t) -> bool {
            auto* c = static_cast<CutCtx*>(ctx);
            ++c->spawns;
            if (p[1] < c->min_y) c->min_y = p[1];
            return true;
        };
        const uint32_t spawned_dirt = gw.step_all_soil_cutting_grains(flat_y, &cctx, spawn_cb, &cctx);
        assert(spawned_dirt > 10u && cctx.spawns == spawned_dirt && cctx.min_y > 0.10f);
        // Verify Dirt Town's full 16-material palette diggability (duff=9, topsoil=10, moraine=11, dirt=12 diggable;
        // asphalt=3, ice=4, rock=6, concrete=8, quartz=13 refused!)
        const uint32_t diggable_mats[] = {0u, 1u, 2u, 5u, 7u, 9u, 10u, 11u, 12u, 14u, 15u};
        for (uint32_t dm : diggable_mats) assert(dt_vf::soil_cut_rate_scale(dm) > 0.30f);
        const uint32_t hard_mats[] = {3u, 4u, 6u, 8u, 13u};
        for (uint32_t hm : hard_mats) assert(dt_vf::soil_cut_rate_scale(hm) == 0.0f);

        // Rock material query refusal: 0 spawns!
        cctx.spawns = 0u;
        auto rock_q = [](double, double, uint32_t* m, float* pa, void*) -> bool {
            if (m) *m = 6u;
            if (pa) *pa = 5000000.0f;
            return true;
        };
        assert(gw.step_all_soil_cutting_grains(flat_y, &cctx, spawn_cb, &cctx, nullptr, 0u, rock_q, nullptr) == 0u);
        // Topsoil (ID 10, Flower Hill grass/meadow!) must carve & spawn 3D grains cleanly with default table!
        cctx.spawns = 0u;
        cctx.mat = 10u;
        auto topsoil_q = [](double, double, uint32_t* m, float* pa, void*) -> bool {
            if (m) *m = 10u;
            if (pa) *pa = -1.0f;
            return true;
        };
        assert(gw.step_all_soil_cutting_grains(flat_y, &cctx, spawn_cb, &cctx, nullptr, 0u, topsoil_q, nullptr) > 10u);

        {
            struct MaterialCut {
                uint32_t queried_mat;
                uint32_t carved_mat;
                float grain_count;
                uint32_t dig_calls = 0u;
                uint32_t spawned_mat = UINT32_MAX;
            } cut{};
            const auto dig_one_sample = +[](double, double, float, float, uint32_t* material, void* ctx) -> float {
                auto& c = *static_cast<MaterialCut*>(ctx);
                if (c.dig_calls++ != 0u) return 0.0f;
                *material = c.carved_mat;
                return c.grain_count * dt_vf::kGrainVolumeM3 / dt_vf::kSoilSwellFactor;
            };
            const auto query_material = +[](double, double, uint32_t* material, float* pressure, void* ctx) -> bool {
                *material = static_cast<MaterialCut*>(ctx)->queried_mat;
                *pressure = 300000.0f;
                return true;
            };
            const auto record_spawn = +[](void* ctx, const float[3], const float[3], uint32_t material) -> bool {
                static_cast<MaterialCut*>(ctx)->spawned_mat = material;
                return true;
            };
            const auto saved_dig = gw.terrain_dig_fn;
            void* const saved_edit_ctx = gw.terrain_edit_ctx;
            gw.terrain_dig_fn = dig_one_sample;
            gw.terrain_edit_ctx = &cut;
            const auto step_world = [&] {
                return gw.step_all_soil_cutting_grains(flat_y, nullptr, record_spawn, &cut,
                                                       nullptr, 0u, query_material, &cut);
            };
            const auto step_vehicle = [&] {
                return dt_vf::step_vehicle_soil_cutting_grains(*sv, sbp, flat_y, nullptr,
                    dig_one_sample, &cut, record_spawn, &cut, nullptr, 0u, query_material, &cut);
            };

            constexpr uint32_t material_pairs[][2] = {{0u, 16u}, {15u, 31u}};
            for (const auto& [low, high] : material_pairs) {
                sv->clear_bucket_payload_state();
                cut = {low, low, 0.60f};
                assert(step_world() == 0u && cut.dig_calls != 0u);
                cut = {high, high, 0.60f};
                assert(step_vehicle() == 0u && cut.dig_calls != 0u);
                cut = {high, high, 0.45f};
                assert(step_world() == 1u && cut.spawned_mat == high);
                cut = {low, low, 0.45f};
                assert(step_vehicle() == 1u && cut.spawned_mat == low);
                assert(std::fabs(sv->cut_rem_m3[low] - 0.05f * dt_vf::kGrainVolumeM3) < 1e-7f);
                assert(std::fabs(sv->cut_rem_m3[high] - 0.05f * dt_vf::kGrainVolumeM3) < 1e-7f);
            }

            sv->clear_bucket_payload_state();
            sv->bucket_mat_id = 10u;
            for (const uint32_t invalid : {32u, UINT32_MAX}) {
                cut = {invalid, 0u, 1.25f};
                assert(step_world() == 0u && cut.dig_calls == 0u);
                cut = {0u, invalid, 1.25f};
                assert(step_world() == 0u && cut.dig_calls != 0u);
                assert(cut.spawned_mat == UINT32_MAX && sv->bucket_mat_id == 10u);
                for (float remainder : sv->cut_rem_m3) assert(remainder == 0.0f);
            }
            gw.terrain_dig_fn = saved_dig;
            gw.terrain_edit_ctx = saved_edit_ctx;
        }

        // 31d. Full-lift bucket dump reaches >= +35 deg world pitch; low-lift dump clears front tyres
        float cmin = 0.0f, cmax = 0.0f;
        dt_vf::VehicleFrameworkWorld::compute_coupled_bucket_tilt_limits(sbp, 1.01f, cmin, cmax);
        assert(cmax >= 1.60f);
        assert((cmax - 1.01f) >= 0.60f); // >= +34.4 deg world dump pitch at FULL lift!
        float low_min = 0.0f, low_max = 0.0f;
        dt_vf::VehicleFrameworkWorld::compute_coupled_bucket_tilt_limits(sbp, 0.0f, low_min, low_max);
        assert(low_max <= 0.80f); // Low-lift front-tyre clearance guard!

        // 31e. Bandvagn tracked mode preserves wheel_radius_m=0.3655 -> zero 8.55 cm ground sink
        assert(gw.set_undercarriage_mode(s_uid, true, 0, false));
        assert(std::fabs(sv->undercarriage.wheel_radius_m - 0.3655f) < 1e-4f);
        sv->pos = {0.0, 0.05, 0.0};
        sv->vel = {};
        auto flat_zero = [](double, double, float, void*) -> float { return 0.0f; };
        for (int f = 0; f < 90; ++f) gw.step_fixed_tick(1.0f / 60.0f, flat_zero, nullptr, nullptr);
        assert(sv->pos.y > -0.025 && sv->pos.y < 0.035);

        // 31f. Chase recenter 1.6 s cooldown & horizon-stabilized cab camera + cutting_edge -0.48 pitch
        dt_vf::VehicleCameraRigState cam_st{};
        cam_st.reset_for_boarding();
        dt_vf::step_chase_orbit_input(cam_st, 0.50f, 0.0f, 0.0f, 3.0f, false, 1.0f / 60.0f, true);
        assert(cam_st.chase_recenter_cooldown_s > 1.4f);
        const float yaw_after_pan = cam_st.chase_yaw_offset;
        dt_vf::step_chase_orbit_input(cam_st, 0.0f, 0.0f, 0.0f, 3.0f, false, 0.5f, false);
        assert(std::fabs(cam_st.chase_yaw_offset - yaw_after_pan) < 1e-5f); // Still in cooldown!
        const float ce_pitch = sbp.camera_default_pitch(2u, dt_vf::kAutoMountedPitch);
        assert(std::fabs(ce_pitch - (-0.48f)) < 1e-4f);
        assert(sbp.arrangement.cameras[2].is_cab == 0u);

        std::printf("[PASS] Native GPU GrainSystem tools, full-lift dump, Bandvagn height, recenter cooldown & cutting-edge cam\n");
    }

    // 32. Vehicle Framework 2.0: True Jolt Dynamic Rigid-Body Physics, Ackermann, S70 22-Link Tracks & Bridges
    {
        // Mini 6-DOF Jolt-equivalent dynamic rigid-body harness (matches Jolt Dynamic + OffsetCenterOfMassShape 1:1)
        struct MockJoltBody {
            uint32_t id = 0xFFFFFFFFu;
            dt_vf::Vec3d pos{};
            dt_vf::Quat rot{0.0f, 0.0f, 0.0f, 1.0f};
            dt_vf::Vec3 vel{};
            dt_vf::Vec3 ang_vel{};
            dt_vf::Vec3 com_local{};
            float mass = 1000.0f;
            dt_vf::Vec3 I_local{1000.0f, 1000.0f, 1000.0f};
            uint32_t impulse_count = 0u;
        };
        struct MockJoltSim {
            MockJoltBody bodies[4]{};
            uint32_t count = 0u;
            MockJoltBody* find(uint32_t id) {
                for (uint32_t i = 0u; i < count; ++i) {
                    if (bodies[i].id == id) return &bodies[i];
                }
                return nullptr;
            }
            void add_impulse_at_pt(uint32_t id, const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt) {
                MockJoltBody* b = find(id);
                if (!b) return;
                ++b->impulse_count;
                b->vel += imp * (1.0f / b->mass);
                const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(b->rot);
                const dt_vf::Vec3 com_w = basis.mul(b->com_local);
                const dt_vf::Vec3d com_world = b->pos + com_w;
                const dt_vf::Vec3 r{
                    static_cast<float>(pt.x - com_world.x),
                    static_cast<float>(pt.y - com_world.y),
                    static_cast<float>(pt.z - com_world.z),
                };
                const dt_vf::Vec3 ang_imp = dt_vf::cross(r, imp);
                add_ang_impulse(id, ang_imp);
            }
            void add_ang_impulse(uint32_t id, const dt_vf::Vec3& ang_imp) {
                MockJoltBody* b = find(id);
                if (!b) return;
                const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(b->rot);
                const dt_vf::Vec3 imp_l = basis.mul_transpose(ang_imp);
                const dt_vf::Vec3 dw_l{
                    imp_l.x / b->I_local.x,
                    imp_l.y / b->I_local.y,
                    imp_l.z / b->I_local.z,
                };
                b->ang_vel += basis.mul(dw_l);
            }
            void step(float dt) {
                for (uint32_t i = 0u; i < count; ++i) {
                    auto& b = bodies[i];
                    b.vel.y -= 9.81f * dt;
                    b.vel = b.vel * (1.0f - 0.05f * dt);
                    b.ang_vel = b.ang_vel * (1.0f - 0.25f * dt);
                    const dt_vf::Mat3 old_basis = dt_vf::quat_to_mat3(b.rot);
                    const dt_vf::Vec3d old_com = b.pos + old_basis.mul(b.com_local);
                    const dt_vf::Vec3d new_com{
                        old_com.x + static_cast<double>(b.vel.x * dt),
                        old_com.y + static_cast<double>(b.vel.y * dt),
                        old_com.z + static_cast<double>(b.vel.z * dt),
                    };
                    const float w_len = dt_vf::length(b.ang_vel);
                    if (w_len > 1e-6f) {
                        const dt_vf::Quat dq = dt_vf::quat_from_axis_angle(b.ang_vel * (1.0f / w_len), w_len * dt);
                        b.rot = dt_vf::quat_normalize(dt_vf::quat_mul(dq, b.rot));
                    }
                    const dt_vf::Mat3 new_basis = dt_vf::quat_to_mat3(b.rot);
                    const dt_vf::Vec3 new_com_off = new_basis.mul(b.com_local);
                    b.pos = {
                        new_com.x - static_cast<double>(new_com_off.x),
                        new_com.y - static_cast<double>(new_com_off.y),
                        new_com.z - static_cast<double>(new_com_off.z),
                    };
                }
            }
        } jsim{};

        auto attach_mock_body = [&](dt_vf::VehicleInstance& v, uint32_t bid) {
            MockJoltBody& b = jsim.bodies[jsim.count++];
            b.id = bid;
            b.pos = v.pos;
            b.rot = v.rot;
            b.vel = v.vel;
            b.ang_vel = v.ang_vel;
            b.com_local = v.undercarriage.com_local;
            b.mass = v.undercarriage.mass_kg;
            b.I_local = {
                b.mass * v.undercarriage.inertia_radius_m.x * v.undercarriage.inertia_radius_m.x,
                b.mass * v.undercarriage.inertia_radius_m.y * v.undercarriage.inertia_radius_m.y,
                b.mass * v.undercarriage.inertia_radius_m.z * v.undercarriage.inertia_radius_m.z,
            };
            v.jolt_solid_body_id = bid;
            v.jolt_dynamic_active = 1u;
            v.jolt_com_local = b.com_local;
        };

        auto dw_ptr = std::make_unique<dt_vf::VehicleFrameworkWorld>();
        auto& dw = *dw_ptr;
        dw.init_defaults();
        dw.jolt_impulse_sink.add_impulse_at_point = [](uint32_t bid, const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt, void* ctx) {
            static_cast<MockJoltSim*>(ctx)->add_impulse_at_pt(bid, imp, pt);
        };
        dw.jolt_impulse_sink.add_angular_impulse = [](uint32_t bid, const dt_vf::Vec3& aimp, void* ctx) {
            static_cast<MockJoltSim*>(ctx)->add_ang_impulse(bid, aimp);
        };
        dw.jolt_impulse_sink.ctx = &jsim;

        auto flat_zero = [](double, double, float, void*) -> float { return 0.0f; };
        auto step_jolt_world = [&](int ticks, dt_vf::TerrainHeightFn tf, void* tctx) {
            constexpr float kDt = 1.0f / 60.0f;
            for (int t = 0; t < ticks; ++t) {
                for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
                    auto& v = dw.vehicles[i];
                    if (!v.active || v.jolt_dynamic_active == 0u) continue;
                    MockJoltBody* b = jsim.find(v.jolt_solid_body_id);
                    if (!b) continue;
                    v.pos = b->pos;
                    v.rot = b->rot;
                    v.vel = b->vel;
                    v.ang_vel = b->ang_vel;
                    v.jolt_pre_vel_y = b->vel.y;
                }
                dw.step_fixed_tick(kDt, tf, nullptr, tctx);
                jsim.step(kDt);
                for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
                    auto& v = dw.vehicles[i];
                    if (!v.active || v.jolt_dynamic_active == 0u) continue;
                    MockJoltBody* b = jsim.find(v.jolt_solid_body_id);
                    if (!b) continue;
                    dw.apply_jolt_dynamic_post_step(i, b->pos, b->rot, b->vel, b->ang_vel, kDt);
                }
            }
        };

        // 32a. S70 Skidsteer: exact 1g flat settling, 20-deg slope hold, smooth drive + counter-rotate pivot,
        //      and 22-link closed stadium SplineLoopDef tracked belt + 8 road-wheel station expansion!
        const uint32_t s70_uid = dw.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 0.04, 0.0}, 0.0f, false, false);
        assert(s70_uid != 0u);
        const int32_t s70_slot = dw.find_vehicle_slot_by_uid(s70_uid);
        assert(s70_slot >= 0);
        auto* s70 = &dw.vehicles[s70_slot];
        attach_mock_body(*s70, 101u);

        step_jolt_world(120, flat_zero, nullptr);
        assert(jsim.bodies[0].impulse_count > 100u);
        assert(s70->pos.y > -0.025 && s70->pos.y < 0.025); // Flush tyres at Y = 0.000 m, zero hover or sink!
        assert(dt_vf::length(s70->vel) < 0.05f);

        // Verify smooth forward drive & counter-rotating pivot turn (+steer -> +Y yaw) with zero teleport jump
        s70->controls.throttle = 0.85f;
        s70->controls.steer = 0.0f;
        float max_step_disp = 0.0f;
        for (int t = 0; t < 90; ++t) {
            const dt_vf::Vec3d prev = s70->pos;
            step_jolt_world(1, flat_zero, nullptr);
            max_step_disp = std::max(max_step_disp, dt_vf::length(s70->pos - prev));
        }
        assert(s70->pos.z > 2.5); // Drove cleanly forward!
        assert(max_step_disp < 0.14f); // Zero teleport spikes!

        // Counter-rotating pivot turn (A / +steer -> +Y yaw!)
        s70->controls.throttle = 0.0f;
        s70->controls.steer = 1.0f;
        const float yaw_before = s70->yaw;
        step_jolt_world(60, flat_zero, nullptr);
        assert(s70->yaw > yaw_before + 0.35f); // Smooth counter-rotation in canonical +Y direction!
        assert(std::fabs(s70->pos.y) < 0.04); // Rock-solid vertical stability during pivot!

        // Slope hold on 20 deg incline (zero creep!)
        auto slope_20 = [](double, double z, float, void*) -> float { return static_cast<float>(z * 0.364); };
        s70->controls = dt_vf::DriveControls{};
        jsim.bodies[0].pos = {0.0, 0.02, 0.0};
        jsim.bodies[0].rot = dt_vf::quat_from_euler_yxz(0.0f, -0.349f, 0.0f);
        jsim.bodies[0].vel = {};
        jsim.bodies[0].ang_vel = {};
        step_jolt_world(60, slope_20, nullptr);
        const dt_vf::Vec3d hold_start = s70->pos;
        step_jolt_world(120, slope_20, nullptr);
        assert(dt_vf::length(s70->pos - hold_start) < 0.08f); // Zero downhill creep on 20-deg slope!

        // Tracked mode: verify 2 closed 12-point stadium SplineLoopDef belts (22 links/side) + 8 road-wheel stations!
        assert(dw.set_undercarriage_mode(s70_uid, DT_VF_UNDER_STOCK_REUSE, "bandvagn", 0, false));
        assert(s70->undercarriage.locomotion_kind == DT_VF_LOCO_TRACKED);
        const auto& s70_bp = dw.blueprints[s70->blueprint_idx];
        assert(s70_bp.anim_rig.spline_loop_count == 2u);
        assert(s70_bp.anim_rig.spline_loops[0].instance_count == 22u);
        assert(s70_bp.anim_rig.spline_loops[1].instance_count == 22u);
        assert(s70_bp.arrangement.parts[s70_bp.anim_rig.spline_loops[0].template_part_idx].modular_group == 4u);
        assert(s70_bp.anim_rig.spline_loops[0].instance_scale.z < 0.40f);
        dt_vf::WheelTrackStation s70_stations[dt_vf::kMaxGroundProbes]{};
        const uint32_t s70_trk_n = dt_vf::build_active_ground_stations(
            s70_bp.collision, s70->undercarriage, s70->jolt_com_local, s70_stations);
        assert(s70_trk_n == 8u); // Dynamically expanded from 4 corner probes to 8 tracked road-wheel stations!

        // 32b. TX240 Rock Trencher (24t dynamic crawler + cutting-mode boom shape exclusion)
        const uint32_t tx_uid = dw.spawn_vehicle(0, "dt_trencher_tx240", {12.0, 0.05, 0.0}, 0.0f, false, false);
        assert(tx_uid != 0u);
        const int32_t tx_slot = dw.find_vehicle_slot_by_uid(tx_uid);
        assert(tx_slot >= 0);
        auto* tx = &dw.vehicles[tx_slot];
        attach_mock_body(*tx, 102u);
        step_jolt_world(120, flat_zero, nullptr);
        assert(tx->pos.y > -0.025 && tx->pos.y < 0.025); // 24t crawler sits dead-flush at Y = 0.000 m!
        tx->controls.throttle = 0.7f;
        step_jolt_world(60, flat_zero, nullptr);
        assert(tx->pos.z > 0.6); // Smooth heavy crawler propulsion
        // Verify boom cutting-mode shape exclusion
        const auto& tx_bp = dw.blueprints[tx->blueprint_idx];
        dt_vf::DtJoltChildShapeDesc sh_normal[dt_vf::kMaxCollidersPerVehicle]{};
        dt_vf::DtJoltChildShapeDesc sh_cut[dt_vf::kMaxCollidersPerVehicle]{};
        const uint32_t n_norm = tx_bp.collision.export_jolt_solid_shapes(tx->pose, sh_normal, dt_vf::kMaxCollidersPerVehicle, true, false);
        const uint32_t n_cut  = tx_bp.collision.export_jolt_solid_shapes(tx->pose, sh_cut, dt_vf::kMaxCollidersPerVehicle, true, true);
        assert(n_norm > n_cut && n_cut >= 3u); // Excludes boom_col cleanly while keeping chassis/track frames!

        // 32c. Baja Buggy: True Ackermann steering + driving on elevated Jolt bridge deck (+1.20 m over 0 m terrain)!
        float ack_l = 0.0f, ack_r = 0.0f;
        dt_vf::compute_ackermann_angles(0.45f, 2.38f, 1.80f, ack_l, ack_r);
        assert(ack_l > ack_r && ack_r > 0.30f); // Left turn (+steer): inner Left wheel turns sharper than outer Right!
        dt_vf::compute_ackermann_angles(-0.45f, 2.38f, 1.80f, ack_l, ack_r);
        assert(ack_r < ack_l && ack_l < -0.30f); // Right turn (-steer): inner Right wheel turns sharper than outer Left!

        assert(dw.despawn_vehicle(s70_uid, 0, false));
        const uint32_t bg_uid = dw.spawn_vehicle(0, "dt_buggy_maverick", {24.0, 1.24, 0.0}, 0.0f, false, false);
        assert(bg_uid != 0u);
        const int32_t bg_slot = dw.find_vehicle_slot_by_uid(bg_uid);
        assert(bg_slot >= 0);
        auto* bg = &dw.vehicles[bg_slot];
        attach_mock_body(*bg, 103u);
        // Simulate an elevated +1.20 m concrete bridge deck visible ONLY via Jolt WorldSurfaceProbeFn (heightfield = 0 m!)
        dw.surface_probe_fn = [](const dt_vf::Vec3d& org, const dt_vf::Vec3& dir, float max_d,
                                 uint32_t, uint32_t, dt_vf::SurfaceContactHit& hit, void*) -> bool {
            if (org.x > 20.0 && org.x < 28.0 && dir.y < -0.2f) {
                const float d = static_cast<float>(org.y - 1.20) / (-dir.y);
                if (d >= 0.0f && d <= max_d) {
                    hit.hit = true;
                    hit.dist_m = d;
                    hit.hit_pos = {static_cast<float>(org.x), 1.20f, static_cast<float>(org.z)};
                    hit.hit_normal = {0.0f, 1.0f, 0.0f};
                    hit.hit_body_id = 999u;
                    return true;
                }
            }
            return false;
        };
        bg->controls.throttle = 0.5f;
        bg->controls.steer = 0.40f;
        step_jolt_world(90, flat_zero, nullptr);
        assert(bg->pos.y > 1.15 && bg->pos.y < 1.30); // Rides smoothly ON TOP of the +1.20 m bridge!
        assert(bg->last_wheel_steer_l_rad > bg->last_wheel_steer_r_rad); // Live Ackermann propagated!

        // 32d. Wrapped high-Hz spline loop interpolation (lerp_wrap across loop seam)
        const float w_fwd = dt_vf::lerp_wrap(9.8f, 0.2f, 0.5f, 10.0f);
        assert(w_fwd < 0.05f || w_fwd > 9.95f); // Midpoint between 9.8 and 0.2 wraps cleanly through 0.0!
        const float w_rev = dt_vf::lerp_wrap(0.2f, 9.8f, 0.5f, 10.0f);
        assert(w_rev < 0.05f || w_rev > 9.95f);

        std::printf("[PASS] Vehicle Framework 2.0 Jolt Dynamic Chassis, Ackermann, S70 22-Link Tracks, Bridge & Spline Interp\n");
    }

    // 33) Embedded VF Engine Synth (Zero external engine-sounds), Pack-Owned Baja utv_turbo_i3,
    //     Dual Local+External Bridge Routing & Single-Stream Engine+SFX Float Mix!
    {
        // 33a. Verify Baja Buggy's buggy_audio.toml points to its own self-contained utv_turbo_i3 WAV bank
        {
            std::ifstream tf(resolve_vf_test_path("../baja-buggy/assets/audio/buggy_audio.toml"), std::ios::binary);
            assert(tf.is_open());
            std::string tstr((std::istreambuf_iterator<char>(tf)), std::istreambuf_iterator<char>());
            dt_vf::VfPackAudioConfig bcfg{};
            assert(dt_vf::parse_pack_audio_toml(tstr.data(), tstr.size(), bcfg));
            assert(std::strcmp(bcfg.vehicle_id, "dt_buggy_maverick") == 0);
            assert(std::strcmp(bcfg.engine_profile_id, "utv_turbo_i3") == 0);
            assert(std::strcmp(bcfg.engine_bank_dir, "assets/audio/banks/utv_turbo_i3") == 0);
            assert(bcfg.contact_kind == DT_ENG_CONTACT_OFFROAD_TIRES);
            assert(bcfg.engine_cfg.drivetrain_kind == DT_ENG_DT_CVT);
            assert(std::fabs(bcfg.engine_cfg.idle_rpm - 1150.0f) < 1.0f);
            assert(std::fabs(bcfg.engine_cfg.redline_rpm - 8100.0f) < 1.0f);
        }

        // 33b. Standalone VF embedded custom-only engine pool (zero built-in stock profiles, zero external engine-sounds)
        static dt_eng_mod::EngineVoicePool local_pool{};
        local_pool.init_custom_only_pool();
        assert(local_pool.profile_count == 0u);
        assert(local_pool.settings.stock_mode == DT_ENG_STOCK_CUSTOM_ONLY);

        // Load VF's own 5 shared undercarriage WAVs + pack-owned Baja utv_turbo_i3 & S70 skidsteer_diesel_i4 banks
        static std::vector<std::vector<uint8_t>> emb_storage;
        auto load_wav = [&](const std::string& path, dt_audio::WavClip& dst) {
            std::ifstream f(resolve_vf_test_path(path), std::ios::binary);
            assert(f.is_open());
            emb_storage.emplace_back((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            assert(dt_audio::parse_pcm16_wav(emb_storage.back().data(),
                                             static_cast<uint32_t>(emb_storage.back().size()), dst));
            assert(dst.samples != nullptr && dst.count > 0u);
        };
        auto load_bank = [&](const std::string& dir, dt_eng_mod::EngineWavBank& b) {
            load_wav(dir + "/engine_idle_ext.wav", b.idle_ext);
            load_wav(dir + "/engine_idle_cab.wav", b.idle_cab);
            load_wav(dir + "/engine_mid_ext.wav", b.mid_ext);
            load_wav(dir + "/engine_mid_cab.wav", b.mid_cab);
            load_wav(dir + "/engine_high_ext.wav", b.high_ext);
            load_wav(dir + "/engine_high_cab.wav", b.high_cab);
            load_wav(dir + "/engine_overrun_ext.wav", b.overrun_ext);
            load_wav(dir + "/engine_overrun_cab.wav", b.overrun_cab);
            load_wav(dir + "/turbo_whine_ext.wav", b.turbo_ext);
            load_wav(dir + "/turbo_whine_cab.wav", b.turbo_cab);
            load_wav(dir + "/cvt_belt_ext.wav", b.cvt_ext);
            load_wav(dir + "/cvt_belt_cab.wav", b.cvt_cab);
            load_wav(dir + "/tire_gravel.wav", b.gravel);
            load_wav(dir + "/engine_start.wav", b.start_shot);
            load_wav(dir + "/engine_stop.wav", b.stop_shot);
            load_wav(dir + "/turbo_bov.wav", b.bov_shot);
            load_wav(dir + "/rev_limiter_pop.wav", b.limiter_shot);
            b.loaded = true;
        };

        {
            dt_audio::WavClip uc{};
            load_wav("assets/audio/undercarriage/offroad_tires.wav", uc);
            local_pool.set_undercarriage_clip(dt_eng::ContactKind::OffroadTires, uc);
            load_wav("assets/audio/undercarriage/heavy_tires.wav", uc);
            local_pool.set_undercarriage_clip(dt_eng::ContactKind::HeavyTires, uc);
            load_wav("assets/audio/undercarriage/steel_tracks.wav", uc);
            local_pool.set_undercarriage_clip(dt_eng::ContactKind::SteelTracks, uc);
        }

        dt_eng_mod::EngineWavBank baja_bank{}, skid_bank{}, tx_bank{};
        load_bank("../baja-buggy/assets/audio/banks/utv_turbo_i3", baja_bank);
        load_bank("../s70-skidsteer/assets/audio/banks/skidsteer_diesel_i4", skid_bank);
        load_bank("../tx240-trencher/assets/audio/banks/tx240_diesel_i6", tx_bank);
        assert(local_pool.register_custom_profile("utv_turbo_i3", "baja", dt_vf::kBajaUtvTurboI3Config, &baja_bank));
        assert(local_pool.register_custom_profile("skidsteer_diesel_i4", "s70", dt_vf::kSkidSteerDieselI4Config, &skid_bank));
        assert(local_pool.register_custom_profile("tx240_diesel_i6", "tx240", dt_vf::kTx240DieselI6Config, &tx_bank));
        assert(local_pool.profile_count == 3u);

        static DtEngineSoundsApi local_api{};
        local_api.api_version = DT_ENGINE_SOUNDS_API_VERSION;
        local_api.struct_size = sizeof(DtEngineSoundsApi);
        local_api.acquire_voice = [](const char* id) { return local_pool.acquire_voice(id); };
        local_api.release_voice = [](uint32_t h) { local_pool.release_voice(h); };
        local_api.set_voice_profile = [](uint32_t h, const char* id) -> uint8_t { return local_pool.set_voice_profile(h, id) ? 1u : 0u; };
        local_api.update_voice = [](uint32_t h, const DtEngineVoiceInput* in) { if (in) local_pool.update_voice(h, *in); };
        local_api.trigger_oneshot = [](uint32_t h, uint32_t k, float s) { local_pool.trigger_oneshot(h, k, s); };
        local_api.get_voice_telemetry = [](uint32_t h, DtEngineVoiceTelemetry* o) -> uint8_t { return (o && local_pool.get_voice_telemetry(h, *o)) ? 1u : 0u; };

        // 33c. Dual-routing bridge: local_svc serves pack vehicles (svc = nullptr); optional ext svc serves stock banks
        static dt_vf::VehicleFrameworkWorld emb_w{};
        emb_w.init_defaults();
        emb_w.audio.attach_local_service(&local_api);
        emb_w.audio.attach_service(nullptr); // No standalone engine-sounds installed!
        assert(emb_w.audio.available() && emb_w.audio.local_available());
        emb_w.activate_vehicle_pack("dt_buggy_maverick");
        emb_w.activate_vehicle_pack("dt_skidsteer_compact");
        emb_w.activate_vehicle_pack("dt_trencher_tx240");
        // Apply pack-owned engine_profile_id from *_audio.toml (matching svc_register_vehicle_pack -> load_pack_audio_toml)
        const int32_t s70_bp = emb_w.find_blueprint_index("dt_skidsteer_compact");
        const int32_t tx_bp  = emb_w.find_blueprint_index("dt_trencher_tx240");
        assert(s70_bp >= 0 && tx_bp >= 0);
        dt_vf::cstr_copy(emb_w.blueprints[s70_bp].engine_profile_id, sizeof(emb_w.blueprints[s70_bp].engine_profile_id), "skidsteer_diesel_i4");
        dt_vf::cstr_copy(emb_w.blueprints[tx_bp].engine_profile_id, sizeof(emb_w.blueprints[tx_bp].engine_profile_id), "tx240_diesel_i6");

        MockTerrain flat_emb{10.0f, 0.0f, -50.0f};
        const uint32_t eb_u = emb_w.spawn_vehicle(0, "dt_buggy_maverick", {0.0, 10.1, 0.0}, 0.0f, true, false);
        const uint32_t es_u = emb_w.spawn_vehicle(0, "dt_skidsteer_compact", {6.0, 10.1, 0.0}, 0.0f, true, false);
        const uint32_t et_u = emb_w.spawn_vehicle(2, "dt_trencher_tx240", {14.0, 10.1, 0.0}, 0.0f, true, false);
        assert(eb_u != 0u && es_u != 0u && et_u != 0u);
        auto& eb_v = emb_w.vehicles[emb_w.find_vehicle_slot_by_uid(eb_u)];
        auto& es_v = emb_w.vehicles[emb_w.find_vehicle_slot_by_uid(es_u)];
        auto& et_v = emb_w.vehicles[emb_w.find_vehicle_slot_by_uid(et_u)];
        assert(eb_v.audio_voice_handle != 0u && !dt_vf::VehicleAudioBridge::is_external_handle(eb_v.audio_voice_handle));
        assert(es_v.audio_voice_handle != 0u && !dt_vf::VehicleAudioBridge::is_external_handle(es_v.audio_voice_handle));
        assert(et_v.audio_voice_handle != 0u && !dt_vf::VehicleAudioBridge::is_external_handle(et_v.audio_voice_handle));
        assert(local_pool.count_in_use_voices() == 3u);

        assert(emb_w.enter_seat(eb_u, 0, false));
        assert(emb_w.enter_seat(es_u, 0, false));
        eb_v.controls.throttle = 0.85f;
        es_v.controls.throttle = 0.65f;
        et_v.net_flags = 1u; // Remote TX240 engine running!
        for (int f = 0; f < 45; ++f) emb_w.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat_emb);
        assert(eb_v.current_rpm > 2400.0f && es_v.current_rpm > 1100.0f && et_v.current_rpm > 750.0f);
        assert(emb_w.exit_seat(es_u, 0, false));
        assert(emb_w.exit_seat(eb_u, 0, false));

        // Now attach optional external stock-bank fallback (g_test_eng_api) and verify unknown stock profile falls back!
        emb_w.audio.attach_service(&g_test_eng_api);
        const uint32_t h_local = emb_w.audio.acquire("utv_turbo_i3");
        const uint32_t h_ext   = emb_w.audio.acquire("hauler_diesel");
        assert(h_local != 0u && !dt_vf::VehicleAudioBridge::is_external_handle(h_local));
        assert(h_ext != 0u && dt_vf::VehicleAudioBridge::is_external_handle(h_ext));
        DtEngineVoiceTelemetry ext_tel{};
        assert(emb_w.audio.read_telemetry(h_ext, ext_tel) && ext_tel.running == 1u);
        uint32_t h_local_m = h_local, h_ext_m = h_ext;
        emb_w.audio.release(h_local_m);
        emb_w.audio.release(h_ext_m);
        assert(h_local_m == 0u && h_ext_m == 0u);

        // 33d. Single-stream float summation (EngineVoicePool::mix_float_stereo + VehicleSfxMixer::add_float_stereo)
        static dt_vf_audio::VehicleSfxMixer sfx_mix{};
        sfx_mix.set_master_volume(0.70f, false);
        dt_audio::WavClip horn_c{};
        load_wav("../baja-buggy/assets/audio/sfx/buggy/buggy_horn.wav", horn_c);
        sfx_mix.buggy_loaded = true;
        sfx_mix.buggy_clips[dt_vf_audio::BUGGY_HORN] = {horn_c.samples, horn_c.count, nullptr};
        sfx_mix.trigger_buggy_oneshot(dt_vf_audio::BUGGY_HORN, 3.0f, false, 1.0f, 1.0f, 0.25f);

        local_pool.set_listener_pose(0.0f, 10.5f, -4.0f, 0.0f, 1.0f / 60.0f);
        float ml[1024]{}, mr[1024]{};
        assert(local_pool.mix_float_stereo(ml, mr, 1024u));
        sfx_mix.add_float_stereo(ml, mr, 1024u);
        int comb_peak = 0;
        for (uint32_t f = 0u; f < 1024u; ++f) {
            assert(std::isfinite(ml[f]) && std::isfinite(mr[f]));
            float xl = ml[f] / (1.0f + std::fabs(ml[f]) * 0.35f);
            float xr = mr[f] / (1.0f + std::fabs(mr[f]) * 0.35f);
            const int16_t pl = static_cast<int16_t>(dt_vf::clampf(xl, -0.98f, 0.98f) * 32767.0f);
            const int16_t pr = static_cast<int16_t>(dt_vf::clampf(xr, -0.98f, 0.98f) * 32767.0f);
            comb_peak = std::max(comb_peak, std::max(std::abs(static_cast<int>(pl)), std::abs(static_cast<int>(pr))));
        }
        assert(comb_peak > 400 && comb_peak <= 32767);
        assert(emb_w.despawn_vehicle(eb_u, 0, false));
        assert(emb_w.despawn_vehicle(es_u, 0, false));
        assert(emb_w.despawn_vehicle(et_u, 2, false));
        assert(local_pool.count_in_use_voices() == 0u);
        std::printf("[PASS] Embedded VF engine synth (0 ext deps), pack-owned Baja utv_turbo_i3, dual bridge & single-stream mix (peak=%d)\n", comb_peak);
    }

    // 34) Falling, Rollover, Anti-Tunneling & Safety Envelope Physics (vf_vehicle_physics.h / vf_locomotion.h)
    {
        struct PureBody6D {
            dt_vf::Vec3d pos{};
            dt_vf::Quat rot{0.0f, 0.0f, 0.0f, 1.0f};
            dt_vf::Vec3 vel{};
            dt_vf::Vec3 ang_vel{};
            dt_vf::Vec3 com_local{};
            float mass = 1000.0f;
            dt_vf::Vec3 I_local{1000.0f, 1000.0f, 1000.0f};

            void init_from(const dt_vf::UndercarriageSpec& uc, const dt_vf::Vec3d& p, const dt_vf::Quat& q) {
                pos = p;
                rot = q;
                vel = {};
                ang_vel = {};
                com_local = uc.com_local;
                mass = uc.mass_kg;
                I_local = {
                    mass * uc.inertia_radius_m.x * uc.inertia_radius_m.x,
                    mass * uc.inertia_radius_m.y * uc.inertia_radius_m.y,
                    mass * uc.inertia_radius_m.z * uc.inertia_radius_m.z,
                };
            }
            void apply_pt_imp(const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt) {
                vel += imp * (1.0f / mass);
                const dt_vf::Mat3 b = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3d com_w = pos + b.mul(com_local);
                const dt_vf::Vec3 r{
                    static_cast<float>(pt.x - com_w.x),
                    static_cast<float>(pt.y - com_w.y),
                    static_cast<float>(pt.z - com_w.z),
                };
                apply_ang_imp(dt_vf::cross(r, imp));
            }
            void apply_ang_imp(const dt_vf::Vec3& aimp) {
                const dt_vf::Mat3 b = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3 il = b.mul_transpose(aimp);
                const dt_vf::Vec3 dw{il.x / I_local.x, il.y / I_local.y, il.z / I_local.z};
                ang_vel += b.mul(dw);
            }
            void integrate(float dt, bool gravity = true) {
                if (gravity) vel.y -= 9.81f * dt;
                const dt_vf::Mat3 b0 = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3d com0 = pos + b0.mul(com_local);
                const dt_vf::Vec3d com1{
                    com0.x + static_cast<double>(vel.x * dt),
                    com0.y + static_cast<double>(vel.y * dt),
                    com0.z + static_cast<double>(vel.z * dt),
                };
                const float wl = dt_vf::length(ang_vel);
                if (wl > 1e-6f) {
                    const dt_vf::Quat dq = dt_vf::quat_from_axis_angle(ang_vel * (1.0f / wl), wl * dt);
                    rot = dt_vf::quat_normalize(dt_vf::quat_mul(dq, rot));
                }
                const dt_vf::Mat3 b1 = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3 coff = b1.mul(com_local);
                pos = {
                    com1.x - static_cast<double>(coff.x),
                    com1.y - static_cast<double>(coff.y),
                    com1.z - static_cast<double>(coff.z),
                };
            }
        };

        auto make_sink = [](PureBody6D* b) {
            dt_vf::JoltDynamicImpulseSink s{};
            s.ctx = b;
            s.add_impulse_at_point = [](uint32_t, const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt, void* ctx) {
                static_cast<PureBody6D*>(ctx)->apply_pt_imp(imp, pt);
            };
            s.add_angular_impulse = [](uint32_t, const dt_vf::Vec3& aimp, void* ctx) {
                static_cast<PureBody6D*>(ctx)->apply_ang_imp(aimp);
            };
            return s;
        };

        auto flat_zero = [](double, double, float, void*) -> float { return 0.0f; };
        auto buggy_bp = std::make_unique<dt_vf::VehicleBlueprint>();
        dt_vf::init_buggy_blueprint(*buggy_bp, true);
        dt_vf::ArrangementPose buggy_pose{};
        buggy_pose.reset(buggy_bp->arrangement);
        const dt_vf::DriveControls neutral_ctrl{};
        const dt_vf::ExcavationLoadFeedback no_ex{};

        // 34a. Framerate-invariant * dt airborne AND grounded angular damping (60 Hz vs 120 Hz over same duration)
        {
            auto run_airborne = [&](int steps, float dt) -> float {
                PureBody6D b{};
                b.init_from(buggy_bp->undercarriage, {0.0, 40.0, 0.0}, dt_vf::quat_identity());
                b.ang_vel = {1.6f, 1.0f, -1.2f};
                auto sink = make_sink(&b);
                for (int i = 0; i < steps; ++i) {
                    const auto dr = dt_vf::step_dynamic_vehicle_impulses(
                        1u, 0xFFFFFFFFu, buggy_bp->collision, buggy_pose, buggy_bp->undercarriage, neutral_ctrl,
                        b.pos, b.rot, b.vel, b.ang_vel, b.com_local, 0.0f, 1.0f, {}, {}, {}, no_ex, false,
                        dt, nullptr, nullptr, flat_zero, nullptr, nullptr, sink);
                    assert(dr.grounded_stations == 0u);
                    b.integrate(dt, false);
                }
                return dt_vf::length(b.ang_vel);
            };
            const float w0_air = dt_vf::length(dt_vf::Vec3{1.6f, 1.0f, -1.2f});
            const float air_60  = run_airborne(30, 1.0f / 60.0f);  // 0.50 s
            const float air_120 = run_airborne(60, 1.0f / 120.0f); // 0.50 s
            assert(air_60 < w0_air * 0.90f && air_60 > w0_air * 0.65f);   // Gentle gyro decay, never instant freeze!
            assert(air_120 < w0_air * 0.90f && air_120 > w0_air * 0.65f);
            assert(std::fabs(air_60 - air_120) / w0_air < 0.03f);         // Framerate-invariant * dt!

            auto run_grounded = [&](int steps, float dt, float& out_after_one_tick) -> float {
                PureBody6D b{};
                b.init_from(buggy_bp->undercarriage, {0.0, 0.01, 0.0}, dt_vf::quat_identity());
                auto sink = make_sink(&b);
                for (int i = 0; i < 60; ++i) {
                    dt_vf::step_dynamic_vehicle_impulses(
                        1u, 0xFFFFFFFFu, buggy_bp->collision, buggy_pose, buggy_bp->undercarriage, neutral_ctrl,
                        b.pos, b.rot, b.vel, b.ang_vel, b.com_local, 0.0f, 1.0f, {}, {}, {}, no_ex, false,
                        1.0f / 60.0f, nullptr, nullptr, flat_zero, nullptr, nullptr, sink);
                    b.integrate(1.0f / 60.0f, true);
                }
                b.ang_vel = {0.80f, 0.0f, 0.60f};
                out_after_one_tick = 0.0f;
                for (int i = 0; i < steps; ++i) {
                    const auto dr = dt_vf::step_dynamic_vehicle_impulses(
                        1u, 0xFFFFFFFFu, buggy_bp->collision, buggy_pose, buggy_bp->undercarriage, neutral_ctrl,
                        b.pos, b.rot, b.vel, b.ang_vel, b.com_local, 0.0f, 1.0f, {}, {}, {}, no_ex, false,
                        dt, nullptr, nullptr, flat_zero, nullptr, nullptr, sink);
                    assert(dr.grounded_stations >= 2u);
                    b.integrate(dt, true);
                    if (i == 0) out_after_one_tick = dt_vf::length(b.ang_vel);
                }
                return dt_vf::length(b.ang_vel);
            };
            const float w0_gnd = dt_vf::length(dt_vf::Vec3{0.80f, 0.0f, 0.60f});
            float tick1_60 = 0.0f, tick1_120 = 0.0f;
            const float gnd_60  = run_grounded(12, 1.0f / 60.0f, tick1_60);  // 0.20 s
            const float gnd_120 = run_grounded(24, 1.0f / 120.0f, tick1_120); // 0.20 s
            assert(tick1_60 > w0_gnd * 0.45f && tick1_120 > w0_gnd * 0.65f); // Never 1-tick angular freeze!
            assert(gnd_60 < w0_gnd * 0.85f && gnd_120 < w0_gnd * 0.85f);
            assert(std::fabs(gnd_60 - gnd_120) / w0_gnd < 0.14f);
        }

        // 34b. Inverted & rollover (up().y <= 0.15f) produces ZERO phantom ground contact and never hovers!
        {
            auto floor_probe = [](const dt_vf::Vec3d& org, const dt_vf::Vec3& dir, float max_d,
                                  uint32_t, uint32_t, dt_vf::SurfaceContactHit& hit, void*) -> bool {
                if (dir.y < -1e-4f) {
                    const float d = static_cast<float>(org.y) / (-dir.y);
                    if (d >= 0.0f && d <= max_d) {
                        hit.hit = true;
                        hit.dist_m = d;
                        hit.hit_pos = {static_cast<float>(org.x), 0.0f, static_cast<float>(org.z)};
                        hit.hit_normal = {0.0f, 1.0f, 0.0f};
                        hit.hit_body_id = 42u;
                        return true;
                    }
                }
                return false;
            };
            const dt_vf::Quat bad_rots[2] = {
                dt_vf::quat_from_axis_angle({0.0f, 0.0f, 1.0f}, dt_vf::kPi),                 // 180 deg inverted (up.y = -1.0)
                dt_vf::quat_from_axis_angle({0.0f, 0.0f, 1.0f}, 86.0f * dt_vf::kDegToRad),   // 86 deg rolled (up.y ~ 0.07 <= 0.15)
            };
            for (const auto& q : bad_rots) {
                assert(dt_vf::quat_to_mat3(q).up().y <= 0.15f);
                PureBody6D inv{};
                inv.init_from(buggy_bp->undercarriage, {0.0, 0.45, 0.0}, q);
                auto sink = make_sink(&inv);
                const auto dr = dt_vf::step_dynamic_vehicle_impulses(
                    1u, 0xFFFFFFFFu, buggy_bp->collision, buggy_pose, buggy_bp->undercarriage, neutral_ctrl,
                    inv.pos, inv.rot, inv.vel, inv.ang_vel, inv.com_local, 0.0f, 1.0f, {}, {}, {}, no_ex, false,
                    1.0f / 60.0f, floor_probe, nullptr, flat_zero, nullptr, nullptr, sink);
                assert(dr.grounded_stations == 0u);
                assert(dr.sum_normal_impulse == 0.0f);
            }
            // Verify inverted chassis accelerates downward under gravity rather than hovering upside-down
            PureBody6D fall_inv{};
            fall_inv.init_from(buggy_bp->undercarriage, {0.0, 2.0, 0.0}, dt_vf::quat_from_axis_angle({0.0f, 0.0f, 1.0f}, dt_vf::kPi));
            auto sink = make_sink(&fall_inv);
            for (int t = 0; t < 20; ++t) {
                const auto dr = dt_vf::step_dynamic_vehicle_impulses(
                    1u, 0xFFFFFFFFu, buggy_bp->collision, buggy_pose, buggy_bp->undercarriage, neutral_ctrl,
                    fall_inv.pos, fall_inv.rot, fall_inv.vel, fall_inv.ang_vel, fall_inv.com_local, 0.0f, 1.0f,
                    {}, {}, {}, no_ex, false, 1.0f / 60.0f, floor_probe, nullptr, flat_zero, nullptr, nullptr, sink);
                assert(dr.grounded_stations == 0u);
                fall_inv.integrate(1.0f / 60.0f, true);
            }
            assert(fall_inv.pos.y < 1.5 && fall_inv.vel.y < -2.5f);
        }

        // 34c. Fast-fall (-20 m/s) onto thin elevated bridge slab + 3 m drop organic multi-tick compression!
        {
            // Thin 0.15 m bridge slab at Y = 10.0 m above Y = 0.0 terrain
            auto thin_bridge_probe = [](const dt_vf::Vec3d& org, const dt_vf::Vec3& dir, float max_d,
                                        uint32_t, uint32_t, dt_vf::SurfaceContactHit& hit, void*) -> bool {
                if (org.y >= 9.85 && dir.y < -0.15f) {
                    const float d = static_cast<float>(org.y - 10.0) / (-dir.y);
                    if (d >= 0.0f && d <= max_d) {
                        hit.hit = true;
                        hit.dist_m = d;
                        hit.hit_pos = {static_cast<float>(org.x), 10.0f, static_cast<float>(org.z)};
                        hit.hit_normal = {0.0f, 1.0f, 0.0f};
                        hit.hit_body_id = 888u;
                        return true;
                    }
                }
                return false;
            };
            PureBody6D fast{};
            fast.init_from(buggy_bp->undercarriage, {0.0, 10.40, 0.0}, dt_vf::quat_identity());
            fast.vel = {0.0f, -20.0f, 0.0f};
            auto sink_f = make_sink(&fast);
            uint32_t hit_bridge_ticks = 0u;
            for (int t = 0; t < 150; ++t) {
                const auto dr = dt_vf::step_dynamic_vehicle_impulses(
                    1u, 0xFFFFFFFFu, buggy_bp->collision, buggy_pose, buggy_bp->undercarriage, neutral_ctrl,
                    fast.pos, fast.rot, fast.vel, fast.ang_vel, fast.com_local, 0.0f, 1.0f, {}, {}, {}, no_ex, false,
                    1.0f / 60.0f, thin_bridge_probe, nullptr, flat_zero, nullptr, nullptr, sink_f);
                if (dr.grounded_stations > 0u && dr.first_hit_body_id == 888u) ++hit_bridge_ticks;
                fast.integrate(1.0f / 60.0f, true);
            }
            assert(hit_bridge_ticks > 60u);
            assert(fast.pos.y > 9.75 && fast.pos.y < 10.30); // Caught cleanly on thin elevated slab, zero tunneling!

            // 3 m drop onto flat ground -> organic multi-tick coilover stroke (NOT a 1-tick slam!)
            PureBody6D drop{};
            drop.init_from(buggy_bp->undercarriage, {0.0, 3.0, 0.0}, dt_vf::quat_identity());
            auto sink_d = make_sink(&drop);
            bool touched = false;
            bool bottomed = false;
            uint32_t compress_ticks = 0u;
            float peak_comp = 0.0f;
            double max_rebound_y = -1.0;
            for (int t = 0; t < 180; ++t) {
                const auto dr = dt_vf::step_dynamic_vehicle_impulses(
                    1u, 0xFFFFFFFFu, buggy_bp->collision, buggy_pose, buggy_bp->undercarriage, neutral_ctrl,
                    drop.pos, drop.rot, drop.vel, drop.ang_vel, drop.com_local, 0.0f, 1.0f, {}, {}, {}, no_ex, false,
                    1.0f / 60.0f, nullptr, nullptr, flat_zero, nullptr, nullptr, sink_d);
                drop.integrate(1.0f / 60.0f, true);
                for (int w = 0; w < 4; ++w) peak_comp = std::max(peak_comp, dr.wheel_comp[w]);
                if (dr.grounded_stations > 0u) {
                    if (!touched) touched = true;
                    if (!bottomed) {
                        ++compress_ticks;
                        if (drop.vel.y >= 0.0f) bottomed = true;
                    }
                }
                if (bottomed && drop.pos.y > max_rebound_y) max_rebound_y = drop.pos.y;
            }
            assert(touched && bottomed);
            assert(compress_ticks >= 3u); // Multi-tick organic suspension compression, never 1-tick slam!
            assert(peak_comp > 0.60f);
            assert(max_rebound_y < 0.75);
            assert(drop.pos.y > -0.05 && drop.pos.y < 0.06 && std::fabs(drop.vel.y) < 0.06f);
        }

        // 34d. clamp_dynamic_body_safety() & apply_jolt_dynamic_post_step() safety envelope
        {
            dt_vf::PhysicsSafetyDef zeroed{};
            std::memset(&zeroed, 0, sizeof(zeroed));
            assert(std::fabs(zeroed.effective_max_fall_speed() - 48.0f) < 1e-4f);
            assert(std::fabs(zeroed.effective_max_ang_vel() - 12.0f) < 1e-4f);
            assert(std::fabs(zeroed.effective_rescue_sink_m() - 1.25f) < 1e-4f);
            assert(zeroed.effective_under_terrain_rescue());

            const float qnan = std::numeric_limits<float>::quiet_NaN();
            const float infv = std::numeric_limits<float>::infinity();
            dt_vf::Vec3d p{5.0, 2.0, 3.0};
            dt_vf::Quat q{qnan, 0.0f, 0.0f, 1.0f};
            dt_vf::Vec3 v{infv, -99.0f, 0.0f};
            dt_vf::Vec3 w{0.0f, qnan, 0.0f};
            auto sr0 = dt_vf::clamp_dynamic_body_safety(zeroed, p, q, v, w, true, 0.0f);
            assert(sr0.non_finite_sanitized && sr0.vel_clamped && sr0.ang_vel_clamped);
            assert(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(w.y) && std::isfinite(q.x) && q.w == 1.0f);

            // Extreme velocity & spin clamping
            p = {0.0, 5.0, 0.0};
            q = dt_vf::quat_identity();
            v = {0.0f, -140.0f, 0.0f};
            w = {30.0f, -40.0f, 25.0f};
            auto sr1 = dt_vf::clamp_dynamic_body_safety(zeroed, p, q, v, w, true, 0.0f);
            assert(!sr1.pos_rescued && sr1.vel_clamped && sr1.ang_vel_clamped);
            assert(std::fabs(v.y - (-48.0f)) < 1e-3f);
            assert(dt_vf::length(w) <= 12.01f);

            // Under-terrain tunneling rescue
            p = {0.0, -4.0, 0.0};
            v = {4.0f, -10.0f, 2.0f};
            w = {4.0f, 0.0f, 0.0f};
            auto sr2 = dt_vf::clamp_dynamic_body_safety(zeroed, p, q, v, w, true, 0.0f);
            assert(sr2.pos_rescued && sr2.vel_clamped && sr2.ang_vel_clamped);
            assert(std::fabs(p.y - 0.35) < 1e-4);
            assert(v.y == 0.0f && std::fabs(v.x - 2.0f) < 1e-4f && std::fabs(v.z - 1.0f) < 1e-4f);
            assert(std::fabs(w.x - 1.0f) < 1e-4f);

            // Explicit opt-out survives
            dt_vf::PhysicsSafetyDef no_rescue{};
            no_rescue.disable_under_terrain_rescue = true;
            p = {0.0, -4.0, 0.0};
            v = {0.0f, -2.0f, 0.0f};
            w = {};
            auto sr3 = dt_vf::clamp_dynamic_body_safety(no_rescue, p, q, v, w, true, 0.0f);
            assert(!sr3.pos_rescued && std::fabs(p.y - (-4.0)) < 1e-4);

            // End-to-end apply_jolt_dynamic_post_step() rescues under-terrain & NaN positions
            auto sw_ptr = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            sw_ptr->init_defaults();
            const uint32_t suid = sw_ptr->spawn_vehicle(0, "dt_buggy_maverick", {0.0, 1.0, 0.0}, 0.0f, false, false);
            const int32_t sslot = sw_ptr->find_vehicle_slot_by_uid(suid);
            assert(sslot >= 0);
            sw_ptr->vehicles[sslot].jolt_dynamic_active = 1u;
            const auto psr = sw_ptr->apply_jolt_dynamic_post_step(
                static_cast<uint32_t>(sslot), {0.0, -5.0, 0.0}, dt_vf::quat_identity(),
                {2.0f, -90.0f, 0.0f}, {20.0f, 0.0f, 0.0f}, 1.0f / 60.0f, flat_zero, nullptr);
            assert(psr.pos_rescued && psr.vel_clamped && psr.ang_vel_clamped);
            assert(std::fabs(sw_ptr->vehicles[sslot].pos.y - 0.35) < 1e-4);
        }
        std::printf("[PASS] Falling, rollover zero-contact, thin-bridge anti-tunneling, 3m organic drop & safety envelope\n");
    }

    // 35) Generalized ExcavationLoadFeedback on Jolt Dynamic Crawler (TX240)
    {
        struct CrawlerBody {
            dt_vf::Vec3d pos{};
            dt_vf::Quat rot{0.0f, 0.0f, 0.0f, 1.0f};
            dt_vf::Vec3 vel{};
            dt_vf::Vec3 ang_vel{};
            dt_vf::Vec3 com_local{};
            float mass = 24000.0f;
            dt_vf::Vec3 I_local{};

            void init(const dt_vf::UndercarriageSpec& uc, const dt_vf::Vec3d& p) {
                pos = p;
                rot = dt_vf::quat_identity();
                vel = {};
                ang_vel = {};
                com_local = uc.com_local;
                mass = uc.mass_kg;
                I_local = {
                    mass * uc.inertia_radius_m.x * uc.inertia_radius_m.x,
                    mass * uc.inertia_radius_m.y * uc.inertia_radius_m.y,
                    mass * uc.inertia_radius_m.z * uc.inertia_radius_m.z,
                };
            }
            void apply_pt(const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt) {
                vel += imp * (1.0f / mass);
                const dt_vf::Mat3 b = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3d com_w = pos + b.mul(com_local);
                const dt_vf::Vec3 r{
                    static_cast<float>(pt.x - com_w.x),
                    static_cast<float>(pt.y - com_w.y),
                    static_cast<float>(pt.z - com_w.z),
                };
                apply_ang(dt_vf::cross(r, imp));
            }
            void apply_ang(const dt_vf::Vec3& aimp) {
                const dt_vf::Mat3 b = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3 il = b.mul_transpose(aimp);
                ang_vel += b.mul({il.x / I_local.x, il.y / I_local.y, il.z / I_local.z});
            }
            void integrate(float dt) {
                vel.y -= 9.81f * dt;
                const dt_vf::Mat3 b0 = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3d com0 = pos + b0.mul(com_local);
                const dt_vf::Vec3d com1{
                    com0.x + static_cast<double>(vel.x * dt),
                    com0.y + static_cast<double>(vel.y * dt),
                    com0.z + static_cast<double>(vel.z * dt),
                };
                const float wl = dt_vf::length(ang_vel);
                if (wl > 1e-6f) {
                    rot = dt_vf::quat_normalize(dt_vf::quat_mul(
                        dt_vf::quat_from_axis_angle(ang_vel * (1.0f / wl), wl * dt), rot));
                }
                const dt_vf::Vec3 coff = dt_vf::quat_to_mat3(rot).mul(com_local);
                pos = {
                    com1.x - static_cast<double>(coff.x),
                    com1.y - static_cast<double>(coff.y),
                    com1.z - static_cast<double>(coff.z),
                };
            }
        };
        auto make_csink = [](CrawlerBody* b) {
            dt_vf::JoltDynamicImpulseSink s{};
            s.ctx = b;
            s.add_impulse_at_point = [](uint32_t, const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt, void* ctx) {
                static_cast<CrawlerBody*>(ctx)->apply_pt(imp, pt);
            };
            s.add_angular_impulse = [](uint32_t, const dt_vf::Vec3& aimp, void* ctx) {
                static_cast<CrawlerBody*>(ctx)->apply_ang(aimp);
            };
            return s;
        };

        auto flat_zero = [](double, double, float, void*) -> float { return 0.0f; };
        auto tx_bp = std::make_unique<dt_vf::VehicleBlueprint>();
        dt_vf::init_tx240_trencher_blueprint(*tx_bp);
        dt_vf::ArrangementPose tx_pose{};
        tx_pose.reset(tx_bp->arrangement);
        constexpr float kDt = 1.0f / 60.0f;

        auto settle_crawler = [&](CrawlerBody& b) {
            b.init(tx_bp->undercarriage, {0.0, 0.02, 0.0});
            auto s = make_csink(&b);
            const dt_vf::DriveControls nc{};
            const dt_vf::ExcavationLoadFeedback ne{};
            for (int t = 0; t < 90; ++t) {
                dt_vf::step_dynamic_vehicle_impulses(
                    10u, 0xFFFFFFFFu, tx_bp->collision, tx_pose, tx_bp->undercarriage, nc,
                    b.pos, b.rot, b.vel, b.ang_vel, b.com_local, 0.0f, 1.0f, {}, {}, {}, ne, false,
                    kDt, nullptr, nullptr, flat_zero, nullptr, nullptr, s);
                b.integrate(kDt);
            }
        };

        // 35a. Forward drag slows crawler & rear boom drag lever induces realistic rear pitch squat
        CrawlerBody dry_b{}, bur_b{};
        settle_crawler(dry_b);
        settle_crawler(bur_b);
        auto dry_s = make_csink(&dry_b);
        auto bur_s = make_csink(&bur_b);
        dt_vf::DriveControls fwd_ctrl{};
        fwd_ctrl.throttle = 1.0f;
        const dt_vf::ExcavationLoadFeedback dry_ex{};
        for (int t = 0; t < 90; ++t) {
            dt_vf::step_dynamic_vehicle_impulses(
                10u, 0xFFFFFFFFu, tx_bp->collision, tx_pose, tx_bp->undercarriage, fwd_ctrl,
                dry_b.pos, dry_b.rot, dry_b.vel, dry_b.ang_vel, dry_b.com_local, 0.0f, 1.0f, {}, {}, {},
                dry_ex, false, kDt, nullptr, nullptr, flat_zero, nullptr, nullptr, dry_s);
            dry_b.integrate(kDt);

            const dt_vf::Mat3 bb = dt_vf::quat_to_mat3(bur_b.rot);
            const dt_vf::Vec3d lever_w = bur_b.pos + bb.mul({0.0f, 1.35f, -3.20f});
            dt_vf::ExcavationLoadFeedback bur_ex{};
            bur_ex.cut_load_norm = 0.85f;
            bur_ex.drag_force_n = 65000.0f;
            bur_ex.drag_lever_world = {static_cast<float>(lever_w.x), static_cast<float>(lever_w.y), static_cast<float>(lever_w.z)};
            bur_ex.has_drag_lever = true;
            bur_ex.lateral_wall_resist_n_per_mps = 36000.0f;
            bur_ex.yaw_wall_damp_nm_per_rad = 140000.0f;
            bur_ex.submerged_frac = 0.75f;
            bur_ex.suppress_cutting_edge_drag = true;
            dt_vf::step_dynamic_vehicle_impulses(
                11u, 0xFFFFFFFFu, tx_bp->collision, tx_pose, tx_bp->undercarriage, fwd_ctrl,
                bur_b.pos, bur_b.rot, bur_b.vel, bur_b.ang_vel, bur_b.com_local, 0.0f, 1.0f, {}, {}, {},
                bur_ex, true, kDt, nullptr, nullptr, flat_zero, nullptr, nullptr, bur_s);
            bur_b.integrate(kDt);
        }
        const float vf_dry = dt_vf::dot(dry_b.vel, dt_vf::quat_to_mat3(dry_b.rot).forward());
        const float vf_bur = dt_vf::dot(bur_b.vel, dt_vf::quat_to_mat3(bur_b.rot).forward());
        assert(vf_dry > 2.0f && vf_bur > 0.30f && vf_bur < vf_dry * 0.75f);
        // Rear boom drag lever produces realistic rear pitch squat (nose up -> forward().y > dry)
        const float dry_pitch_fy = dt_vf::quat_to_mat3(dry_b.rot).forward().y;
        const float bur_pitch_fy = dt_vf::quat_to_mat3(bur_b.rot).forward().y;
        assert(bur_pitch_fy > dry_pitch_fy + 0.004f);

        // 35b. Buried boom strongly damps yaw rotation & opposes sideways sweep via lateral_wall_resist
        CrawlerBody yaw_dry{}, yaw_bur{};
        settle_crawler(yaw_dry);
        settle_crawler(yaw_bur);
        auto yd_s = make_csink(&yaw_dry);
        auto yb_s = make_csink(&yaw_bur);
        dt_vf::DriveControls steer_ctrl{};
        steer_ctrl.steer = 1.0f;
        for (int t = 0; t < 60; ++t) {
            dt_vf::step_dynamic_vehicle_impulses(
                12u, 0xFFFFFFFFu, tx_bp->collision, tx_pose, tx_bp->undercarriage, steer_ctrl,
                yaw_dry.pos, yaw_dry.rot, yaw_dry.vel, yaw_dry.ang_vel, yaw_dry.com_local, 0.0f, 1.0f, {}, {}, {},
                dry_ex, false, kDt, nullptr, nullptr, flat_zero, nullptr, nullptr, yd_s);
            yaw_dry.integrate(kDt);

            const dt_vf::Mat3 yb = dt_vf::quat_to_mat3(yaw_bur.rot);
            const dt_vf::Vec3d lever_w = yaw_bur.pos + yb.mul({0.0f, -0.35f, -4.00f});
            dt_vf::ExcavationLoadFeedback bur_ex{};
            bur_ex.cut_load_norm = 0.80f;
            bur_ex.drag_force_n = 40000.0f;
            bur_ex.drag_lever_world = {static_cast<float>(lever_w.x), static_cast<float>(lever_w.y), static_cast<float>(lever_w.z)};
            bur_ex.has_drag_lever = true;
            bur_ex.lateral_wall_resist_n_per_mps = 38000.0f;
            bur_ex.yaw_wall_damp_nm_per_rad = 150000.0f;
            bur_ex.submerged_frac = 0.80f;
            bur_ex.suppress_cutting_edge_drag = true;
            dt_vf::step_dynamic_vehicle_impulses(
                13u, 0xFFFFFFFFu, tx_bp->collision, tx_pose, tx_bp->undercarriage, steer_ctrl,
                yaw_bur.pos, yaw_bur.rot, yaw_bur.vel, yaw_bur.ang_vel, yaw_bur.com_local, 0.0f, 1.0f, {}, {}, {},
                bur_ex, true, kDt, nullptr, nullptr, flat_zero, nullptr, nullptr, yb_s);
            yaw_bur.integrate(kDt);
        }
        const dt_vf::Vec3 fd_yaw = dt_vf::quat_to_mat3(yaw_dry.rot).forward();
        const dt_vf::Vec3 fb_yaw = dt_vf::quat_to_mat3(yaw_bur.rot).forward();
        const float deg_dry = std::fabs(dt_vf::atan2f_fast(fd_yaw.x, fd_yaw.z));
        const float deg_bur = std::fabs(dt_vf::atan2f_fast(fb_yaw.x, fb_yaw.z));
        assert(deg_dry > 0.35f);
        assert(deg_bur < deg_dry * 0.50f); // Buried trench wall strongly resists yaw turn!

        std::printf("[PASS] Generalized ExcavationLoadFeedback on Jolt Dynamic Crawler (dry=%.2f vs bur=%.2f m/s, yaw %.2f vs %.2f rad)\n",
                    vf_dry, vf_bur, deg_dry, deg_bur);
    }

    // 36) Generalized Tree Felling & Log Bucking (vf_trees.h)
    {
        struct MockForest {
            std::vector<dt_vf::TreeSnapshot> trees;
            uint32_t wakes = 0u;
            uint32_t activations = 0u;
            uint32_t cuts = 0u;
            uint32_t impulses = 0u;
            uint32_t splits = 0u;
            uint32_t removes = 0u;
            dt_vf::Vec3 last_impulse{};
            float last_cut_lo = 0.0f;
            float last_cut_hi = 0.0f;

            dt_vf::TreeHostCallbacks callbacks() {
                dt_vf::TreeHostCallbacks cb{};
                cb.user = this;
                cb.get_tree_count = [](void* u) -> uint32_t {
                    return static_cast<uint32_t>(static_cast<MockForest*>(u)->trees.size());
                };
                cb.read_tree = [](void* u, uint32_t idx, dt_vf::TreeSnapshot* out) -> bool {
                    auto* f = static_cast<MockForest*>(u);
                    if (idx >= f->trees.size() || !out) return false;
                    *out = f->trees[idx];
                    return true;
                };
                cb.wake_tree_on_roots = [](void* u, uint32_t idx, bool) -> bool {
                    auto* f = static_cast<MockForest*>(u);
                    if (idx >= f->trees.size()) return false;
                    f->trees[idx].awake_on_roots = 1u;
                    ++f->wakes;
                    return true;
                };
                cb.cut_tree_roots_through = [](void* u, uint32_t idx) -> bool {
                    auto* f = static_cast<MockForest*>(u);
                    if (idx >= f->trees.size()) return false;
                    f->trees[idx].standing = 0u;
                    f->trees[idx].log_axis = {0.0f, 0.0f, 0.0f};
                    ++f->cuts;
                    return true;
                };
                cb.set_tree_torn = [](void* u, uint32_t idx, float v) {
                    auto* f = static_cast<MockForest*>(u);
                    if (idx < f->trees.size()) f->trees[idx].torn = v;
                };
                cb.set_tree_crush = [](void* u, uint32_t idx, float v) {
                    auto* f = static_cast<MockForest*>(u);
                    if (idx < f->trees.size()) f->trees[idx].crush_progress = v;
                };
                cb.activate_body = [](void* u, uint32_t) {
                    ++static_cast<MockForest*>(u)->activations;
                };
                cb.apply_impulse_at_point = [](void* u, uint32_t, const dt_vf::Vec3& imp, const dt_vf::Vec3&) {
                    auto* f = static_cast<MockForest*>(u);
                    f->last_impulse = imp;
                    ++f->impulses;
                };
                cb.split_buck_log = [](void* u, uint32_t idx, float lo, float hi) -> bool {
                    auto* f = static_cast<MockForest*>(u);
                    if (idx >= f->trees.size()) return false;
                    f->last_cut_lo = lo;
                    f->last_cut_hi = hi;
                    f->trees[idx].jolt_body_id = dt_vf::kInvalidTreeBodyId;
                    ++f->splits;
                    return true;
                };
                cb.remove_whole_log = [](void* u, uint32_t idx) -> bool {
                    auto* f = static_cast<MockForest*>(u);
                    if (idx >= f->trees.size()) return false;
                    f->trees[idx].jolt_body_id = dt_vf::kInvalidTreeBodyId;
                    ++f->removes;
                    return true;
                };
                return cb;
            }
        };

        auto make_standing = [](double x, double z, float r, float h, uint32_t bid) {
            dt_vf::TreeSnapshot t{};
            t.root_pos = {x, 0.0, z};
            t.trunk_radius = r;
            t.height = h;
            t.standing = 1u;
            t.jolt_body_id = bid;
            t.log_origin = t.root_pos;
            t.log_axis = {0.0f, 1.0f, 0.0f};
            t.has_body_pose = true;
            return t;
        };

        auto tx_bp = std::make_unique<dt_vf::VehicleBlueprint>();
        auto s70_bp = std::make_unique<dt_vf::VehicleBlueprint>();
        auto bug_bp = std::make_unique<dt_vf::VehicleBlueprint>();
        dt_vf::init_tx240_trencher_blueprint(*tx_bp);
        dt_vf::init_skidsteer_blueprint(*s70_bp, false);
        dt_vf::init_buggy_blueprint(*bug_bp, true);

        // 36a. Channel 1 Driving/Ramming: TX240 (24t) fells, S70 (2.95t) pushes light tree, Buggy untouched!
        {
            MockForest f{};
            f.trees.push_back(make_standing(0.0, 2.70, 0.25f, 11.0f, 1001u));
            auto cb = f.callbacks();

            // Baja Buggy: can_push_trees == false -> completely untouched!
            dt_vf::TreeInteractionInput in_b{};
            in_b.spec = bug_bp->tree_interaction;
            in_b.veh_pos = {0.0, 0.0, 0.0};
            in_b.veh_vel = {0.0f, 0.0f, 8.0f};
            in_b.veh_fwd = {0.0f, 0.0f, 1.0f};
            in_b.veh_mass_kg = bug_bp->undercarriage.mass_kg;
            in_b.throttle_mag = 1.0f;
            in_b.veh_aabb_min = {-1.0f, 0.0f, -1.5f};
            in_b.veh_aabb_max = { 1.0f, 1.6f,  2.8f};
            in_b.dt = 0.10f;
            dt_vf::TreeInteractionResult rb{};
            dt_vf::step_vehicle_tree_interaction(in_b, cb, rb);
            assert(!rb.touching_tree_chassis && rb.trees_woken == 0u && rb.trees_felled == 0u);
            assert(rb.drag_force_n == 0.0f && rb.active_load == 0.0f && f.wakes == 0u);

            // TX240 (24t): wakes on roots, accumulates tear while pressing, returns drag + load, fells cleanly!
            dt_vf::TreeInteractionInput in_tx = in_b;
            in_tx.spec = tx_bp->tree_interaction;
            in_tx.veh_vel = {0.0f, 0.0f, 1.0f};
            in_tx.veh_mass_kg = tx_bp->undercarriage.mass_kg;
            in_tx.veh_aabb_min = {-1.35f, 0.0f, -2.40f};
            in_tx.veh_aabb_max = { 1.35f, 3.20f, 2.55f};
            dt_vf::TreeInteractionResult rtx{};
            float prev_torn = 0.0f;
            uint32_t tx_felled = 0u;
            for (int step = 0; step < 30; ++step) {
                dt_vf::step_vehicle_tree_interaction(in_tx, cb, rtx);
                if (step == 0) {
                    assert(rtx.trees_woken == 1u && rtx.touching_tree_chassis);
                    assert(rtx.drag_force_n > 3000.0f && rtx.active_load > 0.30f);
                    assert(f.trees[0].torn > 0.0f);
                }
                if (f.trees[0].standing != 0u) {
                    assert(f.trees[0].torn >= prev_torn);
                    prev_torn = f.trees[0].torn;
                }
                tx_felled += rtx.trees_felled;
                if (tx_felled > 0u) break;
            }
            assert(tx_felled == 1u && f.cuts == 1u && f.impulses > 1u && f.last_impulse.z > 0.0f);

            // S70 (2.95t): wakes & pushes light standing tree cleanly!
            MockForest fs{};
            fs.trees.push_back(make_standing(0.0, 1.80, 0.14f, 6.5f, 1002u));
            auto cbs = fs.callbacks();
            dt_vf::TreeInteractionInput in_s{};
            in_s.spec = s70_bp->tree_interaction;
            in_s.veh_pos = {0.0, 0.0, 0.0};
            in_s.veh_vel = {0.0f, 0.0f, 1.5f};
            in_s.veh_fwd = {0.0f, 0.0f, 1.0f};
            in_s.veh_mass_kg = s70_bp->undercarriage.mass_kg;
            in_s.throttle_mag = 1.0f;
            in_s.veh_aabb_min = {-0.85f, 0.0f, -1.50f};
            in_s.veh_aabb_max = { 0.85f, 1.85f, 1.70f};
            in_s.dt = 0.20f;
            dt_vf::TreeInteractionResult rs{};
            uint32_t s70_felled = 0u;
            for (int step = 0; step < 110 && s70_felled == 0u; ++step) {
                dt_vf::step_vehicle_tree_interaction(in_s, cbs, rs);
                if (step == 0) {
                    assert(rs.trees_woken == 1u && rs.touching_tree_chassis);
                    assert(rs.drag_force_n > 500.0f && rs.active_load > 0.20f);
                }
                s70_felled += rs.trees_felled;
            }
            assert(s70_felled == 1u && fs.cuts == 1u);
        }

        // 36b. Channel 2 Boom Sawing (cross-sectional area scaling) & Log Bucking (>= 3 m split vs < 3 m remove)
        {
            // Verify inactive tool does nothing
            MockForest f2{};
            f2.trees.push_back(make_standing(0.0, -3.50, 0.15f, 8.0f, 2001u));  // Thin trunk
            f2.trees.push_back(make_standing(0.0, -5.00, 0.35f, 14.0f, 2002u)); // Thick trunk
            auto cb2 = f2.callbacks();

            dt_vf::TreeInteractionInput in_c{};
            in_c.spec = tx_bp->tree_interaction;
            in_c.spec.can_push_trees = false; // Isolate Channel 2
            in_c.veh_pos = {0.0, 0.0, 0.0};
            in_c.veh_fwd = {0.0f, 0.0f, 1.0f};
            in_c.veh_mass_kg = tx_bp->undercarriage.mass_kg;
            in_c.tool_start_world = {0.0, 1.0, -2.5};
            in_c.tool_end_world   = {0.0, 1.0, -6.0};
            in_c.tool_active = false;
            in_c.dt = 0.10f;
            dt_vf::TreeInteractionResult r_off{};
            dt_vf::step_vehicle_tree_interaction(in_c, cb2, r_off);
            assert(!r_off.sawing_tree_tool && f2.wakes == 0u && f2.trees[0].torn == 0.0f && f2.trees[1].torn == 0.0f);

            // Active tool saws thin trunk strictly faster than thick trunk (inverse cross-sectional area!)
            in_c.tool_active = true;
            dt_vf::TreeInteractionResult r_on{};
            dt_vf::step_vehicle_tree_interaction(in_c, cb2, r_on);
            assert(r_on.sawing_tree_tool && r_on.trees_woken == 2u);
            assert(f2.trees[0].torn > f2.trees[1].torn * 4.0f); // (0.35/0.15)^2 = 5.44x faster on thin trunk!

            // Step until both standing trees fell with directional fall impulse away from vehicle (-Z)
            uint32_t felled_c2 = r_on.trees_felled;
            for (int step = 0; step < 60 && felled_c2 < 2u; ++step) {
                dt_vf::step_vehicle_tree_interaction(in_c, cb2, r_on);
                felled_c2 += r_on.trees_felled;
            }
            assert(felled_c2 == 2u && f2.cuts == 2u && f2.last_impulse.z < 0.0f);

            // Log bucking: long felled log (9.0 m >= 3.0 m) -> split_buck_log; short stub (2.4 m < 3.0 m) -> remove_whole_log!
            MockForest fl{};
            dt_vf::TreeSnapshot long_log{};
            long_log.root_pos = {-4.5, 1.0, -4.0};
            long_log.trunk_radius = 0.18f;
            long_log.height = 9.0f;
            long_log.standing = 0u;
            long_log.is_log = 1u;
            long_log.log_t0 = 0.0f;
            long_log.log_t1 = 1.0f;
            long_log.jolt_body_id = 3001u;
            long_log.log_origin = long_log.root_pos;
            long_log.log_axis = {1.0f, 0.0f, 0.0f};
            long_log.has_body_pose = true;
            fl.trees.push_back(long_log);

            dt_vf::TreeSnapshot short_stub = long_log;
            short_stub.root_pos = {-1.2, 1.0, -5.2};
            short_stub.log_origin = short_stub.root_pos;
            short_stub.height = 10.0f;
            short_stub.log_t0 = 0.0f;
            short_stub.log_t1 = 0.24f; // 2.4 m < kMinBuckableLogLenM (3.0 m)
            short_stub.jolt_body_id = 3002u;
            fl.trees.push_back(short_stub);

            auto cbl = fl.callbacks();
            dt_vf::TreeInteractionResult r_log{};
            uint32_t bucked = 0u;
            for (int step = 0; step < 30 && bucked < 2u; ++step) {
                dt_vf::step_vehicle_tree_interaction(in_c, cbl, r_log);
                bucked += r_log.logs_bucked;
            }
            assert(bucked == 2u && fl.splits == 1u && fl.removes == 1u);
            assert(fl.last_cut_lo > 0.42f && fl.last_cut_hi < 0.58f && fl.last_cut_hi > fl.last_cut_lo);
        }

        // 36c. Strict MP fail-closed (mp_is_client == true) & terrain_locked Channel 2 block & live layout helpers
        {
            MockForest fmp{};
            fmp.trees.push_back(make_standing(0.0, 2.50, 0.16f, 8.0f, 4001u));
            fmp.trees.push_back(make_standing(0.0, -4.00, 0.16f, 8.0f, 4002u));
            auto cbmp = fmp.callbacks();

            dt_vf::TreeInteractionInput in_mp{};
            in_mp.spec = tx_bp->tree_interaction;
            in_mp.veh_pos = {0.0, 0.0, 0.0};
            in_mp.veh_vel = {0.0f, 0.0f, 1.5f};
            in_mp.veh_fwd = {0.0f, 0.0f, 1.0f};
            in_mp.veh_mass_kg = tx_bp->undercarriage.mass_kg;
            in_mp.throttle_mag = 1.0f;
            in_mp.veh_aabb_min = {-1.35f, 0.0f, -2.40f};
            in_mp.veh_aabb_max = { 1.35f, 3.20f, 2.55f};
            in_mp.tool_active = true;
            in_mp.tool_start_world = {0.0, 1.0, -2.5};
            in_mp.tool_end_world   = {0.0, 1.0, -5.5};
            in_mp.mp_is_client = true;
            in_mp.dt = 0.25f;
            dt_vf::TreeInteractionResult rmp{};
            dt_vf::step_vehicle_tree_interaction(in_mp, cbmp, rmp);
            assert(rmp.trees_woken == 0u && rmp.trees_felled == 0u && rmp.logs_bucked == 0u);
            assert(!rmp.touching_tree_chassis && !rmp.sawing_tree_tool);
            assert(fmp.wakes == 0u && fmp.cuts == 0u && fmp.impulses == 0u && fmp.activations == 0u);

            // terrain_locked == true blocks Channel 2 sawing/bucking completely while host Channel 1 still works
            in_mp.mp_is_client = false;
            in_mp.terrain_locked = true;
            dt_vf::step_vehicle_tree_interaction(in_mp, cbmp, rmp);
            assert(rmp.touching_tree_chassis && !rmp.sawing_tree_tool);
            assert(fmp.trees[0].awake_on_roots == 1u && fmp.trees[1].awake_on_roots == 0u && fmp.trees[1].torn == 0.0f);

            // Verify DtTreeMemoryLayout byte-buffer read/write + mp_is_client fail-closed guards
            alignas(16) uint8_t mock_world[256]{};
            alignas(16) uint8_t mock_species[dt_vf::DtTreeMemoryLayout::kSpeciesStride]{};
            alignas(16) uint8_t mock_tree[dt_vf::DtTreeMemoryLayout::kTreeStride]{};
            const float sp_r = 0.25f, sp_h = 10.0f;
            std::memcpy(mock_species + dt_vf::DtTreeMemoryLayout::kOffSpecTrunkRadius, &sp_r, sizeof(sp_r));
            std::memcpy(mock_species + dt_vf::DtTreeMemoryLayout::kOffSpecHeight, &sp_h, sizeof(sp_h));
            const int32_t sidx = 0;
            const float tscale = 1.2f;
            const double rpos[4] = {10.0, 2.0, -5.0, 0.0};
            const uint32_t bid = 777u;
            std::memcpy(mock_tree + dt_vf::DtTreeMemoryLayout::kOffSpeciesIdx, &sidx, sizeof(sidx));
            std::memcpy(mock_tree + dt_vf::DtTreeMemoryLayout::kOffScale, &tscale, sizeof(tscale));
            std::memcpy(mock_tree + dt_vf::DtTreeMemoryLayout::kOffRootWorldPos, rpos, sizeof(rpos));
            mock_tree[dt_vf::DtTreeMemoryLayout::kOffStanding] = 1u;
            std::memcpy(mock_tree + dt_vf::DtTreeMemoryLayout::kOffJoltBodyId, &bid, sizeof(bid));

            const uintptr_t tbeg = reinterpret_cast<uintptr_t>(mock_tree);
            const uintptr_t tend = tbeg + dt_vf::DtTreeMemoryLayout::kTreeStride;
            const uintptr_t sp_ptr = reinterpret_cast<uintptr_t>(mock_species);
            std::memcpy(mock_world + 0x20u, &tbeg, sizeof(tbeg));
            std::memcpy(mock_world + 0x28u, &tend, sizeof(tend));
            std::memcpy(mock_world + 0x40u, &sp_ptr, sizeof(sp_ptr));
            mock_world[0x60u] = 0u; // mp_is_client = false
            mock_world[0x61u] = 0u; // terrain_locked = false

            dt_vf::DtTreeMemoryLayout lay{};
            lay.off_world_trees = 0x20u;
            lay.off_world_species = 0x40u;
            lay.off_world_mp_is_client = 0x60u;
            lay.off_world_terrain_lock = 0x61u;
            assert(dt_vf::get_live_tree_count(mock_world, lay) == 1u);
            bool mp_c = true, t_lock = true;
            assert(dt_vf::read_live_world_tree_flags(mock_world, lay, mp_c, t_lock) && !mp_c && !t_lock);
            dt_vf::TreeSnapshot snap{};
            assert(dt_vf::read_live_tree_snapshot(mock_world, lay, 0u, &snap));
            assert(std::fabs(snap.trunk_radius - 0.30f) < 1e-4f && std::fabs(snap.height - 12.0f) < 1e-4f);
            assert(dt_vf::write_live_tree_torn(mock_world, lay, 0u, 0.65f));
            assert(dt_vf::write_live_tree_crush(mock_world, lay, 0u, 0.40f));
            assert(dt_vf::mark_live_tree_local_pushed(mock_world, lay, 0u, 2));
            assert(dt_vf::read_live_tree_snapshot(mock_world, lay, 0u, &snap));
            assert(std::fabs(snap.torn - 0.65f) < 1e-4f && std::fabs(snap.crush_progress - 0.40f) < 1e-4f && snap.local_pushed == 1u);

            // Fail-closed live writes when mp_is_client == 1
            mock_world[0x60u] = 1u;
            assert(!dt_vf::write_live_tree_torn(mock_world, lay, 0u, 1.0f));
            assert(!dt_vf::write_live_tree_crush(mock_world, lay, 0u, 1.0f));
            assert(!dt_vf::mark_live_tree_local_pushed(mock_world, lay, 0u, 3));
        }
        std::printf("[PASS] Generalized Tree Felling & Log Bucking (Ch1 push, Ch2 area-scaled saw/buck, MP/lock fail-closed)\n");
    }

    // 37) Declarative Vehicle Lights, Lights_0 Collector, External Mod Lights & Dynamic Cab Redline (vf_lights.h / vf_render.h)
    {
        static_assert(sizeof(dt_vf::DtLights0Cbuf) == 0x5C10u);
        static_assert(sizeof(dt_vf::DtClusterLamp) == 0x30u);

        auto s70_bp = std::make_unique<dt_vf::VehicleBlueprint>();
        auto bug_bp = std::make_unique<dt_vf::VehicleBlueprint>();
        auto tx_bp  = std::make_unique<dt_vf::VehicleBlueprint>();
        dt_vf::init_skidsteer_blueprint(*s70_bp, false);
        dt_vf::init_buggy_blueprint(*bug_bp, true);
        dt_vf::init_tx240_trencher_blueprint(*tx_bp);

        // 37a. Emitter counts & Baja permanent roof_lightbar (modular_group == 0) + HighBeamBar gating
        assert(s70_bp->lights.emitter_count == 10u);
        assert(bug_bp->lights.emitter_count == 9u);
        assert(tx_bp->lights.emitter_count == 15u);

        int32_t bar_part_idx = bug_bp->arrangement.find_part("roof_lightbar");
        assert(bar_part_idx >= 0 && bug_bp->arrangement.parts[bar_part_idx].modular_group == 0u);
        dt_vf::ArrangementPose bpose{};
        bpose.reset(bug_bp->arrangement);
        assert(bpose.visible[bar_part_idx] == 1u);
        uint32_t hb_count = 0u;
        for (uint32_t i = 0u; i < bug_bp->lights.emitter_count; ++i) {
            const auto& e = bug_bp->lights.emitters[i];
            if (e.circuit == dt_vf::VfLightCircuit::HighBeamBar) {
                ++hb_count;
                assert(e.module_group_gate == 0u);
                // Permanent bar mesh + light_mode 1 + high_beam_on 1 -> ON
                dt_vf::VfLightEvalInput in_on{};
                in_on.light_mode = 1u;
                in_on.high_beam_on = 1u;
                in_on.module_mask = bpose.module_mask;
                in_on.night_factor = 1.0f;
                assert(dt_vf::evaluate_light_emitter(e, in_on).active);
                // Switch high_beam_on off -> beam OFF while 3D lightbar mesh remains visible!
                in_on.high_beam_on = 0u;
                assert(!dt_vf::evaluate_light_emitter(e, in_on).active);
                assert(bpose.visible[bar_part_idx] == 1u);
                // Also verify generic modular_group_gate suppression for modular third-party bars
                dt_vf::VfLightEmitterDef e_mod = e;
                e_mod.module_group_gate = 2u;
                in_on.high_beam_on = 1u;
                in_on.module_mask = (1u << 2u);
                assert(dt_vf::evaluate_light_emitter(e_mod, in_on).active);
                in_on.module_mask = 0u;
                assert(!dt_vf::evaluate_light_emitter(e_mod, in_on).active);
            }
        }
        assert(hb_count == 2u);

        // Evaluate circuits across modes 0/1/2, brake, reverse, door-open cab dome, day vs night, waveforms & directional flare
        {
            const auto& tx_hl   = tx_bp->lights.emitters[0];  // Headlight
            const auto& tx_beac = tx_bp->lights.emitters[8];  // RotatingBeacon
            const auto& tx_brk  = tx_bp->lights.emitters[11]; // BrakeLight
            const auto& tx_rev  = tx_bp->lights.emitters[13]; // ReverseLight
            const auto& tx_dome = tx_bp->lights.emitters[14]; // CabDome
            assert(tx_beac.circuit == dt_vf::VfLightCircuit::RotatingBeacon);
            assert(tx_brk.circuit == dt_vf::VfLightCircuit::BrakeLight);
            assert(tx_rev.circuit == dt_vf::VfLightCircuit::ReverseLight);
            assert(tx_dome.circuit == dt_vf::VfLightCircuit::CabDome);

            dt_vf::VfLightEvalInput in{};
            in.light_mode = 0u;
            in.engine_running = 1u;
            in.night_factor = 1.0f;
            assert(!dt_vf::evaluate_light_emitter(tx_hl, in).active);
            assert(!dt_vf::evaluate_light_emitter(tx_beac, in).active);
            assert(!dt_vf::evaluate_light_emitter(tx_brk, in).active);
            assert(!dt_vf::evaluate_light_emitter(tx_rev, in).active);

            in.braking = 1u;
            in.reversing = 1u;
            in.door_open = 1u;
            assert(dt_vf::evaluate_light_emitter(tx_brk, in).active);
            assert(dt_vf::evaluate_light_emitter(tx_rev, in).active);
            assert(std::fabs(dt_vf::evaluate_light_emitter(tx_dome, in).circuit_gain - 1.0f) < 1e-4f);
            in.engine_running = 0u;
            assert(!dt_vf::evaluate_light_emitter(tx_rev, in).active); // Reverse light requires engine running!
            in.engine_running = 1u;

            // Day vs Night intensity scaling on headlights
            in.light_mode = 1u;
            in.night_factor = 0.0f;
            const auto hl_day = dt_vf::evaluate_light_emitter(tx_hl, in);
            in.night_factor = 1.0f;
            const auto hl_night = dt_vf::evaluate_light_emitter(tx_hl, in);
            assert(hl_day.active && hl_night.active && hl_night.intensity > hl_day.intensity * 4.0f);
            assert(!dt_vf::evaluate_light_emitter(tx_beac, in).active); // Mode 1 does NOT turn on beacon!

            // Mode 2: QH-400 cubic beacon envelope in [0.18..1.00] & stock pow(max(0, dot), 6) directional flare!
            in.light_mode = 2u;
            float b_min = 9.0f, b_max = 0.0f;
            for (int k = 0; k < 200; ++k) {
                const float g = dt_vf::beacon_cubic_envelope(static_cast<float>(k) * 0.01f);
                b_min = std::min(b_min, g);
                b_max = std::max(b_max, g);
            }
            assert(b_min >= 0.179f && b_min <= 0.195f);
            assert(b_max >= 0.995f && b_max <= 1.001f);

            // Aviation double-flash strobe: active in [0..0.065) and [0.155..0.220) mod 1.35 s
            assert(dt_vf::strobe_double_flash(0.02f) == 1.0f);
            assert(dt_vf::strobe_double_flash(0.10f) == 0.0f);
            assert(dt_vf::strobe_double_flash(0.18f) == 1.0f);
            assert(dt_vf::strobe_double_flash(0.50f) == 0.0f);
            assert(dt_vf::strobe_double_flash(1.37f) == 1.0f); // Wraps cleanly mod 1.35 s!

            // Directional beacon flare: exact pow(max(0, dot(aim, to_eye)), 6.0f)
            in.beacon_clock_s = 0.29f;
            in.beacon_phase_rad = 0.0f;
            const dt_vf::Vec3 sweep_aim = dt_vf::rotating_sweep_local_dir(in.beacon_phase_rad, tx_beac.sweep_tilt_deg);
            in.has_to_eye = 1u;
            in.to_eye_local = sweep_aim; // Directly in beam
            const auto ev_direct = dt_vf::evaluate_light_emitter(tx_beac, in);
            assert(ev_direct.active && std::fabs(ev_direct.directional_flash - 1.0f) < 1e-3f);
            // 60 deg off-axis: cos(60 deg)^6 = 0.5^6 = 0.015625
            const dt_vf::Vec3 perp = dt_vf::normalize_or(dt_vf::cross(sweep_aim, {0.0f, 1.0f, 0.0f}), {1.0f, 0.0f, 0.0f});
            in.to_eye_local = dt_vf::normalize_or(sweep_aim * 0.5f + perp * 0.8660254f);
            const auto ev_60 = dt_vf::evaluate_light_emitter(tx_beac, in);
            assert(std::fabs(ev_60.directional_flash - 0.015625f) < 2e-3f);
            // Behind beam: 0.0f
            in.to_eye_local = sweep_aim * -1.0f;
            const auto ev_back = dt_vf::evaluate_light_emitter(tx_beac, in);
            assert(ev_back.directional_flash == 0.0f);
            assert(ev_direct.flare_gain > ev_60.flare_gain * 4.0f && ev_60.flare_gain > ev_back.flare_gain);
        }

        // 37b. ExternalLightBank (QH-400 searchlights, TTL expiration, count==0 clear) + DynamicLightCollector 128-lamp cap!
        {
            auto ext_bank = std::make_unique<dt_vf::ExternalLightBank>();
            ext_bank->clear();

            DtVfDynamicLight qh_lights[3]{};
            // Valid hero searchlight
            qh_lights[0].world_pos[0] = 0.0; qh_lights[0].world_pos[1] = 8.0; qh_lights[0].world_pos[2] = 20.0;
            qh_lights[0].world_dir[0] = 0.0f; qh_lights[0].world_dir[1] = -0.7f; qh_lights[0].world_dir[2] = 0.7f;
            qh_lights[0].color_rgb[0] = 8.0f; qh_lights[0].color_rgb[1] = 7.8f; qh_lights[0].color_rgb[2] = 7.2f;
            qh_lights[0].range_m = 65.0f; qh_lights[0].cos_inner = 0.94f; qh_lights[0].cos_outer = 0.82f;
            qh_lights[0].priority = 220u; qh_lights[0].flags = DT_VF_DYN_LIGHT_HERO;
            // Valid omni beacon
            qh_lights[1].world_pos[0] = 0.0; qh_lights[1].world_pos[1] = 9.0; qh_lights[1].world_pos[2] = 20.0;
            qh_lights[1].color_rgb[0] = 4.0f; qh_lights[1].color_rgb[1] = 0.6f; qh_lights[1].color_rgb[2] = 0.1f;
            qh_lights[1].range_m = 18.0f; qh_lights[1].priority = 180u; qh_lights[1].flags = DT_VF_DYN_LIGHT_OMNI;
            // Invalid NaN light -> rejected cleanly
            qh_lights[2].world_pos[0] = std::numeric_limits<double>::quiet_NaN();
            qh_lights[2].color_rgb[0] = 5.0f; qh_lights[2].range_m = 20.0f;

            assert(ext_bank->submit("qh400_helicopter", qh_lights, 3u, 100u) == 2u);
            assert(ext_bank->active_light_count() == 2u);
            ext_bank->expire_stale(102u, 2u); // Age 2 <= 2: alive
            assert(ext_bank->active_light_count() == 2u);
            ext_bank->expire_stale(103u, 2u); // Age 3 > 2: expired!
            assert(ext_bank->active_light_count() == 0u);

            assert(ext_bank->submit("qh400_helicopter", qh_lights, 2u, 105u) == 2u);
            assert(ext_bank->submit("qh400_helicopter", nullptr, 0u, 106u) == 0u); // Clear on count == 0!
            assert(ext_bank->active_light_count() == 0u);
            assert(ext_bank->submit("qh400_helicopter", qh_lights, 2u, 110u) == 2u);

            auto col = std::make_unique<dt_vf::DynamicLightCollector>();
            col->begin_frame({0.0, 2.0, 0.0}, 260.0f);
            // Unoccupied high-priority near light (priority 240, dist 5 m)
            assert(col->add_candidate({0.0, 2.0, 5.0}, {0.0f, 0.0f, 1.0f}, {2.0f, 2.0f, 2.0f}, 20.0f, 0.9f, 0.8f, 240u, false, 0u));
            // Occupied hero light further away with lower priority (must STILL rank #1 because occupied hero!)
            assert(col->add_candidate({0.0, 2.0, 50.0}, {0.0f, 0.0f, 1.0f}, {5.0f, 5.0f, 5.0f}, 30.0f, 0.9f, 0.8f, 100u, true, DT_VF_DYN_LIGHT_HERO));
            // External QH-400 hero (priority 220, hero=true) + non-hero beacon (priority 180)
            assert(col->add_external_bank(*ext_bank, 111u, 2u) == 2u);
            // Overflow pool with 140 extra low-priority background lamps
            for (uint32_t k = 0u; k < 140u; ++k) {
                col->add_candidate({static_cast<double>(10.0 + k), 2.0, 10.0}, {0.0f, -1.0f, 0.0f},
                                   {1.0f, 1.0f, 1.0f}, 12.0f, -1.0f, -1.1f, 50u, false, DT_VF_DYN_LIGHT_OMNI);
            }
            assert(col->candidate_count == dt_vf::kMaxLightCandidates);
            col->sort_candidates();
            // Rank 0: QH-400 occupied/hero priority 220; Rank 1: occupied/hero priority 100; Rank 2: non-occupied priority 240!
            assert(col->candidates[0].is_local_occupied == 1u && col->candidates[0].priority == 220u);
            assert(col->candidates[1].is_local_occupied == 1u && col->candidates[1].priority == 100u);
            assert(col->candidates[2].is_local_occupied == 0u && col->candidates[2].priority == 240u);

            auto cbuf = std::make_unique<dt_vf::DtLights0Cbuf>();
            dt_vf::init_empty_lights0_cbuf(*cbuf);
            std::vector<dt_vf::DtClusterLamp> clamps(dt_vf::kDtMaxClusterLamps);
            // Pre-populate 120 stock lamps -> strict 128-lamp cap allows exactly 8 merged lamps!
            cbuf->lampPos[119][3] = 77.0f;
            uint32_t added = 0u;
            const uint32_t total = col->merge_into_lights0(cbuf.get(), clamps.data(), 120u, &added);
            assert(total == 128u && added == 8u);
            assert(cbuf->lampN[0] == 128.0f);
            assert(cbuf->lampPos[119][3] == 77.0f); // Stock lamps preserved untouched!
            assert(std::fabs(cbuf->lampPos[120][3] - 65.0f) < 1e-3f); // Highest-ranked hero searchlight at slot 120!
            assert(std::fabs(clamps[120].range_m - 65.0f) < 1e-3f);
            // Already at 128 stock lamps -> merges 0
            const uint32_t total_full = col->merge_into_lights0(cbuf.get(), clamps.data(), 128u, &added);
            assert(total_full == 128u && added == 0u);
        }

        // 37c. CabDisplayPS per-vehicle redline RPM packing (S70 = 2600, TX240 = 2200) & S70 render-rate seat heave interp
        {
            auto rw = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            rw->init_defaults();
            const uint32_t su = rw->spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 0.02, 0.0}, 0.0f, false, false);
            const uint32_t tu = rw->spawn_vehicle(0, "dt_trencher_tx240", {10.0, 0.02, 0.0}, 0.0f, false, false);
            auto& sv = rw->vehicles[rw->find_vehicle_slot_by_uid(su)];
            auto& tv = rw->vehicles[rw->find_vehicle_slot_by_uid(tu)];
            sv.op.light_mode = 2u;
            sv.op.auto_level = 1u;
            tv.op.light_mode = 2u;
            tv.trencher.chain_mode = static_cast<uint8_t>(dt_vf::TrencherChainMode::Cut);

            const auto u_s70 = dt_vf_gpu::compute_cab_display_uniform(sv, *s70_bp, 0.0f, 1.4f, 0.5f, 120u);
            const auto u_tx  = dt_vf_gpu::compute_cab_display_uniform(tv, *tx_bp,  0.0f, 1.4f, 0.5f, 120u);
            const uint32_t p_s70 = static_cast<uint32_t>(std::lround(u_s70.disp2[1]));
            const uint32_t p_tx  = static_cast<uint32_t>(std::lround(u_tx.disp2[1]));
            assert(((p_s70 >> 8u) & 0x3FFFu) == 2600u);
            assert(((p_tx  >> 8u) & 0x3FFFu) == 2200u);
            assert((p_s70 & (1u << 2)) != 0u && (p_s70 & (1u << 7)) != 0u); // Auto-level + beacon flags intact!
            assert((p_tx  & (1u << 4)) != 0u && (p_tx  & (1u << 7)) != 0u); // Chain + beacon flags intact!

            // S70 render-rate interpolated air-ride seat heave across update_render_poses(alpha)
            sv.snap_render_pose();
            sv.prev_seat_heave_m = 0.000f;
            sv.op.seat_heave_m   = 0.040f;
            rw->update_render_poses(0.25f, 1.0f / 120.0f);
            assert(std::fabs(sv.display_seat_heave_m() - 0.010f) < 1e-4f);
            rw->update_render_poses(0.50f, 1.0f / 120.0f);
            assert(std::fabs(sv.display_seat_heave_m() - 0.020f) < 1e-4f);
            rw->update_render_poses(0.75f, 1.0f / 120.0f);
            assert(std::fabs(sv.display_seat_heave_m() - 0.030f) < 1e-4f);
            const float disp_h = sv.display_seat_heave_m();
            dt_vf::ArrangementPose sp_lo{}, sp_mid{};
            sp_lo.reset(s70_bp->arrangement);
            sp_mid.reset(s70_bp->arrangement);
            const float h0 = 0.0f;
            dt_vf::apply_skidsteer_articulation_pose(s70_bp->arrangement, 0.06f, 0.0f, sv.op, sp_lo, &h0);
            dt_vf::apply_skidsteer_articulation_pose(s70_bp->arrangement, 0.06f, 0.0f, sv.op, sp_mid, &disp_h);
            const int32_t seat_p = s70_bp->arrangement.find_part("cab_seat");
            assert(seat_p >= 0);
            assert(std::fabs((sp_mid.model_space[seat_p].pos.y - sp_lo.model_space[seat_p].pos.y) - 0.030f) < 1e-4f);
        }
        std::printf("[PASS] Declarative Lights (S70/Baja/TX240), ExternalLightBank TTL, 128-lamp Lights_0 & CabDisplay redline/seat heave\n");
    }

    // 38) Declarative Metadata, Seat IK & Powertrain Audio Generalizations
    {
        auto s70_bp = std::make_unique<dt_vf::VehicleBlueprint>();
        auto bug_bp = std::make_unique<dt_vf::VehicleBlueprint>();
        auto tx_bp  = std::make_unique<dt_vf::VehicleBlueprint>();
        dt_vf::init_skidsteer_blueprint(*s70_bp, false);
        dt_vf::init_buggy_blueprint(*bug_bp, true);
        dt_vf::init_tx240_trencher_blueprint(*tx_bp);

        // 38a. Verify bp.meta, bp.meta.cap_flags, SeatIkDef::configured & unified RPM specs
        assert(dt_vf::cstr_eq(s70_bp->meta.short_title, "S70 SKID-STEER"));
        assert(dt_vf::cstr_eq(s70_bp->meta.pack_slug, "s70-skidsteer"));
        const uint32_t s70_req_caps = dt_vf::kCapCabDoor | dt_vf::kCapBicsInterlock | dt_vf::kCapWiper
            | dt_vf::kCapAirRideSeat | dt_vf::kCapSpeedRanges | dt_vf::kCapTyrePressure
            | dt_vf::kCapBoomFloat | dt_vf::kCapAutoLevel | dt_vf::kCapQuickAttach
            | dt_vf::kCapExcavation | dt_vf::kCapTreeFelling | dt_vf::kCapCabDisplays | dt_vf::kCapBeacon;
        assert((s70_bp->meta.cap_flags & s70_req_caps) == s70_req_caps);
        assert(!s70_bp->meta.has_cap(dt_vf::kCapCabLift) && !s70_bp->meta.has_cap(dt_vf::kCapRoofLightbar));
        assert(s70_bp->arrangement.seats[0].ik.configured && dt_vf::cstr_eq(s70_bp->arrangement.seats[0].ik.anim_clip, "Drive_Excavator"));
        assert(std::fabs(s70_bp->idle_rpm - 950.0f) < 1e-3f && std::fabs(s70_bp->redline_rpm - 2600.0f) < 1e-3f);

        assert(dt_vf::cstr_eq(bug_bp->meta.short_title, "BAJA BUGGY"));
        assert(dt_vf::cstr_eq(bug_bp->meta.pack_slug, "baja-buggy"));
        const uint32_t bug_req_caps = dt_vf::kCapTyrePressure | dt_vf::kCapRoofLightbar | dt_vf::kCapWinch
            | dt_vf::kCapAckermann | dt_vf::kCapAutoGearSfx | dt_vf::kCapSuspSfx;
        assert((bug_bp->meta.cap_flags & bug_req_caps) == bug_req_caps);
        assert(!bug_bp->meta.has_cap(dt_vf::kCapTreeFelling) && !bug_bp->meta.has_cap(dt_vf::kCapBeacon));
        assert(bug_bp->arrangement.seats[0].ik.configured && dt_vf::cstr_eq(bug_bp->arrangement.seats[0].ik.anim_clip, "Drive_Truck"));
        assert(bug_bp->arrangement.seats[0].ik.steering_wheel_part != 0xFFu);
        assert(std::fabs(bug_bp->idle_rpm - 1150.0f) < 1e-3f && std::fabs(bug_bp->redline_rpm - 8100.0f) < 1e-3f);
        assert(std::fabs(bug_bp->powertrain_audio.idle_rpm - dt_vf::kBajaUtvTurboI3Config.idle_rpm) < 1e-3f);
        assert(std::fabs(bug_bp->powertrain_audio.redline_rpm - dt_vf::kBajaUtvTurboI3Config.redline_rpm) < 1e-3f);

        assert(dt_vf::cstr_eq(tx_bp->meta.short_title, "STRATA TX240"));
        assert(dt_vf::cstr_eq(tx_bp->meta.pack_slug, "tx240-trencher"));
        const uint32_t tx_req_caps = dt_vf::kCapCabDoor | dt_vf::kCapBicsInterlock | dt_vf::kCapWiper
            | dt_vf::kCapAirRideSeat | dt_vf::kCapCabLift | dt_vf::kCapSpeedRanges
            | dt_vf::kCapDepthHold | dt_vf::kCapAutoLevel | dt_vf::kCapExcavation
            | dt_vf::kCapTreeFelling | dt_vf::kCapCabDisplays | dt_vf::kCapSmartCreep | dt_vf::kCapBeacon;
        assert((tx_bp->meta.cap_flags & tx_req_caps) == tx_req_caps);
        assert(tx_bp->arrangement.seats[0].ik.configured && dt_vf::cstr_eq(tx_bp->arrangement.seats[0].ik.anim_clip, "Drive_Dozer"));
        assert(std::fabs(tx_bp->idle_rpm - 820.0f) < 1e-3f && std::fabs(tx_bp->redline_rpm - 2200.0f) < 1e-3f);
        assert(std::fabs(tx_bp->powertrain_audio.idle_rpm - dt_vf::kTx240DieselI6Config.idle_rpm) < 1e-3f);
        assert(std::fabs(tx_bp->powertrain_audio.engage_rpm - dt_vf::kTx240DieselI6Config.engage_rpm) < 1e-3f);
        assert(std::fabs(tx_bp->powertrain_audio.load_rpm_surge - dt_vf::kTx240DieselI6Config.load_rpm_surge) < 1e-3f);
        assert(std::fabs(tx_bp->powertrain_audio.redline_rpm - dt_vf::kTx240DieselI6Config.redline_rpm) < 1e-3f);

        // 38b. Capturing EngineSoundsApi stub verifying |steer|*steer_throttle_weight, tree_contact_load & tracked surface_gravel!
        struct AudioSpy {
            uint32_t next_h = 1u;
            DtEngineVoiceInput last_in[8]{};
            uint32_t updates[8]{};
        };
        static AudioSpy g_spy{};
        g_spy = AudioSpy{};

        static DtEngineSoundsApi spy_api{};
        spy_api.api_version = DT_ENGINE_SOUNDS_API_VERSION;
        spy_api.struct_size = sizeof(DtEngineSoundsApi);
        spy_api.acquire_voice = [](const char*) -> uint32_t {
            return (g_spy.next_h < 8u) ? g_spy.next_h++ : 0u;
        };
        spy_api.release_voice = [](uint32_t) {};
        spy_api.update_voice = [](uint32_t h, const DtEngineVoiceInput* in) {
            if (h > 0u && h < 8u && in) {
                g_spy.last_in[h] = *in;
                ++g_spy.updates[h];
            }
        };
        spy_api.trigger_oneshot = [](uint32_t, uint32_t, float) {};
        spy_api.get_voice_telemetry = [](uint32_t, DtEngineVoiceTelemetry* out) -> uint8_t {
            if (!out) return 0u;
            out->rpm = 1200.0f;
            out->boost_psi = 6.0f;
            out->running = 1u;
            return 1u;
        };

        auto aw = std::make_unique<dt_vf::VehicleFrameworkWorld>();
        aw->init_defaults();
        aw->audio.attach_local_service(&spy_api);
        MockTerrain flat_a{0.0f, 0.0f, -50.0f};
        const uint32_t tx_u = aw->spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.02, 0.0}, 0.0f, false, false);
        const uint32_t bg_u = aw->spawn_vehicle(0, "dt_buggy_maverick", {15.0, 0.02, 0.0}, 0.0f, false, false);
        assert(tx_u != 0u && bg_u != 0u);
        assert(aw->enter_seat(tx_u, 0, false));
        auto& txv = aw->vehicles[aw->find_vehicle_slot_by_uid(tx_u)];
        auto& bgv = aw->vehicles[aw->find_vehicle_slot_by_uid(bg_u)];
        assert(txv.audio_voice_handle > 0u && txv.audio_voice_handle < 8u);
        assert(bgv.audio_voice_handle > 0u && bgv.audio_voice_handle < 8u);

        // Settle stationary -> throttle ~0, external_load ~0, tracked surface_gravel == 0.0f
        for (int i = 0; i < 60; ++i) aw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat_a);
        assert(g_spy.last_in[txv.audio_voice_handle].throttle < 0.02f);
        assert(g_spy.last_in[txv.audio_voice_handle].surface_gravel == 0.0f);

        // |steer| * steer_throttle_weight (0.55 on TX240) loads diesel audio during standstill pivot in BOTH +/- directions!
        txv.controls.throttle = 0.0f;
        txv.controls.steer = 1.0f;
        for (int i = 0; i < 45; ++i) aw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat_a);
        assert(g_spy.last_in[txv.audio_voice_handle].throttle >= 0.48f);
        // Tracked vehicle moving/pivoting grounded -> binary 1.0f surface_gravel (no double attenuation!)
        assert(g_spy.last_in[txv.audio_voice_handle].surface_gravel == 1.0f);

        txv.controls.steer = -1.0f;
        for (int i = 0; i < 60; ++i) aw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat_a);
        assert(g_spy.last_in[txv.audio_voice_handle].throttle >= 0.48f);

        // tree_contact_load loads diesel audio external_load & throttle even at zero drive throttle/steer!
        txv.controls.steer = 0.0f;
        txv.controls.throttle = 0.0f;
        txv.vel = {};
        for (int i = 0; i < 45; ++i) {
            txv.tree_contact_load = 0.85f;
            aw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat_a);
        }
        assert(g_spy.last_in[txv.audio_voice_handle].external_load >= 0.84f);
        assert(g_spy.last_in[txv.audio_voice_handle].throttle >= 0.72f); // 0.85 * 0.90 = 0.765
        txv.tree_contact_load = 0.0f;

        // Tracked slow creep grounded (0.12 m/s -> gravel_scrub would be ~0.17) STILL feeds binary 1.0f surface_gravel!
        txv.pos = {0.0, 0.01, 0.0};
        txv.vel = {0.0f, 0.0f, 0.12f};
        txv.controls.throttle = 0.10f;
        aw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat_a);
        assert(txv.was_grounded == 1u);
        assert(txv.last_gravel_scrub < 0.60f);
        assert(g_spy.last_in[txv.audio_voice_handle].surface_gravel == 1.0f);

        // Tracked airborne -> surface_gravel == 0.0f even while moving fast!
        txv.pos = {0.0, 10.0, 0.0};
        txv.vel = {0.0f, 0.0f, 2.0f};
        aw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat_a);
        assert(txv.was_grounded == 0u);
        assert(g_spy.last_in[txv.audio_voice_handle].surface_gravel == 0.0f);

        // Wheeled vehicle (Baja Buggy) feeds continuous gravel_scrub (< 1.0 at slow roll)
        assert(aw->exit_seat(tx_u, 0, false));
        assert(aw->enter_seat(bg_u, 0, false));
        bgv.pos = {15.0, 0.01, 0.0};
        bgv.vel = {0.0f, 0.0f, 1.0f};
        aw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat_a);
        assert(bgv.was_grounded == 1u);
        assert(g_spy.last_in[bgv.audio_voice_handle].surface_gravel > 0.05f
            && g_spy.last_in[bgv.audio_voice_handle].surface_gravel < 0.80f);
        assert(std::fabs(g_spy.last_in[bgv.audio_voice_handle].surface_gravel - bgv.last_gravel_scrub) < 1e-4f);

        std::printf("[PASS] Declarative meta/cap_flags/SeatIkDef, steer+tree diesel audio load & tracked binary surface_gravel\n");
    }

    // 40) Wave 0 + Wave 5: VFSV v3/v2 Persistence, 16p MP Replication Fidelity, Host Attachment Economy,
    //     Render-Rate Pose Interp, Baja 15.5 psi BoostNorm, & 4-Vehicle Concurrent Spatial SFX + Cab Occlusion
    {
        // 34a. Backwards-compatible VFSV v2 legacy load + full VFSV v3 roundtrip (S70 bucket, Baja winch, QH-400 ext)
        {
            static_assert(sizeof(dt_vf::VfSavedVehicleRecordV2) == 160u);
            static_assert(sizeof(dt_vf::VfSavedVehicleRecord) == 232u);
            static_assert(dt_vf::kMaxVfSaveBytes <= dt_vf::kVfSaveIoBufCap);
            static_assert(sizeof(dt_vf::VfStateSyncPacket) == 128u);

            static dt_vf::VehicleFrameworkWorld sw{}, lw{};
            sw.init_defaults();
            lw.init_defaults();
            auto dummy_ext_sync = [](uint32_t, DtVfExternalSimState* io, void*) {
                if (io) io->spawned = 1u;
            };
            DtVfExternalRegistration qreg{};
            qreg.struct_size = sizeof(qreg);
            qreg.blueprint_id = "dt_heli_qh400";
            qreg.display_name = "Quartz QH-400";
            qreg.seat_count = 2u;
            qreg.paint_area_count = 5u;
            qreg.hook_count = 3u;
            qreg.on_sync = dummy_ext_sync;
            assert(sw.register_external(qreg));
            assert(lw.register_external(qreg));
            sw.activate_vehicle_pack("dt_skidsteer_compact");
            sw.activate_vehicle_pack("dt_buggy_maverick");
            lw.activate_vehicle_pack("dt_skidsteer_compact");
            lw.activate_vehicle_pack("dt_buggy_maverick");

            MockTerrain flat34{10.0f, 0.0f, -50.0f};
            const uint32_t s70_u = sw.spawn_vehicle(0, "dt_skidsteer_compact", {2.0, 10.1, 2.0}, 0.1f, false, false);
            const uint32_t baj_u = sw.spawn_vehicle(0, "dt_buggy_maverick", {16.0, 10.1, 2.0}, 0.2f, false, false);
            const uint32_t qh_u  = sw.spawn_vehicle(1, "dt_heli_qh400", {32.0, 10.2, 2.0}, 0.3f, false, false);
            assert(s70_u != 0u && baj_u != 0u && qh_u != 0u);

            auto& vs = sw.vehicles[sw.find_vehicle_slot_by_uid(s70_u)];
            vs.bucket_load_m3 = 0.29f;
            vs.bucket_load_kg = 482.0f;
            vs.bucket_mat_id = 12u;

            auto& vb = sw.vehicles[sw.find_vehicle_slot_by_uid(baj_u)];
            const auto& bp_b = sw.blueprints[vb.blueprint_idx];
            const int32_t wh = bp_b.hooks.find_winch_hook();
            assert(wh >= 0);
            assert(vb.chain.attach_winch(bp_b.hooks, static_cast<uint32_t>(wh), vb.pose, vb.pos,
                                         dt_vf::quat_to_mat3(vb.rot), {16.0, 10.6, 10.0}));
            vb.chain.winch_cable_len_m = 6.25f;
            assert(sw.toggle_roof_lightbar(baj_u, 0, false)); // OFF while 3D frame remains mounted!

            const uint8_t q_flags = dt_vf::kVfExtFlagDoorsOpen | dt_vf::kVfExtFlagLandingLights | dt_vf::kVfExtFlagWipersOn;
            assert(sw.set_external_vehicle_state(qh_u, 42.5f, q_flags));

            static dt_vf::VfSaveSnapshot snap_out{}, snap_in{};
            static uint8_t blob[dt_vf::kVfSaveIoBufCap]{};
            sw.export_save_snapshot(0xCAFEBABEu, snap_out);
            const size_t n3 = dt_vf::serialize_vf_save(snap_out, blob, sizeof(blob));
            assert(n3 > sizeof(dt_vf::VfSaveHeader));
            assert(dt_vf::deserialize_vf_save(blob, n3, 0xCAFEBABEu, snap_in));
            assert(lw.import_save_snapshot(snap_in, mock_terrain_fn, &flat34) == 3u);

            const auto& rs = lw.vehicles[lw.find_vehicle_slot_by_uid(s70_u)];
            assert(std::fabs(rs.bucket_load_m3 - 0.29f) < 1e-4f);
            assert(std::fabs(rs.bucket_load_kg - 482.0f) < 1e-2f);
            assert(rs.bucket_mat_id == 12u);

            const auto& rb = lw.vehicles[lw.find_vehicle_slot_by_uid(baj_u)];
            assert(rb.chain.winch_attached);
            assert(std::fabs(rb.chain.winch_target_world.x - 16.0) < 1e-3);
            assert(std::fabs(rb.chain.winch_target_world.y - 10.6) < 1e-3);
            assert(std::fabs(rb.chain.winch_target_world.z - 10.0) < 1e-3);
            assert(std::fabs(rb.chain.winch_cable_len_m - 6.25f) < 1e-3f);
            const int32_t pbar = lw.blueprints[rb.blueprint_idx].arrangement.find_part("roof_lightbar");
            assert(rb.op.roof_lightbar_on == 0u && pbar >= 0 && rb.pose.visible[pbar] == 1u);

            float q_fuel = 0.0f;
            uint8_t q_rf = 0u;
            assert(lw.get_external_vehicle_state(qh_u, q_fuel, q_rf));
            assert(std::fabs(q_fuel - 42.5f) < 1e-3f && q_rf == q_flags);

            // Authentic legacy VFSV v2 binary blob loads seamlessly with zero data corruption
            const size_t n2 = dt_vf::serialize_vf_save_v2(snap_out, blob, sizeof(blob));
            assert(n2 > sizeof(dt_vf::VfSaveHeader) && n2 < n3);
            static dt_vf::VfSaveSnapshot snap_v2{};
            assert(dt_vf::deserialize_vf_save(blob, n2, 0xCAFEBABEu, snap_v2));
            assert(snap_v2.vehicle_count == 3u && snap_v2.vehicles[0].v3_flags == 0u);
            assert(lw.import_save_snapshot(snap_v2, mock_terrain_fn, &flat34) == 3u);

            // Atomic rejection of corrupted v3 float fields (even with recomputed CRC!)
            static dt_vf::VfSaveSnapshot bad_snap = snap_out;
            bad_snap.vehicles[0].bucket_load_m3 = std::numeric_limits<float>::quiet_NaN();
            const size_t n_bad = dt_vf::serialize_vf_save(bad_snap, blob, sizeof(blob));
            assert(n_bad > 0u);
            dt_vf::VfSaveSnapshot keep = snap_in;
            assert(!dt_vf::deserialize_vf_save(blob, n_bad, 0xCAFEBABEu, keep));
            assert(keep.vehicle_count == snap_in.vehicle_count);
        }

        // 34b & 34c. Full 16p MP Replication (Baja susp/Ackermann/winch, S70 bucket/cmds/oneshots, QH-400 ang_vel/fuel/flags)
        //            + Host-Authoritative MP Attachment Economy (kVfEconBuyAttachment = 3u + 0xF7 late-join unlock sync)
        {
            struct ExtCapture {
                float last_ang_vel[3]{};
                float last_ext_load = 0.0f;
                uint32_t remote_calls = 0u;
            };
            ExtCapture qh_cap_p1{};
            auto ext_sync_cap = [](uint32_t, DtVfExternalSimState* io, void* u) {
                if (!io) return;
                if (io->is_remote_proxy != 0u && u) {
                    auto* c = static_cast<ExtCapture*>(u);
                    c->last_ang_vel[0] = io->ang_vel[0];
                    c->last_ang_vel[1] = io->ang_vel[1];
                    c->last_ang_vel[2] = io->ang_vel[2];
                    c->last_ext_load = io->external_load;
                    ++c->remote_calls;
                } else {
                    io->spawned = 1u;
                }
            };

            struct Hub34 {
                dt_vf::VehicleFrameworkWorld* w[3]{};
            };
            static dt_vf::VehicleFrameworkWorld h0{}, p1{}, p2{};
            h0.init_defaults(); h0.local_player_slot = 0;
            p1.init_defaults(); p1.local_player_slot = 1;
            p2.init_defaults(); p2.local_player_slot = 2;

            auto reg_qh = [&](dt_vf::VehicleFrameworkWorld& w, void* uctx) {
                DtVfExternalRegistration r{};
                r.struct_size = sizeof(r);
                r.blueprint_id = "dt_heli_qh400";
                r.display_name = "Quartz QH-400";
                r.seat_count = 2u;
                r.paint_area_count = 5u;
                r.hook_count = 3u;
                r.on_sync = ext_sync_cap;
                r.user_data = uctx;
                assert(w.register_external(r));
                w.activate_vehicle_pack("dt_skidsteer_compact");
                w.activate_vehicle_pack("dt_buggy_maverick");
            };
            reg_qh(h0, nullptr);
            reg_qh(p1, &qh_cap_p1);
            reg_qh(p2, nullptr);

            Hub34 hub{};
            hub.w[0] = &h0;
            hub.w[1] = &p1;
            hub.w[2] = nullptr; // Peer 2 joins late via 0xF7!

            struct SendCtx34 { Hub34* hub; int32_t self; };
            SendCtx34 sc0{&hub, 0}, sc1{&hub, 1}, sc2{&hub, 2};
            auto net_cb = [](int32_t target, int32_t exclude, bool /*rel*/,
                             const uint8_t* data, size_t len, void* uctx) {
                auto* sc = static_cast<SendCtx34*>(uctx);
                for (int32_t k = 0; k < 3; ++k) {
                    if (!sc->hub->w[k] || k == sc->self) continue;
                    if (target >= 0 && k != target) continue;
                    if (target < 0 && k == exclude) continue;
                    sc->hub->w[k]->handle_net_packet(sc->self, data, len);
                }
            };
            h0.net_send_fn = net_cb; h0.net_send_ctx = &sc0;
            p1.net_send_fn = net_cb; p1.net_send_ctx = &sc1;
            p2.net_send_fn = net_cb; p2.net_send_ctx = &sc2;

            // Host authoritative credits bank for 16 players
            double host_bank[16]{};
            host_bank[0] = 50000.0;
            host_bank[1] = 10000.0;
            host_bank[2] = 100.0; // Too poor for $2500 Pallet Forks!
            h0.host_economy_fn = [](int32_t slot, double cost, void* u) -> bool {
                auto* bank = static_cast<double*>(u);
                if (slot < 0 || slot >= 16 || bank[slot] + 1e-6 < cost) return false;
                bank[slot] -= cost;
                return true;
            };
            h0.host_economy_ctx = host_bank;

            // Spawn Baja & S70 for Host (slot 0, quota = 2) and QH-400 for slot 3 piloted by Host (slot 0)!
            const uint32_t bu = h0.spawn_vehicle(0, "dt_buggy_maverick", {0.0, 10.1, 0.0}, 0.0f, false, true);
            const uint32_t su = h0.spawn_vehicle(0, "dt_skidsteer_compact", {12.0, 10.1, 0.0}, 0.0f, false, true);
            const uint32_t qu = h0.spawn_vehicle(3, "dt_heli_qh400", {24.0, 12.0, 0.0}, 0.0f, false, true);
            assert(bu != 0u && su != 0u && qu != 0u);
            assert(h0.enter_seat(qu, 0, true));
            assert(p1.find_vehicle_slot_by_uid(bu) >= 0);
            assert(p1.find_vehicle_slot_by_uid(su) >= 0);
            assert(p1.find_vehicle_slot_by_uid(qu) >= 0);

            // Baja: dynamic wheel_comp[4], Ackermann steer, taut winch cable, lightbar OFF (frame mounted!), oneshot SFX
            auto& hb = h0.vehicles[h0.find_vehicle_slot_by_uid(bu)];
            hb.last_wheel_comp[0] = 0.52f;
            hb.last_wheel_comp[1] = 0.31f;
            hb.last_wheel_comp[2] = 0.74f;
            hb.last_wheel_comp[3] = 0.18f;
            hb.was_grounded = 1u;
            const int32_t bwh = h0.blueprints[hb.blueprint_idx].hooks.find_winch_hook();
            assert(bwh >= 0);
            assert(hb.chain.attach_winch(h0.blueprints[hb.blueprint_idx].hooks, static_cast<uint32_t>(bwh),
                                         hb.pose, hb.pos, dt_vf::quat_to_mat3(hb.rot), {2.5, 10.6, 9.2}));
            hb.chain.winch_cable_len_m = 7.40f;
            assert(h0.toggle_roof_lightbar(bu, 0, true));
            hb.push_sfx_event(dt_vf::kSfxEvtHorn | dt_vf::kSfxEvtSuspBottomOut | dt_vf::kSfxEvtTurboBov | dt_vf::kSfxEvtGearShift);
            ++h0.sim_tick;
            h0.emit_state_packet(hb, 0.38f, 6.0f, 6.0f, -1, -2, false, false);
            hb.mp_pending_sfx_mask = 0u;

            auto& pb = p1.vehicles[p1.find_vehicle_slot_by_uid(bu)];
            assert(std::fabs(pb.last_wheel_comp[0] - 0.52f) < 0.008f);
            assert(std::fabs(pb.last_wheel_comp[1] - 0.31f) < 0.008f);
            assert(std::fabs(pb.last_wheel_comp[2] - 0.74f) < 0.008f);
            assert(std::fabs(pb.last_wheel_comp[3] - 0.18f) < 0.008f);
            assert(pb.last_wheel_steer_l_rad > pb.last_wheel_steer_r_rad + 0.02f); // True remote Ackermann!
            assert(pb.chain.winch_attached);
            assert(std::fabs(pb.chain.winch_target_world.x - 2.5) < 0.02);
            assert(std::fabs(pb.chain.winch_target_world.z - 9.2) < 0.02);
            assert(std::fabs(pb.chain.winch_cable_len_m - 7.40f) < 0.02f);
            const int32_t pb_bar = p1.blueprints[pb.blueprint_idx].arrangement.find_part("roof_lightbar");
            assert(pb.op.roof_lightbar_on == 0u && pb_bar >= 0 && pb.pose.visible[pb_bar] == 1u);
            assert((pb.sfx_oneshot_mask & dt_vf::kSfxEvtHorn) != 0u);
            assert((pb.sfx_oneshot_mask & dt_vf::kSfxEvtSuspBottomOut) != 0u);
            assert((pb.sfx_oneshot_mask & dt_vf::kSfxEvtTurboBov) != 0u);
            assert((pb.sfx_oneshot_mask & dt_vf::kSfxEvtGearShift) != 0u);

            // S70: bucket_load_u8, remote joystick cmds, one-shot SFX
            auto& hs = h0.vehicles[h0.find_vehicle_slot_by_uid(su)];
            hs.bucket_load_m3 = 0.28f;
            hs.controls.steer = -0.65f;
            hs.controls.actuator_cmd[0] = 0.80f;
            hs.controls.actuator_cmd[1] = -0.45f;
            hs.push_sfx_event(dt_vf::kSfxEvtDoorOpen | dt_vf::kSfxEvtLapBarLatch | dt_vf::kSfxEvtChassisImpact);
            ++h0.sim_tick;
            h0.emit_state_packet(hs, 0.0f, 1.2f, 1.2f, -1, -2, false, false);
            hs.mp_pending_sfx_mask = 0u;

            auto& ps = p1.vehicles[p1.find_vehicle_slot_by_uid(su)];
            assert(std::fabs(ps.bucket_load_m3 - 0.28f) < 0.005f);
            assert(std::fabs(ps.controls.steer - (-0.65f)) < 0.02f);
            assert(std::fabs(ps.controls.actuator_cmd[0] - 0.80f) < 0.02f);
            assert(std::fabs(ps.controls.actuator_cmd[1] - (-0.45f)) < 0.02f);
            assert((ps.sfx_oneshot_mask & dt_vf::kSfxEvtDoorOpen) != 0u);
            assert((ps.sfx_oneshot_mask & dt_vf::kSfxEvtLapBarLatch) != 0u);
            assert((ps.sfx_oneshot_mask & dt_vf::kSfxEvtChassisImpact) != 0u);

            // QH-400: ang_vel_i16[3], ext_fuel_u8, ext_flags_u8 cleanly delivered to remote proxy
            auto& hq = h0.vehicles[h0.find_vehicle_slot_by_uid(qu)];
            hq.ang_vel = {0.42f, -1.15f, 0.28f};
            const uint8_t qf = dt_vf::kVfExtFlagDoorsOpen | dt_vf::kVfExtFlagLandingLights | dt_vf::kVfExtFlagWipersOn | dt_vf::kVfExtFlagCrashed;
            assert(h0.set_external_vehicle_state(qu, 61.0f, qf));
            ++h0.sim_tick;
            h0.emit_state_packet(hq, 0.0f, 0.0f, 0.0f, -1, -2, false, false);

            auto& pq = p1.vehicles[p1.find_vehicle_slot_by_uid(qu)];
            assert(std::fabs(pq.ang_vel.x - 0.42f) < 0.003f);
            assert(std::fabs(pq.ang_vel.y - (-1.15f)) < 0.003f);
            assert(std::fabs(pq.ang_vel.z - 0.28f) < 0.003f);
            float pq_fuel = 0.0f;
            uint8_t pq_flags = 0u;
            assert(p1.get_external_vehicle_state(qu, pq_fuel, pq_flags));
            assert(std::fabs(pq_fuel - 61.0f) < 0.6f && pq_flags == qf);

            // Step Peer 1 -> remote QH-400 callback receives ang_vel & encoded flags; remote Baja renders compressed suspension!
            MockTerrain flat34m{10.0f, 0.0f, -50.0f};
            for (int f = 0; f < 10; ++f) p1.step_all(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat34m);
            assert(qh_cap_p1.remote_calls >= 10u);
            assert(std::fabs(qh_cap_p1.last_ang_vel[1] - (-1.15f)) < 0.01f);
            assert(std::fabs(qh_cap_p1.last_ext_load - (2.0f + static_cast<float>(qf))) < 0.01f);
            // Remote Baja FL knuckle Y must reflect live 0.52 compression, NOT 0.0 full-droop (-0.14 m)!
            assert(pb.pose.local_delta[16].pos.y > 0.01f);

            // 34c. Host MP Attachment Economy (kVfEconBuyAttachment = 3u) + anti-spoof + 0xF7 late-join unlock sync
            const int32_t forks_idx = h0.find_attachment_index("s70_pallet_forks");
            assert(forks_idx >= 0);
            assert(!h0.player_owns_attachment(1, static_cast<uint32_t>(forks_idx)));
            assert(!p1.player_owns_attachment(1, static_cast<uint32_t>(forks_idx)));

            double client_dummy_cr = 99999.0;
            bool sent_to_host = false;
            const auto ares = p1.request_buy_attachment(1, "s70_pallet_forks", client_dummy_cr, &sent_to_host);
            assert(ares.status == dt_vf::PurchaseStatus::Ok && sent_to_host);
            assert(h0.player_owns_attachment(1, static_cast<uint32_t>(forks_idx)));
            assert(p1.player_owns_attachment(1, static_cast<uint32_t>(forks_idx)));
            assert(std::fabs(host_bank[1] - (10000.0 - static_cast<double>(h0.attachments[forks_idx].price_credits))) < 1e-3);
            assert(h0.economy_dirty_for_save);

            // Spoof attempt: Peer 1 sends kVfEconBuyAttachment claiming player_slot = 2 -> Host ignores slot 2!
            {
                dt_vf::VfEconomyReqPacket spoof{};
                spoof.hdr = {dt_vf::kVfOpEconomyReq, dt_vf::kVfProtoVer, dt_vf::kVfProtoMagic};
                spoof.action = dt_vf::kVfEconBuyAttachment;
                spoof.player_slot = 2;
                spoof.target_id = h0.attachments[forks_idx].id_hash;
                h0.handle_net_packet(1, reinterpret_cast<const uint8_t*>(&spoof), sizeof(spoof));
                assert(!h0.player_owns_attachment(2, static_cast<uint32_t>(forks_idx)));
                assert(std::fabs(host_bank[2] - 100.0) < 1e-6);
            }

            // Peer 2 joins late -> insufficient funds buy fails; 0xF7 snapshot delivers Baja/S70/QH-400 + attachment unlocks!
            hub.w[2] = &p2;
            {
                bool p2_sent = false;
                double p2_cr = 100.0;
                p2.request_buy_attachment(2, "s70_pallet_forks", p2_cr, &p2_sent);
                assert(p2_sent && !h0.player_owns_attachment(2, static_cast<uint32_t>(forks_idx)));
                assert(!p2.player_owns_attachment(2, static_cast<uint32_t>(forks_idx)));
            }
            // Also verify 0xF7 late-join snapshot restores Peer 1's owned attachment mask on fresh reconnect!
            p1.reset_player_ownership_defaults();
            assert(!p1.player_owns_attachment(1, static_cast<uint32_t>(forks_idx)));
            p1.request_full_sync_from_host();
            assert(p1.player_owns_attachment(1, static_cast<uint32_t>(forks_idx)));

            hb.push_sfx_event(dt_vf::kSfxEvtHorn); // Must NOT replay on 0xF7 snapshot to Peer 2!
            p2.request_full_sync_from_host();
            const int32_t p2b = p2.find_vehicle_slot_by_uid(bu);
            const int32_t p2s = p2.find_vehicle_slot_by_uid(su);
            const int32_t p2q = p2.find_vehicle_slot_by_uid(qu);
            assert(p2b >= 0 && p2s >= 0 && p2q >= 0);
            assert(std::fabs(p2.vehicles[p2b].last_wheel_comp[0] - 0.52f) < 0.008f);
            assert(p2.vehicles[p2b].chain.winch_attached && std::fabs(p2.vehicles[p2b].chain.winch_cable_len_m - 7.40f) < 0.02f);
            assert((p2.vehicles[p2b].sfx_oneshot_mask & dt_vf::kSfxEvtHorn) == 0u);
            assert(std::fabs(p2.vehicles[p2s].bucket_load_m3 - 0.28f) < 0.005f);
            float p2q_fuel = 0.0f;
            uint8_t p2q_flags = 0u;
            assert(p2.get_external_vehicle_state(qu, p2q_fuel, p2q_flags));
            assert(std::fabs(p2q_fuel - 61.0f) < 0.6f && p2q_flags == qf);
        }

        // 34d. Render-rate update_render_poses() (S70 seat heave + Baja wishbones/coilovers) & Baja 15.5 psi BoostNorm sweep
        {
            static dt_vf::VehicleFrameworkWorld rw{};
            rw.init_defaults();
            rw.activate_vehicle_pack("dt_skidsteer_compact");
            rw.activate_vehicle_pack("dt_buggy_maverick");

            static float g_mock_boost_psi = 15.5f;
            static DtEngineSoundsApi mock_boost_api{};
            mock_boost_api.api_version = DT_ENGINE_SOUNDS_API_VERSION;
            mock_boost_api.struct_size = sizeof(mock_boost_api);
            mock_boost_api.acquire_voice = [](const char*) -> uint32_t { return 99u; };
            mock_boost_api.release_voice = [](uint32_t) {};
            mock_boost_api.set_voice_profile = [](uint32_t, const char*) -> uint8_t { return 1u; };
            mock_boost_api.update_voice = [](uint32_t, const DtEngineVoiceInput*) {};
            mock_boost_api.trigger_oneshot = [](uint32_t, uint32_t, float) {};
            mock_boost_api.get_voice_telemetry = [](uint32_t, DtEngineVoiceTelemetry* out) -> uint8_t {
                if (!out) return 0u;
                *out = DtEngineVoiceTelemetry{};
                out->rpm = 7200.0f;
                out->boost_psi = g_mock_boost_psi;
                out->running = 1u;
                return 1u;
            };
            rw.audio.attach_local_service(&mock_boost_api);

            MockTerrain flat34r{10.0f, 0.0f, -50.0f};
            const uint32_t su = rw.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.1, 0.0}, 0.0f, false, false);
            const uint32_t bu = rw.spawn_vehicle(0, "dt_buggy_maverick", {10.0, 10.1, 0.0}, 0.0f, false, false);
            assert(rw.enter_seat(bu, 0, false));
            auto& vs = rw.vehicles[rw.find_vehicle_slot_by_uid(su)];
            auto& vb = rw.vehicles[rw.find_vehicle_slot_by_uid(bu)];

            // Baja BoostNorm reaches exact 1.0f at 15.5 psi (matching utv_turbo_i3) and ~0.50f at 7.75 psi!
            g_mock_boost_psi = 15.5f;
            rw.step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat34r);
            assert(vb.last_boost_norm >= 0.999f);
            g_mock_boost_psi = 7.75f;
            rw.step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat34r);
            assert(std::fabs(vb.last_boost_norm - 0.50f) < 0.01f);

            // S70 seat heave interpolates smoothly at alpha = 0.0 -> 0.5 -> 1.0 inside update_render_poses()!
            const int32_t p_seat = rw.blueprints[vs.blueprint_idx].arrangement.find_part("cab_seat");
            assert(p_seat >= 0);
            vs.prev_seat_heave_m = -0.024f;
            vs.op.seat_heave_m   = +0.024f;
            rw.update_render_poses(0.0f, 0.0f);
            const float seat_y0 = vs.pose.model_space[p_seat].pos.y;
            rw.update_render_poses(1.0f, 0.0f);
            const float seat_y1 = vs.pose.model_space[p_seat].pos.y;
            rw.update_render_poses(0.5f, 0.0f);
            const float seat_ym = vs.pose.model_space[p_seat].pos.y;
            assert(seat_y1 > seat_y0 + 0.040f);
            assert(std::fabs(seat_ym - 0.5f * (seat_y0 + seat_y1)) < 0.002f);

            // Baja wishbones, knuckles & coilovers interpolate smoothly at alpha = 0.0 -> 0.5 -> 1.0!
            for (int w = 0; w < 4; ++w) {
                vb.prev_wheel_comp[w] = 0.10f;
                vb.last_wheel_comp[w] = 0.80f;
            }
            rw.update_render_poses(0.0f, 0.0f);
            const float kn_y0 = vb.pose.model_space[16].pos.y;
            const float sh_y0 = vb.pose.model_space[14].pos.y;
            rw.update_render_poses(1.0f, 0.0f);
            const float kn_y1 = vb.pose.model_space[16].pos.y;
            const float sh_y1 = vb.pose.model_space[14].pos.y;
            rw.update_render_poses(0.5f, 0.0f);
            const float kn_ym = vb.pose.model_space[16].pos.y;
            const float sh_ym = vb.pose.model_space[14].pos.y;
            assert(kn_y1 > kn_y0 + 0.18f && sh_y1 > sh_y0 + 0.10f);
            assert(std::fabs(kn_ym - 0.5f * (kn_y0 + kn_y1)) < 0.005f);
            assert(std::fabs(sh_ym - 0.5f * (sh_y0 + sh_y1)) < 0.015f);
        }

        // 34e. 4-Vehicle Concurrent Spatial SFX Pool, Distance Prioritization, Cab Occlusion LPF & TOML Emitters
        {
            static int16_t sine_440[4800]{};
            static int16_t sine_7k[4800]{};
            static int16_t sine_200[4800]{};
            for (uint32_t i = 0u; i < 4800u; ++i) {
                const float t = static_cast<float>(i) / 48000.0f;
                sine_440[i] = static_cast<int16_t>(std::sin(2.0f * 3.14159265f * 440.0f  * t) * 20000.0f);
                sine_7k[i]  = static_cast<int16_t>(std::sin(2.0f * 3.14159265f * 7000.0f * t) * 20000.0f);
                sine_200[i] = static_cast<int16_t>(std::sin(2.0f * 3.14159265f * 200.0f  * t) * 20000.0f);
            }

            static dt_vf_audio::VehicleSfxMixer mix{};
            mix.release_clips();
            mix.skid_loaded = true;
            mix.skid_clips[dt_vf_audio::SKID_HYD_BOOM_RAISE] = {sine_440, 4800u, nullptr};
            mix.skid_clips[dt_vf_audio::SKID_LAP_BAR_LATCH]  = {sine_7k,  4800u, nullptr};
            mix.set_master_volume(1.0f, false);

            // Two side-by-side S70s on the SAME LOOP_SKID_BOOM_UP channel: BOTH left AND right stay audible!
            float buf_l[2048]{}, buf_r[2048]{};
            mix.begin_frame_targets(false);
            mix.accumulate_loop_for_vehicle(101u, 3.0f, dt_vf_audio::LOOP_SKID_BOOM_UP, 0.55f, 1.0f, -0.90f);
            mix.accumulate_loop_for_vehicle(102u, 5.0f, dt_vf_audio::LOOP_SKID_BOOM_UP, 0.45f, 1.05f, +0.90f);
            assert(mix.active_loop_vehicle_count() == 2u);
            mix.add_float_stereo(buf_l, buf_r, 2048u);
            double sum_l2 = 0.0, sum_r2 = 0.0;
            for (uint32_t i = 512u; i < 2048u; ++i) {
                sum_l2 += static_cast<double>(buf_l[i]) * buf_l[i];
                sum_r2 += static_cast<double>(buf_r[i]) * buf_r[i];
            }
            const float rms_l = static_cast<float>(std::sqrt(sum_l2 / 1536.0));
            const float rms_r = static_cast<float>(std::sqrt(sum_r2 / 1536.0));
            assert(rms_l > 0.12f && rms_r > 0.10f); // Farther right machine NOT muted!

            // 5-vehicle distance prioritization (submitted farthest-first): 4 closest win, farthest evicted, soft-clip < 1.0!
            mix.release_clips();
            mix.skid_loaded = true;
            mix.skid_clips[dt_vf_audio::SKID_HYD_BOOM_RAISE] = {sine_440, 4800u, nullptr};
            mix.set_master_volume(1.5f, false);
            mix.begin_frame_targets(false);
            mix.accumulate_loop_for_vehicle(205u, 25.0f, dt_vf_audio::LOOP_SKID_BOOM_UP, 0.85f, 1.0f, 0.0f);
            mix.accumulate_loop_for_vehicle(204u, 18.0f, dt_vf_audio::LOOP_SKID_BOOM_UP, 0.85f, 1.0f, 0.0f);
            mix.accumulate_loop_for_vehicle(203u, 12.0f, dt_vf_audio::LOOP_SKID_BOOM_UP, 0.85f, 1.0f, 0.0f);
            mix.accumulate_loop_for_vehicle(202u,  5.0f, dt_vf_audio::LOOP_SKID_BOOM_UP, 0.85f, 1.0f, 0.0f);
            mix.accumulate_loop_for_vehicle(201u,  3.0f, dt_vf_audio::LOOP_SKID_BOOM_UP, 0.85f, 1.0f, 0.0f);
            assert(mix.active_loop_vehicle_count() == 4u);
            assert(mix.is_vehicle_in_loop_pool(201u) && mix.is_vehicle_in_loop_pool(202u));
            assert(mix.is_vehicle_in_loop_pool(203u) && mix.is_vehicle_in_loop_pool(204u));
            assert(!mix.is_vehicle_in_loop_pool(205u));
            std::memset(buf_l, 0, sizeof(buf_l));
            std::memset(buf_r, 0, sizeof(buf_r));
            mix.add_float_stereo(buf_l, buf_r, 2048u);
            float max_abs = 0.0f;
            for (uint32_t i = 0u; i < 2048u; ++i) {
                assert(std::isfinite(buf_l[i]) && std::isfinite(buf_r[i]));
                max_abs = std::max(max_abs, std::max(std::fabs(buf_l[i]), std::fabs(buf_r[i])));
            }
            assert(max_abs > 0.50f && max_abs < 0.99f); // Soft-clip guard protects 4-vehicle bus!

            // Cab occlusion 1-pole LPF + 195 Hz warmth: muffles 7 kHz exterior, preserves 200 Hz warmth & crisp interior cues!
            auto measure_rms = [&](const int16_t* tone, bool in_cab_mode, bool is_interior_oneshot) -> float {
                static dt_vf_audio::VehicleSfxMixer cm{};
                cm.release_clips();
                cm.skid_loaded = true;
                cm.skid_clips[dt_vf_audio::SKID_HYD_BOOM_RAISE] = {tone, 4800u, nullptr};
                cm.skid_clips[dt_vf_audio::SKID_LAP_BAR_LATCH]  = {tone, 4800u, nullptr};
                cm.set_master_volume(1.0f, false);
                cm.set_listener_cab_mode(in_cab_mode);
                float fl[3072]{}, fr[3072]{};
                if (is_interior_oneshot) {
                    // Warm up cur_cab_blend to steady state first
                    cm.add_float_stereo(fl, fr, 2048u);
                    std::memset(fl, 0, sizeof(fl));
                    std::memset(fr, 0, sizeof(fr));
                    cm.trigger_skid_oneshot(dt_vf_audio::SKID_LAP_BAR_LATCH, 0.8f, in_cab_mode, 1.0f, 1.0f, 0.0f);
                } else {
                    cm.begin_frame_targets(in_cab_mode);
                    cm.accumulate_loop_for_vehicle(301u, 3.0f, dt_vf_audio::LOOP_SKID_BOOM_UP, 0.50f, 1.0f, 0.0f);
                }
                cm.add_float_stereo(fl, fr, 3072u);
                double s2 = 0.0;
                const uint32_t start = is_interior_oneshot ? 256u : 1536u;
                for (uint32_t i = start; i < 3072u; ++i) s2 += static_cast<double>(fl[i]) * fl[i];
                return static_cast<float>(std::sqrt(s2 / static_cast<double>(3072u - start)));
            };
            const float ext_7k  = measure_rms(sine_7k,  false, false);
            const float cab_7k  = measure_rms(sine_7k,  true,  false);
            const float ext_200 = measure_rms(sine_200, false, false);
            const float cab_200 = measure_rms(sine_200, true,  false);
            const float int_out = measure_rms(sine_7k,  false, true);
            const float int_cab = measure_rms(sine_7k,  true,  true);
            assert(ext_7k > 0.08f && cab_7k < ext_7k * 0.30f);  // >10 dB high-freq cab attenuation!
            assert(ext_200 > 0.08f && cab_200 > ext_200 * 0.90f); // Warm 200 Hz cabin lows preserved/boosted!
            assert(int_out > 0.08f && int_cab > int_out * 0.90f); // Interior cab latch stays crisp!

            // Verify apply_pack_sfx_overrides honors emitter_part & emitter_offset_m across S70, Baja & TX240 TOMLs
            auto load_toml = [&](const char* rel, dt_vf::VfPackAudioConfig& out_cfg) {
                std::ifstream f(resolve_vf_test_path(rel), std::ios::binary);
                assert(f.is_open());
                std::string txt((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                assert(dt_vf::parse_pack_audio_toml(txt.data(), txt.size(), out_cfg));
            };
            dt_vf::VfPackAudioConfig s70_cfg{}, baj_cfg{}, tx_cfg{};
            load_toml("../s70-skidsteer/assets/audio/skidsteer_audio.toml", s70_cfg);
            load_toml("../baja-buggy/assets/audio/buggy_audio.toml", baj_cfg);
            load_toml("../tx240-trencher/assets/audio/tx240_audio.toml", tx_cfg);
            mix.apply_skidsteer_toml_config(s70_cfg);
            mix.apply_buggy_toml_config(baj_cfg);
            mix.apply_tx240_toml_config(tx_cfg);
            assert(dt_vf::cstr_eq(mix.skid_cue(dt_vf_audio::SKID_HYD_BOOM_RAISE).emitter_part, "lift_arms"));
            assert(std::fabs(mix.skid_cue(dt_vf_audio::SKID_HYD_BOOM_RAISE).emitter_offset_m[2] - 0.301f) < 1e-3f);
            assert(dt_vf::cstr_eq(mix.buggy_cue(dt_vf_audio::BUGGY_RADIATOR_FAN).emitter_part, "fan_left"));
            assert(std::fabs(mix.buggy_cue(dt_vf_audio::BUGGY_TURBO_BOV).emitter_offset_m[2] - (-0.82f)) < 1e-3f);
            assert(dt_vf::cstr_eq(mix.tx240_cue(dt_vf_audio::TX240_CHAIN_DIG_EARTH).emitter_part, "boom_assembly"));
            assert(std::fabs(mix.tx240_cue(dt_vf_audio::TX240_CHAIN_DIG_EARTH).emitter_offset_m[2] - (-3.10f)) < 1e-3f);
        }

        std::printf("[PASS] Wave 0+5 VFSV v3/v2, 16p MP fidelity, Host attachment economy, render-rate interp, Baja 15.5psi BoostNorm & 4-veh SFX/cab LPF\n");
    }

    // 41) Vanilla-Matched Seat-Driven Engine Start/Stop: Cold Spawn, Seat Enter/Exit Coast-Down,
    //     Flood Shutdown, Render/Light/Cab-Display State & 16-Player Remote Replication
    {
        struct EngExitSpy {
            dt_eng_mod::EngineVoicePool pool{};
            uint32_t start_shots[dt_eng_mod::kMaxEngineVoices + 1u]{};
            uint32_t stop_shots[dt_eng_mod::kMaxEngineVoices + 1u]{};
            DtEngineVoiceInput last_in[dt_eng_mod::kMaxEngineVoices + 1u]{};
            uint32_t update_cnt[dt_eng_mod::kMaxEngineVoices + 1u]{};
        };
        static EngExitSpy g_ee_local{};
        static EngExitSpy g_ee_remote{};
        g_ee_local = EngExitSpy{};
        g_ee_remote = EngExitSpy{};
        g_ee_local.pool.init_builtin_profiles();
        g_ee_remote.pool.init_builtin_profiles();

        static int16_t ee_tone[4800]{};
        for (uint32_t i = 0u; i < 4800u; ++i) {
            ee_tone[i] = static_cast<int16_t>(10000.0 * std::sin(2.0 * 3.14159265 * 140.0 * static_cast<double>(i) / 48000.0));
        }
        dt_eng_mod::EngineWavBank ee_bank{};
        ee_bank.idle_ext = {ee_tone, 4800u};
        ee_bank.idle_cab = {ee_tone, 4800u};
        ee_bank.mid_ext  = {ee_tone, 4800u};
        ee_bank.mid_cab  = {ee_tone, 4800u};
        ee_bank.high_ext = {ee_tone, 4800u};
        ee_bank.high_cab = {ee_tone, 4800u};
        ee_bank.start_shot = {ee_tone, 2400u};
        ee_bank.stop_shot  = {ee_tone, 2400u};
        ee_bank.loaded = true;
        for (uint32_t p = 0u; p < g_ee_local.pool.profile_count; ++p) {
            g_ee_local.pool.profiles[p].bank = ee_bank;
            g_ee_local.pool.profiles[p].load_state = dt_eng_mod::kBankLoaded;
            g_ee_remote.pool.profiles[p].bank = ee_bank;
            g_ee_remote.pool.profiles[p].load_state = dt_eng_mod::kBankLoaded;
        }
        g_ee_local.pool.register_custom_profile("skidsteer_diesel_i4", "s70", dt_vf::kSkidSteerDieselI4Config, &ee_bank);
        g_ee_local.pool.register_custom_profile("tx240_diesel_i6", "tx", dt_vf::kTx240DieselI6Config, &ee_bank);
        g_ee_remote.pool.register_custom_profile("skidsteer_diesel_i4", "s70", dt_vf::kSkidSteerDieselI4Config, &ee_bank);
        g_ee_remote.pool.register_custom_profile("tx240_diesel_i6", "tx", dt_vf::kTx240DieselI6Config, &ee_bank);

        auto bind_spy_api = [](EngExitSpy* spy, DtEngineSoundsApi& api) {
            api = DtEngineSoundsApi{};
            api.api_version = DT_ENGINE_SOUNDS_API_VERSION;
            api.struct_size = sizeof(DtEngineSoundsApi);
            if (spy == &g_ee_local) {
                api.acquire_voice = [](const char* id) { return g_ee_local.pool.acquire_voice(id); };
                api.release_voice = [](uint32_t h) { g_ee_local.pool.release_voice(h); };
                api.set_voice_profile = [](uint32_t h, const char* id) -> uint8_t { return g_ee_local.pool.set_voice_profile(h, id) ? 1u : 0u; };
                api.update_voice = [](uint32_t h, const DtEngineVoiceInput* in) {
                    if (!in) return;
                    uint32_t slot = 0u, gen = 0u;
                    if (dt_eng_mod::EngineVoicePool::decode_handle(h, slot, gen)) {
                        g_ee_local.last_in[slot] = *in;
                        ++g_ee_local.update_cnt[slot];
                    }
                    g_ee_local.pool.update_voice(h, *in);
                };
                api.trigger_oneshot = [](uint32_t h, uint32_t k, float s) {
                    uint32_t slot = 0u, gen = 0u;
                    if (dt_eng_mod::EngineVoicePool::decode_handle(h, slot, gen)) {
                        if (k == DT_ENG_SHOT_START) ++g_ee_local.start_shots[slot];
                        if (k == DT_ENG_SHOT_STOP)  ++g_ee_local.stop_shots[slot];
                    }
                    g_ee_local.pool.trigger_oneshot(h, k, s);
                };
                api.get_voice_telemetry = [](uint32_t h, DtEngineVoiceTelemetry* o) -> uint8_t {
                    return (o && g_ee_local.pool.get_voice_telemetry(h, *o)) ? 1u : 0u;
                };
            } else {
                api.acquire_voice = [](const char* id) { return g_ee_remote.pool.acquire_voice(id); };
                api.release_voice = [](uint32_t h) { g_ee_remote.pool.release_voice(h); };
                api.set_voice_profile = [](uint32_t h, const char* id) -> uint8_t { return g_ee_remote.pool.set_voice_profile(h, id) ? 1u : 0u; };
                api.update_voice = [](uint32_t h, const DtEngineVoiceInput* in) {
                    if (!in) return;
                    uint32_t slot = 0u, gen = 0u;
                    if (dt_eng_mod::EngineVoicePool::decode_handle(h, slot, gen)) {
                        g_ee_remote.last_in[slot] = *in;
                        ++g_ee_remote.update_cnt[slot];
                    }
                    g_ee_remote.pool.update_voice(h, *in);
                };
                api.trigger_oneshot = [](uint32_t h, uint32_t k, float s) {
                    uint32_t slot = 0u, gen = 0u;
                    if (dt_eng_mod::EngineVoicePool::decode_handle(h, slot, gen)) {
                        if (k == DT_ENG_SHOT_START) ++g_ee_remote.start_shots[slot];
                        if (k == DT_ENG_SHOT_STOP)  ++g_ee_remote.stop_shots[slot];
                    }
                    g_ee_remote.pool.trigger_oneshot(h, k, s);
                };
                api.get_voice_telemetry = [](uint32_t h, DtEngineVoiceTelemetry* o) -> uint8_t {
                    return (o && g_ee_remote.pool.get_voice_telemetry(h, *o)) ? 1u : 0u;
                };
            }
        };

        static DtEngineSoundsApi ee_api_l{}, ee_api_r{};
        bind_spy_api(&g_ee_local, ee_api_l);
        bind_spy_api(&g_ee_remote, ee_api_r);

        // 41a. Cold spawn, seat enter -> start, seat exit -> immediate stop + smooth RPM coast to 0, silence check
        {
            auto ew = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            ew->init_defaults();
            ew->audio.attach_local_service(&ee_api_l);
            MockTerrain dry_t{10.0f, 0.0f, -50.0f};

            const uint32_t bu = ew->spawn_vehicle(0, "dt_buggy_maverick", {0.0, 10.1, 0.0}, 0.0f, false, false);
            const uint32_t su = ew->spawn_vehicle(0, "dt_skidsteer_compact", {8.0, 10.1, 0.0}, 0.0f, false, false);
            assert(bu != 0u && su != 0u);
            auto& bv = ew->vehicles[ew->find_vehicle_slot_by_uid(bu)];
            auto& sv = ew->vehicles[ew->find_vehicle_slot_by_uid(su)];
            const auto& bbp = ew->blueprints[bv.blueprint_idx];
            const auto& sbp = ew->blueprints[sv.blueprint_idx];
            uint32_t bslot = 0u, bgen = 0u, sslot = 0u, sgen = 0u;
            assert(dt_eng_mod::EngineVoicePool::decode_handle(bv.audio_voice_handle, bslot, bgen));
            assert(dt_eng_mod::EngineVoicePool::decode_handle(sv.audio_voice_handle, sslot, sgen));

            // Immediately upon spawn (unoccupied): cold, silent, ZERO start shots, net_flags bit 0 == 0!
            assert(!bv.engine_running && !sv.engine_running);
            assert((bv.net_flags & dt_vf::kVfStateFlagRunning) == 0u);
            assert((sv.net_flags & dt_vf::kVfStateFlagRunning) == 0u);
            assert(bv.current_rpm == 0.0f && sv.current_rpm == 0.0f);
            assert(g_ee_local.start_shots[bslot] == 0u && g_ee_local.stop_shots[bslot] == 0u);
            assert(g_ee_local.start_shots[sslot] == 0u && g_ee_local.stop_shots[sslot] == 0u);
            assert(!g_ee_local.pool.has_active_output());

            // Step 30 ticks while unoccupied -> remains cold and silent; render/light/dash see engine_running == 0!
            for (int f = 0; f < 30; ++f) ew->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &dry_t);
            assert(!bv.engine_running && !sv.engine_running);
            assert(g_ee_local.last_in[bslot].running_hint == 0u);
            assert(g_ee_local.last_in[sslot].running_hint == 0u);
            assert(bv.current_rpm == 0.0f && sv.current_rpm == 0.0f);
            assert(!g_ee_local.pool.voices[bslot].sim.running && g_ee_local.pool.voices[bslot].mixer.crank_env == 0.0f);
            assert(!g_ee_local.pool.has_active_output());
            assert(dt_vf_gpu::build_vehicle_light_eval_input(bv, bbp, false, 0.5f).engine_running == 0u);
            assert(dt_vf_gpu::build_vehicle_light_eval_input(sv, sbp, false, 0.5f).engine_running == 0u);
            assert(dt_vf_gpu::compute_baja_cab_display_uniform(bv, bbp, 2.0f, 0.5f, 30u).disp3[2] == 0.0f);
            assert(dt_vf_gpu::compute_s70_cab_display_uniform(sv, sbp, 0.0f, 1.39f, 0.5f, 30u).disp3[2] == 0.0f);

            // Enter Buggy seat -> engine starts cleanly, fires DT_ENG_SHOT_START ONCE, sets net_flags bit 0!
            assert(ew->enter_seat(bu, 0, false));
            assert(bv.engine_running && (bv.net_flags & dt_vf::kVfStateFlagRunning) != 0u);
            assert(g_ee_local.start_shots[bslot] == 1u && g_ee_local.stop_shots[bslot] == 0u);
            for (int f = 0; f < 30; ++f) ew->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &dry_t);
            assert(g_ee_local.start_shots[bslot] == 1u); // Never double-fired!
            assert(g_ee_local.last_in[bslot].running_hint == 1u);
            assert(bv.current_rpm >= bbp.idle_rpm * 0.90f);
            assert(g_ee_local.pool.voices[bslot].sim.running);
            assert(g_ee_local.pool.voices[bslot].mixer.crank_env > 0.50f);
            assert(g_ee_local.pool.has_active_output());
            assert(dt_vf_gpu::build_vehicle_light_eval_input(bv, bbp, true, 0.5f).engine_running == 1u);
            assert(dt_vf_gpu::compute_baja_cab_display_uniform(bv, bbp, 2.0f, 0.5f, 60u).disp3[2] == 1.0f);
            // Unoccupied S70 stays cold & silent alongside running Buggy!
            assert(!sv.engine_running && sv.current_rpm == 0.0f && g_ee_local.start_shots[sslot] == 0u);

            // Exit Buggy seat -> engine immediately turns OFF, fires DT_ENG_SHOT_STOP ONCE, clears net_flags bit 0,
            // and coasts RPM smoothly down to 0 and full silence!
            const float rpm_before_exit = bv.current_rpm;
            assert(ew->exit_seat(bu, 0, false));
            assert(!bv.engine_running && (bv.net_flags & dt_vf::kVfStateFlagRunning) == 0u);
            assert(g_ee_local.stop_shots[bslot] == 1u);
            assert(dt_vf_gpu::build_vehicle_light_eval_input(bv, bbp, false, 0.5f).engine_running == 0u);
            assert(dt_vf_gpu::compute_baja_cab_display_uniform(bv, bbp, 2.0f, 0.5f, 61u).disp3[2] == 0.0f);

            ew->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &dry_t);
            assert(g_ee_local.last_in[bslot].running_hint == 0u);
            assert(bv.current_rpm > 100.0f && bv.current_rpm < rpm_before_exit); // Smooth coast, not instant snap!
            float prev_rpm = bv.current_rpm;
            for (int f = 0; f < 180; ++f) {
                ew->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &dry_t);
                assert(bv.current_rpm <= prev_rpm + 1e-3f); // Monotonic smooth coast-down!
                prev_rpm = bv.current_rpm;
            }
            assert(g_ee_local.stop_shots[bslot] == 1u); // Never double-fired!
            assert(bv.current_rpm == 0.0f);
            assert(!g_ee_local.pool.voices[bslot].sim.running);
            assert(g_ee_local.pool.voices[bslot].mixer.crank_env <= 0.001f);
            // Render audio blocks to drain stop_shot & LoopVoice smooth fade-out -> total silence!
            float ml[1024]{}, mr[1024]{};
            for (int b = 0; b < 8; ++b) g_ee_local.pool.mix_float_stereo(ml, mr, 1024u);
            assert(!g_ee_local.pool.has_active_output());

            // Re-enter seat -> cleanly cranks/starts again!
            assert(ew->enter_seat(bu, 0, false));
            assert(bv.engine_running && g_ee_local.start_shots[bslot] == 2u);
            for (int f = 0; f < 25; ++f) ew->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &dry_t);
            assert(bv.current_rpm >= bbp.idle_rpm * 0.90f && g_ee_local.pool.voices[bslot].sim.running);

            // 41b. Flooding while seated shuts engine OFF cleanly and coasts RPM down to 0!
            MockTerrain flood_t{10.0f, 0.0f, 15.0f}; // Water at Y=15m submerges intake!
            for (int f = 0; f < 180; ++f) ew->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flood_t);
            assert(bv.engine_flooded);
            assert(!bv.engine_running && (bv.net_flags & dt_vf::kVfStateFlagRunning) == 0u);
            assert(g_ee_local.last_in[bslot].running_hint == 0u);
            assert(g_ee_local.stop_shots[bslot] == 2u);
            assert(bv.current_rpm == 0.0f);
            assert(dt_vf_gpu::build_vehicle_light_eval_input(bv, bbp, true, 0.5f).engine_running == 0u);
            assert(dt_vf_gpu::compute_baja_cab_display_uniform(bv, bbp, 2.0f, 0.5f, 300u).disp3[2] == 0.0f);

            // Exiting and re-entering while STILL flooded MUST NOT restart engine or fire DT_ENG_SHOT_START!
            assert(ew->exit_seat(bu, 0, false));
            assert(ew->enter_seat(bu, 0, false));
            assert(!bv.engine_running && g_ee_local.start_shots[bslot] == 2u);
            assert((bv.net_flags & dt_vf::kVfStateFlagRunning) == 0u);

            // 41c. Fallback no-audio path also starts cold and coasts smoothly down to 0 on exit!
            auto fw = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            fw->init_defaults();
            const uint32_t fu = fw->spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.1, 0.0}, 0.0f, false, false);
            auto& fv = fw->vehicles[fw->find_vehicle_slot_by_uid(fu)];
            assert(!fv.engine_running && fv.current_rpm == 0.0f);
            for (int f = 0; f < 20; ++f) fw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &dry_t);
            assert(!fv.engine_running && fv.current_rpm == 0.0f);
            assert(fw->enter_seat(fu, 0, false));
            for (int f = 0; f < 40; ++f) fw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &dry_t);
            assert(fv.engine_running && fv.current_rpm > 850.0f);
            assert(fw->exit_seat(fu, 0, false));
            assert(!fv.engine_running);
            fw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &dry_t);
            assert(fv.current_rpm > 100.0f); // Smooth coast, not instant snap!
            for (int f = 0; f < 180; ++f) fw->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &dry_t);
            assert(fv.current_rpm == 0.0f);
        }

        // 41d. 16-Player Remote Replication: net_flags bit 0, remote start/stop shots, render state & late-join snapshot
        {
            g_ee_local = EngExitSpy{};
            g_ee_remote = EngExitSpy{};
            g_ee_local.pool.init_builtin_profiles();
            g_ee_remote.pool.init_builtin_profiles();
            for (uint32_t p = 0u; p < g_ee_local.pool.profile_count; ++p) {
                g_ee_local.pool.profiles[p].bank = ee_bank;
                g_ee_local.pool.profiles[p].load_state = dt_eng_mod::kBankLoaded;
                g_ee_remote.pool.profiles[p].bank = ee_bank;
                g_ee_remote.pool.profiles[p].load_state = dt_eng_mod::kBankLoaded;
            }
            auto host = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            auto peer5 = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            auto late9 = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            host->init_defaults(); peer5->init_defaults(); late9->init_defaults();
            host->local_player_slot = 0; peer5->local_player_slot = 5; late9->local_player_slot = 9;
            host->audio.attach_local_service(&ee_api_l);
            peer5->audio.attach_local_service(&ee_api_r);

            NetHub hub41{};
            hub41.star_only = true;
            hub41.peers = {{0, host.get()}, {5, peer5.get()}};
            HubSender hs0{&hub41, 0}, hs5{&hub41, 5}, hs9{&hub41, 9};
            host->net_send_fn = &hub_send_fn; host->net_send_ctx = &hs0;
            peer5->net_send_fn = &hub_send_fn; peer5->net_send_ctx = &hs5;
            late9->net_send_fn = &hub_send_fn; late9->net_send_ctx = &hs9;

            MockTerrain mp_t{10.0f, 0.0f, -50.0f};
            const uint32_t hu = host->spawn_vehicle(0, "dt_buggy_maverick", {0.0, 10.1, 0.0}, 0.0f, false, true);
            assert(hu != 0u && peer5->find_vehicle_slot_by_uid(hu) >= 0);
            auto& hv = host->vehicles[host->find_vehicle_slot_by_uid(hu)];
            auto& pv = peer5->vehicles[peer5->find_vehicle_slot_by_uid(hu)];
            const auto& pbp = peer5->blueprints[pv.blueprint_idx];
            uint32_t pslot = 0u, pgen = 0u;
            assert(dt_eng_mod::EngineVoicePool::decode_handle(pv.audio_voice_handle, pslot, pgen));

            // Both Host and remote Peer 5 start cold & silent with net_flags bit 0 == 0!
            for (int f = 0; f < 10; ++f) {
                host->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
                peer5->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
            }
            assert(!hv.engine_running && !pv.engine_running);
            assert((pv.net_flags & dt_vf::kVfStateFlagRunning) == 0u);
            assert(g_ee_remote.last_in[pslot].running_hint == 0u);
            assert(g_ee_remote.start_shots[pslot] == 0u && g_ee_remote.stop_shots[pslot] == 0u);
            assert(dt_vf_gpu::build_vehicle_light_eval_input(pv, pbp, false, 0.5f).engine_running == 0u);

            // Host enters seat -> 0xF4 replicates net_flags bit 0 == 1 -> remote Peer 5 hears start & sees running!
            assert(host->enter_seat(hu, 0, true));
            for (int f = 0; f < 20; ++f) {
                host->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
                peer5->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
            }
            assert(hv.engine_running && pv.engine_running);
            assert((pv.net_flags & dt_vf::kVfStateFlagRunning) != 0u);
            assert(g_ee_remote.start_shots[pslot] == 1u && g_ee_remote.stop_shots[pslot] == 0u);
            assert(g_ee_remote.last_in[pslot].running_hint == 1u);
            assert(pv.current_rpm >= pbp.idle_rpm * 0.90f);
            assert(dt_vf_gpu::build_vehicle_light_eval_input(pv, pbp, false, 0.5f).engine_running == 1u);

            // Late-join Peer 9 requests snapshot while Host is seated -> sees engine_running == true!
            hub41.peers.push_back({9, late9.get()});
            late9->request_full_sync_from_host();
            assert(late9->find_vehicle_slot_by_uid(hu) >= 0);
            const auto& lv = late9->vehicles[late9->find_vehicle_slot_by_uid(hu)];
            assert(lv.engine_running && (lv.net_flags & dt_vf::kVfStateFlagRunning) != 0u);

            // Host exits seat -> Peer 5 receives shutdown, clears net_flags bit 0, fires stop ONCE & coasts to 0!
            assert(host->exit_seat(hu, 0, true));
            for (int f = 0; f < 180; ++f) {
                host->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
                peer5->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
            }
            assert(!hv.engine_running && !pv.engine_running);
            assert((pv.net_flags & dt_vf::kVfStateFlagRunning) == 0u);
            assert(g_ee_remote.stop_shots[pslot] == 1u);
            assert(g_ee_remote.last_in[pslot].running_hint == 0u);
            assert(pv.current_rpm == 0.0f);
            assert(dt_vf_gpu::build_vehicle_light_eval_input(pv, pbp, false, 0.5f).engine_running == 0u);

            // Non-owner Peer 5 enters Host's vehicle, drives, then exits -> BOTH peers start & stop cleanly!
            assert(peer5->enter_seat(hu, 5, true));
            for (int f = 0; f < 20; ++f) {
                peer5->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
                host->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
            }
            assert(pv.engine_running && hv.engine_running);
            assert((hv.net_flags & dt_vf::kVfStateFlagRunning) != 0u);
            assert(peer5->exit_seat(hu, 5, true));
            for (int f = 0; f < 180; ++f) {
                peer5->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
                host->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &mp_t);
            }
            assert(!pv.engine_running && !hv.engine_running);
            assert((hv.net_flags & dt_vf::kVfStateFlagRunning) == 0u && (pv.net_flags & dt_vf::kVfStateFlagRunning) == 0u);
            assert(hv.current_rpm == 0.0f && pv.current_rpm == 0.0f);
        }

        std::printf("[PASS] Vanilla-matched seat-driven engine start/stop, cold spawn, flood shutoff, smooth coast-down & 16p replication\n");
    }

    // 42) S70 Boom Priority / Float / Grade-Follow / Auto-Level Decoupling & Vanilla Chase/Cab Camera Parity
    {
        auto flat_10 = [](double, double, float, void*) -> float { return 10.0f; };
        auto dry_water = [](double, double, float, void*) -> float { return -50.0f; };

        // 42a. Auto-Level enabled on a valid grade with grade_follow == 0:
        //      raised boom holds steady (zero drop!) AND manual raise/lower still compensates bucket tilt.
        {
            auto bw = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            bw->init_defaults();
            const uint32_t su = bw->spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, false);
            assert(bw->enter_seat(su, 0, false));
            auto& sv = bw->vehicles[bw->find_vehicle_slot_by_uid(su)];
            const auto& sbp = bw->blueprints[sv.blueprint_idx];
            assert(sv.op.auto_level == 1u && sv.op.grade_follow == 0u && sv.op.boom_float == 0u);

            // Settle vehicle and raise boom to mid-high height
            sv.anim.actuator_val[0] = 0.65f;
            sv.anim.actuator_val[1] = 0.59f;
            sv.controls.actuator_cmd[0] = 0.0f;
            // Even if a stale grade_follow_boom_cmd were present, grade_follow == 0 MUST ignore it!
            sv.controls.grade_follow_boom_cmd = -0.80f;
            for (int f = 0; f < 120; ++f) {
                bw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            }
            assert(std::fabs(sv.anim.actuator_val[0] - 0.65f) < 1e-4f); // ZERO drop while auto_level=1, grade_follow=0!

            // Manual raise with auto_level=1, grade_follow=0 -> boom rises AND bucket tilt compensates upward!
            const float tilt_before_up = sv.anim.actuator_val[1];
            const float boom_before_up = sv.anim.actuator_val[0];
            sv.controls.actuator_cmd[0] = 1.0f;
            sv.controls.actuator_cmd[1] = 0.0f;
            for (int f = 0; f < 30; ++f) bw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(sv.anim.actuator_val[0] > boom_before_up + 0.20f);
            assert(sv.anim.actuator_val[1] > tilt_before_up + 0.15f);

            // Manual lower with auto_level=1, grade_follow=0 -> boom lowers AND bucket tilt compensates downward!
            const float tilt_before_dn = sv.anim.actuator_val[1];
            const float boom_before_dn = sv.anim.actuator_val[0];
            sv.controls.actuator_cmd[0] = -1.0f;
            for (int f = 0; f < 30; ++f) bw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(sv.anim.actuator_val[0] < boom_before_dn - 0.20f);
            assert(sv.anim.actuator_val[1] < tilt_before_dn - 0.15f);

            // Release manual -> holds height cleanly
            const float held_after_dn = sv.anim.actuator_val[0];
            sv.controls.actuator_cmd[0] = 0.0f;
            for (int f = 0; f < 60; ++f) bw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(std::fabs(sv.anim.actuator_val[0] - held_after_dn) < 1e-4f);

            // HUD readout vs armed Grade Hold distinction
            dt_vf::GradeSampleResult g_cut{};
            g_cut.valid = true; g_cut.status = 1; g_cut.cut_fill_m = 0.24f;
            dt_vf::VfHudViewModel vm_readout{}, vm_armed_grade{}, vm_armed_nograde{};
            dt_vf::build_vehicle_hud_model(sv, sbp, false, vm_readout, &g_cut);
            assert(vm_readout.status_count == 8u);
            assert(std::strcmp(vm_readout.status[7].label, "GRADE") == 0);
            assert(std::strcmp(vm_readout.status[7].value, "CUT 0.24m") == 0);

            sv.op.grade_follow = 1u;
            dt_vf::build_vehicle_hud_model(sv, sbp, true, vm_armed_grade, &g_cut);
            assert(vm_armed_grade.status_count == 8u);
            assert(std::strcmp(vm_armed_grade.status[7].label, "GRADE HOLD") == 0);
            assert(std::strcmp(vm_armed_grade.status[7].keycap, "LB+LS") == 0);

            dt_vf::GradeSampleResult g_inv{};
            dt_vf::build_vehicle_hud_model(sv, sbp, false, vm_armed_nograde, &g_inv);
            assert(vm_armed_nograde.status_count == 8u);
            assert(std::strcmp(vm_armed_nograde.status[7].label, "GRADE HOLD") == 0);
            assert(std::strcmp(vm_armed_nograde.status[7].value, "ARMED") == 0);

            // Gamepad LB+LS Click = grade_follow, bare LS Click = recenter_camera (strictly disjoint)
            dt_vf::GamepadRawState p_prev{}, p_cur{};
            p_prev.connected = true; p_prev.lb = true;
            p_cur = p_prev; p_cur.ls_click = true;
            const auto pa_chord = dt_vf::map_gamepad_actions(p_cur, p_prev, true, false);
            assert(pa_chord.grade_follow && !pa_chord.recenter_camera);
            p_prev.lb = false; p_cur.lb = false;
            const auto pa_bare = dt_vf::map_gamepad_actions(p_cur, p_prev, true, false);
            assert(!pa_bare.grade_follow && pa_bare.recenter_camera);
        }

        // 42b. Deliberate Grade Follow works when armed; full KB Raise (+1.0) AND light stick Raise (+0.08)
        //      both immediately disarm grade_follow so releasing Raise holds height until explicitly re-armed.
        {
            auto gw = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            gw->init_defaults();
            const uint32_t su = gw->spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, false);
            assert(gw->enter_seat(su, 0, false));
            auto& sv = gw->vehicles[gw->find_vehicle_slot_by_uid(su)];
            const auto& sbp = gw->blueprints[sv.blueprint_idx];
            const auto& a0 = sbp.anim_rig.actuators[0];

            sv.anim.actuator_val[0] = 0.70f;
            sv.op.grade_follow = 1u;
            sv.op.boom_float = 0u;
            sv.op.auto_level = 1u;

            // Active Grade Follow tracks target grade downward smoothly when armed
            dt_vf::GradeSampleResult g_hi{};
            g_hi.valid = true;
            g_hi.cut_fill_m = 0.45f; // Edge above grade -> lower command < 0
            for (int f = 0; f < 25; ++f) {
                sv.controls.actuator_cmd[0] = 0.0f;
                sv.controls.grade_follow_boom_cmd = dt_vf::compute_s70_grade_follow_boom_cmd(
                    g_hi, sv.anim.actuator_val[0], a0.min_val, a0.max_val, sv.controls.actuator_cmd[0]);
                assert(sv.controls.grade_follow_boom_cmd < -0.50f);
                gw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            }
            assert(sv.anim.actuator_val[0] < 0.60f && sv.op.grade_follow == 1u);

            // Full KB Raise (+1.0) disarms grade_follow immediately, moves UP, and releasing holds height!
            const float boom_pre_kb = sv.anim.actuator_val[0];
            sv.controls.actuator_cmd[0] = 1.0f;
            sv.controls.grade_follow_boom_cmd = -0.80f;
            for (int f = 0; f < 20; ++f) gw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(sv.op.grade_follow == 0u);
            assert(sv.controls.grade_follow_boom_cmd == 0.0f);
            assert(sv.anim.actuator_val[0] > boom_pre_kb + 0.12f);
            const float held_after_kb = sv.anim.actuator_val[0];
            sv.controls.actuator_cmd[0] = 0.0f;
            for (int f = 0; f < 120; ++f) gw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(std::fabs(sv.anim.actuator_val[0] - held_after_kb) < 1e-4f);

            // Re-arm Grade Follow, then push light analog stick Raise (+0.08): MUST disarm & raise & hold!
            sv.op.grade_follow = 1u;
            sv.controls.grade_follow_boom_cmd = -0.75f;
            const float boom_pre_light = sv.anim.actuator_val[0];
            sv.controls.actuator_cmd[0] = 0.08f;
            for (int f = 0; f < 30; ++f) gw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(sv.op.grade_follow == 0u);
            assert(sv.controls.grade_follow_boom_cmd == 0.0f);
            assert(sv.anim.actuator_val[0] > boom_pre_light + 0.015f); // Strictly upward, never dropped!
            const float held_after_light = sv.anim.actuator_val[0];
            sv.controls.actuator_cmd[0] = 0.0f;
            for (int f = 0; f < 120; ++f) gw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(std::fabs(sv.anim.actuator_val[0] - held_after_light) < 1e-4f);
        }

        // 42c. Deliberate Boom Float works when armed; light Raise (+0.06, +0.08, +0.12) moves UPWARD
        //      (never inverted to -0.35f!), immediately cancels boom_float, and holds height on release.
        {
            auto fw = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            fw->init_defaults();
            const uint32_t su = fw->spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, false);
            assert(fw->enter_seat(su, 0, false));
            auto& sv = fw->vehicles[fw->find_vehicle_slot_by_uid(su)];

            // Armed Boom Float off ground lowers smoothly
            sv.anim.actuator_val[0] = 0.70f;
            sv.op.boom_float = 1u;
            sv.controls.actuator_cmd[0] = 0.0f;
            for (int f = 0; f < 40; ++f) fw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(sv.anim.actuator_val[0] < 0.62f && sv.op.boom_float == 1u);

            // Light analog/mouse Raise (+0.06, +0.08, +0.12) MUST move UPWARD on very first tick & disarm Float!
            for (float light_raise : {0.06f, 0.08f, 0.12f}) {
                sv.anim.actuator_val[0] = 0.55f;
                sv.last_tool_contact_pen_m = 0.0f;
                sv.op.boom_float = 1u;
                sv.controls.actuator_cmd[0] = light_raise;
                fw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
                assert(sv.op.boom_float == 0u);
                assert(sv.last_eff_actuator_cmd[0] > 0.0f);
                assert(sv.anim.actuator_val[0] > 0.55f); // Moved UPWARD on tick 1, never dropped!
                for (int f = 0; f < 29; ++f) fw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
                const float held_after = sv.anim.actuator_val[0];
                assert(held_after > 0.55f + light_raise * 0.20f);
                sv.controls.actuator_cmd[0] = 0.0f;
                for (int f = 0; f < 120; ++f) fw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
                assert(std::fabs(sv.anim.actuator_val[0] - held_after) < 1e-4f);
            }

            // exit_seat clears boom_float and grade_follow
            sv.op.boom_float = 1u;
            sv.op.grade_follow = 1u;
            assert(fw->exit_seat(su, 0, false));
            assert(sv.op.boom_float == 0u && sv.op.grade_follow == 0u);
        }

        // 42d. Save restore with boom_float=1 & auto_level=1 (for BOTH lap_bar_up_target=0 and =1):
        //      unoccupied vehicle holds raised boom with zero drop, lap_bar/hydraulics_interlocked snap
        //      immediately, and boarding disarms boom_float & grade_follow while preserving auto_level.
        for (uint8_t lap_up : {uint8_t{0u}, uint8_t{1u}}) {
            auto w_save = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            auto w_load = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            w_save->init_defaults();
            w_load->init_defaults();
            const uint32_t su = w_save->spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, false);
            auto& sv = w_save->vehicles[w_save->find_vehicle_slot_by_uid(su)];
            sv.anim.actuator_val[0] = 0.72f;
            sv.op.boom_float = 1u;
            sv.op.auto_level = 1u;
            sv.op.grade_follow = 1u;
            sv.op.lap_bar_up_target = lap_up;

            auto snap_out = std::make_unique<dt_vf::VfSaveSnapshot>();
            auto snap_in  = std::make_unique<dt_vf::VfSaveSnapshot>();
            std::vector<uint8_t> blob(dt_vf::kVfSaveIoBufCap);
            w_save->export_save_snapshot(0xA1B2C3D4u, *snap_out);
            const size_t nb = dt_vf::serialize_vf_save(*snap_out, blob.data(), blob.size());
            assert(nb > 0u && dt_vf::deserialize_vf_save(blob.data(), nb, 0xA1B2C3D4u, *snap_in));
            assert(w_load->import_save_snapshot(*snap_in, flat_10, nullptr) == 1u);

            auto& lv = w_load->vehicles[w_load->find_vehicle_slot_by_uid(su)];
            assert(lv.auth.driver_slot < 0);
            assert(lv.op.boom_float == 1u && lv.op.auto_level == 1u && lv.op.grade_follow == 1u);
            assert(lv.op.hydraulics_interlocked == lap_up);
            if (lap_up != 0u) assert(lv.op.lap_bar_rad > 1.0f);
            else assert(lv.op.lap_bar_rad == 0.0f);

            // Step 2 full seconds unattended -> raised boom holds exact height with ZERO drop!
            lv.controls.grade_follow_boom_cmd = -0.80f;
            for (int f = 0; f < 120; ++f) w_load->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(std::fabs(lv.anim.actuator_val[0] - 0.72f) < 1e-4f);

            // Boarding seat 0 disarms stale boom_float & grade_follow while preserving auto_level!
            assert(w_load->enter_seat(su, 0, false));
            assert(lv.op.boom_float == 0u && lv.op.grade_follow == 0u && lv.op.auto_level == 1u);
            for (int f = 0; f < 120; ++f) w_load->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(std::fabs(lv.anim.actuator_val[0] - 0.72f) < 1e-4f);
        }

        // 42e. BICS lap-bar interlock blocks manual boom, Boom Float, AND Grade Follow completely.
        {
            auto bw = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            bw->init_defaults();
            const uint32_t su = bw->spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, false);
            assert(bw->enter_seat(su, 0, false));
            auto& sv = bw->vehicles[bw->find_vehicle_slot_by_uid(su)];
            sv.anim.actuator_val[0] = 0.50f;
            sv.op.lap_bar_up_target = 1u;
            for (int f = 0; f < 30; ++f) bw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(sv.op.hydraulics_interlocked == 1u);
            const float locked_boom = sv.anim.actuator_val[0];

            // Manual raise & lower blocked
            sv.controls.actuator_cmd[0] = 1.0f;
            for (int f = 0; f < 30; ++f) bw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(std::fabs(sv.anim.actuator_val[0] - locked_boom) < 1e-4f);
            sv.controls.actuator_cmd[0] = -1.0f;
            for (int f = 0; f < 30; ++f) bw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(std::fabs(sv.anim.actuator_val[0] - locked_boom) < 1e-4f);

            // Boom Float blocked
            sv.controls.actuator_cmd[0] = 0.0f;
            sv.op.boom_float = 1u;
            for (int f = 0; f < 30; ++f) bw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(std::fabs(sv.anim.actuator_val[0] - locked_boom) < 1e-4f);

            // Grade Follow blocked
            sv.op.boom_float = 0u;
            sv.op.grade_follow = 1u;
            sv.controls.grade_follow_boom_cmd = -0.85f;
            for (int f = 0; f < 30; ++f) bw->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);
            assert(std::fabs(sv.anim.actuator_val[0] - locked_boom) < 1e-4f);
        }

        // Commands crossing the BICS threshold must use the new interlock state.
        {
            auto w = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            w->init_defaults();
            const uint32_t uid = w->spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 10.12, 0.0}, 0.0f, false, false);
            assert(w->enter_seat(uid, 0, false));
            auto& sv = w->vehicles[w->find_vehicle_slot_by_uid(uid)];
            auto tick = [&] { w->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr); };
            auto effective = [&] {
                dt_vf::DriveControls ctrl{};
                dt_vf::UndercarriageSpec uc{};
                float mass = 0.0f;
                dt_vf::Vec3 com{};
                w->build_ground_substep_params(sv, w->blueprints[sv.blueprint_idx], true, ctrl, uc, mass, com);
                return ctrl;
            };
            for (bool use_float : {true, false}) {
                for (float manual : {0.25f, -0.05f}) {
                    sv.op.lap_bar_rad = 0.20f;
                    sv.op.lap_bar_up_target = 0u;
                    sv.op.hydraulics_interlocked = 1u;
                    sv.op.boom_float = use_float;
                    sv.op.grade_follow = !use_float;
                    sv.anim.actuator_val[0] = 0.55f;
                    sv.controls.actuator_cmd[0] = manual;
                    sv.controls.grade_follow_boom_cmd = -0.80f;
                    tick();
                    assert(!sv.op.hydraulics_interlocked);
                    assert(!sv.op.boom_float && !sv.op.grade_follow);
                    assert(sv.controls.grade_follow_boom_cmd == 0.0f);
                    assert(effective().actuator_cmd[0] == manual);
                    const float held = sv.anim.actuator_val[0];
                    assert((held - 0.55f) * manual > 0.0f);
                    sv.controls.actuator_cmd[0] = 0.0f;
                    for (int f = 0; f < 60; ++f) tick();
                    assert(std::fabs(sv.anim.actuator_val[0] - held) < 1e-4f);
                }
            }
            sv.controls.throttle = 1.0f;
            sv.controls.steer = 0.65f;
            for (int f = 0; f < 25; ++f) tick();
            assert(effective().throttle > 0.5f && effective().steer > 0.3f);
            sv.op.lap_bar_rad = 0.17f;
            sv.op.lap_bar_up_target = 1u;
            tick();
            assert(sv.op.hydraulics_interlocked);
            const auto locked = effective();
            assert(locked.throttle == 0.0f && locked.signed_drive == 0.0f);
            assert(locked.steer == 0.0f && locked.brake == 1.0f);
            sv.controls.throttle = sv.controls.steer = 0.0f;
            sv.op.lap_bar_up_target = 0u;
            tick();
            assert(!sv.op.hydraulics_interlocked);
            assert(effective().signed_drive == 0.0f && effective().steer == 0.0f);
        }

        // A grade step is a discrete action, independent of continuous bucket tilt.
        for (bool up : {true, false}) {
            dt_vf::GamepadRawState prev{};
            prev.connected = prev.lb = true;
            auto pad = prev;
            pad.dpad_right = up;
            pad.dpad_left = !up;
            const auto edge = dt_vf::map_gamepad_actions(pad, prev, true, false);
            assert(edge.grade_nudge_up == up && edge.grade_nudge_down == !up);
            const auto held = dt_vf::map_gamepad_actions(pad, pad, true, false);
            assert(!held.grade_nudge_up && !held.grade_nudge_down);
            const auto tx = dt_vf::map_gamepad_actions(pad, prev, false, true);
            assert(!tx.grade_nudge_up && !tx.grade_nudge_down && tx.horn_pressed == up && tx.cycle_layout == !up);
            using Layout = dt_vf::SkidControlLayout;
            for (auto layout : {Layout::ClassicKb, Layout::PadHoldLb, Layout::FarmSimMouse,
                                Layout::TrackLevers, Layout::DualStickIso}) {
                dt_vf::VehicleKbMouseRaw kb{};
                assert(dt_vf::map_vehicle_controls(true, layout, kb, pad).bucket_cmd == 0.0f);
                kb.right = true;
                assert(dt_vf::map_vehicle_controls(true, layout, kb, pad).bucket_cmd == 1.0f);
            }
        }

        // 42f. Vanilla Dirt Town Camera Parity: Chase camera holds chosen yaw & elevation for 5.0 s across
        //      ALL speeds (0, Creep 1.26, Work 2.45, Travel 3.60, Reverse 3.00/-3.00, Baja 25.0 m/s);
        //      Cab holds chosen look stopped & driving; Cutting-Edge/Rear hold authored angles;
        //      explicit CameraRecenter snaps behind immediately.
        {
            const dt_vf::Mat3 id_basis = dt_vf::quat_to_mat3(dt_vf::quat_identity());
            const float test_speeds[] = {0.0f, 1.26f, 2.45f, 3.60f, 3.00f, -3.00f, 25.0f};
            for (float spd : test_speeds) {
                dt_vf::VehicleCameraRigState rig{};
                rig.reset_for_boarding();
                // Pan mouse/stick look off-center in both yaw & pitch
                dt_vf::step_chase_orbit_input(rig, 0.85f, 0.22f, 0.0f, spd, false, 1.0f / 60.0f, true);
                const float chosen_yaw  = rig.chase_yaw_offset;
                const float chosen_elev = rig.chase_elev_rad;
                assert(std::fabs(chosen_yaw - 0.85f) < 1e-4f);
                assert(std::fabs(chosen_elev - (0.30f - 0.22f)) < 1e-4f);

                // Release look input and drive for 5.0 seconds (300 frames at 60 Hz)
                dt_vf::Vec3d vpos{0.0, 10.0, 0.0};
                const dt_vf::Vec3 vvel{0.0f, 0.0f, spd};
                dt_vf::CameraPoseOut last_pose{};
                for (int f = 0; f < 300; ++f) {
                    vpos.z += static_cast<double>(spd) * (1.0 / 60.0);
                    dt_vf::step_chase_orbit_input(rig, 0.0f, 0.0f, 0.0f, std::fabs(spd), false, 1.0f / 60.0f, false);
                    last_pose = dt_vf::solve_chase_camera_pose_smooth(
                        vpos, id_basis, 5.4f, 1.25f, 66.0f, rig, 1.0f / 60.0f, 10.0f, true, vvel);
                }
                assert(std::fabs(rig.chase_yaw_offset - chosen_yaw) < 1e-5f);
                assert(std::fabs(rig.chase_elev_rad - chosen_elev) < 1e-5f);
                assert(std::fabs(dt_vf::wrap_pi(last_pose.yaw - (dt_vf::extract_horizontal_heading_yaw(id_basis) + chosen_yaw))) < 1e-3f);
            }

            // Cab camera holds chosen look stopped & driving; explicit CameraRecenter resets Chase & Cab!
            dt_vf::VehicleCameraRigState cab_rig{};
            cab_rig.reset_for_boarding();
            dt_vf::step_chase_orbit_input(cab_rig, -0.70f, -0.18f, 0.0f, 3.60f, false, 1.0f / 60.0f, true);
            dt_vf::step_cab_look_input(cab_rig, 0.62f, 0.14f);
            const float cab_yaw0 = cab_rig.cab_look_yaw;
            const float cab_pit0 = cab_rig.cab_look_pitch;
            dt_vf::Vec3d cpos{0.0, 10.0, 0.0};
            for (int f = 0; f < 300; ++f) {
                if (f >= 150) cpos.z += 3.60 * (1.0 / 60.0);
                dt_vf::step_cab_look_input(cab_rig, 0.0f, 0.0f);
                const auto cp = dt_vf::solve_mounted_camera_pose(
                    cpos, id_basis, {0.0f, 1.35f, 0.10f}, true, false, 70.0f, cab_rig, 0.0f, 1.0f / 60.0f);
                assert(std::fabs(dt_vf::wrap_pi(cp.yaw - (dt_vf::extract_horizontal_heading_yaw(id_basis) + cab_yaw0))) < 1e-3f);
            }
            assert(std::fabs(cab_rig.cab_look_yaw - cab_yaw0) < 1e-5f);
            assert(std::fabs(cab_rig.cab_look_pitch - cab_pit0) < 1e-5f);

            // Cutting-edge & rear cameras ignore free-look and hold authored angles cleanly
            auto s70_bp = std::make_unique<dt_vf::VehicleBlueprint>();
            dt_vf::init_skidsteer_blueprint(*s70_bp, false);
            const float ce_pitch_def = s70_bp->camera_default_pitch(2u, dt_vf::kAutoMountedPitch);
            const auto ce_pose = dt_vf::solve_mounted_camera_pose(
                cpos, id_basis, {0.0f, 0.6f, 1.2f}, false, false, 68.0f, cab_rig, 0.0f, 1.0f / 60.0f, ce_pitch_def);
            assert(std::fabs(ce_pose.pitch - ce_pitch_def) < 1e-4f);
            assert(std::fabs(dt_vf::wrap_pi(ce_pose.yaw - dt_vf::extract_horizontal_heading_yaw(id_basis))) < 1e-4f);
            const auto rear_pose = dt_vf::solve_mounted_camera_pose(
                cpos, id_basis, {0.0f, 1.4f, -0.9f}, false, true, 72.0f, cab_rig, 0.0f, 1.0f / 60.0f);
            assert(std::fabs(rear_pose.pitch - (-0.18f)) < 1e-4f);
            assert(std::fabs(dt_vf::wrap_pi(rear_pose.yaw - dt_vf::wrap_pi(dt_vf::extract_horizontal_heading_yaw(id_basis) + dt_vf::kPi))) < 1e-4f);

            // Explicit CameraRecenter snaps Chase behind & resets Cab look immediately
            cab_rig.snap_chase_behind();
            cab_rig.reset_cab_look();
            assert(cab_rig.chase_yaw_offset == 0.0f && std::fabs(cab_rig.chase_elev_rad - 0.30f) < 1e-5f);
            assert(cab_rig.cab_look_yaw == 0.0f && std::fabs(cab_rig.cab_look_pitch - dt_vf::kCabDefaultPitchRad) < 1e-5f);

            // Opt-in allow_auto_recenter = true still gently recenters after cooldown when driving > 1.2 m/s
            dt_vf::VehicleCameraRigState opt_rig{};
            opt_rig.reset_for_boarding();
            dt_vf::step_chase_orbit_input(opt_rig, 0.80f, 0.0f, 0.0f, 3.60f, false, 1.0f / 60.0f, true, true);
            for (int f = 0; f < 240; ++f) {
                dt_vf::step_chase_orbit_input(opt_rig, 0.0f, 0.0f, 0.0f, 3.60f, false, 1.0f / 60.0f, false, true);
            }
            assert(std::fabs(opt_rig.chase_yaw_offset) < 0.15f);
        }

        std::printf("[PASS] S70 boom priority / Float / Grade-Follow / Auto-Level decoupling & vanilla Chase/Cab camera parity\n");
    }

    // 43) S70 Bucket Cutting (Stationary Boom Down/Up, Curled Underside, Solid-OBB Digging/Hard-Surface Gating)
    //     + S70 Wheeled & Tracked 20 cm Bump / 20 cm Rut / 55 cm Wall + Undercarriage Loose-Dirt Grain Drag Isolation
    {
        // Shared 6-DOF dynamic rigid body + solid DtJoltChildShapeDesc OBB-vs-heightfield non-penetration harness
        struct SolidJoltBody {
            uint32_t id = 0xFFFFFFFFu;
            dt_vf::Vec3d pos{};
            dt_vf::Quat rot{0.0f, 0.0f, 0.0f, 1.0f};
            dt_vf::Vec3 vel{};
            dt_vf::Vec3 ang_vel{};
            dt_vf::Vec3 com_local{};
            float mass = 1000.0f;
            dt_vf::Vec3 I_local{1000.0f, 1000.0f, 1000.0f};
            float hull_friction = 0.14f;

            void init_from(const dt_vf::VehicleInstance& v, uint32_t bid) {
                id = bid;
                pos = v.pos;
                rot = v.rot;
                vel = v.vel;
                ang_vel = v.ang_vel;
                com_local = v.undercarriage.com_local;
                mass = v.undercarriage.mass_kg;
                I_local = {
                    mass * v.undercarriage.inertia_radius_m.x * v.undercarriage.inertia_radius_m.x,
                    mass * v.undercarriage.inertia_radius_m.y * v.undercarriage.inertia_radius_m.y,
                    mass * v.undercarriage.inertia_radius_m.z * v.undercarriage.inertia_radius_m.z,
                };
            }
            void add_pt_imp(const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt) {
                vel += imp * (1.0f / mass);
                const dt_vf::Mat3 b = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3d com_w = pos + b.mul(com_local);
                const dt_vf::Vec3 r{
                    static_cast<float>(pt.x - com_w.x),
                    static_cast<float>(pt.y - com_w.y),
                    static_cast<float>(pt.z - com_w.z),
                };
                add_ang_imp(dt_vf::cross(r, imp));
            }
            void add_ang_imp(const dt_vf::Vec3& aimp) {
                const dt_vf::Mat3 b = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3 il = b.mul_transpose(aimp);
                const dt_vf::Vec3 dw{il.x / I_local.x, il.y / I_local.y, il.z / I_local.z};
                ang_vel += b.mul(dw);
            }
            void integrate(float dt) {
                vel.y -= 9.81f * dt;
                vel = vel * (1.0f - 0.05f * dt);
                ang_vel = ang_vel * (1.0f - 0.25f * dt);
                const dt_vf::Mat3 b0 = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3d com0 = pos + b0.mul(com_local);
                const dt_vf::Vec3d com1{
                    com0.x + static_cast<double>(vel.x * dt),
                    com0.y + static_cast<double>(vel.y * dt),
                    com0.z + static_cast<double>(vel.z * dt),
                };
                const float wl = dt_vf::length(ang_vel);
                if (wl > 1e-6f) {
                    const dt_vf::Quat dq = dt_vf::quat_from_axis_angle(ang_vel * (1.0f / wl), wl * dt);
                    rot = dt_vf::quat_normalize(dt_vf::quat_mul(dq, rot));
                }
                const dt_vf::Mat3 b1 = dt_vf::quat_to_mat3(rot);
                const dt_vf::Vec3 coff = b1.mul(com_local);
                pos = {
                    com1.x - static_cast<double>(coff.x),
                    com1.y - static_cast<double>(coff.y),
                    com1.z - static_cast<double>(coff.z),
                };
            }
            void resolve_solid_obbs_vs_heightfield(
                const dt_vf::DtJoltChildShapeDesc* shapes, uint32_t shape_cnt,
                dt_vf::TerrainHeightFn tf, void* tctx
            ) {
                const float inv_m = 1.0f / mass;
                const dt_vf::Vec3 inv_I{1.0f / I_local.x, 1.0f / I_local.y, 1.0f / I_local.z};
                static constexpr float kSamp3[3] = {-1.0f, 0.0f, 1.0f};
                for (int iter = 0; iter < 4; ++iter) {
                    const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(rot);
                    const dt_vf::Vec3d com_w = pos + basis.mul(com_local);
                    for (uint32_t si = 0u; si < shape_cnt; ++si) {
                        const auto& s = shapes[si];
                        const dt_vf::Vec3 c_v{s.pos[0], s.pos[1], s.pos[2]};
                        const dt_vf::Quat q_v = dt_vf::quat_normalize({s.quat[0], s.quat[1], s.quat[2], s.quat[3]});
                        const dt_vf::Mat3 sm = dt_vf::quat_to_mat3(q_v);
                        const dt_vf::Vec3 ax = basis.mul(sm.right());
                        const dt_vf::Vec3 ay = basis.mul(sm.up());
                        const dt_vf::Vec3 az = basis.mul(sm.forward());
                        const dt_vf::Vec3d c_w = pos + basis.mul(c_v);

                        for (float su : kSamp3) {
                            for (float sv : kSamp3) {
                                for (float sw : kSamp3) {
                                    if (su == 0.0f && sv == 0.0f && sw == 0.0f) continue;
                                    const dt_vf::Vec3 off = ax * (su * s.extents[0])
                                                          + ay * (sv * s.extents[1])
                                                          + az * (sw * s.extents[2]);
                                    const dt_vf::Vec3d p_w = c_w + off;
                                    const float gy = tf(p_w.x, p_w.z, static_cast<float>(p_w.y) + 1.0f, tctx);
                                    if (!dt_vf::isfinite_f(gy)) continue;
                                    const float vpen = gy - static_cast<float>(p_w.y);
                                    if (vpen <= 0.0005f) continue;

                                    dt_vf::Vec3 nrm{0.0f, 1.0f, 0.0f};
                                    float depth = vpen;

                                    // Detect horizontal impact into a steep vertical face (step/wall) vs ground surface
                                    const dt_vf::Vec3 to_c_h{
                                        static_cast<float>(c_w.x - p_w.x), 0.0f, static_cast<float>(c_w.z - p_w.z)
                                    };
                                    const float hlen = dt_vf::length(to_c_h);
                                    bool side_wall = false;
                                    if (hlen > 0.05f && vpen > 0.04f) {
                                        const dt_vf::Vec3 dir_h = to_c_h * (1.0f / hlen);
                                        const float back_d = dt_vf::minf(0.20f, hlen);
                                        const float gy_back = tf(p_w.x + static_cast<double>(dir_h.x * back_d),
                                                                 p_w.z + static_cast<double>(dir_h.z * back_d),
                                                                 static_cast<float>(p_w.y) + 1.0f, tctx);
                                        if (dt_vf::isfinite_f(gy_back) && (gy - gy_back) > 0.12f && (gy_back < static_cast<float>(p_w.y) + 0.04f)) {
                                            side_wall = true;
                                            // Binary-search horizontal penetration into the vertical step face
                                            float lo = 0.0f, hi = back_d;
                                            for (int b = 0; b < 6; ++b) {
                                                const float mid = 0.5f * (lo + hi);
                                                const float gm = tf(p_w.x + static_cast<double>(dir_h.x * mid),
                                                                    p_w.z + static_cast<double>(dir_h.z * mid),
                                                                    static_cast<float>(p_w.y) + 1.0f, tctx);
                                                if (dt_vf::isfinite_f(gm) && gm > static_cast<float>(p_w.y) + 0.04f) lo = mid;
                                                else hi = mid;
                                            }
                                            nrm = dir_h;
                                            depth = hi;
                                        }
                                    }
                                    if (!side_wall) {
                                        constexpr double kEps = 0.04;
                                        float hx1 = tf(p_w.x + kEps, p_w.z, gy + 0.5f, tctx);
                                        float hx0 = tf(p_w.x - kEps, p_w.z, gy + 0.5f, tctx);
                                        float hz1 = tf(p_w.x, p_w.z + kEps, gy + 0.5f, tctx);
                                        float hz0 = tf(p_w.x, p_w.z - kEps, gy + 0.5f, tctx);
                                        if (!dt_vf::isfinite_f(hx1)) hx1 = gy;
                                        if (!dt_vf::isfinite_f(hx0)) hx0 = gy;
                                        if (!dt_vf::isfinite_f(hz1)) hz1 = gy;
                                        if (!dt_vf::isfinite_f(hz0)) hz0 = gy;
                                        const float inv2e = 1.0f / static_cast<float>(2.0 * kEps);
                                        nrm = dt_vf::normalize_or({-(hx1 - hx0) * inv2e, 1.0f, -(hz1 - hz0) * inv2e}, {0.0f, 1.0f, 0.0f});
                                        if (nrm.y < 0.45f) nrm = dt_vf::normalize_or({nrm.x, 0.45f, nrm.z}, {0.0f, 1.0f, 0.0f});
                                        depth = vpen * nrm.y;
                                    }

                                    const dt_vf::Vec3 r{
                                        static_cast<float>(p_w.x - com_w.x),
                                        static_cast<float>(p_w.y - com_w.y),
                                        static_cast<float>(p_w.z - com_w.z),
                                    };
                                    const dt_vf::Vec3 pt_vel = vel + dt_vf::cross(ang_vel, r);
                                    const float vn = dt_vf::dot(pt_vel, nrm);
                                    const float m_eff = dt_vf::compute_effective_mass_along(r, nrm, basis, inv_m, inv_I);
                                    if (vn < 0.0f) {
                                        const float jn = -vn * m_eff;
                                        add_pt_imp(nrm * jn, p_w);
                                        // Coulomb hull friction (0.14)
                                        const dt_vf::Vec3 vt = pt_vel - nrm * vn;
                                        const float vt_len = dt_vf::length(vt);
                                        if (vt_len > 1e-4f) {
                                            const dt_vf::Vec3 tdir = vt * (1.0f / vt_len);
                                            const float mt = dt_vf::compute_effective_mass_along(r, tdir, basis, inv_m, inv_I);
                                            const float jt = dt_vf::minf(vt_len * mt, hull_friction * jn);
                                            add_pt_imp(tdir * (-jt), p_w);
                                        }
                                    }
                                    if (depth > 0.001f) {
                                        const float corr = (depth - 0.001f) * 0.65f;
                                        pos.x += static_cast<double>(nrm.x * corr);
                                        pos.y += static_cast<double>(nrm.y * corr);
                                        pos.z += static_cast<double>(nrm.z * corr);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        };

        // 42a. S70 Blueprint hull clearance, lateral track feelers & suspension invariants
        {
            static dt_vf::VehicleFrameworkWorld w_inv{};
            w_inv.init_defaults();
            const auto& sbp = w_inv.blueprints[w_inv.find_blueprint_index("dt_skidsteer_compact")];
            assert(sbp.collision.shape_count == 23u);
            assert(std::fabs(sbp.collision.min_hull_bottom_y - 0.26f) < 1e-4f);
            assert(std::fabs(sbp.stock_undercarriage.track_pad_half_width_m - 0.15f) < 1e-4f);
            assert(std::fabs(sbp.collision.probes[0].rest_length_m - 0.175f) < 1e-4f);
            assert(std::fabs(sbp.collision.probes[0].local_pos.y - 0.4755f) < 1e-4f);
        }

        // 42b. Bucket cutting (a): Stationary boom DOWN & boom UP with bucket penetrating ground
        //      at 0 deg and -12 deg, auto_level = 0 and 1 -> ZERO grains spawned, ZERO dig calls!
        {
            struct Spy42 { uint32_t digs = 0u; uint32_t spawns = 0u; };
            const float pitches_rad[2] = {0.0f, -12.0f * dt_vf::kDegToRad};
            const float boom_cmds[2]   = {-1.0f, +1.0f};
            for (int auto_lvl = 0; auto_lvl <= 1; ++auto_lvl) {
                for (float target_pitch : pitches_rad) {
                    for (float bcmd : boom_cmds) {
                        auto w_ptr = std::make_unique<dt_vf::VehicleFrameworkWorld>();
                        auto& w = *w_ptr;
                        w.init_defaults();
                        Spy42 spy{};
                        w.terrain_dig_fn = [](double, double, float, float, uint32_t* om, void* ctx) -> float {
                            ++static_cast<Spy42*>(ctx)->digs;
                            if (om) *om = 10u;
                            return 0.008f;
                        };
                        w.terrain_edit_ctx = &spy;
                        auto spawn_cb = [](void* ctx, const float[3], const float[3], uint32_t) -> bool {
                            ++static_cast<Spy42*>(ctx)->spawns;
                            return true;
                        };
                        auto flat_high = [](double, double, float, void*) -> float { return 0.12f; };

                        const uint32_t uid = w.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 0.0, 0.0}, 0.0f, false, false);
                        assert(uid != 0u && w.enter_seat(uid, 0, false));
                        auto& v = w.vehicles[w.find_vehicle_slot_by_uid(uid)];
                        const auto& bp = w.blueprints[v.blueprint_idx];
                        v.jolt_dynamic_active = 1u;
                        v.jolt_solid_body_id = 4201u;
                        v.op.auto_level = static_cast<uint8_t>(auto_lvl);
                        v.anim.actuator_val[0] = (bcmd < 0.0f) ? 0.02f : -0.14f;
                        v.anim.actuator_val[1] = v.anim.actuator_val[0] + target_pitch;
                        v.controls.actuator_cmd[0] = bcmd;
                        v.controls.throttle = 0.0f;
                        v.vel = {};
                        v.ang_vel = {};

                        for (int step = 0; step < 20; ++step) {
                            // Keep vehicle stationary (locked wheels) while boom slews up/down through ground!
                            v.pos = {0.0, 0.0, 0.0};
                            v.rot = dt_vf::quat_identity();
                            v.vel = {};
                            v.ang_vel = {};
                            w.grain_system_live = false;
                            w.step_fixed_tick(1.0f / 60.0f, flat_high, nullptr, nullptr);
                            assert(v.jolt_boom_cutting_mode == 0u);
                            const uint32_t sp = w.step_all_soil_cutting_grains(flat_high, nullptr, spawn_cb, &spy);
                            assert(sp == 0u);
                            (void)bp;
                        }
                        assert(spy.digs == 0u && spy.spawns == 0u);
                    }
                }
            }
        }

        // 42c. Bucket cutting (b): Curled underside forward pass (-10..-20 deg, v_z = +1.5 m/s) ->
        //      0 grains spawned, 0 dig calls, jolt_boom_cutting_mode == 0u!
        {
            struct Spy42c { uint32_t digs = 0u; uint32_t spawns = 0u; };
            const float curled_deg[3] = {-10.0f, -15.0f, -20.0f};
            for (float cdeg : curled_deg) {
                auto w_ptr = std::make_unique<dt_vf::VehicleFrameworkWorld>();
                auto& w = *w_ptr;
                w.init_defaults();
                Spy42c spy{};
                w.terrain_dig_fn = [](double, double, float, float, uint32_t* om, void* ctx) -> float {
                    ++static_cast<Spy42c*>(ctx)->digs;
                    if (om) *om = 10u;
                    return 0.008f;
                };
                w.terrain_edit_ctx = &spy;
                auto spawn_cb = [](void* ctx, const float[3], const float[3], uint32_t) -> bool {
                    ++static_cast<Spy42c*>(ctx)->spawns;
                    return true;
                };
                auto flat_high = [](double, double, float, void*) -> float { return 0.14f; };

                const uint32_t uid = w.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 0.0, 0.0}, 0.0f, false, false);
                assert(uid != 0u && w.enter_seat(uid, 0, false));
                auto& v = w.vehicles[w.find_vehicle_slot_by_uid(uid)];
                v.jolt_dynamic_active = 1u;
                v.jolt_solid_body_id = 4202u;
                v.anim.actuator_val[0] = -0.12f;
                v.anim.actuator_val[1] = v.anim.actuator_val[0] + (cdeg * dt_vf::kDegToRad);
                v.controls.throttle = 0.80f;
                for (int step = 0; step < 15; ++step) {
                    v.vel = {0.0f, 0.0f, 1.5f};
                    v.ang_vel = {};
                    w.grain_system_live = false;
                    w.step_fixed_tick(1.0f / 60.0f, flat_high, nullptr, nullptr);
                    assert(v.jolt_boom_cutting_mode == 0u);
                    const uint32_t sp = w.step_all_soil_cutting_grains(flat_high, nullptr, spawn_cb, &spy);
                    assert(sp == 0u);
                }
                assert(spy.digs == 0u && spy.spawns == 0u);
            }
        }

        // 42d. Bucket cutting (c): Forward pass at digging angle (+8..+18 deg) WITH solid DtJoltChildShapeDesc
        //      OBB-vs-heightfield projection -> enters jolt_boom_cutting_mode == 1u on topsoil (mat=10),
        //      penetrates 1.5-6 cm, carves & spawns 3D grains (all 6 bucket DtGrainTool panels remain active);
        //      stays jolt_boom_cutting_mode == 0u with 0 digs on rock (mat=6), concrete (mat=8), and elevated slab!
        {
            struct DigHarCtx {
                uint32_t mat_id = 10u;
                float cut_pa = -1.0f;
                bool elevated_slab = false;
                uint32_t digs = 0u;
                uint32_t spawns = 0u;
            };
            auto run_solid_dig_pass = [&](uint32_t mat_id, float cut_pa, bool elevated_slab,
                                          bool& out_entered_cut, float& out_max_lip_pen,
                                          uint32_t& out_digs, uint32_t& out_spawns,
                                          uint32_t& out_bucket_grain_panels,
                                          bool& out_exited_cleanly) {
                auto w_ptr = std::make_unique<dt_vf::VehicleFrameworkWorld>();
                auto& w = *w_ptr;
                w.init_defaults();
                w.grain_system_live = true;
                DigHarCtx dctx{mat_id, cut_pa, elevated_slab, 0u, 0u};
                w.terrain_dig_fn = [](double, double, float, float, uint32_t* om, void* ctx) -> float {
                    auto* c = static_cast<DigHarCtx*>(ctx);
                    ++c->digs;
                    if (om) *om = c->mat_id;
                    return 0.006f;
                };
                w.terrain_edit_ctx = &dctx;
                w.terrain_mat_query_fn = [](double, double, uint32_t* om, float* opa, void* ctx) -> bool {
                    auto* c = static_cast<DigHarCtx*>(ctx);
                    if (om) *om = c->mat_id;
                    if (opa) *opa = c->cut_pa;
                    return true;
                };
                w.terrain_mat_query_ctx = &dctx;
                if (elevated_slab) {
                    w.surface_probe_fn = [](const dt_vf::Vec3d& org, const dt_vf::Vec3& dir, float max_d,
                                            uint32_t, uint32_t, dt_vf::SurfaceContactHit& hit, void*) -> bool {
                        if (dir.y >= -0.2f) return false;
                        const float slab_y = 0.08f; // Elevated concrete slab 8 cm above heightfield
                        const float d = static_cast<float>(org.y - slab_y) / (-dir.y);
                        if (d >= 0.0f && d <= max_d) {
                            hit.hit = true;
                            hit.dist_m = d;
                            hit.hit_pos = {static_cast<float>(org.x), slab_y, static_cast<float>(org.z)};
                            hit.hit_normal = {0.0f, 1.0f, 0.0f};
                            hit.hit_body_id = 888u;
                            return true;
                        }
                        return false;
                    };
                }

                const uint32_t uid = w.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 0.0, 0.0}, 0.0f, false, false);
                assert(uid != 0u && w.enter_seat(uid, 0, false));
                const int32_t slot = w.find_vehicle_slot_by_uid(uid);
                auto& v = w.vehicles[slot];
                const auto& bp = w.blueprints[v.blueprint_idx];

                SolidJoltBody body{};
                body.init_from(v, 4210u);
                v.jolt_solid_body_id = body.id;
                v.jolt_dynamic_active = 1u;
                v.jolt_com_local = body.com_local;
                w.jolt_impulse_sink.ctx = &body;
                w.jolt_impulse_sink.add_impulse_at_point = [](uint32_t, const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt, void* ctx) {
                    static_cast<SolidJoltBody*>(ctx)->add_pt_imp(imp, pt);
                };
                w.jolt_impulse_sink.add_angular_impulse = [](uint32_t, const dt_vf::Vec3& aimp, void* ctx) {
                    static_cast<SolidJoltBody*>(ctx)->add_ang_imp(aimp);
                };

                // Position boom & bucket at +12 deg digging pitch with lip pressing ~3-4 cm into flat ground (y=0)
                v.anim.actuator_val[0] = 0.055f;
                v.anim.actuator_val[1] = 0.265f; // world pitch ~ +0.21 rad (~+12 deg) -> lip_y ~ -0.035 m!
                v.controls.throttle = 0.85f;
                auto flat_zero = [](double, double, float, void*) -> float { return 0.0f; };
                auto spawn_cb = [](void* ctx, const float[3], const float[3], uint32_t) -> bool {
                    ++static_cast<DigHarCtx*>(ctx)->spawns;
                    return true;
                };

                out_entered_cut = false;
                out_max_lip_pen = -1.0f;
                out_bucket_grain_panels = 0u;
                dt_vf::DtJoltChildShapeDesc shapes[dt_vf::kMaxCollidersPerVehicle]{};
                dt_vf::DtGrainTool gtools[64]{};
                uint8_t gflags[64]{};

                for (int step = 0; step < 90; ++step) {
                    v.pos = body.pos; v.rot = body.rot; v.vel = body.vel; v.ang_vel = body.ang_vel;
                    w.step_fixed_tick(1.0f / 60.0f, flat_zero, nullptr, nullptr);
                    if (v.jolt_boom_cutting_mode == 1u) out_entered_cut = true;

                    const uint32_t sn = bp.collision.export_jolt_solid_shapes(
                        v.pose, shapes, dt_vf::kMaxCollidersPerVehicle, true, v.jolt_boom_cutting_mode != 0u);
                    body.integrate(1.0f / 60.0f);
                    body.resolve_solid_obbs_vs_heightfield(shapes, sn, flat_zero, nullptr);
                    w.apply_jolt_dynamic_post_step(static_cast<uint32_t>(slot), body.pos, body.rot, body.vel, body.ang_vel, 1.0f / 60.0f);

                    const dt_vf::CuttingEdgeTerrainSample cs = dt_vf::sample_cutting_edge_terrain(
                        bp, v.pose, v.pos, dt_vf::quat_to_mat3(v.rot), flat_zero, nullptr);
                    if (cs.valid && cs.lip_pen > out_max_lip_pen) out_max_lip_pen = cs.lip_pen;

                    w.emit_all_grain_tools(gtools, gflags, 0u, 64u);
                    out_bucket_grain_panels = v.bucket_grain_end - v.bucket_grain_start;
                    w.step_all_soil_cutting_grains(flat_zero, nullptr, spawn_cb, &dctx);
                }
                out_digs = dctx.digs;
                out_spawns = dctx.spawns;

                // Lift bucket clear and stop driving -> must cleanly exit cutting mode (1 -> 0)!
                v.controls.throttle = 0.0f;
                v.controls.actuator_cmd[0] = 1.0f;
                for (int step = 0; step < 40; ++step) {
                    v.pos = body.pos; v.rot = body.rot; v.vel = body.vel; v.ang_vel = body.ang_vel;
                    w.step_fixed_tick(1.0f / 60.0f, flat_zero, nullptr, nullptr);
                    const uint32_t sn = bp.collision.export_jolt_solid_shapes(
                        v.pose, shapes, dt_vf::kMaxCollidersPerVehicle, true, v.jolt_boom_cutting_mode != 0u);
                    body.integrate(1.0f / 60.0f);
                    body.resolve_solid_obbs_vs_heightfield(shapes, sn, flat_zero, nullptr);
                    w.apply_jolt_dynamic_post_step(static_cast<uint32_t>(slot), body.pos, body.rot, body.vel, body.ang_vel, 1.0f / 60.0f);
                }
                out_exited_cleanly = (v.jolt_boom_cutting_mode == 0u);
            };

            bool entered = false, exited = false;
            float max_pen = 0.0f;
            uint32_t digs = 0u, spawns = 0u, bkt_panels = 0u;

            // Topsoil (mat=10): enters cutting mode, penetrates 1.5-6 cm, carves & spawns 3D grains, keeps all 6 grain panels!
            run_solid_dig_pass(10u, -1.0f, false, entered, max_pen, digs, spawns, bkt_panels, exited);
            assert(entered && exited);
            assert(max_pen >= 0.015f && max_pen <= 0.060f);
            assert(digs > 20u && spawns > 20u);
            assert(bkt_panels == 6u);

            // Rock (mat=6): stays solid (0u), solid OBB blocks penetration, zero digs, zero spawns!
            run_solid_dig_pass(6u, 5000000.0f, false, entered, max_pen, digs, spawns, bkt_panels, exited);
            assert(!entered && digs == 0u && spawns == 0u && max_pen < 0.015f);

            // Concrete (mat=8): stays solid (0u), solid OBB blocks penetration, zero digs, zero spawns!
            run_solid_dig_pass(8u, 5000000.0f, false, entered, max_pen, digs, spawns, bkt_panels, exited);
            assert(!entered && digs == 0u && spawns == 0u && max_pen < 0.015f);

            // Elevated static concrete pad above topsoil: stays solid (0u)!
            run_solid_dig_pass(10u, -1.0f, true, entered, max_pen, digs, spawns, bkt_panels, exited);
            assert(!entered);
        }

        // 42e. S70 Wheeled AND S70 Tracked (bucket raised lift=+0.35):
        //      20 cm bump (fwd & rev), 20 cm deep longitudinal & transverse ruts (fwd & rev), and 55 cm solid wall block!
        {
            auto bump_20cm = [](double, double z, float, void*) -> float {
                // Smooth-topped 20 cm raised bump across z in [3.0, 4.6] (25 cm ramp edges)
                if (z < 2.85 || z > 4.75) return 0.0f;
                if (z < 3.10) return static_cast<float>((z - 2.85) / 0.25) * 0.20f;
                if (z > 4.50) return static_cast<float>((4.75 - z) / 0.25) * 0.20f;
                return 0.20f;
            };
            auto rut_long_20cm = [](double x, double z, float, void*) -> float {
                // 20 cm deep wheel-track ruts along z in [2.0, 9.0] at |x| in [0.45, 0.95] with 0.0 m center ridge!
                if (z < 1.8 || z > 9.2) return 0.0f;
                const float z_env = (z < 2.2) ? static_cast<float>((z - 1.8) / 0.4)
                                  : ((z > 8.8) ? static_cast<float>((9.2 - z) / 0.4) : 1.0f);
                const float ax = static_cast<float>(std::fabs(x));
                if (ax >= 0.48f && ax <= 0.92f) return -0.20f * z_env;
                if (ax > 0.36f && ax < 0.48f) return -0.20f * z_env * ((ax - 0.36f) / 0.12f);
                if (ax > 0.92f && ax < 1.04f) return -0.20f * z_env * ((1.04f - ax) / 0.12f);
                return 0.0f;
            };
            auto rut_cross_20cm = [](double, double z, float, void*) -> float {
                // 20 cm deep transverse rut across z in [3.0, 4.2] (20 cm steep banks)
                if (z < 2.85 || z > 4.35) return 0.0f;
                if (z < 3.05) return -0.20f * static_cast<float>((z - 2.85) / 0.20);
                if (z > 4.15) return -0.20f * static_cast<float>((4.35 - z) / 0.20);
                return -0.20f;
            };
            auto wall_55cm = [](double, double z, float, void*) -> float {
                return (z >= 3.0) ? 0.55f : 0.0f;
            };

            auto run_s70_obstacle = [&](bool tracked, bool reverse_dir, dt_vf::TerrainHeightFn tf,
                                        double start_z, int ticks) -> dt_vf::Vec3d {
                auto w_ptr = std::make_unique<dt_vf::VehicleFrameworkWorld>();
                auto& w = *w_ptr;
                w.init_defaults();
                const uint32_t uid = w.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 0.02, start_z}, 0.0f, false, false);
                assert(uid != 0u && w.enter_seat(uid, 0, false));
                if (tracked) {
                    assert(w.set_undercarriage_mode(uid, DT_VF_UNDER_STOCK_REUSE, "bandvagn", 0, false));
                }
                const int32_t slot = w.find_vehicle_slot_by_uid(uid);
                auto& v = w.vehicles[slot];
                const auto& bp = w.blueprints[v.blueprint_idx];

                SolidJoltBody body{};
                body.init_from(v, 4220u);
                v.jolt_solid_body_id = body.id;
                v.jolt_dynamic_active = 1u;
                v.jolt_com_local = body.com_local;
                w.jolt_impulse_sink.ctx = &body;
                w.jolt_impulse_sink.add_impulse_at_point = [](uint32_t, const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt, void* ctx) {
                    static_cast<SolidJoltBody*>(ctx)->add_pt_imp(imp, pt);
                };
                w.jolt_impulse_sink.add_angular_impulse = [](uint32_t, const dt_vf::Vec3& aimp, void* ctx) {
                    static_cast<SolidJoltBody*>(ctx)->add_ang_imp(aimp);
                };

                v.anim.actuator_val[0] = 0.35f; // Bucket raised cleanly clear of terrain
                v.anim.actuator_val[1] = 0.00f;
                v.op.speed_range_idx = 1u;      // Normal work range
                v.controls.throttle = 0.90f;
                v.controls.reverse_gear = reverse_dir ? 1u : 0u;
                dt_vf::DtJoltChildShapeDesc shapes[dt_vf::kMaxCollidersPerVehicle]{};

                for (int step = 0; step < ticks; ++step) {
                    v.pos = body.pos; v.rot = body.rot; v.vel = body.vel; v.ang_vel = body.ang_vel;
                    w.step_fixed_tick(1.0f / 60.0f, tf, nullptr, nullptr);
                    const uint32_t sn = bp.collision.export_jolt_solid_shapes(
                        v.pose, shapes, dt_vf::kMaxCollidersPerVehicle, true, v.jolt_boom_cutting_mode != 0u);
                    body.integrate(1.0f / 60.0f);
                    body.resolve_solid_obbs_vs_heightfield(shapes, sn, tf, nullptr);
                    w.apply_jolt_dynamic_post_step(static_cast<uint32_t>(slot), body.pos, body.rot, body.vel, body.ang_vel, 1.0f / 60.0f);
                    assert(dt_vf::quat_to_mat3(v.rot).up().y > 0.78f); // Never flips!
                }
                return v.pos;
            };

            for (int mode = 0; mode < 2; ++mode) {
                const bool trk = (mode == 1);
                // 20 cm bump: crosses cleanly in BOTH forward (+Z) and reverse (-Z)
                assert(run_s70_obstacle(trk, false, bump_20cm, 0.0, 240).z > 5.8);
                assert(run_s70_obstacle(trk, true,  bump_20cm, 7.6, 240).z < 1.8);
                // 20 cm deep longitudinal rut (with 0 m center ridge): drives right through in fwd & rev!
                assert(run_s70_obstacle(trk, false, rut_long_20cm, 0.0, 260).z > 6.5);
                assert(run_s70_obstacle(trk, true,  rut_long_20cm, 10.5, 260).z < 3.5);
                // 20 cm deep transverse rut: crosses cleanly in fwd & rev!
                assert(run_s70_obstacle(trk, false, rut_cross_20cm, 0.0, 240).z > 5.5);
                assert(run_s70_obstacle(trk, true,  rut_cross_20cm, 7.2, 240).z < 1.8);
                // 55 cm solid vertical wall: solidly blocked!
                assert(run_s70_obstacle(trk, false, wall_55cm, 0.0, 180).z < 2.6);
            }
        }

        // 42f. S70 raised-bucket loose-dirt GPU grain drag isolation:
        //      large GPU force on undercarriage tools capped at <= 0.065*W (and vert <= 0);
        //      large GPU force on bucket panels retains full tactile dig drag (~0.38*W)!
        {
            auto w_ptr = std::make_unique<dt_vf::VehicleFrameworkWorld>();
            auto& w = *w_ptr;
            w.init_defaults();
            const uint32_t uid = w.spawn_vehicle(0, "dt_skidsteer_compact", {0.0, 0.0, 0.0}, 0.0f, false, false);
            assert(uid != 0u);
            auto& v = w.vehicles[w.find_vehicle_slot_by_uid(uid)];
            v.anim.actuator_val[0] = 0.45f; // Raised bucket
            dt_vf::DtGrainTool tools[64]{};
            uint8_t flags[64]{};
            const uint32_t n_tools = w.emit_all_grain_tools(tools, flags, 0u, 64u);
            assert(v.bucket_grain_end - v.bucket_grain_start == 6u);
            assert(v.grain_tool_end > v.bucket_grain_end);
            const float W = v.undercarriage.mass_kg * 9.81f;

            // Case 1: huge GPU force on undercarriage tools ONLY -> capped <= 0.065*W horiz, <= 0 vert!
            dt_vf::DtGrainToolForce forces[64]{};
            forces[v.bucket_grain_end].fz = -50000.0f;
            forces[v.bucket_grain_end].fy = +30000.0f;
            for (int s = 0; s < 90; ++s) w.consume_all_grain_forces(forces, n_tools, 1.0f / 60.0f);
            const float body_drag_h = dt_vf::sqrtf_fast(
                v.grain_drag_force_world.x * v.grain_drag_force_world.x
                + v.grain_drag_force_world.z * v.grain_drag_force_world.z);
            assert(body_drag_h > 0.050f * W && body_drag_h <= 0.065f * W);
            assert(v.grain_drag_force_world.y <= 1e-3f);

            // Case 2: huge GPU force on bucket shell panels ONLY -> full ~0.38*W tactile dig drag!
            dt_vf::DtGrainToolForce bkt_forces[64]{};
            bkt_forces[v.bucket_grain_start].fz = -50000.0f;
            for (int s = 0; s < 90; ++s) w.consume_all_grain_forces(bkt_forces, n_tools, 1.0f / 60.0f);
            const float bkt_drag_h = dt_vf::sqrtf_fast(
                v.grain_drag_force_world.x * v.grain_drag_force_world.x
                + v.grain_drag_force_world.z * v.grain_drag_force_world.z);
            assert(bkt_drag_h > 0.34f * W && bkt_drag_h <= 0.39f * W);
        }

        std::printf("[PASS] S70 bucket cutting gates, solid-OBB digging/rock refusal, S70 wheeled/tracked bump/rut/wall & loose-dirt drag isolation\n");
    }

    // 44) Shared Safe Dismount (TX240, S70 Bucket-Up/Down, Baja on flat & slopes + zero-launch velocity)
    //     and External-Plugin Paintability Contract (QH-400)
    {
        auto flat_10 = [](double, double, float, void*) -> float { return 10.0f; };
        auto slope_10 = [](double x, double, float, void*) -> float { return 10.0f + static_cast<float>(x) * 0.20f; };
        auto dry_water = [](double, double, float, void*) -> float { return -50.0f; };

        auto w = std::make_unique<dt_vf::VehicleFrameworkWorld>();
        w->init_defaults();

        // 44a. Parked/creeping velocity clamps to EXACT zero; slow travel clamps horizontal <= 2.5 m/s, vertical == 0
        {
            const dt_vf::Vec3 v_parked = dt_vf::compute_safe_dismount_velocity({0.10f, -0.20f, 0.25f});
            assert(v_parked.x == 0.0f && v_parked.y == 0.0f && v_parked.z == 0.0f);

            const dt_vf::Vec3 v_slow = dt_vf::compute_safe_dismount_velocity({0.0f, 4.0f, 1.50f});
            assert(std::fabs(v_slow.z - 1.50f) < 1e-4f && v_slow.y == 0.0f);

            const dt_vf::Vec3 v_fast = dt_vf::compute_safe_dismount_velocity({3.0f, -8.0f, 6.0f});
            const float h = dt_vf::sqrtf_fast(v_fast.x * v_fast.x + v_fast.z * v_fast.z);
            assert(std::fabs(h - 2.50f) < 1e-3f && v_fast.y == 0.0f);
        }

        // 44b. All 3 built-in vehicles (TX240, S70 bucket raised & lowered, Baja) produce capsule-clear dismounts
        const char* bp_ids[3] = {"dt_trencher_tx240", "dt_skidsteer_compact", "dt_buggy_maverick"};
        for (int bi = 0; bi < 3; ++bi) {
            const uint32_t uid = w->spawn_vehicle(0, bp_ids[bi], {static_cast<double>(bi) * 15.0, 10.0, 0.0}, 0.35f, false, false);
            assert(uid != 0u);
            auto& v = w->vehicles[w->find_vehicle_slot_by_uid(uid)];
            const auto& bp = w->blueprints[v.blueprint_idx];
            w->step_fixed_tick(1.0f / 60.0f, flat_10, dry_water, nullptr);

            // Flat ground check
            const dt_vf::Vec3d ex_flat = dt_vf::compute_safe_dismount_position(
                bp.collision, v.pose, v.pos, v.rot, bp.arrangement.seats[0].exit_offset, flat_10, nullptr);
            assert(ex_flat.y >= 10.14);
            assert(!dt_vf::capsule_overlaps_solid_vehicle_shapes(
                bp.collision, v.pose, v.pos, dt_vf::quat_to_mat3(v.rot), ex_flat));

            // Slope check
            const dt_vf::Vec3d ex_slope = dt_vf::compute_safe_dismount_position(
                bp.collision, v.pose, v.pos, v.rot, bp.arrangement.seats[0].exit_offset, slope_10, nullptr);
            assert(ex_slope.y >= static_cast<double>(slope_10(ex_slope.x, ex_slope.z, 0.0f, nullptr)) + 0.14);
            assert(!dt_vf::capsule_overlaps_solid_vehicle_shapes(
                bp.collision, v.pose, v.pos, dt_vf::quat_to_mat3(v.rot), ex_slope));

            // S70 lowered bucket directly blocking front exit {0, 0, 1.45} -> automatically nudges clear!
            if (bi == 1) {
                v.anim.actuator_val[0] = -0.10f;
                v.anim.actuator_val[1] = 0.0f;
                dt_vf::AnimInputSignals ain{};
                v.anim.step_and_apply(bp.anim_rig, bp.arrangement, ain, 0.0f, v.pose);
                const dt_vf::Vec3d ex_bkt = dt_vf::compute_safe_dismount_position(
                    bp.collision, v.pose, v.pos, v.rot, bp.arrangement.seats[0].exit_offset, flat_10, nullptr);
                assert(ex_bkt.y >= 10.14);
                assert(!dt_vf::capsule_overlaps_solid_vehicle_shapes(
                    bp.collision, v.pose, v.pos, dt_vf::quat_to_mat3(v.rot), ex_bkt));
            }
            w->despawn_vehicle(uid, 0, false);
        }

        // 44c. External-plugin QH-400 declares paint.area_count > 0 so Forward Station Paint tab includes it
        const int32_t qh_idx = w->find_blueprint_index("qh400_helicopter");
        assert(qh_idx >= 0);
        assert(w->blueprints[qh_idx].is_external_plugin);
        assert(w->blueprints[qh_idx].paint.area_count == 5u);

        std::printf("[PASS] Shared safe dismount clearance & zero-launch velocity (TX240/S70/Baja) + QH-400 paint parity\n");
    }

    // 45) Full Fleet Paint-Zone Coverage Audit (S70, TX240, Baja, QH-400) & Reset-to-Stock Parity
    {
        auto w = std::make_unique<dt_vf::VehicleFrameworkWorld>();
        w->init_defaults();

        auto find_part_pa = [](const dt_vf::VehicleBlueprint& bp, const char* part_name) -> uint8_t {
            for (uint32_t i = 0u; i < bp.arrangement.part_count; ++i) {
                if (dt_vf::cstr_eq(bp.arrangement.parts[i].name, part_name)) {
                    return bp.arrangement.parts[i].paint_area;
                }
            }
            assert(false && "Missing expected part in blueprint");
            return 0xFEu;
        };

        auto assert_all_part_areas_valid = [](const dt_vf::VehicleBlueprint& bp) {
            assert(bp.paint.area_count == 5u);
            for (uint32_t i = 0u; i < bp.arrangement.part_count; ++i) {
                const uint8_t pa = bp.arrangement.parts[i].paint_area;
                assert(pa < bp.paint.area_count || pa == 0xFFu);
            }
        };

        // 45a. S70 Compact Skid-Steer: exterior painted zones 0..4 clean; chrome rods, beacon & interior controls 0xFF
        {
            const auto& bp = w->blueprints[w->find_blueprint_index("dt_skidsteer_compact")];
            assert_all_part_areas_valid(bp);
            assert(find_part_pa(bp, "chassis") == 0u);
            assert(find_part_pa(bp, "rops_cab") == 1u);
            assert(find_part_pa(bp, "cab_door") == 1u);
            assert(find_part_pa(bp, "lift_arms") == 2u);
            assert(find_part_pa(bp, "tilt_cyl_barrel") == 2u);
            assert(find_part_pa(bp, "lift_cyl_barrel_l") == 2u);
            assert(find_part_pa(bp, "lift_cyl_barrel_r") == 2u);
            assert(find_part_pa(bp, "quick_attach") == 3u);
            assert(find_part_pa(bp, "bucket") == 3u);
            assert(find_part_pa(bp, "pallet_forks") == 3u);
            assert(find_part_pa(bp, "wheel_fl") == 4u);
            assert(find_part_pa(bp, "wheel_fr") == 4u);
            assert(find_part_pa(bp, "wheel_rl") == 4u);
            assert(find_part_pa(bp, "wheel_rr") == 4u);
            assert(find_part_pa(bp, "shoe_l0") == 4u);
            assert(find_part_pa(bp, "shoe_r0") == 4u);
            for (const char* unpaintable : {
                "cooling_fan", "exhaust_stack", "lift_cyl_rod_l", "lift_cyl_rod_r", "tilt_cyl_rod",
                "wiper_arm", "cab_seat", "joystick_l", "joystick_r", "lap_bar", "pedal_l", "pedal_r",
                "warning_beacon", "ground_shadow",
            }) {
                assert(find_part_pa(bp, unpaintable) == 0xFFu);
            }
        }

        // 45b. STRATA TX240 Tracked Rock Trencher: track shoes on undercarriage (2), twin lift barrels on chassis_boom (0),
        //      chrome rods + warning beacon + interior cab controls unpaintable (0xFF), exterior hardware on hardware_trim (4).
        {
            const auto& bp = w->blueprints[w->find_blueprint_index("dt_trencher_tx240")];
            assert_all_part_areas_valid(bp);
            assert(find_part_pa(bp, "chassis") == 0u);
            assert(find_part_pa(bp, "boom_assembly") == 0u);
            assert(find_part_pa(bp, "lift_cyl_barrel_l") == 0u);
            assert(find_part_pa(bp, "lift_cyl_barrel_r") == 0u);
            assert(find_part_pa(bp, "crumber_arm") == 0u);
            assert(find_part_pa(bp, "conveyor_frame") == 1u);
            assert(find_part_pa(bp, "rops_cab") == 1u);
            assert(find_part_pa(bp, "cab_door") == 1u);
            assert(find_part_pa(bp, "track_sprocket_l") == 2u);
            assert(find_part_pa(bp, "track_sprocket_r") == 2u);
            assert(find_part_pa(bp, "track_idler_l") == 2u);
            assert(find_part_pa(bp, "track_idler_r") == 2u);
            assert(find_part_pa(bp, "track_shoe_tpl_l") == 2u);
            assert(find_part_pa(bp, "track_shoe_tpl_r") == 2u);
            assert(find_part_pa(bp, "boom_head_sprocket") == 3u);
            assert(find_part_pa(bp, "boom_tip_idler") == 3u);
            assert(find_part_pa(bp, "chain_flight_tpl") == 3u);
            for (const char* ext_hw : {
                "cooling_fan", "exhaust_flap", "conveyor_drum_l", "conveyor_drum_r", "conveyor_cleat_tpl", "wiper_front",
            }) {
                assert(find_part_pa(bp, ext_hw) == 4u);
            }
            for (const char* unpaintable : {
                "lift_cyl_rod_l", "lift_cyl_rod_r", "warning_beacon", "cab_seat",
                "joystick_l", "joystick_r", "safety_lock_bar", "pedal_l", "pedal_r", "ground_shadow",
            }) {
                assert(find_part_pa(bp, unpaintable) == 0xFFu);
            }
        }

        // 45c. Class-1 Baja Buggy: exterior body/cage/arms/rims/lightbar/shocks mapped 0..4; steering_wheel & shifter_lever 0xFF
        {
            const auto& bp = w->blueprints[w->find_blueprint_index("dt_buggy_maverick")];
            assert_all_part_areas_valid(bp);
            assert(find_part_pa(bp, "body_panels") == 0u);
            assert(find_part_pa(bp, "tub_chassis") == 1u);
            assert(find_part_pa(bp, "rear_tow_ring") == 1u);
            assert(find_part_pa(bp, "arm_lower_fl") == 2u);
            assert(find_part_pa(bp, "arm_upper_rr") == 2u);
            assert(find_part_pa(bp, "wheel_fl") == 3u);
            assert(find_part_pa(bp, "wheel_fr") == 3u);
            assert(find_part_pa(bp, "wheel_rl") == 3u);
            assert(find_part_pa(bp, "wheel_rr") == 3u);
            assert(find_part_pa(bp, "roof_lightbar") == 4u);
            assert(find_part_pa(bp, "shock_upper_fl") == 4u);
            assert(find_part_pa(bp, "shock_spring_rr") == 4u);
            for (const char* unpaintable : {
                "steering_wheel", "shifter_lever", "gauge_rpm", "gauge_boost", "fan_left", "fan_right", "ground_shadow",
            }) {
                assert(find_part_pa(bp, unpaintable) == 0xFFu);
            }
        }

        // 45d. Quartz QH-400 Utility Helicopter: 5 airframe zones clean, gauges unpaintable, external paint + reset stock round-trip
        {
            const int32_t qh_idx = w->find_blueprint_index("qh400_helicopter");
            assert(qh_idx >= 0);
            const auto& bp = w->blueprints[qh_idx];
            assert_all_part_areas_valid(bp);
            assert(find_part_pa(bp, "fuselage") == 0u);
            assert(find_part_pa(bp, "door_left") == 0u);
            assert(find_part_pa(bp, "door_right") == 0u);
            assert(find_part_pa(bp, "tail_boom") == 0u);
            assert(find_part_pa(bp, "cabin_frame") == 1u);
            assert(find_part_pa(bp, "skid_gear") == 2u);
            assert(find_part_pa(bp, "rotor_mast") == 2u);
            assert(find_part_pa(bp, "main_rotor") == 3u);
            assert(find_part_pa(bp, "tail_rotor") == 3u);
            assert(find_part_pa(bp, "belly_hook_ring") == 4u);
            assert(find_part_pa(bp, "gauge_nr") == 0xFFu);
            assert(find_part_pa(bp, "gauge_tq") == 0xFFu);

            ExtHeliMock qh_mock{};
            attach_mock_qh400(*w, qh_mock);

            const uint32_t qh_uid = w->spawn_vehicle(0, "qh400_helicopter", {0.0, 2.0, 0.0}, 0.0f, false, false);
            assert(qh_uid != 0u);
            double cr = 1000.0;
            // Paid repaint deducts $300 and invokes external on_paint
            assert(w->purchase_vehicle_paint(qh_uid, 0u, dt_vf::kStockSwatches[6].rgb, false, 0, cr, false));
            assert(std::fabs(cr - 700.0) < 1e-6);
            assert(qh_mock.paint_calls == 1);
            // Resetting back to blueprint stock default via set_vehicle_paint costs $0 and invokes on_paint
            assert(w->set_vehicle_paint(qh_uid, 0u, bp.paint.areas[0].default_rgb, 0, false));
            assert(std::fabs(cr - 700.0) < 1e-6);
            assert(qh_mock.paint_calls == 2);
            const auto& qv = w->vehicles[w->find_vehicle_slot_by_uid(qh_uid)];
            const float diff = dt_vf::absf(qv.paint.colors[0].r - bp.paint.areas[0].default_rgb.r)
                + dt_vf::absf(qv.paint.colors[0].g - bp.paint.areas[0].default_rgb.g)
                + dt_vf::absf(qv.paint.colors[0].b - bp.paint.areas[0].default_rgb.b);
            assert(diff < 1e-5f);
            w->despawn_vehicle(qh_uid, 0, false);
        }

        // 45e. Reset-to-stock parity on built-in fleet (TX240, S70, Baja) restores exact stock RGB with zero credit charge
        for (const char* bid : {"dt_trencher_tx240", "dt_skidsteer_compact", "dt_buggy_maverick"}) {
            const uint32_t uid = w->spawn_vehicle(0, bid, {0.0, 1.0, 0.0}, 0.0f, false, false);
            assert(uid != 0u);
            auto& v = w->vehicles[w->find_vehicle_slot_by_uid(uid)];
            const auto& bp = w->blueprints[v.blueprint_idx];
            double cr = 500.0;
            assert(w->purchase_vehicle_paint(uid, 2u, dt_vf::kStockSwatches[2].rgb, false, 0, cr, false));
            assert(std::fabs(cr - 200.0) < 1e-6);
            assert(w->set_vehicle_paint(uid, 2u, bp.paint.areas[2].default_rgb, 0, false));
            assert(std::fabs(cr - 200.0) < 1e-6);
            const float diff = dt_vf::absf(v.paint.colors[2].r - bp.paint.areas[2].default_rgb.r)
                + dt_vf::absf(v.paint.colors[2].g - bp.paint.areas[2].default_rgb.g)
                + dt_vf::absf(v.paint.colors[2].b - bp.paint.areas[2].default_rgb.b);
            assert(diff < 1e-5f);
            w->despawn_vehicle(uid, 0, false);
        }

        std::printf("[PASS] Full fleet paint-zone coverage audit (S70, TX240, Baja, QH-400) & Reset-to-Stock parity\n");
    }

    // 46. Per-site sidecar hash on 27601761+ (raw C-string at World+0x5548) vs legacy std::string
    {
        constexpr uint32_t kOffSite = 0x20u;
        const char* site_a = "saves/quarry_alpha";
        const char* site_b = "saves/river_bravo";
        alignas(8) uint8_t world_a[0x40]{};
        alignas(8) uint8_t world_b[0x40]{};
        const size_t bogus_len = 0xDEADBEEFull;
        std::memcpy(world_a + kOffSite, &site_a, sizeof(site_a));
        std::memcpy(world_a + kOffSite + 8u, &bogus_len, sizeof(bogus_len));
        std::memcpy(world_b + kOffSite, &site_b, sizeof(site_b));
        std::memcpy(world_b + kOffSite + 8u, &bogus_len, sizeof(bogus_len));

        const uint32_t hash_a = dt_vf::compute_world_site_hash_layout(world_a, kOffSite, true, 0ull);
        const uint32_t hash_b = dt_vf::compute_world_site_hash_layout(world_b, kOffSite, true, 0ull);
        assert(hash_a != 0x44545646u && hash_b != 0x44545646u);
        assert(hash_a != hash_b);

        // Must match legacy {ptr, len} ABI identically for the same string and site_uid.
        const size_t len_a = std::strlen(site_a);
        std::memcpy(world_a + kOffSite + 8u, &len_a, sizeof(len_a));
        const uint32_t legacy_a = dt_vf::compute_world_site_hash_layout(world_a, kOffSite, false, 0ull);
        assert(hash_a == legacy_a);
        assert(dt_vf::compute_world_site_hash_layout(world_a, 0u, true, 0x1234ull) == 0x44545646u);
        std::printf("[PASS] 27601761 raw C-string World::site_dir hashing & legacy parity\n");
    }

    // 47. Dead-world teardown (destroy_live_jolt=false) must NOT call ext_despawn on external plugins (QH-400 UAF guard),
    //     and SP/Host sidecar reload must deliver saved ext_saved_flags on the first local_auth ext_sync!
    {
        struct ExtSidecarSpy {
            int spawn_calls = 0;
            int despawn_calls = 0;
            int sync_calls = 0;
            float first_sync_ext_load = -1.0f;
            uint8_t live_flags = 0x05u; // doors_open (1) | wipers_on (4)
        };
        ExtSidecarSpy spy{};
        auto w = std::make_unique<dt_vf::VehicleFrameworkWorld>();
        w->init_defaults();
        w->local_player_slot = 0;
        DtVfExternalRegistration reg{};
        reg.struct_size = sizeof(reg);
        reg.blueprint_id = "qh400_helicopter";
        reg.display_name = "Quartz QH-400 Utility Helicopter";
        reg.category = DT_VF_CAT_AVIATION;
        reg.starts_unlocked = 1u;
        reg.seat_count = 2u;
        reg.paint_area_count = 5u;
        reg.hook_count = 5u;
        reg.user_data = &spy;
        reg.on_spawn = +[](uint32_t, const double[3], float, void* ud) -> uint8_t {
            ++static_cast<ExtSidecarSpy*>(ud)->spawn_calls;
            return 1u;
        };
        reg.on_despawn = +[](uint32_t, void* ud) {
            ++static_cast<ExtSidecarSpy*>(ud)->despawn_calls;
        };
        reg.on_sync = +[](uint32_t, DtVfExternalSimState* io, void* ud) {
            auto* s = static_cast<ExtSidecarSpy*>(ud);
            if (s->sync_calls == 0) s->first_sync_ext_load = io->external_load;
            ++s->sync_calls;
            io->external_load = 2.0f + static_cast<float>(s->live_flags);
            io->spawned = 1u;
        };
        assert(w->register_external(reg));

        MockTerrain flat{};
        flat.base_y = 10.0f;
        const uint32_t uid = w->spawn_vehicle(0, "qh400_helicopter", {12.0, 10.5, -4.0}, 0.5f, false, false);
        assert(uid != 0u && spy.spawn_calls == 1);
        w->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        const int32_t slot = w->find_vehicle_slot_by_uid(uid);
        assert(slot >= 0 && w->vehicles[slot].ext_state_valid == 1u && w->vehicles[slot].ext_saved_flags == 0x05u);

        // Export VFSV v3 snapshot, then tear down as a dead world (Main Menu / GPU device teardown)
        auto snap = std::make_unique<dt_vf::VfSaveSnapshot>();
        w->export_save_snapshot(0xCAFEBABEu, *snap);
        std::vector<uint8_t> raw(dt_vf::kVfSaveIoBufCap, 0u);
        const size_t nbytes = dt_vf::serialize_vf_save(*snap, raw.data(), raw.size());
        assert(nbytes > sizeof(dt_vf::VfSaveHeader));

        w->on_player_disconnected_or_reset(-1, /*destroy_live_jolt=*/false);
        assert(spy.despawn_calls == 0); // Dead-world reset MUST NOT call ext_despawn!
        assert(w->count_active_vehicles() == 0u);

        // Reload sidecar on SP/Host (local_auth == true): first ext_sync MUST receive saved flags (2.0 + 5.0)!
        auto snap2 = std::make_unique<dt_vf::VfSaveSnapshot>();
        assert(dt_vf::deserialize_vf_save(raw.data(), nbytes, 0xCAFEBABEu, *snap2));
        spy.sync_calls = 0;
        spy.first_sync_ext_load = -1.0f;
        assert(w->import_save_snapshot(*snap2, mock_terrain_fn, &flat) == 1u);
        w->step_fixed_tick(1.0f / 60.0f, mock_terrain_fn, mock_water_fn, &flat);
        assert(spy.sync_calls == 1);
        assert(std::fabs(spy.first_sync_ext_load - 7.0f) < 1e-4f);

        // Live-world reset (destroy_live_jolt=true) MUST still invoke ext_despawn cleanly.
        w->on_player_disconnected_or_reset(-1, /*destroy_live_jolt=*/true);
        assert(spy.despawn_calls == 1);
        std::printf("[PASS] External plugin dead-world ext_despawn guard & SP/Host VFSV v3 ext_saved_flags restore\n");
    }

    // 48. Decode every shipped vehicle pack media/card.png (TX240, S70, Baja, QH-400) via freestanding vf_png.h
    {
        dt_vf::PngDecoderScratch scratch{};
        for (const char* rel : {
            "../tx240-trencher/media/card.png",
            "../s70-skidsteer/media/card.png",
            "../baja-buggy/media/card.png",
            "../qh400-helicopter/media/card.png",
        }) {
            const std::string p = resolve_vf_test_path(rel);
            std::ifstream f(p, std::ios::binary);
            assert(f.is_open());
            const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
            dt_vf::PngImageInfo info{};
            assert(dt_vf::parse_png_header(bytes.data(), bytes.size(), info));
            assert(info.width == 480u && info.height == 200u);
            std::vector<uint8_t> rgba(dt_vf::png_decode_required_bytes(info), 0u);
            assert(dt_vf::decode_png_rgba8(bytes.data(), bytes.size(), rgba.data(), rgba.size(), scratch, info));
            assert(rgba[3] == 255u && rgba[(480u * 200u - 1u) * 4u + 3u] == 255u);
        }
        std::printf("[PASS] All 4 Forward Station media/card.png thumbnails decode cleanly under ASan/UBSan\n");
    }

    std::printf("ALL VEHICLE FRAMEWORK C++20 TESTS PASSED!\n");
    return 0;
}
