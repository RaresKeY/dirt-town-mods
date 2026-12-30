/* Shared in-process state and clean-room contracts for Dirt Town Multiplayer
 * Optimizations & 16-Player Co-op (multiplayer_optimizations.dll).
 *
 * All three networking modules (16p cap + wire extensions, terrain sync rework,
 * ghost/machine-state/transport rework) live in one DLL and coordinate directly
 * through zero-overhead `.bss` state.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifndef DT_MP_OPT_HOST_TEST
#include "dt_mod_api.h"
#endif

#if defined(__GNUC__) || defined(__clang__)
#define DT_WIN_ABI __attribute__((ms_abi))
#else
#define DT_WIN_ABI
#endif

namespace dt_mp_opt {

constexpr char kBuild27700264Sha[] =
    "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc";
constexpr char kBuild27634278Sha[] =
    "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876";
constexpr char kBuild27601761Sha[] =
    "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6";
constexpr char kBuild27535554Sha[] =
    "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c";
constexpr char kBuild27489676Sha[] =
    "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970";
constexpr char kBuild27427751Sha[] =
    "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24";
constexpr char kBuild27397682Sha[] =
    "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef";
constexpr char kBuild27366926Sha[] =
    "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35";
constexpr char kBuild27314317Sha[] =
    "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd";
constexpr char kBuild27290801Sha[] =
    "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1";
constexpr char kBuild27267753Sha[] =
    "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
constexpr char kBuild27184849Sha[] =
    "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] =
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

enum class MpGameBuild : uint8_t {
    Build27140130 = 0,
    Build27184849 = 1,
    Build27267753 = 2,
    Build27290801 = 3,
    Build27314317 = 4,
    Build27366926 = 5,
    Build27397682 = 6,
    Build27427751 = 7,
    Build27489676 = 8,
    Build27601761 = 9,
    Build27634278 = 10,
    Build27700264 = 11,
    Build27535554 = 12,
};

constexpr uint32_t kMaxPlayers = 16u;
constexpr uint32_t kStockMaxPlayers = 8u;
constexpr uint32_t kMaxExtBeds = 512u;

// Stock-safe out-of-band extension opcodes (>= 0xE0: silently ignored by stock
// NetRecvDispatch opcode guard and replay reader with zero OOB writes or logs).
constexpr uint8_t kExtOpP2pMask16 = 0xF1u;
constexpr uint8_t kExtOpBedSeq16 = 0xF2u;
constexpr uint8_t kExtProtoVersion = 1u;
constexpr uint16_t kExtProtoMagic = 0x5444u; // "DT"

#pragma pack(push, 1)
struct ExtP2pMaskPacket {
    uint8_t op;       // kExtOpP2pMask16 (0xF1)
    uint8_t ver;      // kExtProtoVersion (1)
    uint16_t magic;   // kExtProtoMagic (0x5444)
    uint16_t mask16;  // full 16-bit direct-P2P connectivity bitmask
    uint16_t reserved;
};

struct ExtBedSeqHeader {
    uint8_t op;       // kExtOpBedSeq16 (0xF2)
    uint8_t ver;      // kExtProtoVersion (1)
    uint16_t magic;   // kExtProtoMagic (0x5444)
    uint16_t count;   // number of trailing ExtBedSeqEntry records
    uint16_t reserved;
};

struct ExtBedSeqEntry {
    uint32_t bed_index;
    uint32_t seq_hi[8]; // deposit_seq for player slots 8..15
};
#pragma pack(pop)

static_assert(sizeof(ExtP2pMaskPacket) == 8, "ExtP2pMaskPacket must be 8 bytes");
static_assert(sizeof(ExtBedSeqHeader) == 8, "ExtBedSeqHeader must be 8 bytes");
static_assert(sizeof(ExtBedSeqEntry) == 36, "ExtBedSeqEntry must be 36 bytes");

struct MpSharedState {
    uint32_t active_peer_count;
    uint32_t effective_send_rate_kbs;
    uint16_t local_p2p_mask16;
    uint16_t last_sent_p2p_mask16;
    uint16_t peer_p2p_mask16[kMaxPlayers];
    uint8_t peer_ext_p2p_capable[kMaxPlayers];
    // Cached outbound queued bytes per peer slot (populated by 1 Hz conninfo hook)
    // plus intra-tick TX accumulator cleared on each Steam RealTimeStatus refresh.
    uint32_t peer_queued_bytes[kMaxPlayers];
    uint32_t peer_reliable_queued_bytes[kMaxPlayers];
    uint32_t peer_tick_tx_bytes[kMaxPlayers];
    uint32_t peer_tick_tx_reliable_bytes[kMaxPlayers];
    // Per-peer flag: 1 once the peer has received an initial full 0xF2 snapshot (enables delta-only 0xF2).
    uint8_t peer_f2_synced[kMaxPlayers];
    // Extended bed deposit_seq for slots 8..15 (slot - 8) across up to 512 beds.
    uint32_t ext_bed_seq[kMaxExtBeds][8];
    // Per-bed dirty flags: zero_dirty forces explicit zero broadcast; delta_dirty marks changed beds.
    uint8_t ext_bed_zero_dirty[kMaxExtBeds];
    uint8_t ext_bed_delta_dirty[kMaxExtBeds];
    uint32_t ext_bed_count;
};

struct MpNetOffsets {
    size_t enabled_mask = 0x80u;
    size_t peers_begin = 0x1440u;
    size_t peers_end = 0x1448u;
    size_t tick_div = 0x1598u;
    size_t last_status_tick = 0x15F8u;
    size_t stat_slot_base = 0x1748u;
    size_t is_host = 0x1B6Cu;
    size_t peer_queue = 0x130u;
    size_t peer_terrain_set = 0x290u;
    size_t peer_backoff = 0x31Cu;
    uint8_t relay_table_size = 0x31u;
};

constexpr MpNetOffsets net_offsets_for(MpGameBuild build) {
    switch (build) {
        case MpGameBuild::Build27700264:
        case MpGameBuild::Build27634278:
        case MpGameBuild::Build27601761:
        case MpGameBuild::Build27535554:
        case MpGameBuild::Build27489676:
        case MpGameBuild::Build27427751:
        case MpGameBuild::Build27397682:
        case MpGameBuild::Build27366926:
            return {0x80u, 0x1460u, 0x1468u, 0x15B8u, 0x1618u, 0x1798u, 0x1BBCu,
                    0x140u, 0x2A0u, 0x32Cu, static_cast<uint8_t>(build == MpGameBuild::Build27366926 ? 0x35u : 0x3Au)};
        case MpGameBuild::Build27314317:
        case MpGameBuild::Build27290801:
        case MpGameBuild::Build27267753:
            return {0x80u, 0x1440u, 0x1448u, 0x1598u, 0x15F8u, 0x1778u, 0x1B9Cu};
        case MpGameBuild::Build27140130:
            return {0x60u, 0x1418u, 0x1420u, 0x1558u, 0x15B0u, 0x1700u, 0x1B24u};
        case MpGameBuild::Build27184849:
            return {};
    }
    return {};
}

#ifndef DT_MP_OPT_HOST_TEST
struct MpRuntimeContext {
    const DtHostApi* api = nullptr;
    uintptr_t game_base = 0;
    uint32_t image_size = 0;
    bool has_avx2 = false;
    bool has_f16c = false;
    bool verbose = false;
    MpGameBuild build = MpGameBuild::Build27184849;
    MpNetOffsets net_off{};
    // Build 27535554 switched engine vectors from {begin, end, cap} to {data, size, cap}.
    bool vec_size_abi = false;
};

// Build-gated engine vector accessors (supports both legacy {begin, end, cap} and
// Staging 4 27601761 {data, size, cap} layouts over the same 24-byte footprint).
inline size_t vec_byte_len(const void* vec_ptr, bool size_abi) {
    if (!vec_ptr)
        return 0u;
    const auto* raw = static_cast<const uintptr_t*>(vec_ptr);
    if (!raw[0])
        return 0u;
    if (size_abi)
        return static_cast<size_t>(raw[1]);
    return (raw[1] >= raw[0]) ? static_cast<size_t>(raw[1] - raw[0]) : 0u;
}

inline size_t vec_elem_count(const void* vec_ptr, size_t elem_size, bool size_abi) {
    if (!vec_ptr || elem_size == 0u)
        return 0u;
    const auto* raw = static_cast<const uintptr_t*>(vec_ptr);
    if (!raw[0])
        return 0u;
    if (size_abi)
        return static_cast<size_t>(raw[1]);
    return (raw[1] >= raw[0]) ? (static_cast<size_t>(raw[1] - raw[0]) / elem_size) : 0u;
}

inline uint8_t* const* peer_iter_end(const uint8_t* net, const MpNetOffsets& no, bool size_abi) {
    auto* const* beg = *reinterpret_cast<uint8_t* const* const*>(net + no.peers_begin);
    if (!size_abi)
        return *reinterpret_cast<uint8_t* const* const*>(net + no.peers_end);
    const size_t count = *reinterpret_cast<const size_t*>(net + no.peers_end);
    return beg ? (beg + count) : nullptr;
}

extern MpRuntimeContext g_mp_ctx;
extern MpSharedState g_mp_state;

inline uintptr_t game_va(uint32_t rva) {
    return g_mp_ctx.game_base + static_cast<uintptr_t>(rva);
}

inline void mp_log(const char* msg) {
    if (g_mp_ctx.api && g_mp_ctx.api->log)
        g_mp_ctx.api->log(DT_LOG_INFO, "multiplayer-optimizations", msg);
}

inline void mp_warn(const char* msg) {
    if (g_mp_ctx.api && g_mp_ctx.api->log)
        g_mp_ctx.api->log(DT_LOG_WARN, "multiplayer-optimizations", msg);
}

// Module registration entry points implemented in disjoint compilation units.
uint32_t init_mp_cap_16p(const DtHostApi* api);
uint32_t init_mp_terrain_opt(const DtHostApi* api);
uint32_t init_mp_ghost_state_opt(const DtHostApi* api, bool has_f16c);
uint32_t init_mp_chain_net_opt(const DtHostApi* api);

// Session-reset helpers invoked on map/session teardown (ClearPlayerHoldPairs(world, -1))
// and per-peer disconnect invalidation.
void reset_mp_terrain_session_caches();
void reset_mp_terrain_peer_dedup_cache();
void reset_mp_ghost_session_caches();
void reset_mp_chain_net_session_caches();
#endif

} // namespace dt_mp_opt
