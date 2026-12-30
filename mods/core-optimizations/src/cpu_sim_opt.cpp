/* Dirt Town Core Optimizations — Core CPU Simulation Module (cpu_sim_opt.cpp)
 *
 * Freestanding Win64 compilation unit (zero CRT imports, zero OS imports).
 * Implements dt_core_opt::init_cpu_sim_opt(api, cpu) for supported Steam builds:
 *   1. Ground FastDiv32 + pooled O(1) ShadowEditIndex + fused layer fast paths
 *      (readCell, topCell, resolveLayer, clipSheetHeight, readSurfaceHeight)
 *      synchronized across all Ground edit-map & terrain mutators.
 *   2. 512-slot epoch-keyed SoilStencilCache for World::neighborWallHeight and
 *      World::ridgeFactor with 1-ring local sheet-free y-key canonicalization.
 *   3. 128-slot cached Model::findPartByName with .rdata literal caching,
 *      content-verified non-literal hints, and single upfront strlen.
 *   4. Chainable pre-reserved save serialization buffer hook.
 */

#include "core_opt_common.h"
#include "cpu_sim_opt.h"

extern "C" {
__declspec(dllimport) void* __stdcall VirtualAlloc(void* addr, size_t size, uint32_t alloc_type, uint32_t protect);
}

namespace dt_core_opt {
namespace {

// ============================================================================
// Verified Steam build RVAs & immutable .rdata bounds
// ============================================================================
struct CpuSimProfile {
    uint32_t rdata_begin;
    uint32_t rdata_size;
    uint32_t operator_new;
    uint32_t serialize_save;
    uint32_t call_serialize_save;
    uint32_t model_find_part;
    uint32_t ground_read_cell;
    uint32_t ground_resolve_layer;
    uint32_t ground_clip_sheet;
    uint32_t ground_top_cell;
    uint32_t ground_dtor;
    uint32_t ground_readback;
    uint32_t ground_flush_block;
    uint32_t ground_write_cell;
    uint32_t ground_init;
    uint32_t ground_write_quiet;
    uint32_t world_rebuild_floor;
    uint32_t world_read_surface;
    uint32_t world_neighbor_wall;
    uint32_t world_ridge_factor;
    size_t off_world_ground;
    size_t off_world_floor_heights;
    size_t off_ground_terrain_revision;
    uint8_t exp_ground_read_cell[10];
    uint8_t exp_ground_clip_sheet[7];
};

constexpr CpuSimProfile kCpuSim27267753 = {
    0x01B80000u, 0x002163D0u,
    0x01B55180u, 0x00417A90u, 0x0041AF7Eu,
    0x004338A0u,
    0x007FFAB0u, 0x00811050u, 0x008111A0u, 0x00811910u,
    0x0080E570u, 0x00813B60u, 0x00815BC0u, 0x00816B30u, 0x00819460u, 0x0081CF20u,
    0x00E126D0u, 0x01007010u, 0x010070D0u, 0x01007510u,
    0x3970u, 0x263E8u, 0x940u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x18u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC9u},
};

constexpr CpuSimProfile kCpuSim27700264 = {
    0x01B5B000u, 0x001DCC00u,
    0x01B24CE0u, 0x00542760u, 0x00545C58u,
    0x005633E0u,
    0x008B6410u, 0x008CA8F0u, 0x008CAA40u, 0x008CB5F0u,
    0x008C6B30u, 0x008C7770u, 0x008B7D00u, 0x008B6C00u, 0x008CCF80u, 0x008B7100u,
    // World::ridgeFactor takes a 5th-arg cache pointer on 27601761+; leave stock intact.
    0x00DFB0B0u, 0x00FE6BA0u, 0x00FE6C70u, 0u,
    0x1BB8u, 0x14A38u, 0x968u,
    {0x48u, 0x83u, 0xECu, 0x28u, 0x89u, 0xD0u, 0x41u, 0x89u, 0xD1u, 0x31u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC8u},
};

constexpr CpuSimProfile kCpuSim27634278 = {
    0x01CC8000u, 0x001E16C0u,
    0x01C974D0u, 0x005212C0u, 0x005247AEu,
    0x0053D520u,
    0x008DD630u, 0x008EEDB0u, 0x008EEEF0u, 0x008EF660u,
    0x008ECBC0u, 0x008F51E0u, 0x008F6ED0u, 0x008F7CA0u, 0x008F0CE0u, 0x008F87B0u,
    // World::ridgeFactor takes a 5th-arg cache pointer on 27601761+; leave stock intact.
    0x00E81E90u, 0x010988A0u, 0x01098960u, 0u,
    0x1C48u, 0x158C8u, 0x980u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x58u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC8u},
};

constexpr CpuSimProfile kCpuSim27601761 = {
    0x01CA3000u, 0x001DEEC0u,
    0x01C73E10u, 0x0051ADC0u, 0x0051E2AEu,
    0x00537020u,
    0x008D5B70u, 0x008E72F0u, 0x008E7430u, 0x008E7BA0u,
    0x008E5100u, 0x008ED720u, 0x008EF410u, 0x008F01E0u, 0x008E9220u, 0x008F0CF0u,
    // World::ridgeFactor took a new 5th-arg cache pointer on 27601761; leave stock intact.
    0x00E9C2D0u, 0x01083DC0u, 0x01083E80u, 0u,
    0x3198u, 0x23E28u, 0x980u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x58u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC8u},
};

constexpr CpuSimProfile kCpuSim27535554 = {
    0x01D2A000u, 0x002301B0u,
    0x01CFA9F0u, 0x0050C280u, 0x0050F76Eu,
    0x00529860u,
    0x008F9FB0u, 0x0090B730u, 0x0090B870u, 0x0090BFE0u,
    0x00909540u, 0x00911B60u, 0x00913850u, 0x00914620u, 0x0090D660u, 0x00915130u,
    // Stock writes a caller-owned cache through the fourth and fifth arguments respectively.
    0x00F10B50u, 0x010FBD70u, 0u, 0u,
    0x3978u, 0x264E8u, 0x980u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x58u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC8u},
};

constexpr CpuSimProfile kCpuSim27489676 = {
    0x01D29000u, 0x00230F10u,
    0x01CFCE40u, 0x004E4DA0u, 0x004E81DEu,
    0x005008E0u,
    0x009045B0u, 0x00918510u, 0x00918660u, 0x00918DD0u,
    0x00915A20u, 0x0091B020u, 0x0091D080u, 0x0091DFF0u, 0x0091EE30u, 0x00922940u,
    0x00F4ED50u, 0x01156FF0u, 0x011570B0u, 0x011574F0u,
    0x39F0u, 0x25EA8u, 0x980u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x58u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC9u},
};

constexpr CpuSimProfile kCpuSim27427751 = {
    0x01D12000u, 0x0022FBF0u,
    0x01CE5A00u, 0x004DA9A0u, 0x004DDDDEu,
    0x004F64A0u,
    0x008FA430u, 0x0090E390u, 0x0090E4E0u, 0x0090EC50u,
    0x0090B8A0u, 0x00910EA0u, 0x00912F00u, 0x00913E70u, 0x00914CB0u, 0x009187C0u,
    0x00F3EF50u, 0x01143130u, 0x011431F0u, 0x01143630u,
    0x39D0u, 0x25DE8u, 0x980u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x58u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC9u},
};

constexpr CpuSimProfile kCpuSim27397682 = {
    0x01CEF000u, 0x0022DD70u,
    0x01CC2B00u, 0x004CE020u, 0x004D145Eu,
    0x004E9B20u,
    0x008ECBF0u, 0x00900B50u, 0x00900CA0u, 0x00901410u,
    0x008FE060u, 0x00903660u, 0x009056C0u, 0x00906630u, 0x00907470u, 0x0090AF80u,
    0x00F2E410u, 0x0112E270u, 0x0112E330u, 0x0112E770u,
    0x39D0u, 0x259A8u, 0x980u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x58u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC9u},
};

constexpr CpuSimProfile kCpuSim27366926 = {
    0x01C3A000u, 0x00223428u,
    0x01C0E800u, 0x004962C0u, 0x004997EEu,
    0x004B2760u,
    0x0089F8B0u, 0x008B0E90u, 0x008B0FE0u, 0x008B1750u,
    0x008AE3A0u, 0x008B39A0u, 0x008B5A00u, 0x008B6970u, 0x008B9F20u, 0x008BD9E0u,
    0x00EB65D0u, 0x010AB9D0u, 0x010ABA90u, 0x010ABED0u,
    0x3990u, 0x25728u, 0x958u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x30u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC9u},
};

constexpr CpuSimProfile kCpuSim27314317 = {
    0x01BD0000u, 0x0021C588u,
    0x01BA5B40u, 0x0045D890u, 0x00460D7Eu,
    0x004796A0u,
    0x0084FCF0u, 0x008612D0u, 0x00861420u, 0x00861B90u,
    0x0085E7E0u, 0x00863DE0u, 0x00865E40u, 0x00866DB0u, 0x0086A360u, 0x0086DE20u,
    0x00E5A090u, 0x010502D0u, 0x01050390u, 0x010507D0u,
    0x3990u, 0x26428u, 0x958u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x30u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC9u},
};

constexpr CpuSimProfile kCpuSim27290801 = {
    0x01BC0000u, 0x0021B1E8u,
    0x01B95D40u, 0x0044ED90u, 0x0045227Eu,
    0x0046ABA0u,
    0x00838BB0u, 0x0084A150u, 0x0084A2A0u, 0x0084AA10u,
    0x00847670u, 0x0084CC60u, 0x0084ECC0u, 0x0084FC30u, 0x00852560u, 0x00856020u,
    0x00E4D150u, 0x01041BD0u, 0x01041C90u, 0x010420D0u,
    0x3990u, 0x26408u, 0x940u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x18u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC9u},
};

constexpr CpuSimProfile kCpuSim27184849 = {
    0x01B6C000u, 0x002277D0u,
    0x01B43C40u, 0x00356CE0u, 0x0035A0DEu,
    0x00371B80u,
    0x00750230u, 0x00760210u, 0x00760360u, 0x00760AD0u,
    0x0075D730u, 0x00763480u, 0x00765500u, 0x00766470u, 0x00768DA0u, 0x0076C860u,
    0x00E81810u, 0x01086520u, 0x010865E0u, 0x01086A30u,
    0x3850u, 0x253C8u, 0x940u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x18u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC9u},
};

constexpr CpuSimProfile kCpuSim27140130 = {
    0x01AF3000u, 0x0021F0E0u,
    0x01ACC5C0u, 0x00339360u, 0x0033C75Eu,
    0x00350680u,
    0x0071F470u, 0x0072F490u, 0x0072F5E0u, 0x0072FD50u,
    0x0072C9E0u, 0x007325E0u, 0x00734640u, 0x007355B0u, 0x00737EE0u, 0x0073B960u,
    0x00E2BB10u, 0x01029660u, 0x01029720u, 0x01029B70u,
    0x3830u, 0x24D48u, 0x928u,
    {0x57u, 0x56u, 0x53u, 0x4Cu, 0x8Bu, 0x89u, 0x18u, 0x08u, 0x00u, 0x00u},
    {0x89u, 0xD0u, 0x31u, 0xD2u, 0x49u, 0x89u, 0xC9u},
};

size_t g_off_world_ground = kCpuSim27184849.off_world_ground;
size_t g_off_world_floor_heights = kCpuSim27184849.off_world_floor_heights;
size_t g_off_ground_terrain_revision = kCpuSim27184849.off_ground_terrain_revision;
bool g_flat_edit_map = false;
bool g_floor_heights_indirect = false;

inline const float* world_floor_heights(const uint8_t* world) {
    if (g_floor_heights_indirect) {
        const uint8_t* hdr = *reinterpret_cast<const uint8_t* const*>(world + g_off_world_floor_heights);
        return *reinterpret_cast<const float* const*>(hdr + 0x130u);
    }
    return *reinterpret_cast<const float* const*>(world + g_off_world_floor_heights);
}

// ============================================================================
// Verified structure field offsets
// ============================================================================
// Baseline Ground offsets within each independently shifted group.
constexpr size_t kOffGroundWidth = 0x09Cu;
constexpr size_t kOffGroundHeight = 0x0A0u;
constexpr size_t kOffGroundBlocksX = 0x0A4u;
constexpr size_t kOffGroundBlocksY = 0x0A8u;
constexpr size_t kOffGroundBaseCells = 0x0E8u;
constexpr size_t kOffGroundEditMapBuckets = 0x130u;
constexpr size_t kOffGroundEditMapBucketCount = 0x138u;
constexpr size_t kOffGroundEditMapBeforeBegin = 0x140u;
constexpr size_t kOffGroundEditMapSize = 0x148u;
constexpr size_t kOffGroundBlockSheetIds = 0x1F8u;
constexpr size_t kOffGroundSheetCells = 0x230u;
constexpr size_t kOffGroundSheetCellsEnd = 0x238u;
constexpr size_t kOffGroundBlockEditCount = 0x708u;
constexpr size_t kOffGroundBlockWaterEditCount = 0x720u;
constexpr size_t kOffGroundBlockCpuGen = 0x818u;
constexpr size_t kOffGroundBlockGpuGen = 0x830u;
constexpr size_t kOffGroundBlockStaleFlags = 0x878u;
// Ground::terrain_revision is absolute in the CPU profile.

// World (selected per build via g_off_world_ground / g_off_world_floor_heights)

// Model
constexpr size_t kOffModelPartsBegin = 0x18u;
constexpr size_t kOffModelPartsEnd = 0x20u;

// SaveData
constexpr size_t kOffSaveMachineBegin = 0x078u;
constexpr size_t kOffSaveMachineEnd = 0x080u;
constexpr size_t kOffSaveGroundBegin = 0x3C0u;
constexpr size_t kOffSaveGroundEnd = 0x3C8u;

// ============================================================================
// Low-level memory & thread helpers (zero CRT / zero OS imports)
// ============================================================================
inline uint32_t rd_u32(const uint8_t* p) {
    return *reinterpret_cast<const uint32_t*>(p);
}

inline uint64_t rd_u64(const uint8_t* p) {
    return *reinterpret_cast<const uint64_t*>(p);
}

template <typename T>
inline T* rd_ptr(const uint8_t* p) {
    return *reinterpret_cast<T* const*>(p);
}

// Win64 TEB->ClientId.UniqueThread (DWORD at gs:[0x48]).
inline uint32_t current_thread_id() {
    uint32_t tid = 0u;
    __asm__ __volatile__("movl %%gs:0x48, %0" : "=r"(tid));
    return tid;
}

inline bool is_sim_owner_strict(uint32_t& owner_tid) {
    const uint32_t cur = __atomic_load_n(&owner_tid, __ATOMIC_ACQUIRE);
    return (cur != 0u) && (cur == current_thread_id());
}

inline void bind_sim_owner(uint32_t& owner_tid) {
    __atomic_store_n(&owner_tid, current_thread_id(), __ATOMIC_RELEASE);
}

inline bool is_cache_owner(uint32_t& owner_tid) {
    const uint32_t tid = current_thread_id();
    const uint32_t cur = __atomic_load_n(&owner_tid, __ATOMIC_ACQUIRE);
    if (cur == tid)
        return true;
    if (cur == 0u) {
        uint32_t expected = 0u;
        if (__atomic_compare_exchange_n(
                &owner_tid, &expected, tid, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            return true;
        }
    }
    return false;
}

// ============================================================================
// Static freestanding state (zero-initialized in .bss)
// ============================================================================
using GameNewFn = void* (DT_WIN_ABI *)(size_t);
using SerializeSaveFn = void* (DT_WIN_ABI *)(const uint8_t*, StdVecU8*);

GameNewFn g_game_new = nullptr;
SerializeSaveFn g_stock_serialize_save = nullptr;

uint32_t g_sim_owner_tid = 0u;
uint32_t g_draw_owner_tid = 0u;
uint32_t g_model_part_cache_reset_req = 0u;

uint32_t g_ground_div_ready_width = 0u;
uint32_t g_ground_div_seq = 0u;
FastDiv32 g_ground_div{};

// Monotonic terrain/floor mutation epoch bumped by every Ground & floor mutator.
uint64_t g_terrain_epoch = 1u;

ShadowEditIndex* g_shadow_index = nullptr;
SoilStencilCache g_stencil_cache{};
ModelPartCache g_model_part_cache{};

__attribute__((noinline)) FastDiv32 resolve_fast_div_slow(uint32_t width) {
    const FastDiv32 fd = FastDiv32::from_divisor(width);
    if (width != 0u && is_sim_owner_strict(g_sim_owner_tid)) {
        // Seqlock write: odd sequence while updating g_ground_div so concurrent readers
        // never observe a torn 24-byte FastDiv32 struct.
        const uint32_t s = __atomic_load_n(&g_ground_div_seq, __ATOMIC_RELAXED);
        __atomic_store_n(&g_ground_div_seq, s + 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ground_div_ready_width, 0u, __ATOMIC_RELEASE);
        g_ground_div = fd;
        __atomic_store_n(&g_ground_div_ready_width, width, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ground_div_seq, s + 2u, __ATOMIC_RELEASE);
    }
    return fd;
}

inline FastDiv32 resolve_fast_div(uint32_t width) {
    if (__builtin_expect(width != 0u, 1)) {
        const uint32_t s1 = __atomic_load_n(&g_ground_div_seq, __ATOMIC_ACQUIRE);
        if (__builtin_expect((s1 & 1u) == 0u && __atomic_load_n(&g_ground_div_ready_width, __ATOMIC_ACQUIRE) == width, 1)) {
            const FastDiv32 copy = g_ground_div;
            const uint32_t s2 = __atomic_load_n(&g_ground_div_seq, __ATOMIC_ACQUIRE);
            if (__builtin_expect(s1 == s2, 1))
                return copy;
        }
    }
    return resolve_fast_div_slow(width);
}

inline void bump_terrain_epoch() {
    __atomic_fetch_add(&g_terrain_epoch, 1ull, __ATOMIC_RELEASE);
}

// ============================================================================
// Exact stock edit_map lookup (fallback & new-node pointer capture)
// ============================================================================
// Flat open-addressed edit map lookup introduced on Build 27700264 (Ground+0x138).
__attribute__((noinline)) GroundCell* find_in_stock_edit_map_flat(const uint8_t* ground, uint32_t cell) {
    const uint8_t* map = ground_cells(ground) + kOffGroundEditMapBuckets;
    const uint32_t size = rd_u32(map + 0x08u);
    if (size == 0u)
        return nullptr;
    const uint32_t cap = rd_u32(map + 0x18u);
    const uint32_t* table = rd_ptr<const uint32_t>(map + 0x10u);
    const uint32_t* keys = rd_ptr<const uint32_t>(map + 0x00u);
    GroundCell* values = rd_ptr<GroundCell>(map + 0x20u);
    if (cap == 0u || !table || !keys || !values)
        return nullptr;
    const uint32_t mask = cap - 1u;
    uint64_t h = static_cast<uint64_t>(cell) * 0x9E3779B97F4A7C15ULL;
    uint32_t idx = static_cast<uint32_t>(h ^ (h >> 32u)) & mask;
    for (uint32_t probes = 0u; probes < cap; ++probes) {
        const uint32_t entry = table[idx];
        if (entry == 0u)
            return nullptr;
        const uint32_t slot = entry - 1u;
        if (keys[slot] == cell)
            return values + slot;
        idx = (idx + 1u) & mask;
    }
    return nullptr;
}

__attribute__((noinline)) GroundCell* find_in_stock_edit_map(const uint8_t* ground, uint32_t cell) {
    if (g_flat_edit_map)
        return find_in_stock_edit_map_flat(ground, cell);
    const uint64_t count = rd_u64(ground_cells(ground) + kOffGroundEditMapSize);
    if (count == 0u) {
        uint8_t* node = rd_ptr<uint8_t>(ground_cells(ground) + kOffGroundEditMapBeforeBegin);
        while (node != nullptr) {
            if (rd_u32(node + 0x10u) == cell)
                return reinterpret_cast<GroundCell*>(node + 0x20u);
            node = rd_ptr<uint8_t>(node);
        }
        return nullptr;
    }
    const uint64_t bucket_count = rd_u64(ground_cells(ground) + kOffGroundEditMapBucketCount);
    if (bucket_count == 0u)
        return nullptr;
    const uint64_t bkt = static_cast<uint64_t>(cell) % bucket_count;
    uint8_t* const* buckets = rd_ptr<uint8_t* const>(ground_cells(ground) + kOffGroundEditMapBuckets);
    if (!buckets)
        return nullptr;
    uint8_t* const* prev = reinterpret_cast<uint8_t* const*>(buckets[bkt]);
    if (!prev)
        return nullptr;
    uint8_t* node = *prev;
    if (!node)
        return nullptr;
    for (;;) {
        if (rd_u32(node + 0x10u) == cell)
            return reinterpret_cast<GroundCell*>(node + 0x20u);
        uint8_t* next = rd_ptr<uint8_t>(node);
        if (!next)
            return nullptr;
        const uint32_t next_key = rd_u32(next + 0x10u);
        if ((static_cast<uint64_t>(next_key) % bucket_count) != bkt)
            return nullptr;
        node = next;
    }
}

// ============================================================================
// Core Ground::readCell fast implementation (known block & local_idx)
// ============================================================================
inline GroundCell* read_cell_known(
    uint8_t* ground,
    uint32_t cell,
    uint32_t block,
    uint32_t local_idx
) {
    const uint32_t* cpu_gen = rd_ptr<const uint32_t>(ground_blocks(ground) + kOffGroundBlockCpuGen);
    const uint32_t* gpu_gen = rd_ptr<const uint32_t>(ground_blocks(ground) + kOffGroundBlockGpuGen);
    if (cpu_gen[block] < gpu_gen[block]) {
        uint8_t* stale = rd_ptr<uint8_t>(ground_blocks(ground) + kOffGroundBlockStaleFlags);
        // Non-atomic read guard before LOCK OR, matching exact stock semantics.
        if ((stale[block] & 1u) == 0u) {
            __atomic_fetch_or(&stale[block], static_cast<uint8_t>(1u), __ATOMIC_SEQ_CST);
        }
    }

    const uint32_t* blk_edits = rd_ptr<const uint32_t>(ground_blocks(ground) + kOffGroundBlockEditCount);
    if (blk_edits[block] != 0u) {
        // Build 27700264 uses an O(1) flat open-addressed hash map in stock; query it directly
        // so ShadowEditIndex never retains pointers across flat-values vector growth.
        if (g_flat_edit_map) {
            if (GroundCell* edited = find_in_stock_edit_map_flat(ground, cell))
                return edited;
            return rd_ptr<GroundCell>(ground_cells(ground) + kOffGroundBaseCells) + cell;
        }
        // Restrict ShadowEditIndex fast path to the sim owner thread so worker threads
        // never race with writeCell / flushBlock / Ground::init mutations.
        if (is_sim_owner_strict(g_sim_owner_tid)) {
            const uint64_t edit_size = rd_u64(ground_cells(ground) + kOffGroundEditMapSize);
            if (g_shadow_index->can_serve(ground, edit_size)) {
                bool has_slot = false;
                void* edited = g_shadow_index->lookup_in_block(block, local_idx, has_slot);
                if (has_slot) {
                    if (edited != nullptr)
                        return static_cast<GroundCell*>(edited);
                    return rd_ptr<GroundCell>(ground_cells(ground) + kOffGroundBaseCells) + cell;
                }
            }
        }
        // Worker thread, pool overflow, secondary Ground instance, or unsynced state: stock hash fallback.
        if (GroundCell* edited = find_in_stock_edit_map(ground, cell))
            return edited;
    }

    return rd_ptr<GroundCell>(ground_cells(ground) + kOffGroundBaseCells) + cell;
}

// ============================================================================
// Hooked Ground hot readers & layer resolvers
// ============================================================================
GroundCell* DT_WIN_ABI hook_ground_read_cell(uint8_t* ground, uint32_t cell) {
    const uint32_t width = rd_u32(ground_dimensions(ground) + kOffGroundWidth);
    const uint32_t blocks_x = rd_u32(ground_dimensions(ground) + kOffGroundBlocksX);
    const FastDiv32 fd = resolve_fast_div(width);
    uint32_t row = 0u;
    uint32_t col = 0u;
    uint32_t block = 0u;
    uint32_t local_idx = 0u;
    fd.cell_to_block_local(cell, blocks_x, row, col, block, local_idx);
    return read_cell_known(ground, cell, block, local_idx);
}

inline int32_t block_sheet_count(const BlockSheetVec& vec) {
    return g_core_ctx.vec_size_abi
        ? static_cast<int32_t>(reinterpret_cast<uintptr_t>(vec.end))
        : static_cast<int32_t>(vec.end - vec.begin);
}

const GroundCell* DT_WIN_ABI hook_ground_top_cell(uint8_t* ground, uint32_t cell) {
    const uint32_t width = rd_u32(ground_dimensions(ground) + kOffGroundWidth);
    const uint32_t blocks_x = rd_u32(ground_dimensions(ground) + kOffGroundBlocksX);
    const FastDiv32 fd = resolve_fast_div(width);
    uint32_t row = 0u;
    uint32_t col = 0u;
    uint32_t block = 0u;
    uint32_t local_idx = 0u;
    fd.cell_to_block_local(cell, blocks_x, row, col, block, local_idx);

    const BlockSheetVec& vec = rd_ptr<const BlockSheetVec>(ground_blocks(ground) + kOffGroundBlockSheetIds)[block];
    const int32_t count = block_sheet_count(vec);
    const GroundCell* best = read_cell_known(ground, cell, block, local_idx);
    if (count > 0) {
        const GroundCell* sheets = rd_ptr<const GroundCell>(ground_blocks(ground) + kOffGroundSheetCells);
        const uint32_t* ids = vec.begin;
        for (int32_t i = 0; i < count; ++i) {
            const GroundCell* cand = sheets + (static_cast<uint64_t>(ids[i]) << 10u) + local_idx;
            if (cell_has_material(*cand)) {
                if (cell_top_height(*cand) > cell_top_height(*best))
                    best = cand;
            }
        }
    }
    return best;
}

// Exact Win64 sret ABI: rcx=LayerRef* out, rdx=Ground*, r8d=cell, xmm3=y; returns out in rax.
LayerRef* DT_WIN_ABI hook_ground_resolve_layer(LayerRef* out, uint8_t* ground, uint32_t cell, float y) {
    const uint32_t width = rd_u32(ground_dimensions(ground) + kOffGroundWidth);
    const uint32_t blocks_x = rd_u32(ground_dimensions(ground) + kOffGroundBlocksX);
    const FastDiv32 fd = resolve_fast_div(width);
    uint32_t row = 0u;
    uint32_t col = 0u;
    uint32_t block = 0u;
    uint32_t local_idx = 0u;
    fd.cell_to_block_local(cell, blocks_x, row, col, block, local_idx);

    out->cell = cell;
    out->sheet_idx = -1;
    out->local_idx = local_idx;

    const BlockSheetVec& vec = rd_ptr<const BlockSheetVec>(ground_blocks(ground) + kOffGroundBlockSheetIds)[block];
    const int32_t count = block_sheet_count(vec);
    if (count == 0)
        return out;

    const GroundCell* base = read_cell_known(ground, cell, block, local_idx);
    if (count <= 0)
        return out;

    float best_base_y = base->base_y;
    uint32_t best_idx = 0u;
    bool found = false;
    const GroundCell* sheets = rd_ptr<const GroundCell>(ground_blocks(ground) + kOffGroundSheetCells);
    const uint32_t* ids = vec.begin;

    for (int32_t i = 0; i < count; ++i) {
        const GroundCell* cand = sheets + (static_cast<uint64_t>(ids[i]) << 10u) + local_idx;
        if (cell_has_material(*cand)) {
            const float cy = cand->base_y;
            if (!(cy > y)) {
                if (best_base_y <= cy) {
                    best_base_y = cy;
                    best_idx = static_cast<uint32_t>(i);
                    found = true;
                }
            }
        }
    }

    if (found)
        out->sheet_idx = static_cast<int32_t>(best_idx);
    return out;
}

float DT_WIN_ABI hook_ground_clip_sheet_height(uint8_t* ground, uint32_t cell, float y) {
    const uint32_t width = rd_u32(ground_dimensions(ground) + kOffGroundWidth);
    const uint32_t blocks_x = rd_u32(ground_dimensions(ground) + kOffGroundBlocksX);
    const FastDiv32 fd = resolve_fast_div(width);
    uint32_t row = 0u;
    uint32_t col = 0u;
    uint32_t block = 0u;
    uint32_t local_idx = 0u;
    fd.cell_to_block_local(cell, blocks_x, row, col, block, local_idx);

    const BlockSheetVec& vec = rd_ptr<const BlockSheetVec>(ground_blocks(ground) + kOffGroundBlockSheetIds)[block];
    const int32_t count = block_sheet_count(vec);
    if (count <= 0)
        return y;

    const GroundCell* sheets = rd_ptr<const GroundCell>(ground_blocks(ground) + kOffGroundSheetCells);
    const uint32_t* ids = vec.begin;
    for (int32_t i = 0; i < count; ++i) {
        const GroundCell* cand = sheets + (static_cast<uint64_t>(ids[i]) << 10u) + local_idx;
        if (cell_has_material(*cand)) {
            const float base_y = cand->base_y;
            if (!(base_y > y)) {
                const float top_y = cell_top_height(*cand);
                if (top_y > y) {
                    const float mid_y = (top_y + base_y) * 0.5f;
                    if (mid_y > y) {
                        y = base_y - kClipSheetEps;
                    }
                }
            }
        }
    }
    return y;
}

// ============================================================================
// Fused World::readSurfaceHeight (zero extra divisions)
// ============================================================================
template <bool CheckSheets>
inline float read_surface_height_coords(
    uint8_t* world,
    uint8_t* ground,
    uint32_t width,
    uint32_t blocks_x,
    uint32_t col,
    uint32_t row,
    float y
) {
    const uint32_t cell = row * width + col;
    const uint32_t block = (row >> 5u) * blocks_x + (col >> 5u);
    const uint32_t local_idx = ((row & 31u) << 5u) | (col & 31u);

    const GroundCell* chosen = read_cell_known(ground, cell, block, local_idx);
    if constexpr (CheckSheets) {
        const BlockSheetVec& vec = rd_ptr<const BlockSheetVec>(ground_blocks(ground) + kOffGroundBlockSheetIds)[block];
        const int32_t count = block_sheet_count(vec);
        if (count > 0) {
            float best_base_y = chosen->base_y;
            const GroundCell* sheets = rd_ptr<const GroundCell>(ground_blocks(ground) + kOffGroundSheetCells);
            const uint32_t* ids = vec.begin;
            for (int32_t i = 0; i < count; ++i) {
                const GroundCell* cand = sheets + (static_cast<uint64_t>(ids[i]) << 10u) + local_idx;
                if (cell_has_material(*cand)) {
                    const float cy = cand->base_y;
                    if (!(cy > y) && best_base_y <= cy) {
                        best_base_y = cy;
                        chosen = cand;
                    }
                }
            }
        }
    }

    const float h = cell_top_height(*chosen);
    const float floor_h = world_floor_heights(world)[cell];
    return (h > floor_h) ? h : floor_h;
}

float DT_WIN_ABI hook_world_read_surface_height(uint8_t* world, uint32_t cell, float y) {
    uint8_t* ground = world + g_off_world_ground;
    const uint32_t width = rd_u32(ground_dimensions(ground) + kOffGroundWidth);
    const uint32_t blocks_x = rd_u32(ground_dimensions(ground) + kOffGroundBlocksX);
    const FastDiv32 fd = resolve_fast_div(width);
    uint32_t row = 0u;
    uint32_t col = 0u;
    uint32_t block = 0u;
    uint32_t local_idx = 0u;
    fd.cell_to_block_local(cell, blocks_x, row, col, block, local_idx);

    const GroundCell* chosen = read_cell_known(ground, cell, block, local_idx);
    const BlockSheetVec& vec = rd_ptr<const BlockSheetVec>(ground_blocks(ground) + kOffGroundBlockSheetIds)[block];
    const int32_t count = block_sheet_count(vec);
    if (count > 0) {
        float best_base_y = chosen->base_y;
        const GroundCell* sheets = rd_ptr<const GroundCell>(ground_blocks(ground) + kOffGroundSheetCells);
        const uint32_t* ids = vec.begin;
        for (int32_t i = 0; i < count; ++i) {
            const GroundCell* cand = sheets + (static_cast<uint64_t>(ids[i]) << 10u) + local_idx;
            if (cell_has_material(*cand)) {
                const float cy = cand->base_y;
                if (!(cy > y) && best_base_y <= cy) {
                    best_base_y = cy;
                    chosen = cand;
                }
            }
        }
    }

    const float h = cell_top_height(*chosen);
    const float floor_h = world_floor_heights(world)[cell];
    return (h > floor_h) ? h : floor_h;
}

// ============================================================================
// 512-Slot Epoch-Keyed Soil-Stencil Hooks (neighborWallHeight & ridgeFactor)
// ============================================================================
inline bool world_has_any_sheets(const uint8_t* ground) {
    if (g_core_ctx.vec_size_abi)
        return rd_u64(ground_blocks(ground) + kOffGroundSheetCellsEnd) != 0u;
    return rd_u64(ground_blocks(ground) + kOffGroundSheetCells) != rd_u64(ground_blocks(ground) + kOffGroundSheetCellsEnd);
}

float DT_WIN_ABI hook_world_neighbor_wall_height(uint8_t* world, uint32_t cell, float y) {
    uint8_t* ground = world + g_off_world_ground;
    const uint32_t width = rd_u32(ground_dimensions(ground) + kOffGroundWidth);
    const uint32_t height = rd_u32(ground_dimensions(ground) + kOffGroundHeight);
    const uint32_t blocks_x = rd_u32(ground_dimensions(ground) + kOffGroundBlocksX);
    const uint32_t blocks_y = rd_u32(ground_dimensions(ground) + kOffGroundBlocksY);

    const FastDiv32 fd = resolve_fast_div(width);
    uint32_t row = 0u;
    uint32_t col = 0u;
    fd.divmod(cell, row, col);

    const uint32_t bx = col >> 5u;
    const uint32_t by = row >> 5u;
    const bool any_sheets = world_has_any_sheets(ground);
    const auto* block_sheets = any_sheets
        ? rd_ptr<const BlockSheetVec>(ground_blocks(ground) + kOffGroundBlockSheetIds)
        : nullptr;
    const bool use_cache = is_sim_owner_strict(g_sim_owner_tid);

    uint64_t epoch = 0u;
    bool has_sheets = false;
    uint32_t y_key = 0u;
    if (use_cache) {
        const uint64_t t_epoch = __atomic_load_n(&g_terrain_epoch, __ATOMIC_ACQUIRE);
        const uint64_t g_rev = rd_u64(ground + g_off_ground_terrain_revision);
        epoch = g_stencil_cache.sync_epoch(world, t_epoch, g_rev);
        has_sheets = g_stencil_cache.check_local_sheets_cached(
            epoch, any_sheets, block_sheets, blocks_x, blocks_y, bx, by);
        y_key = stencil_y_key(has_sheets, y);
        float cached = 0.0f;
        if (g_stencil_cache.lookup_wall(epoch, col, row, cell, y_key, cached))
            return cached;
    } else {
        has_sheets = any_sheets && has_local_sheets_1ring(block_sheets, blocks_x, blocks_y, bx, by);
    }

    float result = 0.0f;
    if (!has_sheets) {
        result = compute_neighbor_wall_height(
            col, row, width, height,
            [world, ground, width, blocks_x, y](uint32_t nx, uint32_t ny) -> float {
                return read_surface_height_coords<false>(world, ground, width, blocks_x, nx, ny, y);
            }
        );
    } else {
        result = compute_neighbor_wall_height(
            col, row, width, height,
            [world, ground, width, blocks_x, y](uint32_t nx, uint32_t ny) -> float {
                return read_surface_height_coords<true>(world, ground, width, blocks_x, nx, ny, y);
            }
        );
    }

    if (use_cache)
        g_stencil_cache.store_wall(epoch, col, row, cell, y_key, result);
    return result;
}

float DT_WIN_ABI hook_world_ridge_factor(
    uint8_t* world,
    const GroundCell* cell_ptr,
    uint32_t cell,
    float y
) {
    uint8_t* ground = world + g_off_world_ground;
    const uint32_t width = rd_u32(ground_dimensions(ground) + kOffGroundWidth);
    const uint32_t height = rd_u32(ground_dimensions(ground) + kOffGroundHeight);
    const uint32_t blocks_x = rd_u32(ground_dimensions(ground) + kOffGroundBlocksX);
    const uint32_t blocks_y = rd_u32(ground_dimensions(ground) + kOffGroundBlocksY);

    const FastDiv32 fd = resolve_fast_div(width);
    uint32_t row = 0u;
    uint32_t col = 0u;
    fd.divmod(cell, row, col);

    const uint32_t bx = col >> 5u;
    const uint32_t by = row >> 5u;
    const float cell_top = cell_top_height(*cell_ptr);
    const uint32_t cell_top_bits = float_to_bits(cell_top);
    const bool any_sheets = world_has_any_sheets(ground);
    const auto* block_sheets = any_sheets
        ? rd_ptr<const BlockSheetVec>(ground_blocks(ground) + kOffGroundBlockSheetIds)
        : nullptr;
    const bool use_cache = is_sim_owner_strict(g_sim_owner_tid);

    uint64_t epoch = 0u;
    bool has_sheets = false;
    uint32_t y_key = 0u;
    if (use_cache) {
        const uint64_t t_epoch = __atomic_load_n(&g_terrain_epoch, __ATOMIC_ACQUIRE);
        const uint64_t g_rev = rd_u64(ground + g_off_ground_terrain_revision);
        epoch = g_stencil_cache.sync_epoch(world, t_epoch, g_rev);
        has_sheets = g_stencil_cache.check_local_sheets_cached(
            epoch, any_sheets, block_sheets, blocks_x, blocks_y, bx, by);
        y_key = stencil_y_key(has_sheets, y);
        float cached = 0.0f;
        if (g_stencil_cache.lookup_ridge(epoch, col, row, cell, y_key, cell_top_bits, cached))
            return cached;
    } else {
        has_sheets = any_sheets && has_local_sheets_1ring(block_sheets, blocks_x, blocks_y, bx, by);
    }

    float result = 0.0f;
    if (!has_sheets) {
        result = compute_ridge_factor(
            cell_top, col, row, width, height,
            [world, ground, width, blocks_x, y](uint32_t nx, uint32_t ny) -> float {
                return read_surface_height_coords<false>(world, ground, width, blocks_x, nx, ny, y);
            }
        );
    } else {
        result = compute_ridge_factor(
            cell_top, col, row, width, height,
            [world, ground, width, blocks_x, y](uint32_t nx, uint32_t ny) -> float {
                return read_surface_height_coords<true>(world, ground, width, blocks_x, nx, ny, y);
            }
        );
    }

    if (use_cache)
        g_stencil_cache.store_ridge(epoch, col, row, cell, y_key, cell_top_bits, result);
    return result;
}

// ============================================================================
// Cached Model::findPartByName (0x350680)
// ============================================================================
int32_t DT_WIN_ABI hook_model_find_part_by_name(const uint8_t* model, const char* name) {
    const auto* parts_begin = rd_ptr<const ModelPartEntry>(model + kOffModelPartsBegin);
    const auto* parts_end = g_core_ctx.vec_size_abi
        ? (parts_begin ? (parts_begin + rd_u64(model + kOffModelPartsEnd)) : nullptr)
        : rd_ptr<const ModelPartEntry>(model + kOffModelPartsEnd);
    const bool allow_cache = is_cache_owner(g_draw_owner_tid);
    if (allow_cache && __atomic_load_n(&g_model_part_cache_reset_req, __ATOMIC_ACQUIRE) != 0u) {
        if (__atomic_exchange_n(&g_model_part_cache_reset_req, 0u, __ATOMIC_ACQ_REL) != 0u) {
            g_model_part_cache.clear_slots();
        }
    }
    return g_model_part_cache.lookup(model, parts_begin, parts_end, name, allow_cache);
}

// ============================================================================
// Save Buffer Pre-Reserve (0x33C75E -> 0x339360)
// ============================================================================
inline void prereserve_empty_vec(StdVecU8* out, size_t bytes) {
    if (!out || !g_game_new || bytes == 0u)
        return;
    if (out->begin != nullptr || out->end != nullptr || out->cap != nullptr)
        return;
    auto* mem = static_cast<uint8_t*>(g_game_new(bytes));
    if (!mem)
        return;
    out->begin = mem;
    if (g_core_ctx.vec_size_abi) {
        out->end = nullptr;
        out->cap = reinterpret_cast<uint8_t*>(bytes);
    } else {
        out->end = mem;
        out->cap = mem + bytes;
    }
}

void* DT_WIN_ABI hook_serialize_save(const uint8_t* save_data, StdVecU8* out) {
    if (save_data && out && out->begin == nullptr) {
        size_t ground_bytes = 0u;
        size_t mach_bytes = 0u;
        if (g_core_ctx.vec_size_abi) {
            ground_bytes = static_cast<size_t>(rd_u64(save_data + kOffSaveGroundEnd));
            mach_bytes = static_cast<size_t>(rd_u64(save_data + kOffSaveMachineEnd)) * 0x3E8u;
        } else {
            const uintptr_t ground_beg = *reinterpret_cast<const uintptr_t*>(save_data + kOffSaveGroundBegin);
            const uintptr_t ground_end = *reinterpret_cast<const uintptr_t*>(save_data + kOffSaveGroundEnd);
            const uintptr_t mach_beg = *reinterpret_cast<const uintptr_t*>(save_data + kOffSaveMachineBegin);
            const uintptr_t mach_end = *reinterpret_cast<const uintptr_t*>(save_data + kOffSaveMachineEnd);
            ground_bytes = (ground_end >= ground_beg) ? static_cast<size_t>(ground_end - ground_beg) : 0u;
            mach_bytes = (mach_end >= mach_beg) ? static_cast<size_t>(mach_end - mach_beg) : 0u;
        }
        prereserve_empty_vec(out, estimate_save_reserve_bytes(ground_bytes, mach_bytes));
    }
    return g_stock_serialize_save(save_data, out);
}

// ============================================================================
// ShadowEditIndex synchronization helpers for mutator hooks
// ============================================================================
inline void sync_shadow_after_write(uint8_t* ground, uint32_t cell, uint64_t before_size) {
    bump_terrain_epoch();
    if (!ground || g_flat_edit_map)
        return;
    if (!is_sim_owner_strict(g_sim_owner_tid)) {
        // Non-owner thread mutated Ground: mark overflowed without touching non-atomic index state.
        __atomic_store_n(&g_shadow_index->overflowed, 1u, __ATOMIC_RELEASE);
        return;
    }
    const uint64_t after_size = rd_u64(ground_cells(ground) + kOffGroundEditMapSize);
    if (g_shadow_index->bound_ground != ground) {
        if (before_size == 0u) {
            g_shadow_index->reset_for(ground);
        } else {
            return;
        }
    }
    if (after_size == before_size)
        return;
    if (after_size == before_size + 1u && g_shadow_index->overflowed == 0u) {
        const uint32_t width = rd_u32(ground_dimensions(ground) + kOffGroundWidth);
        const uint32_t blocks_x = rd_u32(ground_dimensions(ground) + kOffGroundBlocksX);
        if (width == 0u) {
            g_shadow_index->overflowed = 1u;
            return;
        }
        const FastDiv32 fd = resolve_fast_div(width);
        uint32_t row = 0u;
        uint32_t col = 0u;
        uint32_t block = 0u;
        uint32_t local_idx = 0u;
        fd.cell_to_block_local(cell, blocks_x, row, col, block, local_idx);
        GroundCell* ptr = find_in_stock_edit_map(ground, cell);
        if (ptr != nullptr) {
            g_shadow_index->upsert(block, local_idx, ptr);
        } else {
            g_shadow_index->overflowed = 1u;
        }
    } else {
        g_shadow_index->overflowed = 1u;
    }
}

} // namespace
} // namespace dt_core_opt

// ============================================================================
// Exact non-RIP-relative prologue trampolines & pre-hooks (extern "C")
// ============================================================================
extern "C" {

void* dt_cont_write_cell = nullptr;
__attribute__((used)) void* dt_cont_write_cell_quiet = nullptr;
__attribute__((used)) void* dt_cont_flush_block = nullptr;
__attribute__((used)) void* dt_cont_ground_init = nullptr;
__attribute__((used)) void* dt_cont_ground_dtor = nullptr;
__attribute__((used)) void* dt_cont_ground_readback = nullptr;
__attribute__((used)) void* dt_cont_world_rebuild_floor = nullptr;

// Ground::writeCell (0x7355B0, 12-byte prologue: push r15..rbx)
__attribute__((naked)) void DT_WIN_ABI dt_tramp_write_cell(
    uint8_t* ground, uint32_t cell, const dt_core_opt::GroundCell* val) {
    __asm__ __volatile__(
        "pushq %r15\n\t"
        "pushq %r14\n\t"
        "pushq %r13\n\t"
        "pushq %r12\n\t"
        "pushq %rbp\n\t"
        "pushq %rdi\n\t"
        "pushq %rsi\n\t"
        "pushq %rbx\n\t"
        "jmpq *dt_cont_write_cell(%rip)\n\t"
    );
}

// Ground::writeCellQuiet (0x73B960, 10-byte prologue: push r14..rbx)
__attribute__((naked)) void DT_WIN_ABI dt_tramp_write_cell_quiet(
    uint8_t* ground, uint32_t cell, const dt_core_opt::GroundCell* val) {
    __asm__ __volatile__(
        "pushq %r14\n\t"
        "pushq %r13\n\t"
        "pushq %r12\n\t"
        "pushq %rbp\n\t"
        "pushq %rdi\n\t"
        "pushq %rsi\n\t"
        "pushq %rbx\n\t"
        "jmpq *dt_cont_write_cell_quiet(%rip)\n\t"
    );
}

// Build 27700264 Ground::writeCell (0x8B6C00) & Ground::writeCellQuiet (0x8B7100)
// share 12-byte prologue: push r15, r14, rbp, rdi, rsi, rbx; sub $0x58, %rsp.
__attribute__((naked)) void DT_WIN_ABI dt_tramp_write_cell_27700264(
    uint8_t* ground, uint32_t cell, const dt_core_opt::GroundCell* val) {
    __asm__ __volatile__(
        "pushq %r15\n\t"
        "pushq %r14\n\t"
        "pushq %rbp\n\t"
        "pushq %rdi\n\t"
        "pushq %rsi\n\t"
        "pushq %rbx\n\t"
        "subq $0x58, %rsp\n\t"
        "jmpq *dt_cont_write_cell(%rip)\n\t"
    );
}

__attribute__((naked)) void DT_WIN_ABI dt_tramp_write_cell_quiet_27700264(
    uint8_t* ground, uint32_t cell, const dt_core_opt::GroundCell* val) {
    __asm__ __volatile__(
        "pushq %r15\n\t"
        "pushq %r14\n\t"
        "pushq %rbp\n\t"
        "pushq %rdi\n\t"
        "pushq %rsi\n\t"
        "pushq %rbx\n\t"
        "subq $0x58, %rsp\n\t"
        "jmpq *dt_cont_write_cell_quiet(%rip)\n\t"
    );
}

// Ground::flushBlock (0x734640, 12-byte prologue: push r15..rbx)
__attribute__((naked)) void DT_WIN_ABI dt_tramp_flush_block(uint8_t* ground, uint32_t block) {
    __asm__ __volatile__(
        "pushq %r15\n\t"
        "pushq %r14\n\t"
        "pushq %r13\n\t"
        "pushq %r12\n\t"
        "pushq %rbp\n\t"
        "pushq %rdi\n\t"
        "pushq %rsi\n\t"
        "pushq %rbx\n\t"
        "jmpq *dt_cont_flush_block(%rip)\n\t"
    );
}

__attribute__((used)) void DT_WIN_ABI dt_on_ground_init_pre(uint8_t* ground) {
    // Deterministically bind the authoritative sim owner thread on Ground::init so
    // parallel-for worker threads can never hijack g_sim_owner_tid, and clear g_draw_owner_tid
    // so an early setup thread cannot permanently disable ModelPartCache.
    dt_core_opt::bind_sim_owner(dt_core_opt::g_sim_owner_tid);
    __atomic_store_n(&dt_core_opt::g_draw_owner_tid, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&dt_core_opt::g_ground_div_ready_width, 0u, __ATOMIC_RELEASE);
    dt_core_opt::g_shadow_index->reset_for(ground);
    dt_core_opt::g_stencil_cache.reset();
    __atomic_store_n(&dt_core_opt::g_model_part_cache_reset_req, 1u, __ATOMIC_RELEASE);
    dt_core_opt::bump_terrain_epoch();
}

__attribute__((used)) void DT_WIN_ABI dt_on_ground_dtor_pre(uint8_t* ground) {
    if (dt_core_opt::is_sim_owner_strict(dt_core_opt::g_sim_owner_tid)) {
        if (dt_core_opt::g_shadow_index->bound_ground == ground) {
            dt_core_opt::g_shadow_index->reset_for(nullptr);
            __atomic_store_n(&dt_core_opt::g_ground_div_ready_width, 0u, __ATOMIC_RELEASE);
        }
        dt_core_opt::g_stencil_cache.reset();
    } else {
        __atomic_store_n(&dt_core_opt::g_shadow_index->overflowed, 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&dt_core_opt::g_ground_div_ready_width, 0u, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&dt_core_opt::g_model_part_cache_reset_req, 1u, __ATOMIC_RELEASE);
    dt_core_opt::bump_terrain_epoch();
}

__attribute__((used)) void DT_WIN_ABI dt_on_terrain_epoch_bump_pre(uint8_t*) {
    dt_core_opt::bump_terrain_epoch();
}

void dt_prehook_ground_init();
void dt_prehook_ground_dtor();
void dt_prehook_ground_readback();
void dt_prehook_world_rebuild_floor();

// SEH-annotated Win64 pre-hooks for Ground::init, Ground::~Ground, Ground::readbackFromGpu,
// and World::rebuildFloorHeight. Preserves all Win64 argument registers (rcx..r10, xmm0..xmm3)
// and stack args 5..12 while publishing exact .pdata/.xdata unwind info for the 0x88-byte frame.
__asm__(
    ".text\n"
    ".globl dt_prehook_ground_init\n"
    ".def dt_prehook_ground_init; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_prehook_ground_init\n"
    "dt_prehook_ground_init:\n"
    "  subq $0x88, %rsp\n"
    "  .seh_stackalloc 0x88\n"
    "  .seh_endprologue\n"
    "  movq %rcx, 0x20(%rsp)\n"
    "  movq %rdx, 0x28(%rsp)\n"
    "  movq %r8,  0x30(%rsp)\n"
    "  movq %r9,  0x38(%rsp)\n"
    "  movq %r10, 0x80(%rsp)\n"
    "  movups %xmm0, 0x40(%rsp)\n"
    "  movups %xmm1, 0x50(%rsp)\n"
    "  movups %xmm2, 0x60(%rsp)\n"
    "  movups %xmm3, 0x70(%rsp)\n"
    "  call dt_on_ground_init_pre\n"
    "  movups 0x70(%rsp), %xmm3\n"
    "  movups 0x60(%rsp), %xmm2\n"
    "  movups 0x50(%rsp), %xmm1\n"
    "  movups 0x40(%rsp), %xmm0\n"
    "  movq 0x80(%rsp), %r10\n"
    "  movq 0x38(%rsp), %r9\n"
    "  movq 0x30(%rsp), %r8\n"
    "  movq 0x28(%rsp), %rdx\n"
    "  movq 0x20(%rsp), %rcx\n"
    "  addq $0x88, %rsp\n"
    "  pushq %r15\n"
    "  pushq %r14\n"
    "  pushq %r13\n"
    "  pushq %r12\n"
    "  pushq %rbp\n"
    "  pushq %rdi\n"
    "  pushq %rsi\n"
    "  pushq %rbx\n"
    "  jmpq *dt_cont_ground_init(%rip)\n"
    ".seh_endproc\n"

    ".globl dt_prehook_ground_dtor\n"
    ".def dt_prehook_ground_dtor; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_prehook_ground_dtor\n"
    "dt_prehook_ground_dtor:\n"
    "  subq $0x88, %rsp\n"
    "  .seh_stackalloc 0x88\n"
    "  .seh_endprologue\n"
    "  movq %rcx, 0x20(%rsp)\n"
    "  movq %rdx, 0x28(%rsp)\n"
    "  movq %r8,  0x30(%rsp)\n"
    "  movq %r9,  0x38(%rsp)\n"
    "  movq %r10, 0x80(%rsp)\n"
    "  movups %xmm0, 0x40(%rsp)\n"
    "  movups %xmm1, 0x50(%rsp)\n"
    "  movups %xmm2, 0x60(%rsp)\n"
    "  movups %xmm3, 0x70(%rsp)\n"
    "  call dt_on_ground_dtor_pre\n"
    "  movups 0x70(%rsp), %xmm3\n"
    "  movups 0x60(%rsp), %xmm2\n"
    "  movups 0x50(%rsp), %xmm1\n"
    "  movups 0x40(%rsp), %xmm0\n"
    "  movq 0x80(%rsp), %r10\n"
    "  movq 0x38(%rsp), %r9\n"
    "  movq 0x30(%rsp), %r8\n"
    "  movq 0x28(%rsp), %rdx\n"
    "  movq 0x20(%rsp), %rcx\n"
    "  addq $0x88, %rsp\n"
    "  pushq %r13\n"
    "  pushq %r12\n"
    "  pushq %rbp\n"
    "  pushq %rdi\n"
    "  pushq %rsi\n"
    "  pushq %rbx\n"
    "  subq $0x28, %rsp\n"
    "  jmpq *dt_cont_ground_dtor(%rip)\n"
    ".seh_endproc\n"

    ".globl dt_prehook_ground_readback\n"
    ".def dt_prehook_ground_readback; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_prehook_ground_readback\n"
    "dt_prehook_ground_readback:\n"
    "  subq $0x88, %rsp\n"
    "  .seh_stackalloc 0x88\n"
    "  .seh_endprologue\n"
    "  movq %rcx, 0x20(%rsp)\n"
    "  movq %rdx, 0x28(%rsp)\n"
    "  movq %r8,  0x30(%rsp)\n"
    "  movq %r9,  0x38(%rsp)\n"
    "  movq %r10, 0x80(%rsp)\n"
    "  movups %xmm0, 0x40(%rsp)\n"
    "  movups %xmm1, 0x50(%rsp)\n"
    "  movups %xmm2, 0x60(%rsp)\n"
    "  movups %xmm3, 0x70(%rsp)\n"
    "  call dt_on_terrain_epoch_bump_pre\n"
    "  movups 0x70(%rsp), %xmm3\n"
    "  movups 0x60(%rsp), %xmm2\n"
    "  movups 0x50(%rsp), %xmm1\n"
    "  movups 0x40(%rsp), %xmm0\n"
    "  movq 0x80(%rsp), %r10\n"
    "  movq 0x38(%rsp), %r9\n"
    "  movq 0x30(%rsp), %r8\n"
    "  movq 0x28(%rsp), %rdx\n"
    "  movq 0x20(%rsp), %rcx\n"
    "  addq $0x88, %rsp\n"
    "  pushq %r15\n"
    "  pushq %r14\n"
    "  pushq %r13\n"
    "  pushq %r12\n"
    "  pushq %rbp\n"
    "  pushq %rdi\n"
    "  pushq %rsi\n"
    "  pushq %rbx\n"
    "  jmpq *dt_cont_ground_readback(%rip)\n"
    ".seh_endproc\n"

    ".globl dt_prehook_world_rebuild_floor\n"
    ".def dt_prehook_world_rebuild_floor; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_prehook_world_rebuild_floor\n"
    "dt_prehook_world_rebuild_floor:\n"
    "  subq $0x88, %rsp\n"
    "  .seh_stackalloc 0x88\n"
    "  .seh_endprologue\n"
    "  movq %rcx, 0x20(%rsp)\n"
    "  movq %rdx, 0x28(%rsp)\n"
    "  movq %r8,  0x30(%rsp)\n"
    "  movq %r9,  0x38(%rsp)\n"
    "  movq %r10, 0x80(%rsp)\n"
    "  movups %xmm0, 0x40(%rsp)\n"
    "  movups %xmm1, 0x50(%rsp)\n"
    "  movups %xmm2, 0x60(%rsp)\n"
    "  movups %xmm3, 0x70(%rsp)\n"
    "  call dt_on_terrain_epoch_bump_pre\n"
    "  movups 0x70(%rsp), %xmm3\n"
    "  movups 0x60(%rsp), %xmm2\n"
    "  movups 0x50(%rsp), %xmm1\n"
    "  movups 0x40(%rsp), %xmm0\n"
    "  movq 0x80(%rsp), %r10\n"
    "  movq 0x38(%rsp), %r9\n"
    "  movq 0x30(%rsp), %r8\n"
    "  movq 0x28(%rsp), %rdx\n"
    "  movq 0x20(%rsp), %rcx\n"
    "  addq $0x88, %rsp\n"
    "  pushq %r15\n"
    "  pushq %r14\n"
    "  pushq %r13\n"
    "  pushq %r12\n"
    "  pushq %rbp\n"
    "  pushq %rdi\n"
    "  pushq %rsi\n"
    "  pushq %rbx\n"
    "  jmpq *dt_cont_world_rebuild_floor(%rip)\n"
    ".seh_endproc\n"
);

} // extern "C"

namespace dt_core_opt {
namespace {

void DT_WIN_ABI hook_ground_write_cell(uint8_t* ground, uint32_t cell, const GroundCell* val) {
    if (g_flat_edit_map) {
        dt_tramp_write_cell_27700264(ground, cell, val);
        bump_terrain_epoch();
        return;
    }
    const uint64_t before_size = ground ? rd_u64(ground_cells(ground) + kOffGroundEditMapSize) : 0u;
    dt_tramp_write_cell(ground, cell, val);
    sync_shadow_after_write(ground, cell, before_size);
}

void DT_WIN_ABI hook_ground_write_cell_quiet(uint8_t* ground, uint32_t cell, const GroundCell* val) {
    if (g_flat_edit_map) {
        dt_tramp_write_cell_quiet_27700264(ground, cell, val);
        bump_terrain_epoch();
        return;
    }
    const uint64_t before_size = ground ? rd_u64(ground_cells(ground) + kOffGroundEditMapSize) : 0u;
    dt_tramp_write_cell_quiet(ground, cell, val);
    sync_shadow_after_write(ground, cell, before_size);
}

void DT_WIN_ABI hook_ground_flush_block(uint8_t* ground, uint32_t block) {
    bool had_edits = false;
    if (ground) {
        const uint32_t* edit_cnt = rd_ptr<const uint32_t>(ground_blocks(ground) + kOffGroundBlockEditCount);
        const uint32_t* water_cnt = rd_ptr<const uint32_t>(ground_blocks(ground) + kOffGroundBlockWaterEditCount);
        had_edits = (edit_cnt && edit_cnt[block] != 0u) || (water_cnt && water_cnt[block] != 0u);
    }
    dt_tramp_flush_block(ground, block);
    if (!ground)
        return;
    if (had_edits)
        bump_terrain_epoch();
    if (g_flat_edit_map)
        return;
    const uint64_t after_size = rd_u64(ground_cells(ground) + kOffGroundEditMapSize);
    if (!is_sim_owner_strict(g_sim_owner_tid)) {
        __atomic_store_n(&g_shadow_index->overflowed, 1u, __ATOMIC_RELEASE);
        return;
    }
    if (g_shadow_index->bound_ground == ground) {
        g_shadow_index->clear_block(block);
        g_shadow_index->recover_if_empty(ground, after_size);
    } else if (after_size == 0u) {
        // Reclaim shadow index cleanly after a secondary Ground rebound left the primary untracked.
        g_shadow_index->reset_for(ground);
    }
}

} // namespace

uint32_t init_cpu_sim_opt(const DtHostApi* api, const CpuFeatures& cpu) {
    (void)cpu;
    if (!api || !api->resolve_rva || !api->hook_jump || !api->hook_call)
        return DT_MOD_ERR_INVALID_ARG;

    const CpuSimProfile& p = (g_core_ctx.build == GameBuild::Build27700264) ? kCpuSim27700264
                           : (g_core_ctx.build == GameBuild::Build27634278) ? kCpuSim27634278
                           : (g_core_ctx.build == GameBuild::Build27601761) ? kCpuSim27601761
                           : (g_core_ctx.build == GameBuild::Build27535554) ? kCpuSim27535554
                           : (g_core_ctx.build == GameBuild::Build27489676) ? kCpuSim27489676
                           : (g_core_ctx.build == GameBuild::Build27427751) ? kCpuSim27427751
                           : (g_core_ctx.build == GameBuild::Build27397682) ? kCpuSim27397682
                           : (g_core_ctx.build == GameBuild::Build27366926) ? kCpuSim27366926
                           : (g_core_ctx.build == GameBuild::Build27314317) ? kCpuSim27314317
                           : (g_core_ctx.build == GameBuild::Build27290801) ? kCpuSim27290801
                           : (g_core_ctx.build == GameBuild::Build27267753) ? kCpuSim27267753
                           : (g_core_ctx.build == GameBuild::Build27184849) ? kCpuSim27184849
                                                                            : kCpuSim27140130;
    g_off_world_ground = p.off_world_ground;
    g_off_world_floor_heights = p.off_world_floor_heights;
    g_off_ground_terrain_revision = p.off_ground_terrain_revision;
    g_flat_edit_map = (g_core_ctx.build == GameBuild::Build27700264);
    g_floor_heights_indirect = (g_core_ctx.build == GameBuild::Build27700264);

    const uintptr_t base = (g_core_ctx.game_base != 0u) ? g_core_ctx.game_base : api->exe_base;
    const uint32_t img_size = (g_core_ctx.image_size != 0u) ? g_core_ctx.image_size : api->exe_image_size;

    // Bind .rdata immutable literal range for ModelPartCache (strictly fail-closed on bounds mismatch).
    const bool rdata_valid = (base != 0u) && (static_cast<uint64_t>(p.rdata_begin) + p.rdata_size <= img_size);
    const uintptr_t ro_base = rdata_valid ? (base + static_cast<uintptr_t>(p.rdata_begin)) : 0u;
    const uintptr_t ro_size = rdata_valid ? static_cast<uintptr_t>(p.rdata_size) : 0u;

    if (!g_shadow_index) {
        g_shadow_index = static_cast<ShadowEditIndex*>(
            VirtualAlloc(nullptr, sizeof(ShadowEditIndex), 0x3000u, 0x04u)
        );
        if (!g_shadow_index)
            return DT_MOD_ERR_LIMIT_REACHED;
    }

    g_shadow_index->reset_for(nullptr);
    g_stencil_cache.reset();
    g_model_part_cache.reset(ro_base, ro_size);
    __atomic_store_n(&g_ground_div_ready_width, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_terrain_epoch, 1ull, __ATOMIC_RELEASE);

    g_game_new = reinterpret_cast<GameNewFn>(api->resolve_rva(p.operator_new));

    // Common prologues are shared. Ground::readCell embeds the build-specific generation offset.
    static constexpr uint8_t kExpPush8[12] = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
        0x55u, 0x57u, 0x56u, 0x53u
    };
    static constexpr uint8_t kExpGroundTopCell[8] = {
        0x55u, 0x57u, 0x56u, 0x53u, 0x48u, 0x83u, 0xECu, 0x28u
    };
    static constexpr uint8_t kExpGroundResolveLayer[7] = {
        0x57u, 0x56u, 0x53u, 0x48u, 0x83u, 0xECu, 0x30u
    };
    static constexpr uint8_t kExpWorldReadSurfaceHeight[7] = {
        0x57u, 0x56u, 0x53u, 0x48u, 0x83u, 0xECu, 0x30u
    };
    static constexpr uint8_t kExpModelFindPart[10] = {
        0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u, 0x48u, 0x83u, 0xECu, 0x20u
    };
    static constexpr uint8_t kExpGroundWriteQuiet[10] = {
        0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u
    };
    static constexpr uint8_t kExpGroundDtor[12] = {
        0x41u, 0x55u, 0x41u, 0x54u, 0x55u, 0x57u, 0x56u, 0x53u,
        0x48u, 0x83u, 0xECu, 0x28u
    };

    uint32_t rc = DT_MOD_OK;

    // 1. Install Ground & floor mutator hooks first so shadow index and epoch stay synchronized.
    rc = api->hook_jump(
        p.ground_init, kExpPush8, sizeof(kExpPush8),
        reinterpret_cast<void*>(&dt_prehook_ground_init), &dt_cont_ground_init
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::init");
        return rc;
    }

    rc = api->hook_jump(
        p.ground_dtor, kExpGroundDtor, sizeof(kExpGroundDtor),
        reinterpret_cast<void*>(&dt_prehook_ground_dtor), &dt_cont_ground_dtor
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::~Ground");
        return rc;
    }

    static constexpr uint8_t kExpGroundWrite27700264[12] = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x55u, 0x57u, 0x56u, 0x53u,
        0x48u, 0x83u, 0xECu, 0x58u
    };
    rc = api->hook_jump(
        p.ground_write_cell,
        g_flat_edit_map ? kExpGroundWrite27700264 : kExpPush8,
        sizeof(kExpPush8),
        reinterpret_cast<void*>(&hook_ground_write_cell), &dt_cont_write_cell
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::writeCell");
        return rc;
    }

    rc = api->hook_jump(
        p.ground_write_quiet,
        g_flat_edit_map ? kExpGroundWrite27700264 : kExpGroundWriteQuiet,
        g_flat_edit_map ? sizeof(kExpGroundWrite27700264) : sizeof(kExpGroundWriteQuiet),
        reinterpret_cast<void*>(&hook_ground_write_cell_quiet), &dt_cont_write_cell_quiet
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::writeCellQuiet");
        return rc;
    }

    rc = api->hook_jump(
        p.ground_flush_block, kExpPush8, sizeof(kExpPush8),
        reinterpret_cast<void*>(&hook_ground_flush_block), &dt_cont_flush_block
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::flushBlock");
        return rc;
    }

    rc = api->hook_jump(
        p.ground_readback, kExpPush8, sizeof(kExpPush8),
        reinterpret_cast<void*>(&dt_prehook_ground_readback), &dt_cont_ground_readback
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::readbackFromGpu");
        return rc;
    }

    rc = api->hook_jump(
        p.world_rebuild_floor, kExpPush8, sizeof(kExpPush8),
        reinterpret_cast<void*>(&dt_prehook_world_rebuild_floor), &dt_cont_world_rebuild_floor
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook World::rebuildFloorHeight");
        return rc;
    }

    // 2. Install Ground FastDiv + O(1) ShadowEditIndex & layer fast paths.
    rc = api->hook_jump(
        p.ground_read_cell,
        p.exp_ground_read_cell, sizeof(p.exp_ground_read_cell),
        reinterpret_cast<void*>(&hook_ground_read_cell), nullptr
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::readCell");
        return rc;
    }

    rc = api->hook_jump(
        p.ground_top_cell, kExpGroundTopCell, sizeof(kExpGroundTopCell),
        reinterpret_cast<void*>(&hook_ground_top_cell), nullptr
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::topCell");
        return rc;
    }

    rc = api->hook_jump(
        p.ground_resolve_layer, kExpGroundResolveLayer, sizeof(kExpGroundResolveLayer),
        reinterpret_cast<void*>(&hook_ground_resolve_layer), nullptr
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::resolveLayer");
        return rc;
    }

    rc = api->hook_jump(
        p.ground_clip_sheet, p.exp_ground_clip_sheet, sizeof(p.exp_ground_clip_sheet),
        reinterpret_cast<void*>(&hook_ground_clip_sheet_height), nullptr
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Ground::clipSheetHeight");
        return rc;
    }

    rc = api->hook_jump(
        p.world_read_surface, kExpWorldReadSurfaceHeight, sizeof(kExpWorldReadSurfaceHeight),
        reinterpret_cast<void*>(&hook_world_read_surface_height), nullptr
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook World::readSurfaceHeight");
        return rc;
    }

    // 3. Install 512-slot epoch-keyed soil-stencil cache hooks.
    if (p.world_neighbor_wall != 0u) {
        rc = api->hook_jump(
            p.world_neighbor_wall, kExpPush8, sizeof(kExpPush8),
            reinterpret_cast<void*>(&hook_world_neighbor_wall_height), nullptr
        );
        if (rc != DT_MOD_OK) {
            core_warn("cpu_sim_opt: failed to hook World::neighborWallHeight");
            return rc;
        }
    }

    if (p.world_ridge_factor != 0u) {
        rc = api->hook_jump(
            p.world_ridge_factor, kExpPush8, sizeof(kExpPush8),
            reinterpret_cast<void*>(&hook_world_ridge_factor), nullptr
        );
        if (rc != DT_MOD_OK) {
            core_warn("cpu_sim_opt: failed to hook World::ridgeFactor");
            return rc;
        }
    }

    // 4. Install cached Model::findPartByName hook.
    rc = api->hook_jump(
        p.model_find_part, kExpModelFindPart, sizeof(kExpModelFindPart),
        reinterpret_cast<void*>(&hook_model_find_part_by_name), nullptr
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook Model::findPartByName");
        return rc;
    }

    // 5. Install chainable save serialization buffer pre-reserve hook.
    rc = api->hook_call(
        p.call_serialize_save,
        p.serialize_save,
        reinterpret_cast<void*>(&hook_serialize_save),
        reinterpret_cast<void**>(&g_stock_serialize_save)
    );
    if (rc != DT_MOD_OK) {
        core_warn("cpu_sim_opt: failed to hook save serializer pre-reserve");
        return rc;
    }

    if (g_core_ctx.verbose) {
        core_log(
            "cpu_sim_opt initialized (FastDiv32 + O(1) ShadowEditIndex, fused Ground layers, "
            "512-slot epoch SoilStencilCache, 128-slot ModelPartCache, save buffer pre-reserve)"
        );
    }
    return DT_MOD_OK;
}

} // namespace dt_core_opt
