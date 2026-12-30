/* Dirt Town Multiplayer Terrain Sync & Deflate Pipeline Rework (Worker C).
 *
 * Implements dt_mp_opt::init_mp_terrain_opt(const DtHostApi* api) for supported
 * Steam builds as a freestanding Win64 compilation unit (zero CRT dependencies):
 *   1. Peer dirty-block eviction cap raised from 32 -> 256 at all 3 peer init sites.
 *   2. Persistent 320 KiB pooled miniz tdefl_compressor slot at write_deflated_payload
 *      (eliminates per-packet 319,352-byte malloc/free churn, 100% RFC-1950 bit-exact).
 *   3. Zero-alloc / pre-reserved serializers for Packet 0x07 (37-plane delta transpose
 *      + 4-slot exact-match cohort wire cache), Packet 0x0C (persistent raw scratch +
 *      pre-reserved wire buffer), and Packet 0x14 (zero-alloc 4 KiB raw buffer).
 *   4. Smooth non-cliff adaptive terrain-diff backpressure & per-peer scaled budget
 *      (4..32 KiB/tick, pause only >= 256 KiB inflight or >= 500 ms lag), raised whole-
 *      block steady-state cap (32 -> 128 KiB) and lag ceiling (200 -> 500 ms), and O(1)
 *      lazy-resynced per-peer 8,192-block bitset whole-block queue deduplication.
 */

#include "mp_shared_state.h"
#include "mp_terrain_opt.h"

extern "C" __declspec(dllimport) void* __stdcall VirtualAlloc(void*, size_t, uint32_t, uint32_t);

// Symbols shared with the naked mid-function backpressure trampoline.
extern "C" {
void* dt_terrain_diff_proceed_addr = nullptr;
void* dt_terrain_diff_skip_addr = nullptr;

// Replaces the stock 64 KiB / 200 ms cliff check at terrain-diff pump +0x74F.
// Entry state:
//   %rax        = effective channel-1 inflight bytes for current peer (uint64_t)
//   0x98(%rsp)  = pointer to current Peer* iterator entry
//   0x28(%rsp)  = per-peer terrain-diff byte budget stack slot
// Clobbers only volatile scratch registers %rax, %rcx, %rdx; preserves %rsp,
// all callee-saved registers, and all XMM/YMM registers.
__attribute__((naked)) void dt_terrain_diff_backpressure_asm() {
    __asm__ __volatile__(
        "movq 0x98(%%rsp), %%rcx\n\t"
        "movq (%%rcx), %%rcx\n\t"
        "movl 0xa8(%%rcx), %%edx\n\t"
        // Hard limits: inflight >= 256 KiB (0x40000) or lag_ms >= 500 -> skip peer.
        "cmpq $0x40000, %%rax\n\t"
        "jae 9f\n\t"
        "cmpl $500, %%edx\n\t"
        "jge 9f\n\t"
        // Queue-pressure budget in bytes: <64 KiB -> 32 KiB, <192 KiB -> 12 KiB, else 4 KiB.
        "movl $0x8000, %%ecx\n\t"
        "cmpq $0x10000, %%rax\n\t"
        "jb 1f\n\t"
        "movl $0x3000, %%ecx\n\t"
        "cmpq $0x30000, %%rax\n\t"
        "jb 1f\n\t"
        "movl $0x1000, %%ecx\n\t"
        "1:\n\t"
        // Lag budget in bytes (signed lag_ms): <150 ms -> 32 KiB, <300 ms -> 16 KiB, else 4 KiB.
        "movl $0x8000, %%eax\n\t"
        "cmpl $150, %%edx\n\t"
        "jl 2f\n\t"
        "movl $0x4000, %%eax\n\t"
        "cmpl $300, %%edx\n\t"
        "jl 2f\n\t"
        "movl $0x1000, %%eax\n\t"
        "2:\n\t"
        // budget = min(q_budget, l_budget); write to per-peer budget slot [rsp + 0x28].
        "cmpq %%rax, %%rcx\n\t"
        "cmovaq %%rax, %%rcx\n\t"
        "movq %%rcx, 0x28(%%rsp)\n\t"
        "jmp *dt_terrain_diff_proceed_addr(%%rip)\n\t"
        "9:\n\t"
        "jmp *dt_terrain_diff_skip_addr(%%rip)\n\t"
        :
        :
        : "memory"
    );
}

// Build 27601761 variant: inflight bytes in %rsi, Peer* iterator at 0x88(%rsp), budget slot at 0x20(%rsp).
__attribute__((naked)) void dt_terrain_diff_backpressure_27601761_asm() {
    __asm__ __volatile__(
        "movq 0x88(%%rsp), %%rcx\n\t"
        "movq (%%rcx), %%rcx\n\t"
        "movl 0xa8(%%rcx), %%edx\n\t"
        // Hard limits: inflight >= 256 KiB (0x40000) or lag_ms >= 500 -> skip peer.
        "cmpq $0x40000, %%rsi\n\t"
        "jae 9f\n\t"
        "cmpl $500, %%edx\n\t"
        "jge 9f\n\t"
        // Queue-pressure budget in bytes: <64 KiB -> 32 KiB, <192 KiB -> 12 KiB, else 4 KiB.
        "movl $0x8000, %%ecx\n\t"
        "cmpq $0x10000, %%rsi\n\t"
        "jb 1f\n\t"
        "movl $0x3000, %%ecx\n\t"
        "cmpq $0x30000, %%rsi\n\t"
        "jb 1f\n\t"
        "movl $0x1000, %%ecx\n\t"
        "1:\n\t"
        // Lag budget in bytes (signed lag_ms): <150 ms -> 32 KiB, <300 ms -> 16 KiB, else 4 KiB.
        "movl $0x8000, %%eax\n\t"
        "cmpl $150, %%edx\n\t"
        "jl 2f\n\t"
        "movl $0x4000, %%eax\n\t"
        "cmpl $300, %%edx\n\t"
        "jl 2f\n\t"
        "movl $0x1000, %%eax\n\t"
        "2:\n\t"
        // budget = min(q_budget, l_budget); write to per-peer budget slot [rsp + 0x20].
        "cmpq %%rax, %%rcx\n\t"
        "cmovaq %%rax, %%rcx\n\t"
        "movq %%rcx, 0x20(%%rsp)\n\t"
        "jmp *dt_terrain_diff_proceed_addr(%%rip)\n\t"
        "9:\n\t"
        "jmp *dt_terrain_diff_skip_addr(%%rip)\n\t"
        :
        :
        : "memory"
    );
}

// Build 27700264 variant: inflight bytes in %rbx, Peer** iterator in %r15, budget slot at 0x38(%rsp).
__attribute__((naked)) void dt_terrain_diff_backpressure_27700264_asm() {
    __asm__ __volatile__(
        "movq (%%r15), %%rcx\n\t"
        "movl 0xa8(%%rcx), %%edx\n\t"
        // Hard limits: inflight >= 256 KiB (0x40000) or lag_ms >= 500 -> skip peer.
        "cmpq $0x40000, %%rbx\n\t"
        "jae 9f\n\t"
        "cmpl $500, %%edx\n\t"
        "jge 9f\n\t"
        // Queue-pressure budget in bytes: <64 KiB -> 32 KiB, <192 KiB -> 12 KiB, else 4 KiB.
        "movl $0x8000, %%ecx\n\t"
        "cmpq $0x10000, %%rbx\n\t"
        "jb 1f\n\t"
        "movl $0x3000, %%ecx\n\t"
        "cmpq $0x30000, %%rbx\n\t"
        "jb 1f\n\t"
        "movl $0x1000, %%ecx\n\t"
        "1:\n\t"
        // Lag budget in bytes (signed lag_ms): <150 ms -> 32 KiB, <300 ms -> 16 KiB, else 4 KiB.
        "movl $0x8000, %%eax\n\t"
        "cmpl $150, %%edx\n\t"
        "jl 2f\n\t"
        "movl $0x4000, %%eax\n\t"
        "cmpl $300, %%edx\n\t"
        "jl 2f\n\t"
        "movl $0x1000, %%eax\n\t"
        "2:\n\t"
        // budget = min(q_budget, l_budget); write to per-peer budget slot [rsp + 0x38].
        "cmpq %%rax, %%rcx\n\t"
        "cmovaq %%rax, %%rcx\n\t"
        "movq %%rcx, 0x38(%%rsp)\n\t"
        "jmp *dt_terrain_diff_proceed_addr(%%rip)\n\t"
        "9:\n\t"
        "jmp *dt_terrain_diff_skip_addr(%%rip)\n\t"
        :
        :
        : "memory"
    );
}
} // extern "C"

namespace dt_mp_opt {
namespace {

// ---------------------------------------------------------------------------
// Verified Steam build profiles
// ---------------------------------------------------------------------------

struct MpTerrainProfile {
    uint32_t operator_new;
    uint32_t operator_delete;
    uint32_t mz_deflate_init2;
    uint32_t mz_deflate;
    uint32_t mz_deflate_end;
    uint32_t mz_compress2;
    uint32_t mz_compress_bound;
    uint32_t append_sublayer_rle;
    uint32_t serialize_pkt0c_trailing;
    uint32_t uset_erase_u32;
    uint32_t uset_insert_u32;
    uint32_t vec_u32_realloc_append;
    uint32_t dirty_cap_socket_accept;
    uint32_t dirty_cap_steam_accept;
    uint32_t dirty_cap_steam_dial;
    uint32_t call_mz_compress2_in_wire;
    uint32_t serialize_pkt07;
    uint32_t call_pkt07_pump;
    uint32_t call_pkt07_relay;
    uint32_t call_pkt07_replay;
    uint32_t serialize_pkt0c;
    uint32_t call_pkt0c_live_pump;
    uint32_t call_pkt0c_join_pump;
    uint32_t call_pkt0c_batch_send;
    uint32_t serialize_pkt14;
    uint32_t call_pkt14_live_pump;
    uint32_t call_pkt14_join_pump;
    uint32_t terrain_diff_budget_mask_imm;
    uint32_t terrain_diff_proceed;
    uint32_t terrain_diff_stall_gate;
    uint32_t terrain_diff_skip;
    uint32_t enqueue_whole_block_dedup;
    uint32_t call_dedup_terrain;
    uint32_t call_dedup_water;
    uint32_t whole_block_steady_cap_imm;
    uint32_t whole_block_lag_limit_imm;
    size_t off_world_terrain_enq;
    size_t off_world_water_enq;
    // Packet 0x0C BlockSyncEntry layout (build 27184849 inserted a u32 at +0x10, shifting trailing vecs by +0x08).
    size_t pkt0c_hdr_bytes;
    size_t off_pkt0c_cells;
    size_t off_pkt0c_floats;
    size_t off_pkt0c_subvecs;
    size_t off_pkt0c_trailing;
};

constexpr MpTerrainProfile kMpTerrain27700264 = {
    0x1B24CE0u, 0x1B24C60u,
    0x17DB3D0u, 0x17E0C20u, 0x17E1460u, 0x17DB7C0u, 0x17DBA60u,
    0x2440u, 0x881B00u,
    0x129C1C0u, 0x129C1F0u, 0u,
    0xB3C0F6u, 0xB3C523u, 0u,
    0x89FBDDu,
    0x8A4A80u, 0xB418AFu, 0xB72A74u, 0xB891DDu,
    0x8A4260u, 0xB43075u, 0x8A467Au, 0xB87330u,
    0x89FE80u, 0xB4403Cu, 0x8A001Au,
    0xB413ECu, 0xB4157Bu, 0xB41572u, 0xB4158Au,
    0xB3D150u, 0xB3D74Eu, 0xB3D84Au,
    0xB4282Fu, 0xB428E4u,
    0xD620u, 0xD624u,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27634278 = {
    0x1C974D0u, 0x1C97450u,
    0x18B5B90u, 0x18BB3E0u, 0x18BBC20u, 0x18B5F80u, 0x18B6220u,
    0x891100u, 0x89C490u,
    0x1BF50C0u, 0x1BF4CA0u, 0u,
    0xBAA722u, 0xBB1C35u, 0u,
    0x8BEC0Du,
    0x8D1050u, 0xBB8BD6u, 0xBD389Fu, 0xBF4DF9u,
    0x8C3440u, 0xBB3A68u, 0x8C387Au, 0xBE76D8u,
    0x8BEEE0u, 0xBB45C6u, 0x8BF09Au,
    0xBB7CFEu, 0xBB7D97u, 0xBB80B7u, 0xBB80DBu,
    0xBB5FB0u, 0xBB6785u, 0xBB686Cu,
    0xBB2B07u, 0xBB2BE5u,
    0xD658u, 0xD65Cu,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27601761 = {
    0x1C73E10u, 0x1C73D90u,
    0x1893B50u, 0x18993A0u, 0x1899BE0u, 0x1893F40u, 0x18941E0u,
    0x889640u, 0x8949D0u,
    0x1BD1BC0u, 0x1BD17A0u, 0u,
    0xBA40F2u, 0xBAB635u, 0u,
    0x8B714Du,
    0x8C9590u, 0xBB25D6u, 0xBCD444u, 0xBEE179u,
    0x8BB980u, 0xBAD468u, 0x8BBDBAu, 0xBE0ED8u,
    0x8B7420u, 0xBADFC6u, 0x8B75DAu,
    0xBB16FEu, 0xBB1797u, 0xBB1AB7u, 0xBB1ADBu,
    0xBAF9B0u, 0xBB0185u, 0xBB026Cu,
    0xBAC507u, 0xBAC5E5u,
    0xEBA8u, 0xEBACu,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27267753 = {
    0x1B55180u, 0x1B55100u,
    0x17D8490u, 0x17D8640u, 0x17D87F0u, 0x17D8880u, 0x17D8B20u,
    0x7B44C0u, 0x7C3000u,
    0x1A8A400u, 0x1A89FE0u, 0x1B0B060u,
    0xAF30DAu, 0xAF36BAu, 0xAFB848u,
    0x7E8B57u,
    0x7F7290u, 0xAFD11Fu, 0xB1E126u, 0xB3FF15u,
    0x7E9010u, 0xB050CBu, 0x7EA67Au, 0xB3752Cu,
    0x7E8BB0u, 0xB053E6u, 0x7EA5EAu,
    0xAFC7CEu, 0xAFC867u, 0xAFCE9Fu, 0xAFCEC2u,
    0xAFE3F0u, 0xAFEBD3u, 0xAFED2Cu,
    0xB04B13u, 0xB04BFFu,
    0x105C0u, 0x105C4u,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27535554 = {
    0x1CFA9F0u, 0x1CFA970u,
    0x19067D0u, 0x190C020u, 0x190C860u, 0x1906BC0u, 0x1906E60u,
    0x8B1100u, 0x8BC490u,
    0x1C5BB40u, 0x1C5B720u, 0u,
    0xBFE222u, 0xC058D5u, 0u,
    0x8DEE0Du,
    0x8F1310u, 0xC0C896u, 0xC25FC3u, 0xC4C729u,
    0x8E3640u, 0xC07728u, 0x8E3A7Au, 0xC3F2D8u,
    0x8DF0E0u, 0xC08286u, 0x8DF29Au,
    0xC0B9BEu, 0xC0BA57u, 0xC0BD77u, 0xC0BD9Bu,
    0xC09C70u, 0xC0A445u, 0xC0A52Cu,
    0xC067C7u, 0xC068A5u,
    0x10478u, 0x1047Cu,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27489676 = {
    0x1CFCE40u, 0x1CFCDC0u,
    0x1966650u, 0x1966800u, 0x19669B0u, 0x1966A40u, 0x1966CE0u,
    0x8B5FC0u, 0x8C4B00u,
    0x1C2BA00u, 0x1C2B5E0u, 0x1CB2BE0u,
    0xC208B0u, 0xC20E8Eu, 0xC2A124u,
    0x8E9562u,
    0x8FBAD0u, 0xC2B9DFu, 0xC50E60u, 0xC6F945u,
    0x8E9AE0u, 0xC33D4Bu, 0x8ECE9Au, 0xC66F0Cu,
    0x8E97E0u, 0xC34066u, 0x8ECE0Au,
    0xC2B08Eu, 0xC2B127u, 0xC2B75Fu, 0xC2B782u,
    0xC2CCB0u, 0xC2D493u, 0xC2D5ECu,
    0xC33793u, 0xC3387Fu,
    0x101A8u, 0x101ACu,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27427751 = {
    0x1CE5A00u, 0x1CE5980u,
    0x1950290u, 0x1950440u, 0x19505F0u, 0x1950680u, 0x1950920u,
    0x8ABE40u, 0x8BA980u,
    0x1C14DC0u, 0x1C149A0u, 0x1C9BAE0u,
    0xC161F0u, 0xC167CEu, 0xC1FA64u,
    0x8DF3E2u,
    0x8F1950u, 0xC2131Fu, 0xC467A0u, 0xC65285u,
    0x8DF960u, 0xC2968Bu, 0x8E2D1Au, 0xC5C84Cu,
    0x8DF660u, 0xC299A6u, 0x8E2C8Au,
    0xC209CEu, 0xC20A67u, 0xC2109Fu, 0xC210C2u,
    0xC225F0u, 0xC22DD3u, 0xC22F2Cu,
    0xC290D3u, 0xC291BFu,
    0x10168u, 0x1016Cu,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27397682 = {
    0x1CC2B00u, 0x1CC2A80u,
    0x192E990u, 0x192EB40u, 0x192ECF0u, 0x192ED80u, 0x192F020u,
    0x89E600u, 0x8AD140u,
    0x1BF1980u, 0x1BF1560u, 0x1C78C20u,
    0xC069F0u, 0xC06FCEu, 0xC102A4u,
    0x8D1BA2u,
    0x8E4110u, 0xC11B5Fu, 0xC35F2Du, 0xC55935u,
    0x8D2120u, 0xC19ECBu, 0x8D54DAu, 0xC4CF0Cu,
    0x8D1E20u, 0xC1A1E6u, 0x8D544Au,
    0xC1120Eu, 0xC112A7u, 0xC118DFu, 0xC11902u,
    0xC12E30u, 0xC13613u, 0xC1376Cu,
    0xC19913u, 0xC199FFu,
    0x10050u, 0x10054u,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27366926 = {
    0x1C0E800u, 0x1C0E780u,
    0x188D550u, 0x188D700u, 0x188D8B0u, 0x188D940u, 0x188DBE0u,
    0x852AC0u, 0x861600u,
    0x1B430C0u, 0x1B42CA0u, 0x1BC5F60u,
    0xB9FD10u, 0xBA02EEu, 0xBA92DCu,
    0x8869B2u,
    0x896DD0u, 0xBAAB9Fu, 0xBCF693u, 0xBED835u,
    0x886F30u, 0xBB2F0Bu, 0x8893DAu, 0xBE4E0Cu,
    0x886C30u, 0xBB3226u, 0x88934Au,
    0xBAA24Eu, 0xBAA2E7u, 0xBAA91Fu, 0xBAA942u,
    0xBABE70u, 0xBAC653u, 0xBAC7ACu,
    0xBB2953u, 0xBB2A3Fu,
    0xFF80u, 0xFF84u,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27314317 = {
    0x1BA5B40u, 0x1BA5AC0u,
    0x1826310u, 0x18264C0u, 0x1826670u, 0x1826700u, 0x18269A0u,
    0x8044C0u, 0x813000u,
    0x1ADA800u, 0x1ADA3E0u, 0x1B5C820u,
    0xB44EDAu, 0xB454BAu, 0xB4D648u,
    0x838A57u,
    0x8471D0u, 0xB4EF1Fu, 0xB6FF26u, 0xB91CD5u,
    0x838F10u, 0xB56ECBu, 0x83A57Au, 0xB892ECu,
    0x838AB0u, 0xB571E6u, 0x83A4EAu,
    0xB4E5CEu, 0xB4E667u, 0xB4EC9Fu, 0xB4ECC2u,
    0xB501F0u, 0xB509D3u, 0xB50B2Cu,
    0xB56913u, 0xB569FFu,
    0x10600u, 0x10604u,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27290801 = {
    0x1B95D40u, 0x1B95CC0u,
    0x1817A10u, 0x1817BC0u, 0x1817D70u, 0x1817E00u, 0x18180A0u,
    0x7ED380u, 0x7FBEC0u,
    0x1AC9C40u, 0x1AC9820u, 0x1B4AE60u,
    0xB2D09Au, 0xB2D67Au, 0xB35808u,
    0x821917u,
    0x830090u, 0xB370DFu, 0xB580E6u, 0xB79EA5u,
    0x821DD0u, 0xB3F08Bu, 0x82343Au, 0xB714ACu,
    0x821970u, 0xB3F3A6u, 0x8233AAu,
    0xB3678Eu, 0xB36827u, 0xB36E5Fu, 0xB36E82u,
    0xB383B0u, 0xB38B93u, 0xB38CECu,
    0xB3EAD3u, 0xB3EBBFu,
    0x105E0u, 0x105E4u,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27184849 = {
    0x1B43C40u, 0x1B43BC0u,
    0x189F110u, 0x189F2C0u, 0x189F470u, 0x189F500u, 0x189F7A0u,
    0x707040u, 0x716300u,
    0x1A7B4A0u, 0x1A7B020u, 0x1AF80C0u,
    0xB6E87Au, 0xB6EE5Au, 0xB76A68u,
    0x73A817u,
    0x747B90u, 0xB7831Fu, 0xB99B16u, 0xBB91E5u,
    0x73FC00u, 0xB81191u, 0xB7D9EEu, 0xBB048Cu,
    0x73A870u, 0xB8142Cu, 0xB7DEECu,
    0xB779CEu, 0xB77A67u, 0xB7809Fu, 0xB780C2u,
    0xB795F0u, 0xB79DD3u, 0xB79F2Cu,
    0xB80C1Bu, 0xB80D1Fu,
    0x10388u, 0x1038Cu,
    17u, 0x18u, 0x30u, 0x48u, 0x60u,
};

constexpr MpTerrainProfile kMpTerrain27140130 = {
    0x1ACC5C0u, 0x1ACC540u,
    0x182BDD0u, 0x182BF80u, 0x182C130u, 0x182C1C0u, 0x182C460u,
    0x6D6E80u, 0x6E6740u,
    0x1A05CE0u, 0x1A05860u, 0x1A80AC0u,
    0xB2E69Au, 0xB2EC7Au, 0xB36F48u,
    0x709C67u,
    0x716DD0u, 0xB3881Fu, 0xB58F41u, 0xB752F5u,
    0x711750u, 0xB41661u, 0xB3DEE1u, 0xB6E22Cu,
    0x709CC0u, 0xB4190Cu, 0xB3E3CCu,
    0xB37ECEu, 0xB37F67u, 0xB3859Fu, 0xB385C2u,
    0xB39AF0u, 0xB3A2D3u, 0xB3A42Cu,
    0xB4110Fu, 0xB4120Fu,
    0x101D0u, 0x101D4u,
    13u, 0x10u, 0x28u, 0x40u, 0x58u,
};

const MpTerrainProfile* g_terrain_prof = &kMpTerrain27184849;
size_t g_off_world_terrain_enq = kMpTerrain27184849.off_world_terrain_enq;
size_t g_off_world_water_enq = kMpTerrain27184849.off_world_water_enq;

// ---------------------------------------------------------------------------
// Game ABI structs & function pointers
// ---------------------------------------------------------------------------

// MinGW libstdc++ std::vector<uint8_t> layout.
struct StdVecU8 {
    uint8_t* begin;
    uint8_t* end;
    uint8_t* cap;
};
static_assert(sizeof(StdVecU8) == 24u, "StdVecU8 must be 24 bytes");

// MinGW libstdc++ std::vector<uint32_t> layout.
struct StdVecU32 {
    uint32_t* begin;
    uint32_t* end;
    uint32_t* cap;
};

// MinGW libstdc++ _Hashtable node & header for std::unordered_set<uint32_t>.
struct UsetNodeU32 {
    UsetNodeU32* next;
    uint32_t key;
};

struct StdUnorderedSetU32 {
    UsetNodeU32*** buckets;
    size_t bucket_count;
    UsetNodeU32* before_head;
    size_t element_count;
};

struct UsetInsertPair {
    void* iterator_node;
    uint64_t inserted;
};

// Miniz mz_stream layout verified on Win64 (LLP64: unsigned long is 32-bit).
using MzAllocFn = void* (DT_WIN_ABI *)(void* opaque, size_t items, size_t size);
using MzFreeFn = void (DT_WIN_ABI *)(void* opaque, void* address);

struct MzStream {
    const uint8_t* next_in; // +0x00
    uint32_t avail_in;      // +0x08
    uint32_t total_in;      // +0x0C
    uint8_t* next_out;      // +0x10
    uint32_t avail_out;     // +0x18
    uint32_t total_out;     // +0x1C
    const char* msg;        // +0x20
    void* state;            // +0x28
    MzAllocFn zalloc;       // +0x30
    MzFreeFn zfree;         // +0x38
    void* opaque;           // +0x40
    int32_t data_type;      // +0x48
    uint32_t adler;         // +0x4C
    uint32_t reserved;      // +0x50
    uint32_t pad54;         // +0x54
};
static_assert(sizeof(MzStream) == 0x58u, "MzStream must be 0x58 bytes");

constexpr int32_t kMzOk = 0;
constexpr int32_t kMzStreamEnd = 1;
constexpr int32_t kMzStreamError = -2;
constexpr int32_t kMzBufError = -5;
constexpr int32_t kMzDeflated = 8;
constexpr int32_t kMzDefaultWindowBits = 15;
constexpr int32_t kMzDefaultStrategy = 0;
constexpr int32_t kMzFinish = 4;

using GameNewFn = void* (DT_WIN_ABI *)(size_t);
using GameDeleteFn = void (DT_WIN_ABI *)(void*);

using MzDeflateInit2Fn = int32_t (DT_WIN_ABI *)(
    MzStream*, int32_t level, int32_t method, int32_t window_bits, int32_t mem_level, int32_t strategy);
using MzDeflateFn = int32_t (DT_WIN_ABI *)(MzStream*, int32_t flush);
using MzDeflateEndFn = int32_t (DT_WIN_ABI *)(MzStream*);
using MzCompress2Fn = int32_t (DT_WIN_ABI *)(
    uint8_t* dst, uint32_t* dst_len, const uint8_t* src, uint32_t src_len, int32_t level);
using MzCompressBoundFn = uint32_t (DT_WIN_ABI *)(uint32_t src_len);

using SerializePkt07Fn = void (DT_WIN_ABI *)(const TerrainDiffMsg*, StdVecU8*);
using SerializePkt0CFn = void (DT_WIN_ABI *)(const uint8_t*, StdVecU8*);
using SerializePkt14Fn = void (DT_WIN_ABI *)(const uint8_t*, StdVecU8*);
using AppendSublayerRleFn = void (DT_WIN_ABI *)(StdVecU8*, const void*, size_t);
using SerializePkt0CTrailingFn = void (DT_WIN_ABI *)(const void*, StdVecU8*);

using EnqueueWholeBlockFn = uint8_t (DT_WIN_ABI *)(
    uint8_t* net, uint8_t* world, uint8_t* peer, uint32_t block_id, uint8_t is_water_only);
using UsetEraseU32Fn = size_t (DT_WIN_ABI *)(void* uset, const uint32_t* key);
using UsetInsertU32Fn = void (DT_WIN_ABI *)(UsetInsertPair* sret_out, void* uset, const uint32_t* key);
using VecU32ReallocAppendFn = void (DT_WIN_ABI *)(void* vec, const uint32_t* value);

// ---------------------------------------------------------------------------
// Module state (zero-cost .bss storage, zero DLL file bloat)
// ---------------------------------------------------------------------------

GameNewFn g_game_new = nullptr;
GameDeleteFn g_game_delete = nullptr;

MzDeflateInit2Fn g_mz_deflate_init2 = nullptr;
MzDeflateFn g_mz_deflate = nullptr;
MzDeflateEndFn g_mz_deflate_end = nullptr;
MzCompress2Fn g_stock_mz_compress2 = nullptr;
MzCompressBoundFn g_mz_compress_bound = nullptr;

SerializePkt07Fn g_stock_serialize_pkt07 = nullptr;
SerializePkt0CFn g_stock_serialize_pkt0c = nullptr;
SerializePkt14Fn g_stock_serialize_pkt14 = nullptr;
AppendSublayerRleFn g_append_sublayer_rle = nullptr;
SerializePkt0CTrailingFn g_serialize_pkt0c_trailing = nullptr;

EnqueueWholeBlockFn g_stock_enqueue_whole_block = nullptr;
UsetEraseU32Fn g_uset_erase_u32 = nullptr;
UsetInsertU32Fn g_uset_insert_u32 = nullptr;
VecU32ReallocAppendFn g_vec_u32_realloc_append = nullptr;

// Heap-allocated persistent deflate pool, scratch buffers, and cohort/dedup caches
// (allocated once via VirtualAlloc in init_mp_terrain_opt) to keep PE .data small.
struct MpTerrainHeapState {
    alignas(64) uint8_t deflate_pool_storage[kDeflatePoolSlotBytes];
    alignas(64) uint8_t pkt07_raw_buf[kPkt07ScratchRawBytes];
    Pkt07CohortCache pkt07_cohort_cache;
    Pkt0CCohortCache pkt0c_cohort_cache;
    Pkt14CohortCache pkt14_cohort_cache;
    WholeBlockDedupCache whole_block_dedup;
};
MpTerrainHeapState* g_terrain_heap = nullptr;
#define g_deflate_pool_storage (g_terrain_heap->deflate_pool_storage)
#define g_pkt07_raw_buf (g_terrain_heap->pkt07_raw_buf)
#define g_pkt07_cohort_cache (g_terrain_heap->pkt07_cohort_cache)
#define g_pkt0c_cohort_cache (g_terrain_heap->pkt0c_cohort_cache)
#define g_pkt14_cohort_cache (g_terrain_heap->pkt14_cohort_cache)
#define g_whole_block_dedup (g_terrain_heap->whole_block_dedup)

DeflatePoolSlot g_deflate_pool{};

// Persistent zero-alloc Packet 0x07 scratch buffers + 4-slot cohort wire cache.
volatile uint32_t g_pkt07_scratch_in_use = 0u;
uint32_t g_pkt07_indices[kPkt07ScratchMaxCells];
uint32_t g_pkt07_sort_tmp[kPkt07ScratchMaxCells];

// Persistent game-allocator-backed scratch buffer & 8-slot cohort cache for Packet 0x0C.
volatile uint32_t g_pkt0c_scratch_in_use = 0u;
StdVecU8 g_pkt0c_raw_scratch{};

// Persistent 4 KiB staging buffer & 16-slot cohort cache for Packet 0x14.
volatile uint32_t g_pkt14_scratch_in_use = 0u;
alignas(64) uint32_t g_pkt14_raw_buf[kPkt14WaterCells];

// ---------------------------------------------------------------------------
// Fast freestanding memory helpers & StdVecU8 capacity management
// ---------------------------------------------------------------------------

inline void fast_copy_bytes(uint8_t* dst, const uint8_t* src, size_t n) {
    size_t i = 0u;
    while (i + 8u <= n) {
        auto* d64 = reinterpret_cast<uint64_t*>(dst + i);
        const auto* s64 = reinterpret_cast<const uint64_t*>(src + i);
        *d64 = *s64;
        i += 8u;
    }
    while (i < n) {
        dst[i] = src[i];
        ++i;
    }
}

inline void fast_zero_bytes(uint8_t* dst, size_t n) {
    size_t i = 0u;
    while (i + 8u <= n) {
        *reinterpret_cast<uint64_t*>(dst + i) = 0ull;
        i += 8u;
    }
    while (i < n) {
        dst[i] = 0u;
        ++i;
    }
}

inline size_t t_vec_u8_len(const StdVecU8* v) {
    if (!v || !v->begin)
        return 0u;
    if (g_mp_ctx.vec_size_abi)
        return reinterpret_cast<size_t>(v->end);
    return (v->end >= v->begin) ? static_cast<size_t>(v->end - v->begin) : 0u;
}

inline size_t t_vec_u8_cap(const StdVecU8* v) {
    if (!v || !v->begin)
        return 0u;
    if (g_mp_ctx.vec_size_abi)
        return reinterpret_cast<size_t>(v->cap);
    return (v->cap >= v->begin) ? static_cast<size_t>(v->cap - v->begin) : 0u;
}

inline void t_vec_u8_set_len(StdVecU8* v, size_t len) {
    if (g_mp_ctx.vec_size_abi)
        v->end = reinterpret_cast<uint8_t*>(len);
    else
        v->end = v->begin + len;
}

inline bool ensure_vec_capacity(StdVecU8* vec, size_t min_cap) {
    if (!vec || !g_game_new)
        return false;
    const size_t cur_len = t_vec_u8_len(vec);
    const size_t cur_cap = t_vec_u8_cap(vec);
    if (cur_cap >= min_cap)
        return true;

    size_t new_cap = cur_cap * 2u;
    if (new_cap < min_cap)
        new_cap = min_cap;
    auto* mem = static_cast<uint8_t*>(g_game_new(new_cap));
    if (!mem)
        return false;
    if (cur_len != 0u)
        fast_copy_bytes(mem, vec->begin, cur_len);
    if (vec->begin != nullptr && g_game_delete)
        g_game_delete(vec->begin);
    vec->begin = mem;
    if (g_mp_ctx.vec_size_abi) {
        vec->end = reinterpret_cast<uint8_t*>(cur_len);
        vec->cap = reinterpret_cast<uint8_t*>(new_cap);
    } else {
        vec->end = mem + cur_len;
        vec->cap = mem + new_cap;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Hook 2: Pooled 320 KiB Miniz tdefl_compressor (bit-exact RFC-1950 zlib)
// ---------------------------------------------------------------------------

void* DT_WIN_ABI pooled_mz_zalloc(void* opaque, size_t items, size_t size) {
    if (!opaque || items == 0u || size == 0u)
        return nullptr;
    if (items > (kDeflatePoolSlotBytes / size))
        return nullptr;
    return opaque;
}

void DT_WIN_ABI pooled_mz_zfree(void*, void*) {
    // Persistent .bss compressor slot; released by atomic guard on return.
}

int32_t DT_WIN_ABI hook_mz_compress2_pooled(
    uint8_t* dst,
    uint32_t* dst_len,
    const uint8_t* src,
    uint32_t src_len,
    int32_t level
) {
    if (!dst_len)
        return kMzStreamError;

    uint8_t* slot = g_deflate_pool.try_acquire(kMinizCompressorSize);
    if (!slot || !g_mz_deflate_init2 || !g_mz_deflate || !g_mz_deflate_end) {
        return g_stock_mz_compress2
            ? g_stock_mz_compress2(dst, dst_len, src, src_len, level)
            : kMzStreamError;
    }

    MzStream stream{};
    stream.next_in = src;
    stream.avail_in = src_len;
    stream.next_out = dst;
    stream.avail_out = *dst_len;
    stream.zalloc = &pooled_mz_zalloc;
    stream.zfree = &pooled_mz_zfree;
    stream.opaque = slot;

    int32_t status = g_mz_deflate_init2(
        &stream,
        level,
        kMzDeflated,
        kMzDefaultWindowBits,
        9,
        kMzDefaultStrategy
    );
    if (status != kMzOk) {
        g_deflate_pool.release(slot);
        return g_stock_mz_compress2
            ? g_stock_mz_compress2(dst, dst_len, src, src_len, level)
            : status;
    }

    status = g_mz_deflate(&stream, kMzFinish);
    if (status != kMzStreamEnd) {
        g_mz_deflate_end(&stream);
        g_deflate_pool.release(slot);
        return (status == kMzOk) ? kMzBufError : status;
    }

    *dst_len = stream.total_out;
    g_mz_deflate_end(&stream);
    g_deflate_pool.release(slot);
    return kMzOk;
}

// Appends `[u32 comp_len][u32 raw_len][zlib_level1(raw)]` to `out` in a single capacity reserve.
inline bool append_deflated_payload_fast(StdVecU8* out, const uint8_t* raw, size_t raw_len) {
    if (!out || !g_mz_compress_bound || raw_len > 0x7FFFFFFFu)
        return false;
    const uint32_t raw_u32 = static_cast<uint32_t>(raw_len);
    uint32_t comp_len = g_mz_compress_bound(raw_u32);
    const size_t base_off = t_vec_u8_len(out);
    if (!ensure_vec_capacity(out, base_off + kPkt07DeflateHeaderBytes + static_cast<size_t>(comp_len)))
        return false;

    uint8_t* hdr = out->begin + base_off;
    const int32_t rc = hook_mz_compress2_pooled(
        hdr + kPkt07DeflateHeaderBytes,
        &comp_len,
        raw,
        raw_u32,
        1
    );
    if (rc != kMzOk)
        return false;

    write_le32(hdr, comp_len);
    write_le32(hdr + 4u, raw_u32);
    t_vec_u8_set_len(out, base_off + kPkt07DeflateHeaderBytes + static_cast<size_t>(comp_len));
    return true;
}

// ---------------------------------------------------------------------------
// Hook 3A: Zero-alloc Packet 0x07 serializer + 4-slot cohort wire cache
// ---------------------------------------------------------------------------

void DT_WIN_ABI hook_serialize_pkt07(const TerrainDiffMsg* msg, StdVecU8* out) {
    if (!msg || !out) {
        if (g_stock_serialize_pkt07)
            g_stock_serialize_pkt07(msg, out);
        return;
    }

    const bool size_abi = g_mp_ctx.vec_size_abi;
    const size_t cell_count = vec_elem_count(&msg->beg, kPkt07CellStride, size_abi);

    const size_t raw_size = (cell_count != 0u)
        ? compute_pkt07_raw_size(msg->beg, cell_count, size_abi)
        : 0u;

    const bool fits_scratch = (cell_count <= kPkt07ScratchMaxCells) && (raw_size <= kPkt07ScratchRawBytes);
    if (!fits_scratch || __atomic_exchange_n(&g_pkt07_scratch_in_use, 1u, __ATOMIC_ACQUIRE) != 0u) {
        // Pre-reserve out buffer and delegate oversized or reentrant calls to stock serializer.
        if (g_mz_compress_bound && raw_size <= 0x7FFFFFFFu) {
            const size_t cur_len = t_vec_u8_len(out);
            const size_t bound = static_cast<size_t>(g_mz_compress_bound(static_cast<uint32_t>(raw_size)));
            ensure_vec_capacity(out, cur_len + kPkt07HeaderBytes + kPkt07DeflateHeaderBytes + bound);
        }
        if (g_stock_serialize_pkt07)
            g_stock_serialize_pkt07(msg, out);
        return;
    }

    size_t encoded_raw_len = 0u;
    const bool encoded_ok = encode_pkt07_raw_planes(
        msg->beg,
        cell_count,
        g_pkt07_indices,
        g_pkt07_sort_tmp,
        g_pkt07_raw_buf,
        kPkt07ScratchRawBytes,
        encoded_raw_len,
        size_abi
    );
    if (!encoded_ok) {
        __atomic_store_n(&g_pkt07_scratch_in_use, 0u, __ATOMIC_RELEASE);
        if (g_stock_serialize_pkt07)
            g_stock_serialize_pkt07(msg, out);
        return;
    }

    const uint32_t hdr0 = msg->header0;
    const uint32_t hdr1 = msg->header1;
    const uint32_t count_u32 = static_cast<uint32_t>(cell_count);

    size_t cached_wire_len = 0u;
    uint64_t hash_a = 0u;
    uint64_t hash_b = 0u;
    const uint8_t* cached_wire = g_pkt07_cohort_cache.lookup(
        hdr0,
        hdr1,
        count_u32,
        g_pkt07_raw_buf,
        encoded_raw_len,
        cached_wire_len,
        hash_a,
        hash_b
    );

    const size_t base_off = t_vec_u8_len(out);

    if (cached_wire != nullptr && cached_wire_len != 0u) {
        if (ensure_vec_capacity(out, base_off + cached_wire_len)) {
            fast_copy_bytes(out->begin + base_off, cached_wire, cached_wire_len);
            t_vec_u8_set_len(out, base_off + cached_wire_len);
            __atomic_store_n(&g_pkt07_scratch_in_use, 0u, __ATOMIC_RELEASE);
            return;
        }
    }

    // Reserve full wire output upfront (13-byte header + 8-byte deflate header + worst bound).
    const uint32_t bound = g_mz_compress_bound
        ? g_mz_compress_bound(static_cast<uint32_t>(encoded_raw_len))
        : 0u;
    if (!g_mz_compress_bound ||
        !ensure_vec_capacity(out, base_off + kPkt07HeaderBytes + kPkt07DeflateHeaderBytes + bound)) {
        __atomic_store_n(&g_pkt07_scratch_in_use, 0u, __ATOMIC_RELEASE);
        if (g_stock_serialize_pkt07)
            g_stock_serialize_pkt07(msg, out);
        return;
    }

    uint8_t* pkt_start = out->begin + base_off;
    pkt_start[0] = 0x07u;
    write_le32(pkt_start + 1u, hdr0);
    write_le32(pkt_start + 5u, hdr1);
    write_le32(pkt_start + 9u, count_u32);
    t_vec_u8_set_len(out, base_off + kPkt07HeaderBytes);

    if (!append_deflated_payload_fast(out, g_pkt07_raw_buf, encoded_raw_len)) {
        // Restore out length and fall back to stock serializer on unexpected compression failure.
        t_vec_u8_set_len(out, base_off);
        __atomic_store_n(&g_pkt07_scratch_in_use, 0u, __ATOMIC_RELEASE);
        if (g_stock_serialize_pkt07)
            g_stock_serialize_pkt07(msg, out);
        return;
    }

    const size_t wire_len = t_vec_u8_len(out) - base_off;
    g_pkt07_cohort_cache.store(
        hdr0,
        hdr1,
        count_u32,
        hash_a,
        hash_b,
        g_pkt07_raw_buf,
        encoded_raw_len,
        out->begin + base_off,
        wire_len
    );

    __atomic_store_n(&g_pkt07_scratch_in_use, 0u, __ATOMIC_RELEASE);
}

// ---------------------------------------------------------------------------
// Hook 3B: Pre-reserved zero-realloc Packet 0x0C whole-block serializer
// ---------------------------------------------------------------------------

void DT_WIN_ABI hook_serialize_pkt0c(const uint8_t* msg, StdVecU8* out) {
    if (!msg || !out) {
        if (g_stock_serialize_pkt0c)
            g_stock_serialize_pkt0c(msg, out);
        return;
    }

    const uint8_t flags = msg[0x04u];
    const size_t cur_out_len = t_vec_u8_len(out);

    if ((flags & 1u) == 0u) {
        // Fast path when terrain block payload bit is clear.
        ensure_vec_capacity(out, cur_out_len + 128u);
        if (g_stock_serialize_pkt0c)
            g_stock_serialize_pkt0c(msg, out);
        return;
    }

    if (!g_append_sublayer_rle || !g_mz_compress_bound ||
        __atomic_exchange_n(&g_pkt0c_scratch_in_use, 1u, __ATOMIC_ACQUIRE) != 0u) {
        ensure_vec_capacity(out, cur_out_len + kPkt0CReserveMinBytes);
        if (g_stock_serialize_pkt0c)
            g_stock_serialize_pkt0c(msg, out);
        return;
    }

    const MpTerrainProfile& tp = *g_terrain_prof;
    const bool size_abi = g_mp_ctx.vec_size_abi;
    const auto* cells_beg = *reinterpret_cast<const uint8_t* const*>(msg + tp.off_pkt0c_cells);
    const size_t cells_bytes = size_abi
        ? (vec_elem_count(msg + tp.off_pkt0c_cells, 32u, true) << 5u)
        : vec_byte_len(msg + tp.off_pkt0c_cells, false);

    const auto* floats_beg = *reinterpret_cast<const uint32_t* const*>(msg + tp.off_pkt0c_floats);
    const size_t floats_avail = vec_elem_count(msg + tp.off_pkt0c_floats, sizeof(uint32_t), size_abi);

    const auto* subvecs_beg = *reinterpret_cast<const StdVecU8* const*>(msg + tp.off_pkt0c_subvecs);
    const size_t subvec_count = vec_elem_count(msg + tp.off_pkt0c_subvecs, sizeof(StdVecU8), size_abi);

    // Worst-case uncompressed raw size: cells + 4096 B floats + u16 count + sum(5 + subvec_bytes).
    size_t worst_raw = cells_bytes + kPkt14RawPayloadBytes + 2u;
    for (size_t i = 0u; i < subvec_count; ++i) {
        const StdVecU8& sv = subvecs_beg[i];
        const size_t sv_bytes = size_abi
            ? (sv.begin ? (reinterpret_cast<size_t>(sv.end) << 5u) : 0u)
            : t_vec_u8_len(&sv);
        worst_raw += 5u + sv_bytes;
    }

    // Reset persistent game-allocator scratch vector and ensure exact worst-case capacity upfront.
    t_vec_u8_set_len(&g_pkt0c_raw_scratch, 0u);
    if (!ensure_vec_capacity(&g_pkt0c_raw_scratch, (worst_raw < 40960u) ? 40960u : worst_raw)) {
        __atomic_store_n(&g_pkt0c_scratch_in_use, 0u, __ATOMIC_RELEASE);
        ensure_vec_capacity(out, cur_out_len + kPkt0CReserveMinBytes);
        if (g_stock_serialize_pkt0c)
            g_stock_serialize_pkt0c(msg, out);
        return;
    }

    uint8_t* raw_dst = g_pkt0c_raw_scratch.begin;
    if (cells_bytes != 0u) {
        fast_copy_bytes(raw_dst, cells_beg, cells_bytes);
        raw_dst += cells_bytes;
    }

    const size_t copy_floats = (floats_avail < kPkt14WaterCells) ? floats_avail : kPkt14WaterCells;
    if (copy_floats != 0u) {
        fast_copy_bytes(raw_dst, reinterpret_cast<const uint8_t*>(floats_beg), copy_floats * sizeof(uint32_t));
    }
    if (copy_floats < kPkt14WaterCells) {
        fast_zero_bytes(
            raw_dst + copy_floats * sizeof(uint32_t),
            (kPkt14WaterCells - copy_floats) * sizeof(uint32_t)
        );
    }
    raw_dst += kPkt14RawPayloadBytes;

    const uint16_t sub_count_u16 = static_cast<uint16_t>(subvec_count);
    raw_dst[0] = static_cast<uint8_t>(sub_count_u16 & 0xFFu);
    raw_dst[1] = static_cast<uint8_t>((sub_count_u16 >> 8) & 0xFFu);
    raw_dst += 2u;
    t_vec_u8_set_len(&g_pkt0c_raw_scratch, static_cast<size_t>(raw_dst - g_pkt0c_raw_scratch.begin));

    for (size_t i = 0u; i < subvec_count; ++i) {
        const StdVecU8& sv = subvecs_beg[i];
        const size_t sv_count = size_abi
            ? (sv.begin ? reinterpret_cast<size_t>(sv.end) : 0u)
            : (t_vec_u8_len(&sv) >> 5u);
        g_append_sublayer_rle(&g_pkt0c_raw_scratch, sv.begin, sv_count);
    }

    const size_t raw_len = t_vec_u8_len(&g_pkt0c_raw_scratch);
    const uint32_t block_id = *reinterpret_cast<const uint32_t*>(msg);

    size_t cached_deflated_len = 0u;
    uint64_t hash_a = 0u;
    uint64_t hash_b = 0u;
    const uint8_t* cached_deflated = g_pkt0c_cohort_cache.lookup(
        block_id,
        g_pkt0c_raw_scratch.begin,
        raw_len,
        cached_deflated_len,
        hash_a,
        hash_b
    );

    size_t reserve_total = cur_out_len + tp.pkt0c_hdr_bytes;
    if (cached_deflated != nullptr && cached_deflated_len != 0u) {
        reserve_total += cached_deflated_len;
    } else {
        const size_t bound = static_cast<size_t>(g_mz_compress_bound(static_cast<uint32_t>(raw_len)));
        reserve_total += kPkt07DeflateHeaderBytes + bound;
    }
    if (reserve_total < cur_out_len + kPkt0CReserveMinBytes)
        reserve_total = cur_out_len + kPkt0CReserveMinBytes;

    if (!ensure_vec_capacity(out, reserve_total)) {
        __atomic_store_n(&g_pkt0c_scratch_in_use, 0u, __ATOMIC_RELEASE);
        if (g_stock_serialize_pkt0c)
            g_stock_serialize_pkt0c(msg, out);
        return;
    }

    uint8_t* hdr = out->begin + cur_out_len;
    write_le32(hdr, block_id);
    hdr[4] = flags;
    write_le32(hdr + 5u, *reinterpret_cast<const uint32_t*>(msg + 0x08u));
    write_le32(hdr + 9u, *reinterpret_cast<const uint32_t*>(msg + 0x0Cu));
    if (tp.pkt0c_hdr_bytes == 17u)
        write_le32(hdr + 13u, *reinterpret_cast<const uint32_t*>(msg + 0x10u));
    t_vec_u8_set_len(out, cur_out_len + tp.pkt0c_hdr_bytes);

    bool ok = false;
    if (cached_deflated != nullptr && cached_deflated_len != 0u) {
        const size_t dst_off = t_vec_u8_len(out);
        fast_copy_bytes(out->begin + dst_off, cached_deflated, cached_deflated_len);
        t_vec_u8_set_len(out, dst_off + cached_deflated_len);
        ok = true;
    } else {
        const size_t deflate_off = t_vec_u8_len(out);
        ok = append_deflated_payload_fast(out, g_pkt0c_raw_scratch.begin, raw_len);
        if (ok) {
            const size_t deflated_len = t_vec_u8_len(out) - deflate_off;
            g_pkt0c_cohort_cache.store(
                block_id,
                hash_a,
                hash_b,
                g_pkt0c_raw_scratch.begin,
                raw_len,
                out->begin + deflate_off,
                deflated_len
            );
        }
    }
    __atomic_store_n(&g_pkt0c_scratch_in_use, 0u, __ATOMIC_RELEASE);

    if (!ok) {
        t_vec_u8_set_len(out, cur_out_len);
        if (g_stock_serialize_pkt0c)
            g_stock_serialize_pkt0c(msg, out);
        return;
    }

    if ((msg[0x04u] & 2u) != 0u && g_serialize_pkt0c_trailing) {
        g_serialize_pkt0c_trailing(msg + tp.off_pkt0c_trailing, out);
    }
}

// ---------------------------------------------------------------------------
// Hook 3C: Zero-alloc pre-reserved Packet 0x14 water-block serializer
// ---------------------------------------------------------------------------

void DT_WIN_ABI hook_serialize_pkt14(const uint8_t* msg, StdVecU8* out) {
    if (!msg || !out || !g_mz_compress_bound ||
        __atomic_exchange_n(&g_pkt14_scratch_in_use, 1u, __ATOMIC_ACQUIRE) != 0u) {
        if (out) {
            const size_t cur_len = t_vec_u8_len(out);
            ensure_vec_capacity(out, cur_len + kPkt14ReserveMinBytes);
        }
        if (g_stock_serialize_pkt14)
            g_stock_serialize_pkt14(msg, out);
        return;
    }

    const uint32_t block_id = *reinterpret_cast<const uint32_t*>(msg);
    const auto* water_beg = *reinterpret_cast<const uint32_t* const*>(msg + 0x08u);
    const size_t avail = vec_elem_count(msg + 0x08u, sizeof(uint32_t), g_mp_ctx.vec_size_abi);
    const size_t copy_n = (avail < kPkt14WaterCells) ? avail : kPkt14WaterCells;

    if (copy_n != 0u) {
        fast_copy_bytes(
            reinterpret_cast<uint8_t*>(g_pkt14_raw_buf),
            reinterpret_cast<const uint8_t*>(water_beg),
            copy_n * sizeof(uint32_t)
        );
    }
    if (copy_n < kPkt14WaterCells) {
        fast_zero_bytes(
            reinterpret_cast<uint8_t*>(g_pkt14_raw_buf + copy_n),
            (kPkt14WaterCells - copy_n) * sizeof(uint32_t)
        );
    }

    const auto* raw_bytes = reinterpret_cast<const uint8_t*>(g_pkt14_raw_buf);
    size_t cached_deflated_len = 0u;
    uint64_t hash_a = 0u;
    uint64_t hash_b = 0u;
    const uint8_t* cached_deflated = g_pkt14_cohort_cache.lookup(
        block_id,
        raw_bytes,
        kPkt14RawPayloadBytes,
        cached_deflated_len,
        hash_a,
        hash_b
    );

    const size_t cur_len = t_vec_u8_len(out);
    size_t reserve_total = cur_len + 4u;
    if (cached_deflated != nullptr && cached_deflated_len != 0u) {
        reserve_total += cached_deflated_len;
    } else {
        const size_t bound = static_cast<size_t>(g_mz_compress_bound(static_cast<uint32_t>(kPkt14RawPayloadBytes)));
        reserve_total += kPkt07DeflateHeaderBytes + bound;
    }
    if (reserve_total < cur_len + kPkt14ReserveMinBytes)
        reserve_total = cur_len + kPkt14ReserveMinBytes;

    if (!ensure_vec_capacity(out, reserve_total)) {
        __atomic_store_n(&g_pkt14_scratch_in_use, 0u, __ATOMIC_RELEASE);
        if (g_stock_serialize_pkt14)
            g_stock_serialize_pkt14(msg, out);
        return;
    }

    write_le32(out->begin + cur_len, block_id);
    t_vec_u8_set_len(out, cur_len + 4u);

    bool ok = false;
    if (cached_deflated != nullptr && cached_deflated_len != 0u) {
        const size_t dst_off = t_vec_u8_len(out);
        fast_copy_bytes(out->begin + dst_off, cached_deflated, cached_deflated_len);
        t_vec_u8_set_len(out, dst_off + cached_deflated_len);
        ok = true;
    } else {
        const size_t deflate_off = t_vec_u8_len(out);
        ok = append_deflated_payload_fast(out, raw_bytes, kPkt14RawPayloadBytes);
        if (ok) {
            const size_t deflated_len = t_vec_u8_len(out) - deflate_off;
            g_pkt14_cohort_cache.store(
                block_id,
                hash_a,
                hash_b,
                raw_bytes,
                kPkt14RawPayloadBytes,
                out->begin + deflate_off,
                deflated_len
            );
        }
    }
    __atomic_store_n(&g_pkt14_scratch_in_use, 0u, __ATOMIC_RELEASE);

    if (!ok) {
        t_vec_u8_set_len(out, cur_len);
        if (g_stock_serialize_pkt14)
            g_stock_serialize_pkt14(msg, out);
    }
}

// ---------------------------------------------------------------------------
// Hook 4: O(1) Bitset Whole-Block Queue Deduplication (replaces O(Q) scan)
// ---------------------------------------------------------------------------

inline bool uset_contains_u32(const StdUnorderedSetU32* uset, uint32_t key) {
    if (!uset)
        return false;
    if (uset->element_count == 0u) {
        for (const UsetNodeU32* node = uset->before_head; node != nullptr; node = node->next) {
            if (node->key == key)
                return true;
        }
        return false;
    }
    if (!uset->buckets || uset->bucket_count == 0u)
        return false;
    const size_t bkt = static_cast<size_t>(key) % uset->bucket_count;
    UsetNodeU32** prev = uset->buckets[bkt];
    if (!prev)
        return false;
    for (const UsetNodeU32* cur = *prev; cur != nullptr; cur = cur->next) {
        if (cur->key == key)
            return true;
        if (cur->next == nullptr || (static_cast<size_t>(cur->next->key) % uset->bucket_count) != bkt)
            break;
    }
    return false;
}

uint8_t DT_WIN_ABI hook_enqueue_whole_block_dedup(
    uint8_t* net,
    uint8_t* world,
    uint8_t* peer,
    uint32_t block_id,
    uint8_t is_water_only
) {
    if (!net || !world || !peer || !g_uset_erase_u32 || !g_uset_insert_u32 ||
        (!g_vec_u32_realloc_append && !g_mp_ctx.vec_size_abi)) {
        return g_stock_enqueue_whole_block
            ? g_stock_enqueue_whole_block(net, world, peer, block_id, is_water_only)
            : 0u;
    }

    const auto& offsets = g_mp_ctx.net_off;
    auto* terrain_set = reinterpret_cast<StdUnorderedSetU32*>(peer + offsets.peer_terrain_set);
    auto* water_set = reinterpret_cast<StdUnorderedSetU32*>(peer + offsets.peer_terrain_set + 0x38u);

    // 1. Terrain whole-block already pending supersedes both terrain and water requests.
    if (uset_contains_u32(terrain_set, block_id))
        return 0u;

    uint32_t key_local = block_id;

    // 2. Terrain request upgrades an already-queued water-only request in-place without re-queuing.
    if (is_water_only == 0u) {
        if (g_uset_erase_u32(water_set, &key_local) != 0u) {
            UsetInsertPair inserted{};
            g_uset_insert_u32(&inserted, terrain_set, &key_local);
            if (net[g_mp_ctx.net_off.is_host] != 0u)
                *reinterpret_cast<int32_t*>(world + g_off_world_terrain_enq) += 1;
            return 1u;
        }
    } else {
        if (uset_contains_u32(water_set, block_id))
            return 0u;
    }

    // 3. O(1) lazy-resynced bitset membership test over active whole-block queue [head..end).
    auto* queue_vec = reinterpret_cast<StdVecU32*>(peer + offsets.peer_queue);
    const bool size_abi = g_mp_ctx.vec_size_abi;
    const size_t head = *reinterpret_cast<const size_t*>(peer + offsets.peer_queue + 0x18u);
    uint32_t* q_beg = queue_vec->begin;
    uint32_t* q_end = size_abi
        ? (q_beg ? q_beg + reinterpret_cast<size_t>(queue_vec->end) : nullptr)
        : queue_vec->end;
    PeerWholeBlockBitset* slot = nullptr;
    if (g_whole_block_dedup.queue_contains(
            reinterpret_cast<uintptr_t>(peer),
            q_beg,
            q_end,
            head,
            block_id,
            &slot)) {
        return 0u;
    }

    // 4. Pre-allocate queue growth before mutating target_set so OOM leaves no partial state.
    uint32_t* new_q_mem = nullptr;
    size_t cur_sz = 0u;
    size_t new_cap = 0u;
    if (size_abi) {
        cur_sz = q_beg ? reinterpret_cast<size_t>(queue_vec->end) : 0u;
        const size_t cur_cap = q_beg ? reinterpret_cast<size_t>(queue_vec->cap) : 0u;
        if (!(cur_sz < cur_cap && q_beg)) {
            if (!g_game_new)
                return 0u;
            new_cap = cur_cap ? (cur_cap * 2u) : 1u;
            if (new_cap < cur_sz + 1u)
                new_cap = cur_sz + 1u;
            new_q_mem = static_cast<uint32_t*>(g_game_new(new_cap * sizeof(uint32_t)));
            if (!new_q_mem)
                return 0u;
        }
    }

    // 5. Commit to target set + append to whole-block queue + update O(1) bitset.
    void* target_set = (is_water_only == 0u) ? static_cast<void*>(terrain_set) : static_cast<void*>(water_set);
    UsetInsertPair inserted{};
    g_uset_insert_u32(&inserted, target_set, &key_local);

    if (size_abi) {
        if (new_q_mem) {
            if (q_beg && cur_sz != 0u)
                fast_copy_bytes(reinterpret_cast<uint8_t*>(new_q_mem), reinterpret_cast<const uint8_t*>(q_beg), cur_sz * sizeof(uint32_t));
            if (q_beg && g_game_delete)
                g_game_delete(q_beg);
            new_q_mem[cur_sz] = block_id;
            queue_vec->begin = new_q_mem;
            queue_vec->end = reinterpret_cast<uint32_t*>(cur_sz + 1u);
            queue_vec->cap = reinterpret_cast<uint32_t*>(new_cap);
        } else {
            q_beg[cur_sz] = block_id;
            queue_vec->end = reinterpret_cast<uint32_t*>(cur_sz + 1u);
        }
        q_beg = queue_vec->begin;
        q_end = q_beg ? q_beg + reinterpret_cast<size_t>(queue_vec->end) : nullptr;
    } else {
        if (queue_vec->end != queue_vec->cap) {
            *queue_vec->end = block_id;
            queue_vec->end += 1;
        } else {
            g_vec_u32_realloc_append(queue_vec, &key_local);
        }
        q_beg = queue_vec->begin;
        q_end = queue_vec->end;
    }

    g_whole_block_dedup.record_push(
        slot,
        q_beg,
        q_end,
        *reinterpret_cast<const size_t*>(peer + offsets.peer_queue + 0x18u),
        block_id
    );

    const uint8_t is_host = net[g_mp_ctx.net_off.is_host];
    if (is_host == 0u)
        return 1u;
    if (is_water_only != 0u) {
        *reinterpret_cast<int32_t*>(world + g_off_world_water_enq) += 1;
        return is_water_only;
    }
    *reinterpret_cast<int32_t*>(world + g_off_world_terrain_enq) += 1;
    return is_host;
}

} // namespace

void reset_mp_terrain_session_caches() {
    if (!g_terrain_heap)
        return;
    g_pkt07_cohort_cache.reset();
    g_pkt0c_cohort_cache.reset();
    g_pkt14_cohort_cache.reset();
    g_whole_block_dedup.reset();
}

void reset_mp_terrain_peer_dedup_cache() {
    if (!g_terrain_heap)
        return;
    g_whole_block_dedup.reset();
}

uint32_t init_mp_terrain_opt(const DtHostApi* api) {
    if (!api || !api->patch_bytes || !api->hook_call || !api->hook_jump)
        return DT_MOD_ERR_INVALID_ARG;

    const MpTerrainProfile& p = (g_mp_ctx.build == MpGameBuild::Build27700264) ? kMpTerrain27700264
                              : (g_mp_ctx.build == MpGameBuild::Build27634278) ? kMpTerrain27634278
                              : (g_mp_ctx.build == MpGameBuild::Build27601761) ? kMpTerrain27601761
                              : (g_mp_ctx.build == MpGameBuild::Build27535554) ? kMpTerrain27535554
                              : (g_mp_ctx.build == MpGameBuild::Build27489676) ? kMpTerrain27489676
                              : (g_mp_ctx.build == MpGameBuild::Build27427751) ? kMpTerrain27427751
                              : (g_mp_ctx.build == MpGameBuild::Build27397682) ? kMpTerrain27397682
                              : (g_mp_ctx.build == MpGameBuild::Build27366926) ? kMpTerrain27366926
                              : (g_mp_ctx.build == MpGameBuild::Build27314317) ? kMpTerrain27314317
                              : (g_mp_ctx.build == MpGameBuild::Build27290801) ? kMpTerrain27290801
                              : (g_mp_ctx.build == MpGameBuild::Build27267753) ? kMpTerrain27267753
                              : (g_mp_ctx.build == MpGameBuild::Build27184849) ? kMpTerrain27184849
                                                                               : kMpTerrain27140130;
    g_terrain_prof = &p;
    g_off_world_terrain_enq = p.off_world_terrain_enq;
    g_off_world_water_enq = p.off_world_water_enq;

    // Resolve game helpers (ASLR-safe via game_va).
    g_game_new = reinterpret_cast<GameNewFn>(game_va(p.operator_new));
    g_game_delete = reinterpret_cast<GameDeleteFn>(game_va(p.operator_delete));
    g_mz_deflate_init2 = reinterpret_cast<MzDeflateInit2Fn>(game_va(p.mz_deflate_init2));
    g_mz_deflate = reinterpret_cast<MzDeflateFn>(game_va(p.mz_deflate));
    g_mz_deflate_end = reinterpret_cast<MzDeflateEndFn>(game_va(p.mz_deflate_end));
    g_mz_compress_bound = reinterpret_cast<MzCompressBoundFn>(game_va(p.mz_compress_bound));
    g_append_sublayer_rle = reinterpret_cast<AppendSublayerRleFn>(game_va(p.append_sublayer_rle));
    g_serialize_pkt0c_trailing = reinterpret_cast<SerializePkt0CTrailingFn>(game_va(p.serialize_pkt0c_trailing));
    g_uset_erase_u32 = reinterpret_cast<UsetEraseU32Fn>(game_va(p.uset_erase_u32));
    g_uset_insert_u32 = reinterpret_cast<UsetInsertU32Fn>(game_va(p.uset_insert_u32));
    g_vec_u32_realloc_append = p.vec_u32_realloc_append
        ? reinterpret_cast<VecU32ReallocAppendFn>(game_va(p.vec_u32_realloc_append))
        : nullptr;

    // Initialize persistent zero-alloc pools & caches.
    if (!g_terrain_heap) {
        g_terrain_heap = static_cast<MpTerrainHeapState*>(
            VirtualAlloc(nullptr, sizeof(MpTerrainHeapState), 0x3000u, 0x04u)
        );
        if (!g_terrain_heap)
            return DT_MOD_ERR_LIMIT_REACHED;
    }
    g_deflate_pool.init(g_deflate_pool_storage, kDeflatePoolSlotBytes);
    reset_mp_terrain_session_caches();
    g_pkt0c_raw_scratch = {nullptr, nullptr, nullptr};

    // 1. Raise peer dirty-block eviction cap (32 -> 256) at all 3 verified init sites.
    static constexpr uint8_t kCap32[4] = {0x20u, 0x00u, 0x00u, 0x00u};
    static constexpr uint8_t kCap256[4] = {0x00u, 0x01u, 0x00u, 0x00u};
    const uint32_t kDirtyCapSites[3] = {
        p.dirty_cap_socket_accept,
        p.dirty_cap_steam_accept,
        p.dirty_cap_steam_dial,
    };
    for (uint32_t rva : kDirtyCapSites) {
        if (rva == 0u)
            continue;
        const uint32_t rc = api->patch_bytes(rva, kCap32, kCap256, sizeof(kCap32));
        if (rc != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to patch peer dirty-block cap.");
            return rc;
        }
    }

    // 2. Hook miniz compress2 call inside wire payload deflater with persistent 320 KiB pool slot.
    {
        void* orig = nullptr;
        const uint32_t rc = api->hook_call(
            p.call_mz_compress2_in_wire,
            p.mz_compress2,
            reinterpret_cast<void*>(&hook_mz_compress2_pooled),
            &orig
        );
        if (rc != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to hook wire payload deflater.");
            return rc;
        }
        g_stock_mz_compress2 = reinterpret_cast<MzCompress2Fn>(orig);
    }

    // 3A. Hook all 3 Packet 0x07 terrain-diff serializer call sites.
    const uint32_t kPkt07Sites[3] = {
        p.call_pkt07_pump,
        p.call_pkt07_relay,
        p.call_pkt07_replay,
    };
    for (uint32_t rva : kPkt07Sites) {
        void* orig = nullptr;
        const uint32_t rc = api->hook_call(
            rva,
            p.serialize_pkt07,
            reinterpret_cast<void*>(&hook_serialize_pkt07),
            &orig
        );
        if (rc != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to hook Packet 0x07 serializer.");
            return rc;
        }
        if (!g_stock_serialize_pkt07)
            g_stock_serialize_pkt07 = reinterpret_cast<SerializePkt07Fn>(orig);
    }

    // 3B. Hook all 3 Packet 0x0C whole-block terrain snapshot serializer call sites.
    const uint32_t kPkt0CSites[3] = {
        p.call_pkt0c_live_pump,
        p.call_pkt0c_join_pump,
        p.call_pkt0c_batch_send,
    };
    for (uint32_t rva : kPkt0CSites) {
        void* orig = nullptr;
        const uint32_t rc = api->hook_call(
            rva,
            p.serialize_pkt0c,
            reinterpret_cast<void*>(&hook_serialize_pkt0c),
            &orig
        );
        if (rc != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to hook Packet 0x0C serializer.");
            return rc;
        }
        if (!g_stock_serialize_pkt0c)
            g_stock_serialize_pkt0c = reinterpret_cast<SerializePkt0CFn>(orig);
    }

    // 3C. Hook both Packet 0x14 water-block serializer call sites.
    const uint32_t kPkt14Sites[2] = {
        p.call_pkt14_live_pump,
        p.call_pkt14_join_pump,
    };
    for (uint32_t rva : kPkt14Sites) {
        void* orig = nullptr;
        const uint32_t rc = api->hook_call(
            rva,
            p.serialize_pkt14,
            reinterpret_cast<void*>(&hook_serialize_pkt14),
            &orig
        );
        if (rc != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to hook Packet 0x14 serializer.");
            return rc;
        }
        if (!g_stock_serialize_pkt14)
            g_stock_serialize_pkt14 = reinterpret_cast<SerializePkt14Fn>(orig);
    }

    // 4A. Smooth adaptive terrain-diff backpressure & scaled budget ceiling (8 -> 32 KiB).
    {
        static constexpr uint8_t kBudgetMask8K[4] = {0x01u, 0x20u, 0x00u, 0x00u};
        static constexpr uint8_t kBudgetMask32K[4] = {0x01u, 0x80u, 0x00u, 0x00u};
        const uint32_t rc_mask = api->patch_bytes(
            p.terrain_diff_budget_mask_imm,
            kBudgetMask8K,
            kBudgetMask32K,
            sizeof(kBudgetMask8K)
        );
        if (rc_mask != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to patch terrain-diff budget ceiling.");
            return rc_mask;
        }

        dt_terrain_diff_proceed_addr = reinterpret_cast<void*>(game_va(p.terrain_diff_proceed));
        dt_terrain_diff_skip_addr = reinterpret_cast<void*>(game_va(p.terrain_diff_skip));

        static constexpr uint8_t kExpectedStallGate[8] = {
            0x48u, 0x3Du, 0xFFu, 0xFFu, 0x00u, 0x00u, 0x77u, 0x1Bu
        };
        static constexpr uint8_t kExpectedStallGate27601761[9] = {
            0x48u, 0x81u, 0xFEu, 0xFFu, 0xFFu, 0x00u, 0x00u, 0x77u, 0x1Bu
        };
        static constexpr uint8_t kExpectedStallGate27700264[9] = {
            0x48u, 0x81u, 0xFBu, 0xFFu, 0xFFu, 0x00u, 0x00u, 0x77u, 0x0Fu
        };
        const bool is_27700264 = (g_mp_ctx.build == MpGameBuild::Build27700264);
        const bool is_vec_size_stall_gate = (g_mp_ctx.build == MpGameBuild::Build27601761
                                             || g_mp_ctx.build == MpGameBuild::Build27634278
                                             || g_mp_ctx.build == MpGameBuild::Build27535554);
        void* cont_unused = nullptr;
        const uint32_t rc_gate = api->hook_jump(
            p.terrain_diff_stall_gate,
            is_27700264 ? kExpectedStallGate27700264
                : (is_vec_size_stall_gate ? kExpectedStallGate27601761 : kExpectedStallGate),
            (is_27700264 || is_vec_size_stall_gate) ? 9u : sizeof(kExpectedStallGate),
            reinterpret_cast<void*>(is_27700264
                ? &dt_terrain_diff_backpressure_27700264_asm
                : (is_vec_size_stall_gate
                    ? &dt_terrain_diff_backpressure_27601761_asm
                    : &dt_terrain_diff_backpressure_asm)),
            &cont_unused
        );
        if (rc_gate != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to install adaptive terrain-diff backpressure gate.");
            return rc_gate;
        }
    }

    // 4B. Raise whole-block live pump steady-state queue cap (32 -> 128 KiB) & lag cap (200 -> 500 ms).
    {
        // `and rdi, -0x38000` (0x40000 - 0x38000 = 0x8000) -> `and rdi, -0x20000` (0x40000 - 0x20000 = 0x20000).
        static constexpr uint8_t kSteadyMask32K[4] = {0x00u, 0x80u, 0xFCu, 0xFFu};
        static constexpr uint8_t kSteadyMask128K[4] = {0x00u, 0x00u, 0xFEu, 0xFFu};
        const uint32_t rc_cap = api->patch_bytes(
            p.whole_block_steady_cap_imm,
            kSteadyMask32K,
            kSteadyMask128K,
            sizeof(kSteadyMask32K)
        );
        if (rc_cap != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to patch whole-block steady-state queue cap.");
            return rc_cap;
        }

        static constexpr uint8_t kLag199[4] = {0xC7u, 0x00u, 0x00u, 0x00u};
        static constexpr uint8_t kLag499[4] = {0xF3u, 0x01u, 0x00u, 0x00u};
        const uint32_t rc_lag = api->patch_bytes(
            p.whole_block_lag_limit_imm,
            kLag199,
            kLag499,
            sizeof(kLag199)
        );
        if (rc_lag != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to patch whole-block lag stall threshold.");
            return rc_lag;
        }
    }

    // 4C. O(1) Bitset whole-block queue deduplication at both enqueue call sites.
    const uint32_t kDedupSites[2] = {
        p.call_dedup_terrain,
        p.call_dedup_water,
    };
    for (uint32_t rva : kDedupSites) {
        void* orig = nullptr;
        const uint32_t rc = api->hook_call(
            rva,
            p.enqueue_whole_block_dedup,
            reinterpret_cast<void*>(&hook_enqueue_whole_block_dedup),
            &orig
        );
        if (rc != DT_MOD_OK) {
            mp_warn("mp_terrain_opt: failed to hook whole-block queue deduplicator.");
            return rc;
        }
        if (!g_stock_enqueue_whole_block)
            g_stock_enqueue_whole_block = reinterpret_cast<EnqueueWholeBlockFn>(orig);
    }

    if (g_mp_ctx.verbose) {
        mp_log("mp_terrain_opt: installed cap=256, 320 KiB pooled deflate, zero-alloc 0x07/0x0C/0x14 + cohort cache, adaptive backpressure, and O(1) bitset dedup.");
    }
    return DT_MOD_OK;
}

} // namespace dt_mp_opt
