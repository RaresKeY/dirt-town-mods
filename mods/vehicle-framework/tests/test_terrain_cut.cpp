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

static const GroundCell* WIN_ABI read_cell(void*, uint32_t) { return &soil; }

static void WIN_ABI write_cell(void*, uint32_t idx, const GroundCell* cell) {
    assert(idx == expected_cell && cell->layer_h[0] < 1.0f);
    ++writes;
}

static void WIN_ABI modified(void*, uint32_t idx) {
    assert(idx == expected_cell);
    ++notifications;
}

static void check(const VehicleFrameworkBuildTable& build, uint32_t table, uint32_t stride, uint32_t flag) {
    alignas(16) uint8_t world[0x20000]{};
    uint8_t metadata[4 * 72]{};
    *reinterpret_cast<uint8_t**>(world + table) = metadata;
    auto* grid = world + build.off_world_ground + build.off_ground_width;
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
            world[build.off_world_terrain_lock] = locked;
            for (uint32_t side : {0u, 1u}) {
                for (auto& byte : metadata) byte = 0xFF;
                metadata[(2 + side) * stride + flag] = 0;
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

int main() {
    g_vf.active_dig_max_cut_m = 0.05f;
    g_ground_read_cell = read_cell;
    g_ground_write_cell = write_cell;
    g_world_on_ground_modified = modified;
    soil.layer_h[0] = 1.f;
    check(kBuild27314317, 0x16408, 72, 48);
    check(kBuild27290801, 0x163E8, 72, 48);
    check(kBuild27267753, 0x163C8, 72, 48);
    check(kBuild27184849, 0x15B68, 64, 44);
    check(kBuild27140130, 0x158C8, 64, 44);
}
