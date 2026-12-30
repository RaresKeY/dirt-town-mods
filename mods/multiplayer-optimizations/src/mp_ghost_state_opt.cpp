/* Dirt Town Multiplayer Ghost, Machine-State & Transport Optimizations
 * (mp_ghost_state_opt.cpp)
 *
 * Part of multiplayer_optimizations.dll. Covers:
 *   1. Steam send-rate (4,096..16,384 KB/s) & SendBufferSize (4 MiB) scaling
 *   2. 1 Hz Steam GetConnectionInfo cadence gate + per-peer outbound queue depth caching
 *   3. Hoisted broadcast & host-relay fast path with 16-bit direct-P2P suppression,
 *      priority 0x0B ghost shedding under congestion, and pre-0x08 0xF2 emission
 *   4. Pre-reserved packet buffers (0x06 exact 64 B, 0x08, 0x04, 0x0E, 0x30)
 *   5. Zero-alloc stack-SoA 0x0B ghost grain serializer (calling stock DeflateWrapper)
 *   6. Adaptive ghost backoff (peer-count floor 1..4, ceiling 8) & ghost packet budget
 *   7. Single-pass cached-F16 0x05 machine-state serializer (with optional F16C dispatch)
 */

#include "mp_ghost_state_opt.h"
#include "mp_cap_16p.h"

extern "C" {
__declspec(dllimport) void* __stdcall GetModuleHandleA(const char*);
__declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
}

namespace {

// Verified Steam builds 27184849 & 27140130 RVAs (disjoint from terrain sync hooks).
struct MpGhostProfile {
    uint32_t operator_new;
    uint32_t operator_delete_sized;
    uint32_t is_steam_ready;
    uint32_t sim_hz_float;
    uint32_t p2p_relayable_table;
    uint32_t steam_pending_bytes_fn;
    uint32_t iat_steam_net_utils_v004;
    uint32_t iat_set_global_cfg_int32;
    uint32_t iat_get_connection_info;
    uint32_t deflate_wrapper;
    uint32_t compress_rigid_body;
    uint32_t serialize_status_pkt6;
    uint32_t call_status_pkt6_a;
    uint32_t call_status_pkt6_b;
    uint32_t serialize_bed_pkt8;
    uint32_t call_bed_pkt8_a;
    uint32_t call_bed_pkt8_b;
    uint32_t serialize_pkt04;
    uint32_t call_pkt04;
    uint32_t serialize_pkt0e;
    uint32_t call_pkt0e;
    uint32_t serialize_pkt30;
    uint32_t call_pkt30;
    uint32_t serialize_ghost_0b;
    uint32_t call_ghost_0b;
    uint32_t serialize_mach_05;
    uint32_t call_mach_05;
    uint32_t update_ghost_backoff;
    uint32_t call_update_ghost_backoff;
    uint32_t send_loose_grains;
    uint32_t call_send_loose_grains;
    uint32_t ghost_pkt_cap_cmp;
    uint32_t ghost_pkt_cap_loop;
    uint32_t set_steam_send_rate;
    uint32_t jmp_set_steam_send_rate;
    uint32_t call_set_steam_send_rate;
    uint32_t site_get_conn_info_call;
    uint32_t broadcast_or_relay;
    uint32_t broadcast_all;
    uint8_t exp_get_conn_info[6];
};

constexpr MpGhostProfile kMpGhost27700264 = {
    0x1B24CE0u, 0x1B24C80u, 0x1154F20u, 0x1B5ADA0u, 0x1BF5D60u, 0x1A3E100u,
    0x2070F08u, 0x2070F20u, 0x2070EE0u,
    0x89FB60u, 0x8A1860u,
    0x8A0B60u, 0xB3CAD1u, 0xB9E7D3u,
    0x8A3760u, 0xB487B9u, 0xB899D5u,
    0x89C720u, 0xB453B1u,
    0x8A9A30u, 0xB5668Eu,
    0x8AA450u, 0xB4B899u,
    0x8A2E20u, 0xB464C3u,
    0x8AB080u, 0xB7A49Au,
    0xB482D0u, 0xB79761u,
    0xB46130u, 0xB7A5EAu, 0xB461E7u, 0xB461AEu,
    0xBA1F70u, 0xB3BD40u, 0xB3B53Fu,
    0xBA371Au,
    0xB40DB0u, 0xB44FD0u,
    {0xFFu, 0x15u, 0xC0u, 0xD7u, 0x4Cu, 0x01u},
};

constexpr MpGhostProfile kMpGhost27634278 = {
    0x1C974D0u, 0x1C97470u, 0x1226360u, 0x1CC73A0u, 0x1D650A0u, 0x1B83680u,
    0x220FEC8u, 0x220FEE0u, 0x220FEA0u,
    0x8BEB90u, 0x8C0A20u,
    0x8BFBE0u, 0xB980C9u, 0xC03C08u,
    0x8C2940u, 0xBA8904u, 0xBEB195u,
    0x8BB3F0u, 0xB9B2B1u,
    0x8C8610u, 0xBBFB8Cu,
    0x8C8FB0u, 0xBA037Du,
    0x8C1FE0u, 0xB9C503u,
    0x8C9890u, 0xBC7BB5u,
    0xB9DF80u, 0xBC84F1u,
    0xB9C140u, 0xBC91D6u, 0xB9C22Eu, 0xB9C1F5u,
    0xC07660u, 0xB97C90u, 0xB977C3u,
    0xC09452u,
    0xB9A8F0u, 0xB9AEC0u,
    {0xFFu, 0x15u, 0x48u, 0x6Au, 0x60u, 0x01u},
};

constexpr MpGhostProfile kMpGhost27601761 = {
    0x1C73E10u, 0x1C73DB0u, 0x1203FE0u, 0x1CA23A0u, 0x1D3FF60u, 0x1B5FF80u,
    0x21E7EC8u, 0x21E7EE0u, 0x21E7EA0u,
    0x8B70D0u, 0x8B8F60u,
    0x8B8120u, 0xB91A81u, 0xBFCE9Bu,
    0x8BAE80u, 0xBA2304u, 0xBE3D75u,
    0x8B3930u, 0xB94C71u,
    0x8C0B50u, 0xBB958Cu,
    0x8C14F0u, 0xB99D4Du,
    0x8BA520u, 0xB95EC3u,
    0x8C1DD0u, 0xBC161Au,
    0xB97980u, 0xBC204Fu,
    0xB95B00u, 0xBC2CF6u, 0xB95BEEu, 0xB95BB5u,
    0xC008E0u, 0xB91650u, 0xB91183u,
    0xC026D2u,
    0xB942B0u, 0xB94880u,
    {0xFFu, 0x15u, 0xC8u, 0x57u, 0x5Eu, 0x01u},
};

constexpr MpGhostProfile kMpGhost27267753 = {
    0x1B55180u, 0x1B55120u, 0x1183910u, 0x1B7F4C0u, 0x1C49180u, 0x1A1A220u,
    0x20EDDD8u, 0x20EDDF0u, 0x20EDDB0u,
    0x7E8B00u, 0x7ED530u,
    0x7EDED0u, 0xAE2C64u, 0xB4F559u,
    0x7EA010u, 0xAF77D2u, 0xB3C8B3u,
    0x7EA770u, 0xAE5869u,
    0x7EC960u, 0xB0B78Cu,
    0x7EB550u, 0xB03B01u,
    0x7EA880u, 0xAF868Bu,
    0x7F0370u, 0xB12921u,
    0xAE8FB0u, 0xB14031u,
    0xAF81D0u, 0xB15828u, 0xAF82E2u, 0xAF82A3u,
    0xB53120u, 0xAE2840u, 0xB2DD73u,
    0xB5533Du,
    0xAE4E90u, 0xAE5440u,
    {0xFFu, 0x15u, 0x6Du, 0x8Au, 0x59u, 0x01u},
};

constexpr MpGhostProfile kMpGhost27535554 = {
    0x1CFA9F0u, 0x1CFA990u, 0x127B150u, 0x1D29720u, 0x1E0C1E0u, 0x1BEC020u,
    0x22C5EC8u, 0x22C5EE0u, 0x22C5EA0u,
    0x8DED90u, 0x8E0C20u,
    0x8DFDE0u, 0xBEB881u, 0xC5B38Bu,
    0x8E2B40u, 0xBFC484u, 0xC425F5u,
    0x8DB5F0u, 0xBEEA71u,
    0x8E8810u, 0xC1394Cu,
    0x8E91B0u, 0xBF3B4Du,
    0x8E21E0u, 0xBEFCC3u,
    0x8E9B20u, 0xC1A6FCu,
    0xBF1780u, 0xC1AF06u,
    0xBEF900u, 0xC1B9BEu, 0xBEF9EEu, 0xBEF9B5u,
    0xC5EC60u, 0xBEB460u, 0xC36173u,
    0xC60A52u,
    0xBEE0B0u, 0xBEE680u,
    {0xFFu, 0x15u, 0x48u, 0x54u, 0x66u, 0x01u},
};

constexpr MpGhostProfile kMpGhost27489676 = {
    0x1CFCE40u, 0x1CFCDE0u, 0x12E45A0u, 0x1D28720u, 0x1E0A7C0u, 0x1BBB140u,
    0x22C1EC8u, 0x22C1EE0u, 0x22C1EA0u,
    0x8E9510u, 0x8EECF0u,
    0x8F1530u, 0xC100C4u, 0xC7F119u,
    0x8EB030u, 0xC254D2u, 0xC6C2D3u,
    0x8ECF90u, 0xC12CA9u,
    0x8F2890u, 0xC3A44Cu,
    0x8EE010u, 0xC32781u,
    0x8ED0A0u, 0xC2638Bu,
    0x8EF1E0u, 0xC411C1u,
    0xC16770u, 0xC42889u,
    0xC25ED0u, 0xC43F60u, 0xC25FE2u, 0xC25FA3u,
    0xC82CE0u, 0xC0FCA0u, 0xC5CC73u,
    0xC84EFDu,
    0xC122D0u, 0xC12880u,
    {0xFFu, 0x15u, 0x9Du, 0xCFu, 0x63u, 0x01u},
};

constexpr MpGhostProfile kMpGhost27427751 = {
    0x1CE5A00u, 0x1CE59A0u, 0x12CED20u, 0x1D116E0u, 0x1DF2AA0u, 0x1BA44E0u,
    0x22A9EC8u, 0x22A9EE0u, 0x22A9EA0u,
    0x8DF390u, 0x8E4B70u,
    0x8E73B0u, 0xC05A04u, 0xC74A59u,
    0x8E0EB0u, 0xC1AE12u, 0xC61C13u,
    0x8E2E10u, 0xC085E9u,
    0x8E8710u, 0xC2FD8Cu,
    0x8E3E90u, 0xC280C1u,
    0x8E2F20u, 0xC1BCCBu,
    0x8E5060u, 0xC36B01u,
    0xC0C0B0u, 0xC381C9u,
    0xC1B810u, 0xC398A0u, 0xC1B922u, 0xC1B8E3u,
    0xC78620u, 0xC055E0u, 0xC525B3u,
    0xC7A83Du,
    0xC07C10u, 0xC081C0u,
    {0xFFu, 0x15u, 0x5Du, 0xF6u, 0x62u, 0x01u},
};

constexpr MpGhostProfile kMpGhost27397682 = {
    0x1CC2B00u, 0x1CC2AA0u, 0x12B3FA0u, 0x1CEE620u, 0x1DCE320u, 0x1B81400u,
    0x2282EC8u, 0x2282EE0u, 0x2282EA0u,
    0x8D1B50u, 0x8D7330u,
    0x8D9B70u, 0xBF6244u, 0xC65119u,
    0x8D3670u, 0xC0B652u, 0xC522D3u,
    0x8D55D0u, 0xBF8E29u,
    0x8DAED0u, 0xC205CCu,
    0x8D6650u, 0xC18901u,
    0x8D56E0u, 0xC0C50Bu,
    0x8D7820u, 0xC27341u,
    0xBFC8F0u, 0xC289F9u,
    0xC0C050u, 0xC2A0E0u, 0xC0C162u, 0xC0C123u,
    0xC68CE0u, 0xBF5E20u, 0xC42C73u,
    0xC6AEFDu,
    0xBF8450u, 0xBF8A00u,
    {0xFFu, 0x15u, 0x9Du, 0x7Fu, 0x61u, 0x01u},
};

constexpr MpGhostProfile kMpGhost27366926 = {
    0x1C0E800u, 0x1C0E7A0u, 0x122A7A0u, 0x1C395A0u, 0x1D102E0u, 0x1AD2EF0u,
    0x21BCEC8u, 0x21BCEE0u, 0x21BCEA0u,
    0x886960u, 0x88B5C0u,
    0x88CC70u, 0xB90284u, 0xBFCE89u,
    0x888080u, 0xBA46D2u, 0xBEA1D3u,
    0x8894D0u, 0xB92EA9u,
    0x88DFD0u, 0xBB94CCu,
    0x889DE0u, 0xBB1941u,
    0x8895E0u, 0xBA558Bu,
    0x88FDE0u, 0xBC0621u,
    0xB965F0u, 0xBC1D31u,
    0xBA50D0u, 0xBC3528u, 0xBA51E2u, 0xBA51A3u,
    0xC00A20u, 0xB8FE60u, 0xBDB473u,
    0xC02C3Du,
    0xB924D0u, 0xB92A80u,
    {0xFFu, 0x15u, 0x5Du, 0xA2u, 0x5Bu, 0x01u},
};

constexpr MpGhostProfile kMpGhost27314317 = {
    0x1BA5B40u, 0x1BA5AE0u, 0x11CE430u, 0x1BCF4A0u, 0x1CA04A0u, 0x1A6A620u,
    0x2145E38u, 0x2145E50u, 0x2145E10u,
    0x838A00u, 0x83D430u,
    0x83DDD0u, 0xB34A64u, 0xBA1319u,
    0x839F10u, 0xB495D2u, 0xB8E673u,
    0x83A670u, 0xB37669u,
    0x83C860u, 0xB5D58Cu,
    0x83B450u, 0xB55901u,
    0x83A780u, 0xB4A48Bu,
    0x8403C0u, 0xB64721u,
    0xB3ADB0u, 0xB65E31u,
    0xB49FD0u, 0xB67628u, 0xB4A0E2u, 0xB4A0A3u,
    0xBA4EE0u, 0xB34640u, 0xB7FB73u,
    0xBA70FDu,
    0xB36C90u, 0xB37240u,
    {0xFFu, 0x15u, 0x0Du, 0xEDu, 0x59u, 0x01u},
};

constexpr MpGhostProfile kMpGhost27290801 = {
    0x1B95D40u, 0x1B95CE0u, 0x11BFBD0u, 0x1BBF4E0u, 0x1C8D340u, 0x1A59A80u,
    0x2134E18u, 0x2134E30u, 0x2134DF0u,
    0x8218C0u, 0x8262F0u,
    0x826C90u, 0xB1CC24u, 0xB894D9u,
    0x822DD0u, 0xB31792u, 0xB76833u,
    0x823530u, 0xB1F829u,
    0x825720u, 0xB4574Cu,
    0x824310u, 0xB3DAC1u,
    0x823640u, 0xB3264Bu,
    0x829280u, 0xB4C8E1u,
    0xB22F70u, 0xB4DFF1u,
    0xB32190u, 0xB4F7E8u, 0xB322A2u, 0xB32263u,
    0xB8D0A0u, 0xB1C800u, 0xB67D33u,
    0xB8F2BDu,
    0xB1EE50u, 0xB1F400u,
    {0xFFu, 0x15u, 0x2Du, 0x5Bu, 0x5Au, 0x01u},
};

constexpr MpGhostProfile kMpGhost27184849 = {
    0x1B43C40u, 0x1B43BE0u, 0x1224290u, 0x1B6B060u, 0x1C55860u, 0x1A0A5B0u,
    0x27B8C58u, 0x27B8C70u, 0x27B8C30u,
    0x73A7C0u, 0x73E560u,
    0x741290u, 0xB5E784u, 0xBC88C9u,
    0x73B9C0u, 0xB72A52u, 0xBB5C73u,
    0x73C1E0u, 0xB617C9u,
    0x7432A0u, 0xB8730Cu,
    0x73CAF0u, 0xB7FED1u,
    0x73C380u, 0xB7390Bu,
    0x73EA50u, 0xB8E8BFu,
    0xB64ED0u, 0xB8F719u,
    0xB73450u, 0xB90B1Au, 0xB73562u, 0xB73523u,
    0xBCC4A0u, 0xB5DDE0u, 0xBA865Bu,
    0xBCE6BDu,
    0xB60DF0u, 0xB613A0u,
    {0xFFu, 0x15u, 0x6Du, 0xA5u, 0xBEu, 0x01u},
};

constexpr MpGhostProfile kMpGhost27140130 = {
    0x1ACC5C0u, 0x1ACC560u, 0x11BA6A0u, 0x1AF2F00u, 0x1BD5E80u, 0x1995090u,
    0x272DBD8u, 0x272DBF0u, 0x272DBB0u,
    0x709C10u, 0x70DBB0u,
    0x712DF0u, 0xB1EAB4u, 0xB82CFBu,
    0x70ADB0u, 0xB33692u, 0xB72813u,
    0x70C090u, 0xB21AA9u,
    0x710A40u, 0xB4768Cu,
    0x70C9B0u, 0xB403D1u,
    0x70C230u, 0xB3454Bu,
    0x70E0A0u, 0xB4E23Fu,
    0xB250B0u, 0xB4EFE7u,
    0xB34090u, 0xB4FFDBu, 0xB341A2u, 0xB34163u,
    0xB86820u, 0xB1E120u, 0xB674FAu,
    0xB88A3Du,
    0xB210E0u, 0xB21690u,
    {0xFFu, 0x15u, 0x6Du, 0x51u, 0xBAu, 0x01u},
};

// ESteamNetworkingConfigValue::k_ESteamNetworkingConfig_SendBufferSize / SendRateMin / SendRateMax
constexpr int32_t kSteamCfgSendRateMin = 10;
constexpr int32_t kSteamCfgSendRateMax = 11;
constexpr int32_t kSteamCfgScopeGlobal = 1;
constexpr int32_t kSteamCfgDataTypeInt32 = 1;
constexpr int32_t kSteamGetCfgOk = 1;
constexpr int32_t kSteamGetCfgOkInherited = 2;

// Stock std::vector<uint8_t> layout (MinGW libstdc++).
struct StdVecU8 {
    uint8_t* begin;
    uint8_t* end;
    uint8_t* cap;
};

using GameNewFn = void* (DT_WIN_ABI *)(size_t);
using GameDeleteFn = void (DT_WIN_ABI *)(void*, size_t);
using IsSteamReadyFn = uint8_t (DT_WIN_ABI *)();
using SteamNetUtilsFn = void* (DT_WIN_ABI *)();
using SetGlobalCfgInt32Fn = uint8_t (DT_WIN_ABI *)(void*, int32_t, int32_t);
using GetCfgValueFn = int32_t (DT_WIN_ABI *)(void*, int32_t, int32_t, intptr_t, int32_t*, void*, size_t*);
using GetConnInfoFn = uint8_t (DT_WIN_ABI *)(void*, uint32_t, void*);

using DeflateSpanFn = void (DT_WIN_ABI *)(StdVecU8**, const uint8_t*, size_t);
using DeflateWrapperFn = uint64_t (DT_WIN_ABI *)(StdVecU8**, StdVecU8*, const StdVecU8*);
using CompressRigidBodyFn = void (DT_WIN_ABI *)(StdVecU8**, const void*);

using SerializeVecFn = void (DT_WIN_ABI *)(const void*, StdVecU8*);
using SerializeMach05Fn = void (DT_WIN_ABI *)(const uint8_t*, StdVecU8*, int32_t);
using SendLooseGrainsFn = void (DT_WIN_ABI *)(uint8_t*, void*);
using SetSendRateFn = void (DT_WIN_ABI *)(int32_t);

using ConnSendFn = void (DT_WIN_ABI *)(void*, uint8_t, const uint8_t*, size_t);
using ConnIsDirectLaneFn = uint8_t (DT_WIN_ABI *)(void*);
using ConnPendingBytesFn = int64_t (DT_WIN_ABI *)(void*, uint8_t);

GameNewFn g_game_new = nullptr;
GameDeleteFn g_game_delete = nullptr;
IsSteamReadyFn g_is_steam_ready = nullptr;
const float* g_sim_hz = nullptr;
const uint8_t* g_p2p_relayable_table = nullptr;
void* g_steam_pending_bytes_fn = nullptr;

void* const* g_iat_steam_utils = nullptr;
void* const* g_iat_set_global_cfg_int32 = nullptr;
void* const* g_iat_get_conn_info = nullptr;
GetCfgValueFn g_steam_get_cfg_value = nullptr;
bool g_steam_get_cfg_resolved = false;

DeflateWrapperFn g_deflate_wrapper = nullptr;
DeflateSpanFn g_deflate_span = nullptr;
CompressRigidBodyFn g_compress_rigid_body = nullptr;

SerializeVecFn g_stock_serialize_status = nullptr;
SerializeVecFn g_stock_serialize_bed = nullptr;
SerializeVecFn g_stock_serialize_pkt04 = nullptr;
SerializeVecFn g_stock_serialize_pkt0e = nullptr;
SerializeVecFn g_stock_serialize_pkt30 = nullptr;
SerializeVecFn g_stock_serialize_ghost = nullptr;
SerializeMach05Fn g_stock_serialize_mach05 = nullptr;
SendLooseGrainsFn g_stock_send_loose_grains = nullptr;
SetSendRateFn g_stock_set_send_rate = nullptr;

dt_mp_opt::ConnInfoLimiter g_conn_info_limiter{};
bool g_has_f16c = false;

inline void copy_bytes_local(uint8_t* dst, const uint8_t* src, size_t n) {
    for (size_t i = 0; i < n; ++i)
        dst[i] = src[i];
}

inline size_t vec_u8_len(const StdVecU8* v) {
    if (!v || !v->begin)
        return 0u;
    if (dt_mp_opt::g_mp_ctx.vec_size_abi)
        return reinterpret_cast<size_t>(v->end);
    return (v->end >= v->begin) ? static_cast<size_t>(v->end - v->begin) : 0u;
}

inline size_t vec_u8_cap(const StdVecU8* v) {
    if (!v || !v->begin)
        return 0u;
    if (dt_mp_opt::g_mp_ctx.vec_size_abi)
        return reinterpret_cast<size_t>(v->cap);
    return (v->cap >= v->begin) ? static_cast<size_t>(v->cap - v->begin) : 0u;
}

inline void vec_u8_set_len(StdVecU8* v, size_t len) {
    if (dt_mp_opt::g_mp_ctx.vec_size_abi)
        v->end = reinterpret_cast<uint8_t*>(len);
    else
        v->end = v->begin + len;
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
    if (dt_mp_opt::g_mp_ctx.vec_size_abi) {
        out->end = nullptr;
        out->cap = reinterpret_cast<uint8_t*>(bytes);
    } else {
        out->end = mem;
        out->cap = mem + bytes;
    }
}

inline bool ensure_vec_append_capacity(StdVecU8* out, size_t add_bytes, size_t min_alloc) {
    if (!out || !g_game_new)
        return false;
    const size_t cur_len = vec_u8_len(out);
    const size_t cur_cap = vec_u8_cap(out);
    if (out->begin != nullptr && cur_len + add_bytes <= cur_cap)
        return true;

    size_t new_cap = cur_len + add_bytes;
    if (new_cap < min_alloc)
        new_cap = min_alloc;
    auto* mem = static_cast<uint8_t*>(g_game_new(new_cap));
    if (!mem)
        return false;
    if (cur_len != 0u)
        copy_bytes_local(mem, out->begin, cur_len);
    if (out->begin != nullptr && g_game_delete != nullptr)
        g_game_delete(out->begin, cur_cap);
    out->begin = mem;
    if (dt_mp_opt::g_mp_ctx.vec_size_abi) {
        out->end = reinterpret_cast<uint8_t*>(cur_len);
        out->cap = reinterpret_cast<uint8_t*>(new_cap);
    } else {
        out->end = mem + cur_len;
        out->cap = mem + new_cap;
    }
    return true;
}

// Devirtualized SteamConnection::pendingBytes(ch) reading the exact verified queue sums
// at conn + 0x138 + ch*8 and conn + 0x150 + ch*8 (verified on all supported builds).
inline int64_t read_pending_bytes(void* conn, void* const* vtable, uint8_t ch) {
    if (g_steam_pending_bytes_fn != nullptr && vtable[0x48u / 8u] == g_steam_pending_bytes_fn) {
        const auto* raw = static_cast<const uint8_t*>(conn);
        const size_t off = static_cast<size_t>(ch) * 8u;
        const int64_t a = *reinterpret_cast<const int64_t*>(raw + 0x138u + off);
        const int64_t b = *reinterpret_cast<const int64_t*>(raw + 0x150u + off);
        return a + b;
    }
    auto pending_fn = reinterpret_cast<ConnPendingBytesFn>(vtable[0x48u / 8u]);
    return pending_fn ? pending_fn(conn, ch) : 0;
}

uint32_t g_bound_hconn[dt_mp_opt::kMaxPlayers] = {};

// Refresh per-slot outbound queue cache from Steam handle binding or vtable fallback.
inline void sync_peer_queue_cache(uint32_t peer_slot, void* conn, void* const* vtable) {
    if (peer_slot >= dt_mp_opt::kMaxPlayers || !conn || !vtable)
        return;
    if (g_steam_pending_bytes_fn != nullptr && vtable[0x48u / 8u] == g_steam_pending_bytes_fn) {
        const uint32_t h_conn = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(conn) + 0x08u);
        if (h_conn != 0u && g_bound_hconn[peer_slot] == h_conn)
            return;
        g_bound_hconn[peer_slot] = h_conn;
        g_conn_info_limiter.bind_handle_to_slot(h_conn, peer_slot, &dt_mp_opt::g_mp_state);
        return;
    }
    const int64_t p0 = read_pending_bytes(conn, vtable, 0u);
    const int64_t p1 = read_pending_bytes(conn, vtable, 1u);
    const int64_t p2 = read_pending_bytes(conn, vtable, 2u);
    const uint32_t rel = static_cast<uint32_t>((p0 > 0 ? p0 : 0) + (p1 > 0 ? p1 : 0));
    const uint32_t total = rel + static_cast<uint32_t>(p2 > 0 ? p2 : 0);
    dt_mp_opt::g_mp_state.peer_reliable_queued_bytes[peer_slot] = rel;
    dt_mp_opt::g_mp_state.peer_queued_bytes[peer_slot] = total;
}

inline uint32_t count_active_peers(const uint8_t* net) {
    if (!net)
        return 0u;
    const auto& no = dt_mp_opt::g_mp_ctx.net_off;
    auto* const* beg = *reinterpret_cast<uint8_t* const* const*>(net + no.peers_begin);
    auto* const* end = dt_mp_opt::peer_iter_end(net, no, dt_mp_opt::g_mp_ctx.vec_size_abi);
    uint32_t count = 0u;
    for (auto* const* it = beg; it != end; ++it) {
        const uint8_t* peer = *it;
        if (peer && *reinterpret_cast<const int32_t*>(peer + 0x08u) >= 0)
            ++count;
    }
    return count;
}

// --- Pre-reserved packet serializer hooks ---

// Pkt 0x06 (status): exact 64-byte wire payload (0 reallocs).
void DT_WIN_ABI hook_serialize_status_pkt6(const void* msg, StdVecU8* out) {
    prereserve_empty_vec(out, dt_mp_opt::kStatusPkt6ExactBytes);
    g_stock_serialize_status(msg, out);
}

// Pkt 0x08 (bed state): pre-reserve estimated capacity before stock serializer.
void DT_WIN_ABI hook_serialize_bed_pkt8(const void* msg, StdVecU8* out) {
    if (msg && out && out->begin == nullptr) {
        const auto* base = static_cast<const uint8_t*>(msg);
        const bool size_abi = dt_mp_opt::g_mp_ctx.vec_size_abi;
        const size_t bed_count = dt_mp_opt::vec_elem_count(base + 0x08u, 0x88u, size_abi);
        if (bed_count != 0u) {
            constexpr size_t kBedStride = 0x88u;
            const uintptr_t beg = *reinterpret_cast<const uintptr_t*>(base + 0x08u);
            size_t total_cells = 0u;
            const size_t scan_beds = (bed_count > 1024u) ? 1024u : bed_count;
            for (size_t i = 0; i < scan_beds; ++i) {
                const auto* bed = reinterpret_cast<const uint8_t*>(beg + i * kBedStride);
                total_cells += dt_mp_opt::vec_elem_count(bed + 0x08u, 24u, size_abi);
            }
            prereserve_empty_vec(out, dt_mp_opt::estimate_bed_packet_bytes(bed_count, total_cells));
        }
    }
    g_stock_serialize_bed(msg, out);
}

// Pkt 0x04: exact 5 + 4*count bytes.
void DT_WIN_ABI hook_serialize_pkt04(const void* msg, StdVecU8* out) {
    if (msg && out && out->begin == nullptr) {
        const size_t count = dt_mp_opt::vec_elem_count(msg, 4u, dt_mp_opt::g_mp_ctx.vec_size_abi);
        prereserve_empty_vec(out, dt_mp_opt::estimate_pkt04_bytes(count));
    }
    g_stock_serialize_pkt04(msg, out);
}

// Pkt 0x0E (roster): entry stride 0x78 bytes.
void DT_WIN_ABI hook_serialize_pkt0e(const void* msg, StdVecU8* out) {
    if (msg && out && out->begin == nullptr) {
        const size_t entries = dt_mp_opt::vec_elem_count(msg, 0x78u, dt_mp_opt::g_mp_ctx.vec_size_abi);
        prereserve_empty_vec(out, dt_mp_opt::estimate_pkt0e_bytes(entries));
    }
    g_stock_serialize_pkt0e(msg, out);
}

// Pkt 0x30 (polyline/ribbon): 24-byte Vec3d array at msg+0x18..0x20.
void DT_WIN_ABI hook_serialize_pkt30(const void* msg, StdVecU8* out) {
    if (msg && out && out->begin == nullptr) {
        const auto* base = static_cast<const uint8_t*>(msg);
        const size_t pts = dt_mp_opt::vec_elem_count(base + 0x18u, 24u, dt_mp_opt::g_mp_ctx.vec_size_abi);
        prereserve_empty_vec(out, dt_mp_opt::estimate_pkt30_bytes(pts));
    }
    g_stock_serialize_pkt30(msg, out);
}

// --- Zero-alloc stack-SoA Ghost Grain (0x0B) serializer ---

void DT_WIN_ABI hook_serialize_ghost_0b(const void* msg_void, StdVecU8* out) {
    if (!msg_void || !out || (!g_deflate_wrapper && !g_deflate_span)) {
        if (g_stock_serialize_ghost)
            g_stock_serialize_ghost(msg_void, out);
        return;
    }

    const auto* msg = static_cast<const uint8_t*>(msg_void);
    const auto* grains_beg = *reinterpret_cast<const uint8_t* const*>(msg + 0x20u);
    const size_t grain_count = dt_mp_opt::vec_elem_count(msg + 0x20u, 8u, dt_mp_opt::g_mp_ctx.vec_size_abi);

    if (grain_count > dt_mp_opt::kGhostMaxGrainsPerPacket) {
        prereserve_empty_vec(out, dt_mp_opt::kGhostPkt0BReserveBytes);
        g_stock_serialize_ghost(msg_void, out);
        return;
    }

    // Reserve >= 2048 B once (reused across all packets in SendLooseGrains -> 0 reallocs).
    if (!ensure_vec_append_capacity(out, dt_mp_opt::kGhostPkt0BReserveBytes, dt_mp_opt::kGhostPkt0BReserveBytes)) {
        g_stock_serialize_ghost(msg_void, out);
        return;
    }

    const size_t cur_len = vec_u8_len(out);
    dt_mp_opt::write_ghost_0b_header(msg, out->begin + cur_len);
    vec_u8_set_len(out, cur_len + dt_mp_opt::kGhostHeaderWireBytes);

    uint8_t soa[dt_mp_opt::kGhostSoaMaxBytes];
    const size_t soa_len = dt_mp_opt::transpose_ghost_aos_to_soa(grains_beg, grain_count, soa);

    StdVecU8* out_ptr = out;
    if (g_deflate_span) {
        g_deflate_span(&out_ptr, soa, soa_len);
    } else {
        StdVecU8 soa_vec{soa, soa + soa_len, soa + sizeof(soa)};
        g_deflate_wrapper(&out_ptr, out, &soa_vec);
    }
}

// --- Single-pass cached-F16 Machine-State (0x05) serializer ---

void DT_WIN_ABI hook_serialize_mach_05(const uint8_t* msg, StdVecU8* out, int32_t full_precision) {
    if (!msg || !out || !g_compress_rigid_body) {
        if (g_stock_serialize_mach05)
            g_stock_serialize_mach05(msg, out, full_precision);
        return;
    }

    // Staging build 27267753 extended MachineStateMsg trailing wire fields (+0x2FC..+0x3AC);
    // pre-reserve the output vector and delegate to stock serializer for bit-exact wire framing.
    if (dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27267753
        || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27290801
        || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27314317
        || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27366926
        || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27397682
        || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27427751
        || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27489676
        || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27601761
        || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27634278
        || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27535554) {
        ensure_vec_append_capacity(out, dt_mp_opt::kMachPkt05ReserveBytes, dt_mp_opt::kMachPkt05ReserveBytes);
        if (g_stock_serialize_mach05)
            g_stock_serialize_mach05(msg, out, full_precision);
        return;
    }

    uint8_t buf[dt_mp_opt::kMachPkt05ReserveBytes];
    size_t pos = 0u;
    const bool full = (static_cast<uint8_t>(full_precision) != 0u);
    const uint32_t body_count = dt_mp_opt::mach05_write_prefix(msg, full, buf, pos);

    if (body_count != 0u) {
        if (full) {
            dt_mp_opt::append_raw_bytes(buf, pos, msg + 0x10u, static_cast<size_t>(body_count) * 0x40u);
        } else {
            StdVecU8 stack_vec{buf, buf + pos, buf + sizeof(buf)};
            StdVecU8* vec_ptr = &stack_vec;
            for (uint32_t b = 0; b < body_count; ++b) {
                if (stack_vec.begin != buf || static_cast<size_t>(stack_vec.cap - stack_vec.end) < 0x60u) {
                    if (stack_vec.begin != buf && stack_vec.begin != nullptr && g_game_delete != nullptr) {
                        g_game_delete(stack_vec.begin, static_cast<size_t>(stack_vec.cap - stack_vec.begin));
                    }
                    if (g_stock_serialize_mach05)
                        g_stock_serialize_mach05(msg, out, full_precision);
                    return;
                }
                g_compress_rigid_body(&vec_ptr, msg + 0x10u + static_cast<size_t>(b) * 0x40u);
            }
            if (stack_vec.begin != buf || stack_vec.end < buf ||
                static_cast<size_t>(stack_vec.end - buf) > sizeof(buf) - 320u) {
                if (stack_vec.begin != buf && stack_vec.begin != nullptr && g_game_delete != nullptr) {
                    g_game_delete(stack_vec.begin, static_cast<size_t>(stack_vec.cap - stack_vec.begin));
                }
                if (g_stock_serialize_mach05)
                    g_stock_serialize_mach05(msg, out, full_precision);
                return;
            }
            pos = static_cast<size_t>(stack_vec.end - buf);
        }
    }

    dt_mp_opt::mach05_write_post_bodies(msg, full, g_has_f16c, buf, pos);

    if (!ensure_vec_append_capacity(out, pos, dt_mp_opt::kMachPkt05ReserveBytes)) {
        g_stock_serialize_mach05(msg, out, full_precision);
        return;
    }
    copy_bytes_local(out->end, buf, pos);
    out->end += pos;
}

// --- TFRC-preserving Steam send-rate scaling (asymmetric SendRateMin / SendRateMax) ---

void DT_WIN_ABI hook_set_steam_send_rate(int32_t requested_kbs) {
    uint32_t target_peers = dt_mp_opt::kDefaultTargetPeers;
    if (dt_mp_opt::g_mp_state.active_peer_count > target_peers)
        target_peers = dt_mp_opt::g_mp_state.active_peer_count;

    const dt_mp_opt::SteamSendRateBounds bounds =
        dt_mp_opt::compute_steam_send_rate_bounds(requested_kbs, target_peers);
    dt_mp_opt::g_mp_state.effective_send_rate_kbs = static_cast<uint32_t>(bounds.max_kbs);

    if (!g_is_steam_ready || g_is_steam_ready() == 0u)
        return;

    if (g_iat_steam_utils && g_iat_set_global_cfg_int32) {
        auto get_utils = reinterpret_cast<SteamNetUtilsFn>(*g_iat_steam_utils);
        auto set_cfg = reinterpret_cast<SetGlobalCfgInt32Fn>(*g_iat_set_global_cfg_int32);
        if (get_utils && set_cfg) {
            void* utils = get_utils();
            if (utils) {
                // Keep SendRateMin low (256..512 KiB/s) so Valve's TFRC congestion control
                // adapts on consumer uplinks & SDR relays while SendRateMax scales up to 16 MiB/s.
                set_cfg(utils, kSteamCfgSendRateMin, bounds.min_kbs * 1024);
                set_cfg(utils, kSteamCfgSendRateMax, bounds.max_kbs * 1024);

                // Floor-clamp global SendBufferSize (option 9) to >= 4 MiB without ever shrinking
                // larger values (such as stock 128 MiB buffers).
                if (!g_steam_get_cfg_resolved) {
                    g_steam_get_cfg_resolved = true;
                    void* steam_mod = GetModuleHandleA("steam_api64.dll");
                    if (steam_mod) {
                        g_steam_get_cfg_value = reinterpret_cast<GetCfgValueFn>(
                            GetProcAddress(steam_mod, "SteamAPI_ISteamNetworkingUtils_GetConfigValue")
                        );
                    }
                }
                bool apply_buf_floor = true;
                int32_t desired_buf = dt_mp_opt::kMinSteamSendBufferBytes;
                if (g_steam_get_cfg_value) {
                    int32_t dtype = 0;
                    int32_t cur_buf = 0;
                    size_t cb = sizeof(cur_buf);
                    const int32_t qrc = g_steam_get_cfg_value(
                        utils,
                        dt_mp_opt::kSteamCfgSendBufferSize,
                        kSteamCfgScopeGlobal,
                        0,
                        &dtype,
                        &cur_buf,
                        &cb
                    );
                    if ((qrc == kSteamGetCfgOk || qrc == kSteamGetCfgOkInherited) &&
                        dtype == kSteamCfgDataTypeInt32 && cb == sizeof(cur_buf)) {
                        desired_buf = dt_mp_opt::clamp_steam_send_buffer_bytes(cur_buf);
                        apply_buf_floor = (desired_buf > cur_buf);
                    }
                }
                if (apply_buf_floor)
                    set_cfg(utils, dt_mp_opt::kSteamCfgSendBufferSize, desired_buf);
                return;
            }
        }
    }

    if (g_stock_set_send_rate)
        g_stock_set_send_rate(bounds.max_kbs);
}

// --- Adaptive ghost backoff & ghost packet budget ---

void DT_WIN_ABI hook_update_ghost_backoff(uint8_t* net) {
    if (!net)
        return;
    const auto& no = dt_mp_opt::g_mp_ctx.net_off;
    auto* const* beg = *reinterpret_cast<uint8_t* const* const*>(net + no.peers_begin);
    auto* const* end = dt_mp_opt::peer_iter_end(net, no, dt_mp_opt::g_mp_ctx.vec_size_abi);

    const uint32_t active_peers = count_active_peers(net);
    dt_mp_opt::g_mp_state.active_peer_count = active_peers;

    for (auto* const* it = beg; it != end; ++it) {
        uint8_t* peer = *it;
        if (!peer)
            continue;
        const int32_t slot_s = *reinterpret_cast<const int32_t*>(peer + 0x08u);
        if (slot_s < 0)
            continue;
        const uint32_t slot = static_cast<uint32_t>(slot_s);
        void* conn = *reinterpret_cast<void**>(peer);
        if (!conn)
            continue;
        auto* const* vtable = *reinterpret_cast<void* const* const*>(conn);
        if (!vtable)
            continue;

        sync_peer_queue_cache(slot, conn, vtable);

        auto is_direct_fn = reinterpret_cast<ConnIsDirectLaneFn>(vtable[0x40u / 8u]);
        if (!is_direct_fn || is_direct_fn(conn) == 0u)
            continue;

        const int32_t lag_ms = *reinterpret_cast<const int32_t*>(peer + 0xA8u);
        const int32_t cur_backoff = *reinterpret_cast<const int32_t*>(peer + dt_mp_opt::g_mp_ctx.net_off.peer_backoff);
        const uint32_t queued = (slot < dt_mp_opt::kMaxPlayers)
                              ? dt_mp_opt::g_mp_state.peer_queued_bytes[slot]
                              : 0u;
        const int32_t next = dt_mp_opt::next_ghost_backoff(cur_backoff, active_peers, lag_ms, queued);
        *reinterpret_cast<int32_t*>(peer + dt_mp_opt::g_mp_ctx.net_off.peer_backoff) = next;
    }
}

// --- Hoisted broadcast & host-relay fast path (0xB210E0 & 0xB21690) ---

void broadcast_impl(uint8_t* net, const StdVecU8* packet, const uint8_t* exclude_peer) {
    const size_t pkt_len = vec_u8_len(packet);
    if (!net || !packet || !packet->begin || pkt_len == 0u)
        return;

    const uint8_t* pkt_data = packet->begin;
    const uint8_t pkt_type = pkt_data[0];

    // Hoist global channel-enable bitmask check once before scanning peers.
    const auto& no = dt_mp_opt::g_mp_ctx.net_off;
    const uint64_t enabled_mask = *reinterpret_cast<const uint64_t*>(net + no.enabled_mask);
    if (((enabled_mask >> (pkt_type & 0x3Fu)) & 1ull) == 0ull)
        return;

    auto* const* peer_beg = *reinterpret_cast<uint8_t* const* const*>(net + no.peers_begin);
    auto* const* peer_end = dt_mp_opt::peer_iter_end(net, no, dt_mp_opt::g_mp_ctx.vec_size_abi);
    if (peer_beg == peer_end) {
        dt_mp_opt::g_mp_state.active_peer_count = 0u;
        return;
    }

    const bool is_host = (net[no.is_host] != 0u);

    // Emit 0xF2 extended bed deposit_seq[8..15] on channel 0 reliable ordered immediately BEFORE host pkt 0x08 sends.
    if (is_host && pkt_type == 0x08u)
        dt_mp_opt::emit_ext_bed_seq_f2(net, exclude_peer);

    const double sim_hz = g_sim_hz ? static_cast<double>(*g_sim_hz) : 60.0;
    const dt_mp_opt::PacketMeta meta =
        dt_mp_opt::classify_packet(pkt_data, pkt_len, g_p2p_relayable_table, sim_hz,
                                   dt_mp_opt::g_mp_ctx.net_off.relay_table_size);

    const int32_t net_tick_div = *reinterpret_cast<const int32_t*>(net + no.tick_div);

    uint32_t src_slot = 0xFFFFFFFFu;
    uint16_t src_mask = 0u;
    if (exclude_peer != nullptr) {
        src_slot = *reinterpret_cast<const uint32_t*>(exclude_peer + 0x08u);
        if (src_slot < dt_mp_opt::kMaxPlayers) {
            src_mask = dt_mp_opt::g_mp_state.peer_p2p_mask16[src_slot];
            if (dt_mp_opt::g_mp_state.peer_ext_p2p_capable[src_slot] == 0u)
                src_mask = static_cast<uint16_t>(exclude_peer[0x69u]);
        } else {
            src_mask = static_cast<uint16_t>(exclude_peer[0x69u]);
        }
    }

    uint32_t active_peers = 0u;
    uint64_t sent_count = 0u;

    for (auto* const* it = peer_beg; it != peer_end; ++it) {
        uint8_t* peer = *it;
        if (!peer)
            continue;
        const int32_t peer_slot_signed = *reinterpret_cast<const int32_t*>(peer + 0x08u);
        if (peer_slot_signed < 0)
            continue;
        ++active_peers;
        if (peer == exclude_peer)
            continue;

        const uint32_t peer_slot = static_cast<uint32_t>(peer_slot_signed);

        // True 16-bit symmetric direct-P2P host-relay suppression.
        if (exclude_peer != nullptr && meta.p2p_relayable) {
            uint16_t dst_mask = 0u;
            if (peer_slot < dt_mp_opt::kMaxPlayers) {
                dst_mask = dt_mp_opt::g_mp_state.peer_p2p_mask16[peer_slot];
                if (dt_mp_opt::g_mp_state.peer_ext_p2p_capable[peer_slot] == 0u)
                    dst_mask = static_cast<uint16_t>(peer[0x69u]);
            } else {
                dst_mask = static_cast<uint16_t>(peer[0x69u]);
            }
            if (dt_mp_opt::should_suppress_relay_16(true, src_slot, peer_slot, src_mask, dst_mask))
                continue;
        }

        void* conn = *reinterpret_cast<void**>(peer);
        if (!conn)
            continue;
        auto* const* vtable = *reinterpret_cast<void* const* const*>(conn);
        if (!vtable)
            continue;

        sync_peer_queue_cache(peer_slot, conn, vtable);

        // Priority shedding: drop ONLY 0x0B ghost batches for congested peers; never drop critical packets.
        // Combines last Steam RealTimeStatus sample with intra-tick TX accumulator to prevent 1-tick overshoot.
        if (peer_slot < dt_mp_opt::kMaxPlayers) {
            const uint32_t eff_total = dt_mp_opt::effective_peer_queued_bytes(
                dt_mp_opt::g_mp_state.peer_queued_bytes[peer_slot],
                dt_mp_opt::g_mp_state.peer_tick_tx_bytes[peer_slot]
            );
            const uint32_t eff_rel = dt_mp_opt::effective_peer_queued_bytes(
                dt_mp_opt::g_mp_state.peer_reliable_queued_bytes[peer_slot],
                dt_mp_opt::g_mp_state.peer_tick_tx_reliable_bytes[peer_slot]
            );
            if (dt_mp_opt::should_shed_packet(pkt_type, eff_total, eff_rel))
                continue;
        }

        uint8_t lane = 0u;
        if (meta.lane_class == dt_mp_opt::LaneClass::FixedChannel1) {
            lane = 1u;
        } else if (meta.lane_class == dt_mp_opt::LaneClass::DynamicDirectOrFallback) {
            auto is_direct_fn = reinterpret_cast<ConnIsDirectLaneFn>(vtable[0x40u / 8u]);
            const bool is_direct = (is_direct_fn != nullptr && is_direct_fn(conn) != 0u);
            lane = dt_mp_opt::resolve_peer_lane(meta, is_direct);
        }

        const int32_t peer_state = *reinterpret_cast<const int32_t*>(peer + 0x90u);
        bool run_ghost_rate_check = false;
        if (peer_state < 0) {
            if (!is_host) {
                if (peer[0x0Cu] != 0u || peer[0x0Du] == 0u) {
                    run_ghost_rate_check = true;
                } else {
                    continue;
                }
            } else {
                if (lane != 0u)
                    continue;
                if (meta.is_ghost_batch) {
                    const int64_t pending = read_pending_bytes(conn, vtable, 1u);
                    const int32_t lag_score = *reinterpret_cast<const int32_t*>(peer + 0xA8u);
                    if (pending > 0x7FFF || lag_score > 99)
                        continue;
                }
            }
        } else {
            run_ghost_rate_check = true;
        }

        if (run_ghost_rate_check && meta.is_ghost_batch) {
            if (lane == 2u) {
                if (meta.has_ghost_tick) {
                    const int32_t peer_div = *reinterpret_cast<const int32_t*>(peer + dt_mp_opt::g_mp_ctx.net_off.peer_backoff);
                    const uint32_t stride = static_cast<uint32_t>(peer_div * net_tick_div);
                    if (stride != 0u && (meta.rounded_ghost_tick % stride) != 0u)
                        continue;
                }
            } else {
                const int64_t pending = read_pending_bytes(conn, vtable, 1u);
                const int32_t lag_score = *reinterpret_cast<const int32_t*>(peer + 0xA8u);
                if (pending > 0x7FFF || lag_score > 99)
                    continue;
            }
        }

        if (lane == 0u && meta.queue_drop_eligible) {
            const int64_t pending = read_pending_bytes(conn, vtable, 0u);
            if (pending > 0x3FFFF)
                continue;
        }

        auto send_fn = reinterpret_cast<ConnSendFn>(vtable[0x10u / 8u]);
        if (!send_fn)
            continue;
        send_fn(conn, lane, pkt_data, pkt_len);
        dt_mp_opt::record_peer_tick_tx(dt_mp_opt::g_mp_state, peer_slot, lane, pkt_len);
        ++sent_count;
    }

    dt_mp_opt::g_mp_state.active_peer_count = active_peers;

    if (sent_count != 0u && (no.stat_slot_base + static_cast<size_t>(pkt_type) * 8u + 8u) <= no.is_host) {
        auto* stat_slot = reinterpret_cast<int64_t*>(
            net + no.stat_slot_base + static_cast<size_t>(pkt_type) * 8u
        );
        *stat_slot += static_cast<int64_t>(sent_count * (pkt_len + 4u));
    }
}

void DT_WIN_ABI hook_broadcast_or_relay(uint8_t* net, const StdVecU8* packet, const uint8_t* exclude_peer) {
    broadcast_impl(net, packet, exclude_peer);
}

void DT_WIN_ABI hook_broadcast_all(uint8_t* net, const StdVecU8* packet) {
    broadcast_impl(net, packet, nullptr);
}

} // namespace

// x86-64 trampolines for GetConnectionInfo cadence gate (SEH-annotated) & adaptive ghost packet cap.
extern "C" {
__attribute__((used)) void* dt_gso_conn_info_continue = nullptr;
uint64_t dt_gso_ghost_pkt_cap = 32u;
void* dt_gso_ghost_cap_loop = nullptr;
void* dt_gso_ghost_cap_done = nullptr;

__attribute__((used)) uint8_t DT_WIN_ABI dt_gso_conn_info_gate_cpp(
    void* iface,
    uint32_t h_conn,
    void* info_out,
    const uint8_t* rt_status
) {
    // Capture m_cbPendingUnreliable (+0x24) & m_cbPendingReliable (+0x28) from the just-polled
    // SteamNetConnectionRealTimeStatus_t on caller's stack (0 extra Steam IPC calls).
    if (rt_status) {
        const int32_t pend_unrel = *reinterpret_cast<const int32_t*>(rt_status + 0x24u);
        const int32_t pend_rel = *reinterpret_cast<const int32_t*>(rt_status + 0x28u);
        const uint32_t rel = (pend_rel > 0) ? static_cast<uint32_t>(pend_rel) : 0u;
        const uint32_t unrel = (pend_unrel > 0) ? static_cast<uint32_t>(pend_unrel) : 0u;
        g_conn_info_limiter.record_queue_depth(h_conn, rel + unrel, rel, &dt_mp_opt::g_mp_state);
    }

    if (!g_conn_info_limiter.should_poll(h_conn))
        return 0u;
    if (!g_iat_get_conn_info)
        return 0u;
    auto real_fn = reinterpret_cast<GetConnInfoFn>(*g_iat_get_conn_info);
    return real_fn ? real_fn(iface, h_conn, info_out) : 0u;
}

void dt_gso_conn_info_gate_asm();
void dt_gso_conn_info_gate_27601761_asm();

// Replaces 6-byte IAT call at 0xB88A3D (allocates private 32-byte Win64 shadow space; 0xC0(%rsp) = pre-sub 0xA0(%rsp) = rt_status).
__asm__(
    ".text\n"
    ".globl dt_gso_conn_info_gate_asm\n"
    ".def dt_gso_conn_info_gate_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_gso_conn_info_gate_asm\n"
    "dt_gso_conn_info_gate_asm:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  leaq 0xc0(%rsp), %r9\n"
    "  call dt_gso_conn_info_gate_cpp\n"
    "  addq $0x20, %rsp\n"
    "  jmp *dt_gso_conn_info_continue(%rip)\n"
    ".seh_endproc\n"

    // Build 27601761 places rt_status at pre-sub 0x70(%rsp) (0x90(%rsp) after shadow space).
    ".globl dt_gso_conn_info_gate_27601761_asm\n"
    ".def dt_gso_conn_info_gate_27601761_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_gso_conn_info_gate_27601761_asm\n"
    "dt_gso_conn_info_gate_27601761_asm:\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  leaq 0x90(%rsp), %r9\n"
    "  call dt_gso_conn_info_gate_cpp\n"
    "  addq $0x20, %rsp\n"
    "  jmp *dt_gso_conn_info_continue(%rip)\n"
    ".seh_endproc\n"
);

// Replaces 6-byte `cmpq $0x20, %rax; jbe 0xB34163` at 0xB341A2 inside SendLooseGrains.
__attribute__((naked)) void dt_gso_ghost_pkt_cap_asm() {
    __asm__ __volatile__(
        "cmpq dt_gso_ghost_pkt_cap(%%rip), %%rax\n\t"
        "jbe 1f\n\t"
        "jmp *dt_gso_ghost_cap_done(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_gso_ghost_cap_loop(%%rip)\n\t"
        ::: "memory"
    );
}

} // extern "C"

namespace {

void DT_WIN_ABI hook_send_loose_grains(uint8_t* net, void* world) {
    const uint32_t active_peers = count_active_peers(net);
    dt_mp_opt::g_mp_state.active_peer_count = active_peers;
    dt_gso_ghost_pkt_cap = static_cast<uint64_t>(dt_mp_opt::max_ghost_pkts(active_peers));
    g_stock_send_loose_grains(net, world);
}

} // namespace

namespace dt_mp_opt {

#define DT_GSO_CHECK_OK(expr, label)                                                  \
    do {                                                                              \
        const uint32_t _rc = (expr);                                                  \
        if (_rc != DT_MOD_OK) {                                                       \
            if (api && api->log)                                                      \
                api->log(DT_LOG_ERROR, "mp-ghost-opt", "Patch/hook failed: " label);  \
            return _rc;                                                               \
        }                                                                             \
    } while (0)

void reset_mp_ghost_session_caches() {
    g_conn_info_limiter.reset();
    for (uint32_t i = 0u; i < dt_mp_opt::kMaxPlayers; ++i)
        g_bound_hconn[i] = 0u;
    dt_gso_ghost_pkt_cap = 32u;
}

uint32_t init_mp_ghost_state_opt(const DtHostApi* api, bool has_f16c) {
    if (!api)
        return DT_MOD_ERR_INVALID_ARG;

    const MpGhostProfile& p = (g_mp_ctx.build == MpGameBuild::Build27700264) ? kMpGhost27700264
                            : (g_mp_ctx.build == MpGameBuild::Build27634278) ? kMpGhost27634278
                            : (g_mp_ctx.build == MpGameBuild::Build27601761) ? kMpGhost27601761
                            : (g_mp_ctx.build == MpGameBuild::Build27535554) ? kMpGhost27535554
                            : (g_mp_ctx.build == MpGameBuild::Build27489676) ? kMpGhost27489676
                            : (g_mp_ctx.build == MpGameBuild::Build27427751) ? kMpGhost27427751
                            : (g_mp_ctx.build == MpGameBuild::Build27397682) ? kMpGhost27397682
                            : (g_mp_ctx.build == MpGameBuild::Build27366926) ? kMpGhost27366926
                            : (g_mp_ctx.build == MpGameBuild::Build27314317) ? kMpGhost27314317
                            : (g_mp_ctx.build == MpGameBuild::Build27290801) ? kMpGhost27290801
                            : (g_mp_ctx.build == MpGameBuild::Build27267753) ? kMpGhost27267753
                            : (g_mp_ctx.build == MpGameBuild::Build27184849) ? kMpGhost27184849
                                                                             : kMpGhost27140130;

    g_has_f16c = has_f16c;
    g_conn_info_limiter.reset();
    dt_gso_ghost_pkt_cap = 32u;

    g_game_new = reinterpret_cast<GameNewFn>(api->resolve_rva(p.operator_new));
    g_game_delete = reinterpret_cast<GameDeleteFn>(api->resolve_rva(p.operator_delete_sized));
    g_is_steam_ready = reinterpret_cast<IsSteamReadyFn>(api->resolve_rva(p.is_steam_ready));
    g_sim_hz = static_cast<const float*>(api->resolve_rva(p.sim_hz_float));
    g_p2p_relayable_table = static_cast<const uint8_t*>(api->resolve_rva(p.p2p_relayable_table));
    g_steam_pending_bytes_fn = api->resolve_rva(p.steam_pending_bytes_fn);

    g_iat_steam_utils = static_cast<void* const*>(api->resolve_rva(p.iat_steam_net_utils_v004));
    g_iat_set_global_cfg_int32 = static_cast<void* const*>(api->resolve_rva(p.iat_set_global_cfg_int32));
    g_iat_get_conn_info = static_cast<void* const*>(api->resolve_rva(p.iat_get_connection_info));

    // Public 27366926, Staging 3, and Staging 4 pass a byte span in RDX/R8, replacing the two vector arguments.
    const bool uses_span = g_mp_ctx.build == MpGameBuild::Build27366926
                        || g_mp_ctx.build == MpGameBuild::Build27397682
                        || g_mp_ctx.build == MpGameBuild::Build27427751
                        || g_mp_ctx.build == MpGameBuild::Build27489676
                        || g_mp_ctx.build == MpGameBuild::Build27601761
                        || g_mp_ctx.build == MpGameBuild::Build27634278
                        || g_mp_ctx.build == MpGameBuild::Build27535554;
    void* deflater = api->resolve_rva(p.deflate_wrapper);
    g_deflate_span = uses_span ? reinterpret_cast<DeflateSpanFn>(deflater) : nullptr;
    g_deflate_wrapper = uses_span ? nullptr : reinterpret_cast<DeflateWrapperFn>(deflater);
    g_compress_rigid_body = reinterpret_cast<CompressRigidBodyFn>(api->resolve_rva(p.compress_rigid_body));
    dt_gso_ghost_cap_loop = api->resolve_rva(p.ghost_pkt_cap_loop);

    // 1. Steam send-rate & SendBufferSize scaling.
    DT_GSO_CHECK_OK(api->hook_call(
        p.jmp_set_steam_send_rate, p.set_steam_send_rate,
        reinterpret_cast<void*>(&hook_set_steam_send_rate),
        reinterpret_cast<void**>(&g_stock_set_send_rate)), "set_send_rate_jmp");
    DT_GSO_CHECK_OK(api->hook_call(
        p.call_set_steam_send_rate, p.set_steam_send_rate,
        reinterpret_cast<void*>(&hook_set_steam_send_rate), nullptr), "set_send_rate_call");

    // 2. 1 Hz Steam GetConnectionInfo cadence gate + outbound queue caching (6 bytes).
    DT_GSO_CHECK_OK(api->hook_jump(
        p.site_get_conn_info_call, p.exp_get_conn_info, sizeof(p.exp_get_conn_info),
        reinterpret_cast<void*>((g_mp_ctx.build == MpGameBuild::Build27601761
                                 || g_mp_ctx.build == MpGameBuild::Build27634278
                                 || g_mp_ctx.build == MpGameBuild::Build27535554)
            ? &dt_gso_conn_info_gate_27601761_asm
            : &dt_gso_conn_info_gate_asm),
        &dt_gso_conn_info_continue), "get_conn_info_gate");

    // 3. Hoisted broadcast & host-relay fast paths (12-byte verified prologues).
    static constexpr uint8_t kExpBroadcastPrologue[12] = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
        0x55u, 0x57u, 0x56u, 0x53u
    };
    DT_GSO_CHECK_OK(api->hook_jump(
        p.broadcast_or_relay, kExpBroadcastPrologue, sizeof(kExpBroadcastPrologue),
        reinterpret_cast<void*>(&hook_broadcast_or_relay), nullptr), "broadcast_or_relay");
    DT_GSO_CHECK_OK(api->hook_jump(
        p.broadcast_all, kExpBroadcastPrologue, sizeof(kExpBroadcastPrologue),
        reinterpret_cast<void*>(&hook_broadcast_all), nullptr), "broadcast_all");

    // 4. Pre-reserved packet buffers (0x06, 0x08, 0x04, 0x0E, 0x30).
    DT_GSO_CHECK_OK(api->hook_call(
        p.call_status_pkt6_a, p.serialize_status_pkt6,
        reinterpret_cast<void*>(&hook_serialize_status_pkt6),
        reinterpret_cast<void**>(&g_stock_serialize_status)), "status_pkt6_a");
    DT_GSO_CHECK_OK(api->hook_call(
        p.call_status_pkt6_b, p.serialize_status_pkt6,
        reinterpret_cast<void*>(&hook_serialize_status_pkt6), nullptr), "status_pkt6_b");

    DT_GSO_CHECK_OK(api->hook_call(
        p.call_bed_pkt8_a, p.serialize_bed_pkt8,
        reinterpret_cast<void*>(&hook_serialize_bed_pkt8),
        reinterpret_cast<void**>(&g_stock_serialize_bed)), "bed_pkt8_a");
    DT_GSO_CHECK_OK(api->hook_call(
        p.call_bed_pkt8_b, p.serialize_bed_pkt8,
        reinterpret_cast<void*>(&hook_serialize_bed_pkt8), nullptr), "bed_pkt8_b");

    DT_GSO_CHECK_OK(api->hook_call(
        p.call_pkt04, p.serialize_pkt04,
        reinterpret_cast<void*>(&hook_serialize_pkt04),
        reinterpret_cast<void**>(&g_stock_serialize_pkt04)), "pkt04");

    DT_GSO_CHECK_OK(api->hook_call(
        p.call_pkt0e, p.serialize_pkt0e,
        reinterpret_cast<void*>(&hook_serialize_pkt0e),
        reinterpret_cast<void**>(&g_stock_serialize_pkt0e)), "pkt0e");

    DT_GSO_CHECK_OK(api->hook_call(
        p.call_pkt30, p.serialize_pkt30,
        reinterpret_cast<void*>(&hook_serialize_pkt30),
        reinterpret_cast<void**>(&g_stock_serialize_pkt30)), "pkt30");

    // 5. Zero-alloc stack-SoA ghost grain (0x0B) serializer.
    DT_GSO_CHECK_OK(api->hook_call(
        p.call_ghost_0b, p.serialize_ghost_0b,
        reinterpret_cast<void*>(&hook_serialize_ghost_0b),
        reinterpret_cast<void**>(&g_stock_serialize_ghost)), "ghost_0b");

    // 6. Adaptive ghost backoff & adaptive ghost packet budget.
    DT_GSO_CHECK_OK(api->hook_call(
        p.call_update_ghost_backoff, p.update_ghost_backoff,
        reinterpret_cast<void*>(&hook_update_ghost_backoff), nullptr), "update_ghost_backoff");

    DT_GSO_CHECK_OK(api->hook_call(
        p.call_send_loose_grains, p.send_loose_grains,
        reinterpret_cast<void*>(&hook_send_loose_grains),
        reinterpret_cast<void**>(&g_stock_send_loose_grains)), "send_loose_grains");

    static constexpr uint8_t kExpGhostCapCmp[6] = {0x48u, 0x83u, 0xF8u, 0x20u, 0x76u, 0xBBu};
    static constexpr uint8_t kExpGhostCapCmp27601761[6] = {0x48u, 0x83u, 0xF8u, 0x20u, 0x76u, 0xC1u};
    const uint8_t* exp_ghost_cap_cmp = (g_mp_ctx.build == MpGameBuild::Build27601761
                                        || g_mp_ctx.build == MpGameBuild::Build27634278
                                        || g_mp_ctx.build == MpGameBuild::Build27535554
                                        || g_mp_ctx.build == MpGameBuild::Build27700264)
        ? kExpGhostCapCmp27601761
        : kExpGhostCapCmp;
    DT_GSO_CHECK_OK(api->hook_jump(
        p.ghost_pkt_cap_cmp, exp_ghost_cap_cmp, sizeof(kExpGhostCapCmp),
        reinterpret_cast<void*>(&dt_gso_ghost_pkt_cap_asm), &dt_gso_ghost_cap_done), "ghost_pkt_cap");

    // 7. Single-pass cached-F16 machine-state (0x05) serializer.
    DT_GSO_CHECK_OK(api->hook_call(
        p.call_mach_05, p.serialize_mach_05,
        reinterpret_cast<void*>(&hook_serialize_mach_05),
        reinterpret_cast<void**>(&g_stock_serialize_mach05)), "mach_05");

    mp_log(has_f16c
        ? "mp_ghost_state_opt initialized (transport, 1Hz queue cache, shedding, stack-SoA 0x0B, cached-F16C 0x05)"
        : "mp_ghost_state_opt initialized (transport, 1Hz queue cache, shedding, stack-SoA 0x0B, cached-F16 soft 0x05)");
    return DT_MOD_OK;
}

#undef DT_GSO_CHECK_OK

} // namespace dt_mp_opt
