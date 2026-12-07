/* Dirt Town 16-Player Co-op — Standalone Runtime Plugin (sixteen_player_coop.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Expands Dirt Town multiplayer from 4 (stock) / 8 (internal fixed-array ceiling) to 16 players
 * on Steam build 27140130 without modifying dirttown.exe on disk.
 *
 * Required companion mod:
 *   - core-mp-optimizations (Dirt Town Core & Multiplayer Optimizations)
 * Second optimization (recommended for co-op tow chains):
 *   - tow-optimization (Dirt Town Tow-Chain Optimization)
 *
 * Architecture:
 *   Slots 0..7 remain in stock fixed [8] tables; slots 8..15 route cleanly into disjoint
 *   plugin-owned side tables across all seven internal [8] limits:
 *     1. Host admission cap (4 -> 16) and host/joiner full-session messages.
 *     2. Pre-spawned player avatars (8 -> 16, names "avatar 9".."avatar 16") + remote RightHand.
 *     3. Per-player SteamID table (all 6 read/write/clear/dedup sites).
 *     4. Per-player owned-machine roster RB-trees (rebuild + slot lookup).
 *     5. Per-player active hold pairs (write + disconnect/reset clear).
 *     6. Four per-player 1024-bit sliding replay windows + channel-2 slot guard.
 *     7. Per-bed remote grain mass table (receive + summation + clear).
 *     8. 16-bit direct-P2P connected-peer mask (compute + client receive dedup + bridge sync).
 */

#include "dt_mod_api.h"
#include "sixteen_player.h"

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

// Symbols shared with inline assembly trampolines.
extern "C" {
uint64_t dt_ext_steam_ids[dt_sixteen_player::kExtSlots] = {};
dt_sixteen_player::RbTreeHeader dt_ext_roster[dt_sixteen_player::kExtSlots] = {};
dt_sixteen_player::HoldPair dt_ext_hold_pairs[dt_sixteen_player::kExtSlots] = {};
float dt_ext_grain_mass[dt_sixteen_player::kMaxBeds * dt_sixteen_player::kExtSlots] = {};

void* dt_avatar_loop_next = nullptr;
void* dt_avatar_loop_exit = nullptr;

void* dt_steamid_write_cont = nullptr;
void* dt_steamid_dup_cont = nullptr;
void* dt_steamid_clear_cont = nullptr;
void* dt_steamid_read1_cont = nullptr;
void* dt_steamid_read2_cont = nullptr;
void* dt_steamid_lookup_cont = nullptr;

void* dt_roster_get_cont = nullptr;
void* dt_hold_write_cont = nullptr;
void* dt_grain_store_cont = nullptr;

void* dt_replay_ch0_stock = nullptr;
void* dt_replay_ch0_accept = nullptr;
void* dt_replay_ch0_reject = nullptr;
void* dt_replay_ch0_dup = nullptr;

void* dt_replay_ch1_stock = nullptr;
void* dt_replay_ch1_accept = nullptr;
void* dt_replay_ch1_reject = nullptr;

void* dt_replay_ch2_stock = nullptr;
void* dt_replay_ch2_accept = nullptr;
void* dt_replay_ch2_reject = nullptr;

void* dt_replay_ch3_stock = nullptr;
void* dt_replay_ch3_accept = nullptr;
void* dt_replay_ch3_reject = nullptr;
} // extern "C"

namespace {

constexpr char kTargetExeSha256[] =
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

// Verified Steam build 27140130 RVAs.
constexpr uint32_t kRvaAdmissionCmp = 0xB53D8Bu;
constexpr uint32_t kRvaAdmissionHostLogArg = 0xB55A82u;
constexpr uint32_t kRvaAdmissionRefuseArg = 0xB55A9Fu;

constexpr uint32_t kRvaRemoteRightHandCmp = 0xD418A6u;
constexpr uint32_t kRvaAvatarLoopCheck = 0xED73D3u;
constexpr uint32_t kRvaAvatarLoopExit = 0xED793Cu;
constexpr uint32_t kRvaCallSetAvatarName = 0xED73A7u;
constexpr uint32_t kRvaSetMachineName = 0xE4A250u;

constexpr uint32_t kRvaSteamIdWrite = 0xB53E4Fu;
constexpr uint32_t kRvaSteamIdDupCheck = 0xB55CFEu;
constexpr uint32_t kRvaSteamIdClear = 0xB4AD44u;
constexpr uint32_t kRvaSteamIdRead1 = 0xC7A45Bu;
constexpr uint32_t kRvaSteamIdRead2Guard = 0xC7B75Du;
constexpr uint32_t kRvaSteamIdRead2 = 0xC7B858u;
constexpr uint32_t kRvaSteamIdLookupGuard = 0xFC2A2Fu;
constexpr uint32_t kRvaSteamIdLookupCont = 0xFC2A40u;

constexpr uint32_t kRvaRebuildRosterTrees = 0xB2CFE0u;
constexpr uint32_t kRvaCallRebuildRosterA = 0xB4753Du;
constexpr uint32_t kRvaCallRebuildRosterB = 0xB518FBu;
constexpr uint32_t kRvaDestroyRbTreeNodes = 0xB147F0u;
constexpr uint32_t kRvaCloneRbTree = 0xB2C9A0u;
constexpr uint32_t kRvaRosterSlotCmp = 0xC82A64u;
constexpr uint32_t kRvaRosterSelectTree = 0xC823DAu;

constexpr uint32_t kRvaHoldWriteGuard = 0xB58044u;
constexpr uint32_t kRvaHoldWriteStore = 0xB5807Du;
constexpr uint32_t kRvaClearPlayerHoldPairs = 0x11B0010u;
constexpr uint32_t kRvaCallClearHoldA = 0xB4A604u;
constexpr uint32_t kRvaCallClearHoldB = 0xB4AA4Au;
constexpr uint32_t kRvaCallClearHoldC = 0xB515F0u;
constexpr uint32_t kRvaCallClearHoldD = 0xB51FAAu;

constexpr uint32_t kRvaReplayWindowAccept = 0xB0EEE0u;
constexpr uint32_t kRvaCheckReplayCh2Guard = 0xC60EBBu;
constexpr uint32_t kRvaReplayCh0Check = 0xB5AFBAu;
constexpr uint32_t kRvaReplayCh0Accept = 0xB5AFFAu;
constexpr uint32_t kRvaReplayCh0Reject = 0xB5AE86u;
constexpr uint32_t kRvaReplayCh0Dup = 0xB5B103u;

constexpr uint32_t kRvaReplayCh1Check = 0xB578F7u;
constexpr uint32_t kRvaReplayCh1Accept = 0xB57935u;
constexpr uint32_t kRvaReplayCh1Reject = 0xB57F02u;

constexpr uint32_t kRvaReplayCh2Check = 0xB56DDEu;
constexpr uint32_t kRvaReplayCh2Accept = 0xB56E1Cu;
constexpr uint32_t kRvaReplayCh2Reject = 0xB5879Fu;

constexpr uint32_t kRvaReplayCh3Check = 0xB58564u;
constexpr uint32_t kRvaReplayCh3Accept = 0xB5859Eu;
constexpr uint32_t kRvaReplayCh3Reject = 0xB58626u;

constexpr uint32_t kRvaRemoteGrainGuard = 0xB579D4u;
constexpr uint32_t kRvaRemoteGrainStore = 0xB57CFAu;
constexpr uint32_t kRvaSumBedGrainMass = 0x110F7F0u;
constexpr uint32_t kRvaCallSumBedGrain[7] = {
    0xC353B8u, 0xC63A30u, 0x10EAFAAu, 0x10EB71Du, 0x10EBAFDu, 0x10EBEDDu, 0x10EE58Du
};

constexpr uint32_t kRvaP2pRelayableTable = 0x1BD5E80u;
constexpr uint32_t kRvaComputeP2pMask = 0xB1E6F0u;
constexpr uint32_t kRvaCallComputeP2p[4] = {0xB1E80Bu, 0xB1EB83u, 0xB268F9u, 0xB4D3DAu};
constexpr uint32_t kRvaShouldAcceptP2p = 0xB1E7C0u;

struct StdString {
    char* data;
    size_t length;
    char sso_buf[16];
};

struct RecycleState {
    void* root;
    void* cursor;
    void* tree;
};

using SetMachineNameFn = void (WIN_ABI *)(void*, StdString*);
using RebuildRosterFn = void (WIN_ABI *)(uint8_t*, const void*);
using DestroyRbTreeFn = void (WIN_ABI *)(void*);
using CloneRbTreeFn = void* (WIN_ABI *)(void*, void*, RecycleState*);
using ClearHoldPairsFn = void (WIN_ABI *)(void*, int32_t);
using ReplayAcceptFn = uint8_t (WIN_ABI *)(dt_sixteen_player::ReplayWindow*, uint32_t);
using SumBedGrainFn = float (WIN_ABI *)(void*, int32_t);
using ConnIsConnectedFn = uint8_t (WIN_ABI *)(void*);

SetMachineNameFn g_stock_set_machine_name = nullptr;
RebuildRosterFn g_stock_rebuild_roster = nullptr;
DestroyRbTreeFn g_destroy_rbtree = nullptr;
CloneRbTreeFn g_clone_rbtree = nullptr;
ClearHoldPairsFn g_stock_clear_hold = nullptr;
ReplayAcceptFn g_stock_replay_accept = nullptr;
SumBedGrainFn g_stock_sum_bed_grain = nullptr;
const uint8_t* g_p2p_relayable_table = nullptr;

dt_sixteen_player::ReplayWindow g_ext_replay[dt_sixteen_player::kReplayChannels][dt_sixteen_player::kExtSlots] = {};
dt_sixteen_player::MpBridgeState* g_bridge = nullptr;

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

dt_sixteen_player::MpBridgeState* init_bridge() {
    char name[64];
    build_bridge_name(name);
    void* h = CreateFileMappingA(
        reinterpret_cast<void*>(~static_cast<uintptr_t>(0u)),
        nullptr,
        0x04u,
        0u,
        sizeof(dt_sixteen_player::MpBridgeState),
        name
    );
    if (!h)
        return nullptr;
    auto* state = static_cast<dt_sixteen_player::MpBridgeState*>(
        MapViewOfFile(h, 0x000F001Fu, 0u, 0u, sizeof(dt_sixteen_player::MpBridgeState))
    );
    if (!state)
        return nullptr;
    if (state->magic != dt_sixteen_player::kBridgeMagic) {
        memset(state, 0, sizeof(*state));
        state->magic = dt_sixteen_player::kBridgeMagic;
        state->version = dt_sixteen_player::kBridgeVersion;
    }
    state->sixteen_player_active = 1u;
    return state;
}

void init_all_side_tables() {
    for (uint32_t i = 0; i < dt_sixteen_player::kExtSlots; ++i) {
        dt_ext_steam_ids[i] = 0u;
        dt_ext_hold_pairs[i] = {-1, -1};
        dt_sixteen_player::init_empty_rbtree(dt_ext_roster[i]);
        for (uint32_t ch = 0; ch < dt_sixteen_player::kReplayChannels; ++ch)
            dt_sixteen_player::reset_replay_window(g_ext_replay[ch][i]);
    }
    for (size_t i = 0; i < dt_sixteen_player::kMaxBeds * dt_sixteen_player::kExtSlots; ++i)
        dt_ext_grain_mass[i] = 0.0f;
}

void clear_ext_roster_trees() {
    for (uint32_t i = 0; i < dt_sixteen_player::kExtSlots; ++i) {
        if (dt_ext_roster[i].parent != nullptr && g_destroy_rbtree != nullptr) {
            g_destroy_rbtree(dt_ext_roster[i].parent);
        }
        dt_sixteen_player::init_empty_rbtree(dt_ext_roster[i]);
    }
}

// Fix "avatar :".."avatar @" to "avatar 10".."avatar 16" in SSO buffer before SetMachineName.
void WIN_ABI hook_set_avatar_name(void* dst_str, StdString* src_str) {
    if (src_str && src_str->data == src_str->sso_buf) {
        dt_sixteen_player::fix_avatar_name_sso(src_str->data, src_str->length);
    }
    g_stock_set_machine_name(dst_str, src_str);
}

// Rebuild owned-machine roster RB-trees for slots 0..7 (stock) and 8..15 (dt_ext_roster).
void WIN_ABI hook_rebuild_roster_trees(uint8_t* world, const void* roster_vec_ptr) {
    g_stock_rebuild_roster(world, roster_vec_ptr);
    clear_ext_roster_trees();

    if (!world || !roster_vec_ptr || !g_clone_rbtree)
        return;

    const auto* vec = static_cast<const uintptr_t*>(roster_vec_ptr);
    const uintptr_t beg = vec[0];
    const uintptr_t end = vec[1];
    if (end <= beg)
        return;

    const uint32_t local_slot = *reinterpret_cast<const uint32_t*>(world + 0x15134u);
    constexpr size_t kEntryStride = 0x78u; // 0x1E * 4

    for (uintptr_t cur = beg; cur + kEntryStride <= end; cur += kEntryStride) {
        const auto* entry = reinterpret_cast<const uint8_t*>(cur);
        const uint32_t slot = *reinterpret_cast<const uint32_t*>(entry);
        if (slot == local_slot)
            continue;
        const dt_sixteen_player::BankRoute r = dt_sixteen_player::route_slot(slot);
        if (r.kind != dt_sixteen_player::BankKind::Extended)
            continue;

        void* src_root = *reinterpret_cast<void* const*>(entry + 0x58u);
        if (!src_root)
            continue;

        dt_sixteen_player::RbTreeHeader& dst = dt_ext_roster[r.index];
        RecycleState recycle{nullptr, nullptr, &dst};
        void* new_root = g_clone_rbtree(src_root, &dst.color, &recycle);
        if (!new_root)
            continue;

        void* leftmost = new_root;
        while (*reinterpret_cast<void**>(static_cast<uint8_t*>(leftmost) + 0x10u) != nullptr)
            leftmost = *reinterpret_cast<void**>(static_cast<uint8_t*>(leftmost) + 0x10u);

        void* rightmost = new_root;
        while (*reinterpret_cast<void**>(static_cast<uint8_t*>(rightmost) + 0x18u) != nullptr)
            rightmost = *reinterpret_cast<void**>(static_cast<uint8_t*>(rightmost) + 0x18u);

        dst.parent = new_root;
        dst.left = leftmost;
        dst.right = rightmost;
        dst.node_count = *reinterpret_cast<const uint64_t*>(entry + 0x70u);
    }
}

// Clear side tables alongside stock ClearPlayerHoldPairs(world, slot_or_neg1).
void WIN_ABI hook_clear_player_hold_pairs(void* world, int32_t slot) {
    g_stock_clear_hold(world, slot);
    if (slot < 0) {
        for (uint32_t i = 0; i < dt_sixteen_player::kExtSlots; ++i) {
            dt_ext_steam_ids[i] = 0u;
            dt_ext_hold_pairs[i] = {-1, -1};
            for (uint32_t ch = 0; ch < dt_sixteen_player::kReplayChannels; ++ch)
                dt_sixteen_player::reset_replay_window(g_ext_replay[ch][i]);
        }
        for (size_t i = 0; i < dt_sixteen_player::kMaxBeds * dt_sixteen_player::kExtSlots; ++i)
            dt_ext_grain_mass[i] = 0.0f;
        clear_ext_roster_trees();
        if (g_bridge) {
            g_bridge->local_p2p_mask = 0u;
            for (uint32_t i = 0; i < dt_sixteen_player::kMaxPlayers; ++i)
                g_bridge->peer_p2p_mask[i] = 0u;
        }
        return;
    }

    const uint32_t u_slot = static_cast<uint32_t>(slot);
    if (g_bridge && u_slot < dt_sixteen_player::kMaxPlayers) {
        g_bridge->peer_p2p_mask[u_slot] = 0u;
        g_bridge->local_p2p_mask = static_cast<uint16_t>(g_bridge->local_p2p_mask & ~(1u << u_slot));
    }
    const dt_sixteen_player::BankRoute r = dt_sixteen_player::route_slot(u_slot);
    if (r.kind == dt_sixteen_player::BankKind::Extended) {
        dt_ext_steam_ids[r.index] = 0u;
        dt_ext_hold_pairs[r.index] = {-1, -1};
        for (uint32_t ch = 0; ch < dt_sixteen_player::kReplayChannels; ++ch)
            dt_sixteen_player::reset_replay_window(g_ext_replay[ch][r.index]);
        for (size_t b = 0; b < dt_sixteen_player::kMaxBeds; ++b)
            dt_ext_grain_mass[b * dt_sixteen_player::kExtSlots + r.index] = 0.0f;
    }
}

// Add slots 8..15 remote bed grain mass onto stock SumBedGrainMass(world, bed_idx).
float WIN_ABI hook_sum_bed_grain_mass(void* world, int32_t bed_idx) {
    float total = g_stock_sum_bed_grain(world, bed_idx);
    if (bed_idx >= 0 && static_cast<size_t>(bed_idx) < dt_sixteen_player::kMaxBeds) {
        const size_t base = static_cast<size_t>(bed_idx) * dt_sixteen_player::kExtSlots;
        for (uint32_t i = 0; i < dt_sixteen_player::kExtSlots; ++i)
            total += dt_ext_grain_mass[base + i];
    }
    return total;
}

// Compute full 16-bit direct-P2P mask across slots 0..15 and sync bridge for core-mp-optimizations.
uint16_t compute_p2p_mask_16(const uint8_t* net) {
    if (!net)
        return 0u;
    auto* const* beg = *reinterpret_cast<uint8_t* const* const*>(net + 0x1418u);
    auto* const* end = *reinterpret_cast<uint8_t* const* const*>(net + 0x1420u);
    uint16_t mask = 0u;
    for (auto* const* it = beg; it != end; ++it) {
        const uint8_t* peer = *it;
        if (!peer)
            continue;
        const uint32_t slot = *reinterpret_cast<const uint32_t*>(peer + 0x08u);
        if (slot < dt_sixteen_player::kMaxPlayers && g_bridge) {
            // Preserve low-8-bit peer-reported P2P mask for host relay checks.
            g_bridge->peer_p2p_mask[slot] = static_cast<uint16_t>(
                (g_bridge->peer_p2p_mask[slot] & 0xFF00u) | static_cast<uint16_t>(peer[0x69u])
            );
        }
        if (peer[0x0Cu] != 0u || slot >= dt_sixteen_player::kMaxPlayers)
            continue;
        if (*reinterpret_cast<const int32_t*>(peer + 0x90u) < 0)
            continue;
        if (peer[0x68u] == 0u)
            continue;
        void* conn = *reinterpret_cast<void* const*>(peer);
        if (!conn)
            continue;
        auto* const* vtable = *reinterpret_cast<void* const* const*>(conn);
        auto is_connected = reinterpret_cast<ConnIsConnectedFn>(vtable[0x30u / 8u]);
        if (is_connected && is_connected(conn) != 0u) {
            mask = static_cast<uint16_t>(mask | (1u << slot));
        }
    }
    if (g_bridge)
        g_bridge->local_p2p_mask = mask;
    return mask;
}

uint32_t WIN_ABI hook_compute_p2p_mask(const uint8_t* net) {
    return static_cast<uint32_t>(compute_p2p_mask_16(net) & 0xFFu);
}

// Replaces ShouldAcceptP2P (0xB1E7C0) with full 16-bit direct-P2P receive deduplication.
uint8_t WIN_ABI hook_should_accept_p2p(const uint64_t* ctx, uint32_t src_slot) {
    if (!ctx)
        return 0u;
    auto* peer = reinterpret_cast<uint8_t*>(ctx[0]);
    const auto* net = reinterpret_cast<const uint8_t*>(ctx[1]);
    const auto* pkt = reinterpret_cast<const uint8_t*>(ctx[2]);
    if (!peer || !net || !pkt)
        return 0u;

    const uint8_t is_host = net[0x1B24u];
    const uint8_t pkt_type = pkt[0];
    const uint8_t shifted = static_cast<uint8_t>(pkt_type - 1u);
    const bool relayable = (shifted < 0x31u && g_p2p_relayable_table && g_p2p_relayable_table[shifted] == 1u);

    if (*reinterpret_cast<const uint32_t*>(peer + 0x08u) == src_slot) {
        if (is_host == 0u && peer[0x0Cu] == 0u) {
            if (relayable)
                peer[0x68u] = 1u;
            return 1u;
        }
        return is_host != 0u ? 1u : (peer[0x0Cu] != 0u ? 1u : 0u);
    }

    if (is_host != 0u)
        return 0u;

    if (peer[0x0Cu] != 0u && relayable) {
        const uint16_t mask16 = compute_p2p_mask_16(net);
        return dt_sixteen_player::client_should_accept_relayed_16(true, mask16, src_slot) ? 1u : 0u;
    }
    return 0u;
}

} // namespace

// Extended replay window helper + naked x86-64 trampolines for mid-function hooks.
extern "C" {

uint8_t WIN_ABI dt_replay_accept_ext(uint32_t channel, uint32_t slot, uint32_t seq) {
    if (channel >= dt_sixteen_player::kReplayChannels)
        return 0u;
    const dt_sixteen_player::BankRoute r = dt_sixteen_player::route_slot(slot);
    if (r.kind != dt_sixteen_player::BankKind::Extended)
        return 0u;
    dt_sixteen_player::ReplayWindow& w = g_ext_replay[channel][r.index];
    if (w.active == 0u) {
        dt_sixteen_player::init_replay_window(w, seq);
        return 1u;
    }
    return g_stock_replay_accept ? g_stock_replay_accept(&w, seq) : 0u;
}

// 1. Avatar spawn loop continuation (0xED73D3, 10 bytes).
__attribute__((naked)) void dt_avatar_loop_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rbx\n\t"
        "jb 1f\n\t"
        "cmpq $16, %%rbx\n\t"
        "jae 2f\n\t"
        "leaq 0x11B70(%%r14), %%rdi\n\t"
        "1:\n\t"
        "jmp *dt_avatar_loop_next(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_avatar_loop_exit(%%rip)\n\t"
        ::: "memory"
    );
}

// 2. SteamID write on join (0xB53E4F, 8 bytes: movq %rsi, 0x15430(%rbp,%rax,8)).
__attribute__((naked)) void dt_steamid_write_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq %%rsi, 0x15430(%%rbp,%%rax,8)\n\t"
        "jmp *dt_steamid_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq %%rsi, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_steamid_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 3. SteamID duplicate check (0xB55CFE, 8 bytes: cmpq %rsi, 0x15430(%rbp,%rcx,8)).
// Preserves exact ZF for the immediately following jne at 0xB55D06 (popq does not touch EFLAGS).
__attribute__((naked)) void dt_steamid_dup_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rcx\n\t"
        "jae 1f\n\t"
        "cmpq %%rsi, 0x15430(%%rbp,%%rcx,8)\n\t"
        "jmp *dt_steamid_dup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rcx\n\t"
        "jae 2f\n\t"
        "pushq %%rax\n\t"
        "leaq dt_ext_steam_ids(%%rip), %%rax\n\t"
        "cmpq %%rsi, -64(%%rax,%%rcx,8)\n\t"
        "popq %%rax\n\t"
        "jmp *dt_steamid_dup_cont(%%rip)\n\t"
        "2:\n\t"
        "testq %%rsp, %%rsp\n\t"
        "jmp *dt_steamid_dup_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 4. SteamID clear on disconnect (0xB4AD44, 12 bytes: movq $0, 0x15430(%rsi,%rax,8)).
__attribute__((naked)) void dt_steamid_clear_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq $0, 0x15430(%%rsi,%%rax,8)\n\t"
        "jmp *dt_steamid_clear_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%rcx\n\t"
        "leaq dt_ext_steam_ids(%%rip), %%rcx\n\t"
        "movq $0, -64(%%rcx,%%rax,8)\n\t"
        "popq %%rcx\n\t"
        "2:\n\t"
        "jmp *dt_steamid_clear_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 5. SteamID read site 1 (0xC7A45B, 8 bytes: movq 0x15430(%rcx,%rax,8), %rbx).
__attribute__((naked)) void dt_steamid_read1_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%rax\n\t"
        "jae 1f\n\t"
        "movq 0x15430(%%rcx,%%rax,8), %%rbx\n\t"
        "jmp *dt_steamid_read1_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%rax\n\t"
        "jae 2f\n\t"
        "leaq dt_ext_steam_ids(%%rip), %%rbx\n\t"
        "movq -64(%%rbx,%%rax,8), %%rbx\n\t"
        "jmp *dt_steamid_read1_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%ebx, %%ebx\n\t"
        "jmp *dt_steamid_read1_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 6. SteamID read site 2 (0xC7B858, 8 bytes: movq 0x15430(%rbx,%r12,8), %r13).
__attribute__((naked)) void dt_steamid_read2_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r12\n\t"
        "jae 1f\n\t"
        "movq 0x15430(%%rbx,%%r12,8), %%r13\n\t"
        "jmp *dt_steamid_read2_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r12\n\t"
        "jae 2f\n\t"
        "leaq dt_ext_steam_ids(%%rip), %%r13\n\t"
        "movq -64(%%r13,%%r12,8), %%r13\n\t"
        "jmp *dt_steamid_read2_cont(%%rip)\n\t"
        "2:\n\t"
        "xorl %%r13d, %%r13d\n\t"
        "jmp *dt_steamid_read2_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 7. LookupSteamIdBySlot guard+load (0xFC2A2F, 6 bytes -> continues at 0xFC2A40).
__attribute__((naked)) void dt_steamid_lookup_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%r8d\n\t"
        "jae 1f\n\t"
        "movl %%r8d, %%eax\n\t"
        "movq 0x15430(%%rcx,%%rax,8), %%rdi\n\t"
        "jmp *dt_steamid_lookup_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%r8d\n\t"
        "jae 2f\n\t"
        "movl %%r8d, %%eax\n\t"
        "leaq dt_ext_steam_ids(%%rip), %%rdi\n\t"
        "movq -64(%%rdi,%%rax,8), %%rdi\n\t"
        "2:\n\t"
        "jmp *dt_steamid_lookup_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 8. Roster RB-tree slot selection (0xC823DA, 12 bytes, ZF set by prior cmpl %ecx, 0x15134(%r10)).
__attribute__((naked)) void dt_roster_get_asm() {
    __asm__ __volatile__(
        "je 1f\n\t"
        "cmpl $8, %%ecx\n\t"
        "jae 2f\n\t"
        "leaq 0x15470(%%r10,%%rdx), %%rax\n\t"
        "jmp *dt_roster_get_cont(%%rip)\n\t"
        "2:\n\t"
        "cmpl $16, %%ecx\n\t"
        "jae 1f\n\t"
        "leaq dt_ext_roster(%%rip), %%rax\n\t"
        "leaq -0x180(%%rax,%%rdx), %%rax\n\t"
        "1:\n\t"
        "jmp *dt_roster_get_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 9. Hold pair write (0xB5807D, 14 bytes: two movl stores into world+0x10E10[rax]).
__attribute__((naked)) void dt_hold_write_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%eax\n\t"
        "jae 1f\n\t"
        "movl %%edx, 0x10E10(%%rbp,%%rax,8)\n\t"
        "movl %%ecx, 0x10E14(%%rbp,%%rax,8)\n\t"
        "jmp *dt_hold_write_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "pushq %%r8\n\t"
        "leaq dt_ext_hold_pairs(%%rip), %%r8\n\t"
        "movl %%edx, -64(%%r8,%%rax,8)\n\t"
        "movl %%ecx, -60(%%r8,%%rax,8)\n\t"
        "popq %%r8\n\t"
        "2:\n\t"
        "jmp *dt_hold_write_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 10. Remote bed grain mass store (0xB57CFA, 24 bytes: bed_idx in eax, slot in r9, mass in xmm0).
__attribute__((naked)) void dt_grain_store_asm() {
    __asm__ __volatile__(
        "cmpq $8, %%r9\n\t"
        "jae 1f\n\t"
        "imulq $0x360, %%rax, %%rax\n\t"
        "addq 0x15A40(%%rbp), %%rax\n\t"
        "vmovss %%xmm0, 0x328(%%rax,%%r9,4)\n\t"
        "jmp *dt_grain_store_cont(%%rip)\n\t"
        "1:\n\t"
        "cmpq $16, %%r9\n\t"
        "jae 2f\n\t"
        "cmpq $512, %%rax\n\t"
        "jae 2f\n\t"
        "pushq %%r10\n\t"
        "leaq dt_ext_grain_mass(%%rip), %%r10\n\t"
        "shlq $3, %%rax\n\t"
        "addq %%r9, %%rax\n\t"
        "vmovss %%xmm0, -32(%%r10,%%rax,4)\n\t"
        "popq %%r10\n\t"
        "2:\n\t"
        "jmp *dt_grain_store_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// 11a. Replay window channel 0 (0xB5AFBA, 9 bytes: slot in eax, seq at [rsp+0x294]).
__attribute__((naked)) void dt_replay_ch0_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%eax\n\t"
        "jb 1f\n\t"
        "cmpl $16, %%eax\n\t"
        "jae 2f\n\t"
        "movl $0, %%ecx\n\t"
        "movl %%eax, %%edx\n\t"
        "movl 0x294(%%rsp), %%r8d\n\t"
        "call dt_replay_accept_ext\n\t"
        "testb %%al, %%al\n\t"
        "je 3f\n\t"
        "jmp *dt_replay_ch0_accept(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_replay_ch0_stock(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_replay_ch0_reject(%%rip)\n\t"
        "3:\n\t"
        "jmp *dt_replay_ch0_dup(%%rip)\n\t"
        ::: "memory"
    );
}

// 11b. Replay window channel 1 (0xB578F7, 9 bytes: slot in esi, seq at [rsp+0x514]).
__attribute__((naked)) void dt_replay_ch1_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%esi\n\t"
        "jb 1f\n\t"
        "cmpl $16, %%esi\n\t"
        "jae 2f\n\t"
        "movl $1, %%ecx\n\t"
        "movl %%esi, %%edx\n\t"
        "movl 0x514(%%rsp), %%r8d\n\t"
        "call dt_replay_accept_ext\n\t"
        "testb %%al, %%al\n\t"
        "je 2f\n\t"
        "jmp *dt_replay_ch1_accept(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_replay_ch1_stock(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_replay_ch1_reject(%%rip)\n\t"
        ::: "memory"
    );
}

// 11c. Replay window channel 2 (0xB56DDE, 9 bytes: slot in edx, seq at [rsp+0x514]).
__attribute__((naked)) void dt_replay_ch2_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%edx\n\t"
        "jb 1f\n\t"
        "cmpl $16, %%edx\n\t"
        "jae 2f\n\t"
        "movl $2, %%ecx\n\t"
        "movl 0x514(%%rsp), %%r8d\n\t"
        "call dt_replay_accept_ext\n\t"
        "testb %%al, %%al\n\t"
        "je 2f\n\t"
        "jmp *dt_replay_ch2_accept(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_replay_ch2_stock(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_replay_ch2_reject(%%rip)\n\t"
        ::: "memory"
    );
}

// 11d. Replay window channel 3 (0xB58564, 9 bytes: slot in edi, seq at [rsp+0x514]).
__attribute__((naked)) void dt_replay_ch3_asm() {
    __asm__ __volatile__(
        "cmpl $8, %%edi\n\t"
        "jb 1f\n\t"
        "cmpl $16, %%edi\n\t"
        "jae 2f\n\t"
        "movl $3, %%ecx\n\t"
        "movl %%edi, %%edx\n\t"
        "movl 0x514(%%rsp), %%r8d\n\t"
        "call dt_replay_accept_ext\n\t"
        "testb %%al, %%al\n\t"
        "je 2f\n\t"
        "jmp *dt_replay_ch3_accept(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_replay_ch3_stock(%%rip)\n\t"
        "2:\n\t"
        "jmp *dt_replay_ch3_reject(%%rip)\n\t"
        ::: "memory"
    );
}

} // extern "C"

#define CHECK_OK(expr, label)                                                     \
    do {                                                                          \
        const uint32_t _rc = (expr);                                              \
        if (_rc != DT_MOD_OK) {                                                   \
            api->log(DT_LOG_ERROR, "sixteen-player", "Patch/hook failed: " label); \
            return _rc;                                                           \
        }                                                                         \
    } while (0)

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || api->struct_size < sizeof(DtHostApi))
        return DT_MOD_ERR_INVALID_ARG;
    if (!api->exe_sha256 || !str_eq(api->exe_sha256, kTargetExeSha256)) {
        api->log(DT_LOG_WARN, "sixteen-player", "Unsupported Dirt Town build (requires Steam build 27140130); skipping");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    init_all_side_tables();
    g_bridge = init_bridge();
    if (!g_bridge || g_bridge->core_mp_opt_active == 0u) {
        api->log(
            DT_LOG_WARN,
            "sixteen-player",
            "Required companion mod 'core-mp-optimizations' is not active! "
            "Enable Core & Multiplayer Optimizations (and Tow-Chain Optimization as the second optimization) for 16-player co-op."
        );
    }

    g_destroy_rbtree = reinterpret_cast<DestroyRbTreeFn>(api->resolve_rva(kRvaDestroyRbTreeNodes));
    g_clone_rbtree = reinterpret_cast<CloneRbTreeFn>(api->resolve_rva(kRvaCloneRbTree));
    g_stock_replay_accept = reinterpret_cast<ReplayAcceptFn>(api->resolve_rva(kRvaReplayWindowAccept));
    g_p2p_relayable_table = static_cast<const uint8_t*>(api->resolve_rva(kRvaP2pRelayableTable));

    dt_avatar_loop_exit = api->resolve_rva(kRvaAvatarLoopExit);
    dt_steamid_lookup_cont = api->resolve_rva(kRvaSteamIdLookupCont);
    dt_replay_ch0_accept = api->resolve_rva(kRvaReplayCh0Accept);
    dt_replay_ch0_reject = api->resolve_rva(kRvaReplayCh0Reject);
    dt_replay_ch0_dup = api->resolve_rva(kRvaReplayCh0Dup);
    dt_replay_ch1_accept = api->resolve_rva(kRvaReplayCh1Accept);
    dt_replay_ch1_reject = api->resolve_rva(kRvaReplayCh1Reject);
    dt_replay_ch2_accept = api->resolve_rva(kRvaReplayCh2Accept);
    dt_replay_ch2_reject = api->resolve_rva(kRvaReplayCh2Reject);
    dt_replay_ch3_accept = api->resolve_rva(kRvaReplayCh3Accept);
    dt_replay_ch3_reject = api->resolve_rva(kRvaReplayCh3Reject);

    // 1. Admission cap (4 -> 16) and full-session log/refusal strings.
    static constexpr uint8_t kExpAdmCmp[4] = {0x41u, 0x83u, 0xF8u, 0x03u};
    static constexpr uint8_t kNewAdmCmp[4] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    CHECK_OK(api->patch_bytes(kRvaAdmissionCmp, kExpAdmCmp, kNewAdmCmp, sizeof(kExpAdmCmp)), "admission_cmp");

    static constexpr uint8_t kExpImm4[5] = {0xBAu, 0x04u, 0x00u, 0x00u, 0x00u};
    static constexpr uint8_t kNewImm16[5] = {0xBAu, 0x10u, 0x00u, 0x00u, 0x00u};
    CHECK_OK(api->patch_bytes(kRvaAdmissionHostLogArg, kExpImm4, kNewImm16, sizeof(kExpImm4)), "admission_host_log");
    CHECK_OK(api->patch_bytes(kRvaAdmissionRefuseArg, kExpImm4, kNewImm16, sizeof(kExpImm4)), "admission_refuse_msg");

    // 2. Avatars (8 -> 16) + Remote RightHand slot guard.
    static constexpr uint8_t kExpHandCmp[4] = {0x41u, 0x83u, 0xF8u, 0x07u};
    static constexpr uint8_t kNewHandCmp[4] = {0x41u, 0x83u, 0xF8u, 0x0Fu};
    CHECK_OK(api->patch_bytes(kRvaRemoteRightHandCmp, kExpHandCmp, kNewHandCmp, sizeof(kExpHandCmp)), "remote_right_hand");

    static constexpr uint8_t kExpAvatarLoop[10] = {
        0x48u, 0x83u, 0xFBu, 0x08u, 0x0Fu, 0x84u, 0x5Fu, 0x05u, 0x00u, 0x00u
    };
    CHECK_OK(api->hook_jump(
        kRvaAvatarLoopCheck, kExpAvatarLoop, sizeof(kExpAvatarLoop),
        reinterpret_cast<void*>(&dt_avatar_loop_asm), &dt_avatar_loop_next), "avatar_loop");
    CHECK_OK(api->hook_call(
        kRvaCallSetAvatarName, kRvaSetMachineName,
        reinterpret_cast<void*>(&hook_set_avatar_name),
        reinterpret_cast<void**>(&g_stock_set_machine_name)), "avatar_name_sso");

    // 3. SteamID table (all 6 sites).
    static constexpr uint8_t kExpSidWrite[8] = {0x48u, 0x89u, 0xB4u, 0xC5u, 0x30u, 0x54u, 0x01u, 0x00u};
    CHECK_OK(api->hook_jump(
        kRvaSteamIdWrite, kExpSidWrite, sizeof(kExpSidWrite),
        reinterpret_cast<void*>(&dt_steamid_write_asm), &dt_steamid_write_cont), "steamid_write");

    static constexpr uint8_t kExpSidDup[8] = {0x48u, 0x39u, 0xB4u, 0xCDu, 0x30u, 0x54u, 0x01u, 0x00u};
    CHECK_OK(api->hook_jump(
        kRvaSteamIdDupCheck, kExpSidDup, sizeof(kExpSidDup),
        reinterpret_cast<void*>(&dt_steamid_dup_asm), &dt_steamid_dup_cont), "steamid_dup");

    static constexpr uint8_t kExpSidClear[12] = {
        0x48u, 0xC7u, 0x84u, 0xC6u, 0x30u, 0x54u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    CHECK_OK(api->hook_jump(
        kRvaSteamIdClear, kExpSidClear, sizeof(kExpSidClear),
        reinterpret_cast<void*>(&dt_steamid_clear_asm), &dt_steamid_clear_cont), "steamid_clear");

    static constexpr uint8_t kExpSidRead1[8] = {0x48u, 0x8Bu, 0x9Cu, 0xC1u, 0x30u, 0x54u, 0x01u, 0x00u};
    CHECK_OK(api->hook_jump(
        kRvaSteamIdRead1, kExpSidRead1, sizeof(kExpSidRead1),
        reinterpret_cast<void*>(&dt_steamid_read1_asm), &dt_steamid_read1_cont), "steamid_read1");

    static constexpr uint8_t kExpSidRead2Guard[4] = {0x41u, 0x83u, 0xFCu, 0x07u};
    static constexpr uint8_t kNewSidRead2Guard[4] = {0x41u, 0x83u, 0xFCu, 0x0Fu};
    CHECK_OK(api->patch_bytes(kRvaSteamIdRead2Guard, kExpSidRead2Guard, kNewSidRead2Guard, sizeof(kExpSidRead2Guard)), "steamid_read2_guard");

    static constexpr uint8_t kExpSidRead2[8] = {0x4Eu, 0x8Bu, 0xACu, 0xE3u, 0x30u, 0x54u, 0x01u, 0x00u};
    CHECK_OK(api->hook_jump(
        kRvaSteamIdRead2, kExpSidRead2, sizeof(kExpSidRead2),
        reinterpret_cast<void*>(&dt_steamid_read2_asm), &dt_steamid_read2_cont), "steamid_read2");

    static constexpr uint8_t kExpSidLookup[6] = {0x41u, 0x83u, 0xF8u, 0x07u, 0x77u, 0x0Bu};
    CHECK_OK(api->hook_jump(
        kRvaSteamIdLookupGuard, kExpSidLookup, sizeof(kExpSidLookup),
        reinterpret_cast<void*>(&dt_steamid_lookup_asm), nullptr), "steamid_lookup");

    // 4. Owned-machine roster RB-trees.
    CHECK_OK(api->hook_call(
        kRvaCallRebuildRosterA, kRvaRebuildRosterTrees,
        reinterpret_cast<void*>(&hook_rebuild_roster_trees),
        reinterpret_cast<void**>(&g_stock_rebuild_roster)), "rebuild_roster_a");
    CHECK_OK(api->hook_call(
        kRvaCallRebuildRosterB, kRvaRebuildRosterTrees,
        reinterpret_cast<void*>(&hook_rebuild_roster_trees), nullptr), "rebuild_roster_b");

    static constexpr uint8_t kExpRosterCmp[3] = {0x80u, 0xFAu, 0x07u};
    static constexpr uint8_t kNewRosterCmp[3] = {0x80u, 0xFAu, 0x0Fu};
    CHECK_OK(api->patch_bytes(kRvaRosterSlotCmp, kExpRosterCmp, kNewRosterCmp, sizeof(kExpRosterCmp)), "roster_slot_cmp");

    static constexpr uint8_t kExpRosterSelect[12] = {
        0x49u, 0x8Du, 0x94u, 0x12u, 0x70u, 0x54u, 0x01u, 0x00u, 0x48u, 0x0Fu, 0x45u, 0xC2u
    };
    CHECK_OK(api->hook_jump(
        kRvaRosterSelectTree, kExpRosterSelect, sizeof(kExpRosterSelect),
        reinterpret_cast<void*>(&dt_roster_get_asm), &dt_roster_get_cont), "roster_select");

    // 5. Hold pairs + unified leave/reset cleanup.
    static constexpr uint8_t kExpHoldGuard[3] = {0x83u, 0xF8u, 0x07u};
    static constexpr uint8_t kNewHoldGuard[3] = {0x83u, 0xF8u, 0x0Fu};
    CHECK_OK(api->patch_bytes(kRvaHoldWriteGuard, kExpHoldGuard, kNewHoldGuard, sizeof(kExpHoldGuard)), "hold_guard");

    static constexpr uint8_t kExpHoldStore[14] = {
        0x89u, 0x94u, 0xC5u, 0x10u, 0x0Eu, 0x01u, 0x00u,
        0x89u, 0x8Cu, 0xC5u, 0x14u, 0x0Eu, 0x01u, 0x00u
    };
    CHECK_OK(api->hook_jump(
        kRvaHoldWriteStore, kExpHoldStore, sizeof(kExpHoldStore),
        reinterpret_cast<void*>(&dt_hold_write_asm), &dt_hold_write_cont), "hold_store");

    CHECK_OK(api->hook_call(
        kRvaCallClearHoldA, kRvaClearPlayerHoldPairs,
        reinterpret_cast<void*>(&hook_clear_player_hold_pairs),
        reinterpret_cast<void**>(&g_stock_clear_hold)), "clear_hold_a");
    CHECK_OK(api->hook_call(kRvaCallClearHoldB, kRvaClearPlayerHoldPairs, reinterpret_cast<void*>(&hook_clear_player_hold_pairs), nullptr), "clear_hold_b");
    CHECK_OK(api->hook_call(kRvaCallClearHoldC, kRvaClearPlayerHoldPairs, reinterpret_cast<void*>(&hook_clear_player_hold_pairs), nullptr), "clear_hold_c");
    CHECK_OK(api->hook_call(kRvaCallClearHoldD, kRvaClearPlayerHoldPairs, reinterpret_cast<void*>(&hook_clear_player_hold_pairs), nullptr), "clear_hold_d");

    // 6. Replay windows (4 channels + channel-2 slot guard).
    static constexpr uint8_t kExpCh2Guard[3] = {0x83u, 0xFAu, 0x07u};
    static constexpr uint8_t kNewCh2Guard[3] = {0x83u, 0xFAu, 0x0Fu};
    CHECK_OK(api->patch_bytes(kRvaCheckReplayCh2Guard, kExpCh2Guard, kNewCh2Guard, sizeof(kExpCh2Guard)), "replay_ch2_fn_guard");

    static constexpr uint8_t kExpRep0[9] = {0x83u, 0xF8u, 0x07u, 0x0Fu, 0x87u, 0xC3u, 0xFEu, 0xFFu, 0xFFu};
    CHECK_OK(api->hook_jump(kRvaReplayCh0Check, kExpRep0, sizeof(kExpRep0), reinterpret_cast<void*>(&dt_replay_ch0_asm), &dt_replay_ch0_stock), "replay_ch0");

    static constexpr uint8_t kExpRep1[9] = {0x83u, 0xFEu, 0x07u, 0x0Fu, 0x87u, 0x02u, 0x06u, 0x00u, 0x00u};
    CHECK_OK(api->hook_jump(kRvaReplayCh1Check, kExpRep1, sizeof(kExpRep1), reinterpret_cast<void*>(&dt_replay_ch1_asm), &dt_replay_ch1_stock), "replay_ch1");

    static constexpr uint8_t kExpRep2[9] = {0x83u, 0xFAu, 0x07u, 0x0Fu, 0x87u, 0xB8u, 0x19u, 0x00u, 0x00u};
    CHECK_OK(api->hook_jump(kRvaReplayCh2Check, kExpRep2, sizeof(kExpRep2), reinterpret_cast<void*>(&dt_replay_ch2_asm), &dt_replay_ch2_stock), "replay_ch2");

    static constexpr uint8_t kExpRep3[9] = {0x83u, 0xFFu, 0x07u, 0x0Fu, 0x87u, 0xB9u, 0x00u, 0x00u, 0x00u};
    CHECK_OK(api->hook_jump(kRvaReplayCh3Check, kExpRep3, sizeof(kExpRep3), reinterpret_cast<void*>(&dt_replay_ch3_asm), &dt_replay_ch3_stock), "replay_ch3");

    // 7. Remote bed grain mass (receive + 7 summation call sites).
    static constexpr uint8_t kExpGrainGuard[8] = {0x83u, 0xBCu, 0x24u, 0x10u, 0x05u, 0x00u, 0x00u, 0x07u};
    static constexpr uint8_t kNewGrainGuard[8] = {0x83u, 0xBCu, 0x24u, 0x10u, 0x05u, 0x00u, 0x00u, 0x0Fu};
    CHECK_OK(api->patch_bytes(kRvaRemoteGrainGuard, kExpGrainGuard, kNewGrainGuard, sizeof(kExpGrainGuard)), "grain_guard");

    static constexpr uint8_t kExpGrainStore[24] = {
        0x48u, 0x69u, 0xC0u, 0x60u, 0x03u, 0x00u, 0x00u,
        0x48u, 0x03u, 0x85u, 0x40u, 0x5Au, 0x01u, 0x00u,
        0xC4u, 0xA1u, 0x7Au, 0x11u, 0x84u, 0x88u, 0x28u, 0x03u, 0x00u, 0x00u
    };
    CHECK_OK(api->hook_jump(
        kRvaRemoteGrainStore, kExpGrainStore, sizeof(kExpGrainStore),
        reinterpret_cast<void*>(&dt_grain_store_asm), &dt_grain_store_cont), "grain_store");

    for (size_t i = 0; i < 7u; ++i) {
        CHECK_OK(api->hook_call(
            kRvaCallSumBedGrain[i], kRvaSumBedGrainMass,
            reinterpret_cast<void*>(&hook_sum_bed_grain_mass),
            i == 0u ? reinterpret_cast<void**>(&g_stock_sum_bed_grain) : nullptr), "sum_bed_grain");
    }

    // 8. 16-bit direct-P2P mask (ComputeP2PMask + ShouldAcceptP2P).
    for (size_t i = 0; i < 4u; ++i) {
        CHECK_OK(api->hook_call(
            kRvaCallComputeP2p[i], kRvaComputeP2pMask,
            reinterpret_cast<void*>(&hook_compute_p2p_mask), nullptr), "compute_p2p_mask");
    }

    static constexpr uint8_t kExpAcceptP2p[11] = {
        0x48u, 0x83u, 0xECu, 0x28u, 0x4Cu, 0x8Bu, 0x49u, 0x08u, 0x4Cu, 0x8Bu, 0x01u
    };
    CHECK_OK(api->hook_jump(
        kRvaShouldAcceptP2p, kExpAcceptP2p, sizeof(kExpAcceptP2p),
        reinterpret_cast<void*>(&hook_should_accept_p2p), nullptr), "should_accept_p2p");

    api->log(DT_LOG_INFO, "sixteen-player",
             "Dirt Town 16-Player Co-op initialized (slots 0..15 active across avatars, SteamIDs, rosters, holds, replay windows, bed mass, and 16-bit P2P)");
    return DT_MOD_OK;
}
