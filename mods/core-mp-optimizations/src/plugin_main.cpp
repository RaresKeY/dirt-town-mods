/* Dirt Town Core & Multiplayer Optimizations — Standalone Runtime Plugin (core_mp_optimizations.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Targets non-chain CPU and multiplayer bottlenecks on Steam build 27140130:
 *   1. Pre-reserved save serialization buffer (eliminates multi-MB exponential reallocations).
 *   2. Single-allocation pre-reserved hot network packet serializers (status pkt 6 & bed pkt 8).
 *   3. Steam send-rate and send-buffer ceiling scaling (prevents 1 MB/s throttling at 8-16 players).
 *   4. 1 Hz Steam GetConnectionInfo polling cadence limiter (cuts ~98% redundant Steam IPC polls).
 *   5. Hoisted broadcast & host-relay dispatch loop (single classification per packet + optional
 *      16-bit direct-P2P relay suppression via process-local bridge when 16-Player Co-op is loaded).
 *
 * Tow-chain physics solver hooks are intentionally excluded; pair with Tow-Chain Optimization
 * (tow-optimization) as the second optimization for co-op tow chains.
 */

#include "dt_mod_api.h"
#include "core_mp_opt.h"

extern "C" {
int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; ++i)
        d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    for (size_t i = 0; i < n; ++i)
        d[i] = static_cast<uint8_t>(ch);
    return dst;
}

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);
__declspec(dllimport) uint32_t __stdcall GetCurrentProcessId();
__declspec(dllimport) void* __stdcall CreateFileMappingA(
    void* file, void* sec, uint32_t protect, uint32_t max_hi, uint32_t max_lo, const char* name);
__declspec(dllimport) void* __stdcall MapViewOfFile(
    void* mapping, uint32_t access, uint32_t off_hi, uint32_t off_lo, size_t bytes);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}
} // extern "C"

#define WIN_ABI __attribute__((ms_abi))

namespace {

constexpr char kTargetExeSha256[] =
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

// Verified Steam build 27140130 RVAs.
constexpr uint32_t kRvaOperatorNew = 0x1ACC5C0u;
constexpr uint32_t kRvaIsSteamReady = 0x11BA6A0u;
constexpr uint32_t kRvaSimHzDouble = 0x1AF2F00u;
constexpr uint32_t kRvaP2pRelayableTable = 0x1BD5E80u;

constexpr uint32_t kRvaIatSteamNetUtilsV004 = 0x272DBD8u;
constexpr uint32_t kRvaIatSetGlobalConfigInt32 = 0x272DBF0u;
constexpr uint32_t kRvaIatGetConnectionInfo = 0x272DBB0u;

constexpr uint32_t kRvaSerializeSave = 0x339360u;
constexpr uint32_t kRvaCallSerializeSave = 0x33C75Eu;

constexpr uint32_t kRvaSerializeStatusPkt6 = 0x712DF0u;
constexpr uint32_t kRvaCallStatusPkt6A = 0xB1EAB4u;
constexpr uint32_t kRvaCallStatusPkt6B = 0xB82CFBu;

constexpr uint32_t kRvaSerializeBedPkt8 = 0x70ADB0u;
constexpr uint32_t kRvaCallBedPkt8A = 0xB33692u;
constexpr uint32_t kRvaCallBedPkt8B = 0xB72813u;

constexpr uint32_t kRvaSetSteamSendRate = 0xB86820u;
constexpr uint32_t kRvaJmpSetSteamSendRate = 0xB1E120u;
constexpr uint32_t kRvaCallSetSteamSendRate = 0xB674FAu;

constexpr uint32_t kRvaSiteGetConnInfoCall = 0xB88A3Du;

constexpr uint32_t kRvaBroadcastOrRelay = 0xB210E0u;
constexpr uint32_t kRvaBroadcastAll = 0xB21690u;

// ESteamNetworkingConfigValue constants.
constexpr int32_t kSteamCfgSendBufferSize = 9;

// Stock std::vector<uint8_t> layout (MinGW libstdc++).
struct StdVecU8 {
    uint8_t* begin;
    uint8_t* end;
    uint8_t* cap;
};

using GameNewFn = void* (WIN_ABI *)(size_t);
using IsSteamReadyFn = uint8_t (WIN_ABI *)();
using SteamNetUtilsFn = void* (WIN_ABI *)();
using SetGlobalCfgInt32Fn = uint8_t (WIN_ABI *)(void*, int32_t, int32_t);
using GetConnInfoFn = uint8_t (WIN_ABI *)(void*, uint32_t, void*);

using SerializeSaveFn = void* (WIN_ABI *)(const uint8_t*, StdVecU8*);
using SerializeStatusFn = void (WIN_ABI *)(const void*, StdVecU8*);
using SerializeBedFn = void (WIN_ABI *)(const void*, StdVecU8*);
using SetSendRateFn = void (WIN_ABI *)(int32_t);

using ConnSendFn = void (WIN_ABI *)(void*, uint8_t, const uint8_t*, size_t);
using ConnIsDirectLaneFn = uint8_t (WIN_ABI *)(void*);
using ConnPendingBytesFn = int64_t (WIN_ABI *)(void*, uint8_t);

GameNewFn g_game_new = nullptr;
IsSteamReadyFn g_is_steam_ready = nullptr;
const double* g_sim_hz = nullptr;
const uint8_t* g_p2p_relayable_table = nullptr;

void* const* g_iat_steam_utils = nullptr;
void* const* g_iat_set_global_cfg_int32 = nullptr;
void* const* g_iat_get_conn_info = nullptr;

SerializeSaveFn g_stock_serialize_save = nullptr;
SerializeStatusFn g_stock_serialize_status = nullptr;
SerializeBedFn g_stock_serialize_bed = nullptr;
SetSendRateFn g_stock_set_send_rate = nullptr;

dt_core_mp_opt::ConnInfoLimiter g_conn_info_limiter{};
dt_core_mp_opt::MpBridgeState* g_bridge = nullptr;

bool str_eq(const char* a, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return false;
        ++i;
    }
    return a[i] == b[i];
}

void build_bridge_name(char (&buf)[64]) {
    constexpr char kPrefix[] = "Local\\DtMpBridge_";
    size_t pos = 0;
    for (size_t i = 0; kPrefix[i] != '\0'; ++i)
        buf[pos++] = kPrefix[i];
    uint32_t pid = GetCurrentProcessId();
    char digits[16];
    size_t n = 0;
    if (pid == 0u) {
        digits[n++] = '0';
    } else {
        while (pid != 0u && n < sizeof(digits)) {
            digits[n++] = static_cast<char>('0' + (pid % 10u));
            pid /= 10u;
        }
    }
    while (n > 0u && pos + 1u < sizeof(buf))
        buf[pos++] = digits[--n];
    buf[pos] = '\0';
}

dt_core_mp_opt::MpBridgeState* init_bridge() {
    char name[64];
    build_bridge_name(name);
    // INVALID_HANDLE_VALUE = (void*)-1, PAGE_READWRITE = 0x04, FILE_MAP_ALL_ACCESS = 0x000F001F
    void* h = CreateFileMappingA(
        reinterpret_cast<void*>(~static_cast<uintptr_t>(0u)),
        nullptr,
        0x04u,
        0u,
        sizeof(dt_core_mp_opt::MpBridgeState),
        name
    );
    if (!h)
        return nullptr;
    auto* state = static_cast<dt_core_mp_opt::MpBridgeState*>(
        MapViewOfFile(h, 0x000F001Fu, 0u, 0u, sizeof(dt_core_mp_opt::MpBridgeState))
    );
    if (!state)
        return nullptr;
    if (state->magic != dt_core_mp_opt::kBridgeMagic) {
        memset(state, 0, sizeof(*state));
        state->magic = dt_core_mp_opt::kBridgeMagic;
        state->version = dt_core_mp_opt::kBridgeVersion;
    }
    state->core_mp_opt_active = 1u;
    return state;
}

inline void prereserve_empty_vec(StdVecU8* out, size_t bytes) {
    if (!out || !g_game_new || bytes == 0u)
        return;
    if (out->begin != nullptr || out->end != nullptr || out->cap != nullptr)
        return;
    auto* mem = static_cast<uint8_t*>(g_game_new(bytes));
    if (!mem)
        return;
    out->begin = mem;
    out->end = mem;
    out->cap = mem + bytes;
}

// Hook 1: Pre-reserve save output buffer before running stock serializer.
void* WIN_ABI hook_serialize_save(const uint8_t* save_data, StdVecU8* out) {
    if (save_data && out && out->begin == nullptr) {
        const uintptr_t ground_beg = *reinterpret_cast<const uintptr_t*>(save_data + 0x3C0u);
        const uintptr_t ground_end = *reinterpret_cast<const uintptr_t*>(save_data + 0x3C8u);
        const uintptr_t mach_beg = *reinterpret_cast<const uintptr_t*>(save_data + 0x78u);
        const uintptr_t mach_end = *reinterpret_cast<const uintptr_t*>(save_data + 0x80u);
        const size_t ground_bytes = (ground_end >= ground_beg) ? static_cast<size_t>(ground_end - ground_beg) : 0u;
        const size_t mach_bytes = (mach_end >= mach_beg) ? static_cast<size_t>(mach_end - mach_beg) : 0u;
        prereserve_empty_vec(out, dt_core_mp_opt::estimate_save_reserve_bytes(ground_bytes, mach_bytes));
    }
    return g_stock_serialize_save(save_data, out);
}

// Hook 2: Pre-reserve fixed 128-byte buffer for status packet type 6 (stock = 67 bytes, 7 reallocs).
void WIN_ABI hook_serialize_status_pkt6(const void* msg, StdVecU8* out) {
    prereserve_empty_vec(out, 128u);
    g_stock_serialize_status(msg, out);
}

// Hook 3: Pre-reserve exact estimated capacity for bed-state packet type 8.
void WIN_ABI hook_serialize_bed_pkt8(const void* msg, StdVecU8* out) {
    if (msg && out && out->begin == nullptr) {
        const auto* base = static_cast<const uint8_t*>(msg);
        const uintptr_t beg = *reinterpret_cast<const uintptr_t*>(base + 0x08u);
        const uintptr_t end = *reinterpret_cast<const uintptr_t*>(base + 0x10u);
        if (end > beg) {
            constexpr size_t kBedStride = 0x88u;
            const size_t bed_count = static_cast<size_t>(end - beg) / kBedStride;
            size_t total_cells = 0u;
            const size_t scan_beds = (bed_count > 1024u) ? 1024u : bed_count;
            for (size_t i = 0; i < scan_beds; ++i) {
                const auto* bed = reinterpret_cast<const uint8_t*>(beg + i * kBedStride);
                const uintptr_t c_beg = *reinterpret_cast<const uintptr_t*>(bed + 0x08u);
                const uintptr_t c_end = *reinterpret_cast<const uintptr_t*>(bed + 0x10u);
                if (c_end > c_beg)
                    total_cells += static_cast<size_t>(c_end - c_beg) / 24u;
            }
            prereserve_empty_vec(out, dt_core_mp_opt::estimate_bed_packet_bytes(bed_count, total_cells));
        }
    }
    g_stock_serialize_bed(msg, out);
}

// Hook 4: Scale Steam send rate & raise SendBufferSize so 8-16 player sessions do not stall at 1 MB/s.
void WIN_ABI hook_set_steam_send_rate(int32_t requested_kbs) {
    uint32_t target_peers = dt_core_mp_opt::kDefaultTargetPeers;
    if (g_bridge) {
        if (g_bridge->sixteen_player_active != 0u && target_peers < 15u)
            target_peers = 15u;
        if (g_bridge->observed_peer_count > target_peers)
            target_peers = g_bridge->observed_peer_count;
    }
    const int32_t scaled_kbs = dt_core_mp_opt::compute_scaled_send_rate_kbs(requested_kbs, target_peers);
    g_stock_set_send_rate(scaled_kbs);

    if (g_is_steam_ready && g_is_steam_ready() != 0u && g_iat_steam_utils && g_iat_set_global_cfg_int32) {
        auto get_utils = reinterpret_cast<SteamNetUtilsFn>(*g_iat_steam_utils);
        auto set_cfg = reinterpret_cast<SetGlobalCfgInt32Fn>(*g_iat_set_global_cfg_int32);
        if (get_utils && set_cfg) {
            void* utils = get_utils();
            if (utils) {
                set_cfg(utils, kSteamCfgSendBufferSize, dt_core_mp_opt::kTargetSendBufferBytes);
            }
        }
    }
}

// Hook 6: Hoisted broadcast & host-relay fast path (replaces both 0xB210E0 and 0xB21690).
void broadcast_impl(uint8_t* net, const StdVecU8* packet, const uint8_t* exclude_peer) {
    if (!net || !packet || !packet->begin || packet->end <= packet->begin)
        return;

    const uint8_t* pkt_data = packet->begin;
    const size_t pkt_len = static_cast<size_t>(packet->end - packet->begin);
    const uint8_t pkt_type = pkt_data[0];

    // Hoist the global channel-enable bitmask check once before scanning peers.
    const uint64_t enabled_mask = *reinterpret_cast<const uint64_t*>(net + 0x60u);
    if (((enabled_mask >> (pkt_type & 0x3Fu)) & 1ull) == 0ull)
        return;

    auto* const* peer_beg = *reinterpret_cast<uint8_t* const* const*>(net + 0x1418u);
    auto* const* peer_end = *reinterpret_cast<uint8_t* const* const*>(net + 0x1420u);
    if (peer_beg == peer_end)
        return;

    const size_t peer_count = static_cast<size_t>(peer_end - peer_beg);
    if (g_bridge && peer_count > g_bridge->observed_peer_count)
        g_bridge->observed_peer_count = static_cast<uint32_t>(peer_count);

    const double sim_hz = g_sim_hz ? *g_sim_hz : 60.0;
    const dt_core_mp_opt::PacketMeta meta =
        dt_core_mp_opt::classify_packet(pkt_data, pkt_len, g_p2p_relayable_table, sim_hz);

    const bool is_host = (net[0x1B24u] != 0u);
    const int32_t net_tick_div = *reinterpret_cast<const int32_t*>(net + 0x1558u);
    const bool use_bridge_p2p = (g_bridge != nullptr && g_bridge->sixteen_player_active != 0u);

    uint32_t src_slot = 0xFFFFFFFFu;
    uint16_t src_mask = 0u;
    if (exclude_peer != nullptr) {
        src_slot = *reinterpret_cast<const uint32_t*>(exclude_peer + 0x08u);
        if (use_bridge_p2p && src_slot < dt_core_mp_opt::kMaxExpandedPlayers) {
            src_mask = g_bridge->peer_p2p_mask[src_slot];
        } else {
            src_mask = static_cast<uint16_t>(exclude_peer[0x69u]);
        }
    }

    uint64_t sent_count = 0u;

    for (auto* const* it = peer_beg; it != peer_end; ++it) {
        uint8_t* peer = *it;
        if (!peer || peer == exclude_peer)
            continue;

        const int32_t peer_slot_signed = *reinterpret_cast<const int32_t*>(peer + 0x08u);
        if (peer_slot_signed < 0)
            continue;
        const uint32_t peer_slot = static_cast<uint32_t>(peer_slot_signed);

        // Host relay suppression when both peers report a direct P2P link to each other.
        if (exclude_peer != nullptr && meta.p2p_relayable) {
            uint16_t dst_mask = 0u;
            if (use_bridge_p2p && peer_slot < dt_core_mp_opt::kMaxExpandedPlayers) {
                dst_mask = g_bridge->peer_p2p_mask[peer_slot];
            } else {
                dst_mask = static_cast<uint16_t>(peer[0x69u]);
            }
            if (dt_core_mp_opt::should_suppress_relay_16(true, src_slot, peer_slot, src_mask, dst_mask))
                continue;
        }

        void* conn = *reinterpret_cast<void**>(peer);
        if (!conn)
            continue;
        auto* const* vtable = *reinterpret_cast<void* const* const*>(conn);

        // Compute lane once per peer instead of twice (once in broadcast + once in send-one).
        uint8_t lane = 0u;
        if (meta.lane_class == dt_core_mp_opt::LaneClass::FixedChannel1) {
            lane = 1u;
        } else if (meta.lane_class == dt_core_mp_opt::LaneClass::DynamicDirectOrFallback) {
            auto is_direct_fn = reinterpret_cast<ConnIsDirectLaneFn>(vtable[0x40u / 8u]);
            const bool is_direct = (is_direct_fn(conn) != 0u);
            lane = dt_core_mp_opt::resolve_peer_lane(meta, is_direct);
        }

        const int32_t peer_state = *reinterpret_cast<const int32_t*>(peer + 0x90u);
        bool run_machine_rate_check = false;
        if (peer_state < 0) {
            if (!is_host) {
                if (peer[0x0Cu] != 0u || peer[0x0Du] == 0u) {
                    run_machine_rate_check = true;
                } else {
                    continue;
                }
            } else {
                if (lane != 0u)
                    continue;
                if (meta.is_machine_state) {
                    auto pending_fn = reinterpret_cast<ConnPendingBytesFn>(vtable[0x48u / 8u]);
                    const int64_t pending = pending_fn(conn, 1u);
                    const int32_t lag_score = *reinterpret_cast<const int32_t*>(peer + 0xA8u);
                    if (pending > 0x7FFF || lag_score > 99)
                        continue;
                }
            }
        } else {
            run_machine_rate_check = true;
        }

        if (run_machine_rate_check && meta.is_machine_state) {
            if (lane == 2u) {
                if (meta.has_machine_tick) {
                    const int32_t peer_div = *reinterpret_cast<const int32_t*>(peer + 0x31Cu);
                    const uint32_t stride = static_cast<uint32_t>(peer_div * net_tick_div);
                    if (stride != 0u && (meta.rounded_machine_tick % stride) != 0u)
                        continue;
                }
            } else {
                auto pending_fn = reinterpret_cast<ConnPendingBytesFn>(vtable[0x48u / 8u]);
                const int64_t pending = pending_fn(conn, 1u);
                const int32_t lag_score = *reinterpret_cast<const int32_t*>(peer + 0xA8u);
                if (pending > 0x7FFF || lag_score > 99)
                    continue;
            }
        }

        if (lane == 0u && meta.queue_drop_eligible) {
            auto pending_fn = reinterpret_cast<ConnPendingBytesFn>(vtable[0x48u / 8u]);
            const int64_t pending = pending_fn(conn, 0u);
            if (pending > 0x3FFFF)
                continue;
        }

        auto send_fn = reinterpret_cast<ConnSendFn>(vtable[0x10u / 8u]);
        send_fn(conn, lane, pkt_data, pkt_len);
        ++sent_count;
    }

    if (sent_count != 0u) {
        auto* stat_slot = reinterpret_cast<int64_t*>(net + (static_cast<size_t>(pkt_type) + 0x2E0u) * 8u);
        *stat_slot += static_cast<int64_t>(sent_count * (pkt_len + 4u));
    }
}

void WIN_ABI hook_broadcast_or_relay(uint8_t* net, const StdVecU8* packet, const uint8_t* exclude_peer) {
    broadcast_impl(net, packet, exclude_peer);
}

void WIN_ABI hook_broadcast_all(uint8_t* net, const StdVecU8* packet) {
    broadcast_impl(net, packet, nullptr);
}

} // namespace

// Hook 5: 1 Hz Steam GetConnectionInfo cadence gate (6-byte IAT call replacement at 0xB88A3D).
extern "C" {
void* dt_conn_info_continue = nullptr;

uint8_t WIN_ABI dt_conn_info_gate_cpp(void* iface, uint32_t h_conn, void* info_out) {
    if (!g_conn_info_limiter.should_poll(h_conn))
        return 0u;
    if (!g_iat_get_conn_info)
        return 0u;
    auto real_fn = reinterpret_cast<GetConnInfoFn>(*g_iat_get_conn_info);
    return real_fn ? real_fn(iface, h_conn, info_out) : 0u;
}

__attribute__((naked)) void dt_conn_info_gate_asm() {
    __asm__ __volatile__(
        "call dt_conn_info_gate_cpp\n\t"
        "jmp *dt_conn_info_continue(%rip)\n\t"
    );
}
} // extern "C"

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || api->struct_size < sizeof(DtHostApi))
        return DT_MOD_ERR_INVALID_ARG;
    if (!api->exe_sha256 || !str_eq(api->exe_sha256, kTargetExeSha256)) {
        api->log(DT_LOG_WARN, "core-mp-opt", "Unsupported Dirt Town build (requires Steam build 27140130); skipping");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_conn_info_limiter.reset();
    g_bridge = init_bridge();

    g_game_new = reinterpret_cast<GameNewFn>(api->resolve_rva(kRvaOperatorNew));
    g_is_steam_ready = reinterpret_cast<IsSteamReadyFn>(api->resolve_rva(kRvaIsSteamReady));
    g_sim_hz = static_cast<const double*>(api->resolve_rva(kRvaSimHzDouble));
    g_p2p_relayable_table = static_cast<const uint8_t*>(api->resolve_rva(kRvaP2pRelayableTable));

    g_iat_steam_utils = static_cast<void* const*>(api->resolve_rva(kRvaIatSteamNetUtilsV004));
    g_iat_set_global_cfg_int32 = static_cast<void* const*>(api->resolve_rva(kRvaIatSetGlobalConfigInt32));
    g_iat_get_conn_info = static_cast<void* const*>(api->resolve_rva(kRvaIatGetConnectionInfo));

    uint32_t rc = DT_MOD_OK;

    // 1. Pre-reserved save buffer.
    rc = api->hook_call(
        kRvaCallSerializeSave,
        kRvaSerializeSave,
        reinterpret_cast<void*>(&hook_serialize_save),
        reinterpret_cast<void**>(&g_stock_serialize_save)
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook save serializer");
        return rc;
    }

    // 2. Pre-reserved status packet 6 serializer.
    rc = api->hook_call(
        kRvaCallStatusPkt6A,
        kRvaSerializeStatusPkt6,
        reinterpret_cast<void*>(&hook_serialize_status_pkt6),
        reinterpret_cast<void**>(&g_stock_serialize_status)
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook status packet 6 serializer (site A)");
        return rc;
    }
    rc = api->hook_call(
        kRvaCallStatusPkt6B,
        kRvaSerializeStatusPkt6,
        reinterpret_cast<void*>(&hook_serialize_status_pkt6),
        nullptr
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook status packet 6 serializer (site B)");
        return rc;
    }

    // 3. Pre-reserved bed-state packet 8 serializer.
    rc = api->hook_call(
        kRvaCallBedPkt8A,
        kRvaSerializeBedPkt8,
        reinterpret_cast<void*>(&hook_serialize_bed_pkt8),
        reinterpret_cast<void**>(&g_stock_serialize_bed)
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook bed packet 8 serializer (site A)");
        return rc;
    }
    rc = api->hook_call(
        kRvaCallBedPkt8B,
        kRvaSerializeBedPkt8,
        reinterpret_cast<void*>(&hook_serialize_bed_pkt8),
        nullptr
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook bed packet 8 serializer (site B)");
        return rc;
    }

    // 4. Steam send-rate and send-buffer scaling.
    rc = api->hook_call(
        kRvaJmpSetSteamSendRate,
        kRvaSetSteamSendRate,
        reinterpret_cast<void*>(&hook_set_steam_send_rate),
        reinterpret_cast<void**>(&g_stock_set_send_rate)
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook Steam send-rate setter (tail-jmp)");
        return rc;
    }
    rc = api->hook_call(
        kRvaCallSetSteamSendRate,
        kRvaSetSteamSendRate,
        reinterpret_cast<void*>(&hook_set_steam_send_rate),
        nullptr
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook Steam send-rate setter (call)");
        return rc;
    }

    // 5. Steam GetConnectionInfo 1 Hz cadence gate (6 bytes: FF 15 6D 51 BA 01).
    static constexpr uint8_t kExpGetConnInfo[6] = {0xFFu, 0x15u, 0x6Du, 0x51u, 0xBAu, 0x01u};
    rc = api->hook_jump(
        kRvaSiteGetConnInfoCall,
        kExpGetConnInfo,
        sizeof(kExpGetConnInfo),
        reinterpret_cast<void*>(&dt_conn_info_gate_asm),
        &dt_conn_info_continue
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook Steam GetConnectionInfo cadence gate");
        return rc;
    }

    // 6. Hoisted broadcast & host-relay fast paths (12-byte verified prologues).
    static constexpr uint8_t kExpBroadcastPrologue[12] = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
        0x55u, 0x57u, 0x56u, 0x53u
    };
    rc = api->hook_jump(
        kRvaBroadcastOrRelay,
        kExpBroadcastPrologue,
        sizeof(kExpBroadcastPrologue),
        reinterpret_cast<void*>(&hook_broadcast_or_relay),
        nullptr
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook BroadcastOrRelay fast path");
        return rc;
    }
    rc = api->hook_jump(
        kRvaBroadcastAll,
        kExpBroadcastPrologue,
        sizeof(kExpBroadcastPrologue),
        reinterpret_cast<void*>(&hook_broadcast_all),
        nullptr
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "core-mp-opt", "Failed to hook BroadcastAll fast path");
        return rc;
    }

    api->log(DT_LOG_INFO, "core-mp-opt",
             "Dirt Town Core & Multiplayer Optimizations initialized (save/pkt reserve, Steam rate/buffer, 1 Hz conn poll, hoisted broadcast)");
    return DT_MOD_OK;
}
