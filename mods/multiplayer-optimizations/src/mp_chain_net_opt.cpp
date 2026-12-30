/* Dirt Town Multiplayer Optimizations — Co-op Tow-Chain Networking Hysteresis
 *
 * Strictly networking/ownership layer (zero hooks inside the local tow-chain solver):
 *   1. Host soft-take lease hysteresis (`HostLeaseTimeoutCmp`): extends soft-take
 *      lease timeout from 0.5 s (30 ticks) to 3.0 s (180 ticks, capped at 300) when
 *      the machine is attached to an active tow/winch chain, while preserving
 *      immediate host-seat reclaim priority and stock 0.5 s timeout on unattached props.
 *   2. Bounded 0x31 line_pull handoff carryover (`ChainApplyLinePull` owner check):
 *      preserves exact stock 90-tick expiry when sender_slot == cur_owner, and allows
 *      a bounded 15-tick (250 ms) carryover across valid 16-player slots during
 *      ownership transitions (still gated by stock's full endpoint geometry match).
 *
 * Supports both Steam Build 27184849 and Steam Build 27140130.
 */

#include "mp_shared_state.h"
#include "mp_chain_net_opt.h"

namespace {

struct MpChainNetProfile {
    uint32_t host_lease_cmp_site;
    uint32_t host_lease_cont;
    uint32_t line_pull_owner_site;
    uint32_t line_pull_accept;
    uint32_t line_pull_reject;
    size_t off_world_tick;
    size_t off_world_chains_beg;
    size_t off_machine_idx;
    size_t chain_entry_stride;
    size_t off_chain_sender_slot;
    size_t off_chain_pull_tick;
    uint8_t exp_host_lease[32];
    uint8_t exp_line_pull[9];
    uint32_t exp_line_pull_len;
};

constexpr MpChainNetProfile kMpChainNet27267753 = {
    0xB143B8u, 0xB143D8u,
    0xD21A71u, 0xD21AE0u, 0xD21A80u,
    0x17384u, 0x110D0u, 0xFC4u,
    0x420u, 0x28Cu, 0x294u,
    {
        0x85u, 0xC0u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu,
        0x4Eu, 0xC1u, 0x41u, 0x8Bu, 0x8Eu, 0x84u, 0x73u, 0x01u,
        0x00u, 0x29u, 0xD1u, 0x39u, 0xC8u, 0xB8u, 0x00u, 0x00u,
        0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xD0u, 0x0Fu, 0x9Fu, 0xC1u,
    },
    {0x39u, 0x8Bu, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x67u, 0x00u},
    8u,
};

constexpr MpChainNetProfile kMpChainNet27700264 = {
    0xB7AE16u, 0xB7AE34u,
    0xD074AFu, 0xD074F0u, 0xD074B8u,
    0x129E4u, 0xDF60u, 0x1064u,
    0x420u, 0x28Cu, 0x294u,
    // Build 27700264 host_lease_cmp is 33 bytes (ModRM+SIB disp32 on r12); installed from local array.
    {},
    {0x41u, 0x39u, 0x92u, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x38u},
    9u,
};

constexpr MpChainNetProfile kMpChainNet27634278 = {
    0xBC83EEu, 0xBC840Eu,
    0xD779BFu, 0xD77A00u, 0xD779C8u,
    0x12C04u, 0xDFA0u, 0x1064u,
    0x420u, 0x28Cu, 0x294u,
    {0x85u, 0xD2u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x4Eu, 0xD1u, 0x41u,
     0x8Bu, 0x8Fu, 0x04u, 0x2Cu, 0x01u, 0x00u, 0x29u, 0xC1u, 0x39u, 0xCAu, 0xBAu,
     0x00u, 0x00u, 0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xC2u, 0x0Fu, 0x9Fu, 0xC1u},
    {0x41u, 0x39u, 0x92u, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x38u},
    9u,
};

constexpr MpChainNetProfile kMpChainNet27601761 = {
    0xBC1E6Bu, 0xBC1E8Au,
    0xDB51FAu, 0xDB5258u, 0xDB5203u,
    0x14E44u, 0xF6B0u, 0x1064u,
    0x420u, 0x28Cu, 0x294u,
    {0x85u, 0xD2u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x4Eu, 0xD1u, 0x8Bu,
     0x8Eu, 0x44u, 0x4Eu, 0x01u, 0x00u, 0x29u, 0xC1u, 0x39u, 0xCAu, 0xBAu, 0x00u,
     0x00u, 0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xC2u, 0x0Fu, 0x9Fu, 0xC1u, 0x00u},
    {0x41u, 0x39u, 0x93u, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x55u},
    9u,
};

constexpr MpChainNetProfile kMpChainNet27535554 = {
    0xC1916Au, 0xC19189u,
    0xE236BAu, 0xE23718u, 0xE236C3u,
    0x174BCu, 0x10F70u, 0x104Cu,
    0x420u, 0x28Cu, 0x294u,
    {0x85u, 0xC0u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x4Eu, 0xC1u, 0x8Bu,
     0x8Eu, 0xBCu, 0x74u, 0x01u, 0x00u, 0x29u, 0xD1u, 0x39u, 0xC8u, 0xB8u, 0x00u,
     0x00u, 0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xD0u, 0x0Fu, 0x9Fu, 0xC1u, 0x00u},
    {0x41u, 0x39u, 0x93u, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x55u},
    9u,
};

constexpr MpChainNetProfile kMpChainNet27489676 = {
    0xC41F1Bu, 0xC41F3Bu,
    0xE55EF1u, 0xE55F60u, 0xE55F00u,
    0x171E4u, 0x10CB0u, 0xFECu,
    0x420u, 0x28Cu, 0x294u,
    {0x85u, 0xC0u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x4Eu, 0xC1u, 0x41u, 0x8Bu,
     0x8Eu, 0xE4u, 0x71u, 0x01u, 0x00u, 0x29u, 0xD1u, 0x39u, 0xC8u, 0xB8u, 0x00u, 0x00u,
     0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xD0u, 0x0Fu, 0x9Fu, 0xC1u},
    {0x39u, 0x8Bu, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x67u, 0x00u},
    8u,
};

constexpr MpChainNetProfile kMpChainNet27427751 = {
    0xC3785Bu, 0xC3787Bu,
    0xE45D71u, 0xE45DE0u, 0xE45D80u,
    0x17144u, 0x10C70u, 0xFECu,
    0x420u, 0x28Cu, 0x294u,
    {0x85u, 0xC0u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x4Eu, 0xC1u, 0x41u, 0x8Bu,
     0x8Eu, 0x44u, 0x71u, 0x01u, 0x00u, 0x29u, 0xD1u, 0x39u, 0xC8u, 0xB8u, 0x00u, 0x00u,
     0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xD0u, 0x0Fu, 0x9Fu, 0xC1u},
    {0x39u, 0x8Bu, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x67u, 0x00u},
    8u,
};

constexpr MpChainNetProfile kMpChainNet27397682 = {
    0xC2809Bu, 0xC280BBu,
    0xE34EB1u, 0xE34F20u, 0xE34EC0u,
    0x16F84u, 0x10B50u, 0xFECu,
    0x420u, 0x28Cu, 0x294u,
    {0x85u, 0xC0u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x4Eu, 0xC1u, 0x41u, 0x8Bu,
     0x8Eu, 0x84u, 0x6Fu, 0x01u, 0x00u, 0x29u, 0xD1u, 0x39u, 0xC8u, 0xB8u, 0x00u, 0x00u,
     0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xD0u, 0x0Fu, 0x9Fu, 0xC1u},
    {0x39u, 0x8Bu, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x67u, 0x00u},
    8u,
};

constexpr MpChainNetProfile kMpChainNet27366926 = {
    0xBC20B8u, 0xBC20D8u,
    0xDC5671u, 0xDC56E0u, 0xDC5680u,
    0x16D44u, 0x10A90u, 0xFE4u,
    0x420u, 0x28Cu, 0x294u,
    {0x85u, 0xC0u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x4Eu, 0xC1u, 0x41u, 0x8Bu,
     0x8Eu, 0x44u, 0x6Du, 0x01u, 0x00u, 0x29u, 0xD1u, 0x39u, 0xC8u, 0xB8u, 0x00u, 0x00u,
     0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xD0u, 0x0Fu, 0x9Fu, 0xC1u},
    {0x39u, 0x8Bu, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x67u, 0x00u},
    8u,
};

constexpr MpChainNetProfile kMpChainNet27314317 = {
    0xB661B8u, 0xB661D8u,
    0xD693B1u, 0xD69420u, 0xD693C0u,
    0x173C4u, 0x11110u, 0xFE4u,
    0x420u, 0x28Cu, 0x294u,
    {
        0x85u, 0xC0u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu,
        0x4Eu, 0xC1u, 0x41u, 0x8Bu, 0x8Eu, 0xC4u, 0x73u, 0x01u,
        0x00u, 0x29u, 0xD1u, 0x39u, 0xC8u, 0xB8u, 0x00u, 0x00u,
        0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xD0u, 0x0Fu, 0x9Fu, 0xC1u,
    },
    {0x39u, 0x8Bu, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x67u, 0x00u},
    8u,
};

constexpr MpChainNetProfile kMpChainNet27290801 = {
    0xB4E378u, 0xB4E398u,
    0xD5C231u, 0xD5C2A0u, 0xD5C240u,
    0x173A4u, 0x110F0u, 0xFC4u,
    0x420u, 0x28Cu, 0x294u,
    {
        0x85u, 0xC0u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu,
        0x4Eu, 0xC1u, 0x41u, 0x8Bu, 0x8Eu, 0xA4u, 0x73u, 0x01u,
        0x00u, 0x29u, 0xD1u, 0x39u, 0xC8u, 0xB8u, 0x00u, 0x00u,
        0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xD0u, 0x0Fu, 0x9Fu, 0xC1u,
    },
    {0x39u, 0x8Bu, 0x8Cu, 0x02u, 0x00u, 0x00u, 0x74u, 0x67u, 0x00u},
    8u,
};

constexpr MpChainNetProfile kMpChainNet27184849 = {
    0xB907DAu, 0xB907FAu,
    0xD97372u, 0xD973E0u, 0xD97380u,
    0x16A58u, 0x10E70u, 0xDA4u,
    0x3A0u, 0x294u, 0x29Cu,
    {
        0x85u, 0xC0u, 0xBAu, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu,
        0x4Eu, 0xC2u, 0x41u, 0x8Bu, 0x96u, 0x58u, 0x6Au, 0x01u,
        0x00u, 0x29u, 0xCAu, 0x39u, 0xD0u, 0xB8u, 0x00u, 0x00u,
        0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xC8u, 0x0Fu, 0x9Fu, 0xC2u,
    },
    {0x41u, 0x39u, 0x8Bu, 0x94u, 0x02u, 0x00u, 0x00u, 0x74u, 0x65u},
    9u,
};

constexpr MpChainNetProfile kMpChainNet27140130 = {
    0xB5027Du, 0xB5029Du,
    0xD4D432u, 0xD4D4A0u, 0xD4D440u,
    0x164D8u, 0x10CD0u, 0xD84u,
    0x3A0u, 0x294u, 0x29Cu,
    {
        0x85u, 0xC0u, 0xBAu, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu,
        0x4Eu, 0xC2u, 0x41u, 0x8Bu, 0x96u, 0xD8u, 0x64u, 0x01u,
        0x00u, 0x29u, 0xCAu, 0x39u, 0xD0u, 0xB8u, 0x00u, 0x00u,
        0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xC8u, 0x0Fu, 0x9Fu, 0xC2u,
    },
    {0x41u, 0x39u, 0x8Bu, 0x94u, 0x02u, 0x00u, 0x00u, 0x74u, 0x65u},
    9u,
};

const MpChainNetProfile* g_chain_net_prof = &kMpChainNet27184849;
dt_mp_opt::ChainOwnerHistory g_chain_owner_history{};

} // namespace

extern "C" {

__attribute__((used)) void* dt_chain_lease_cont = nullptr;
__attribute__((used)) void* dt_chain_line_pull_accept = nullptr;
__attribute__((used)) void* dt_chain_line_pull_reject = nullptr;

// Pure integer helper called from dt_chain_host_lease_asm (enforced general-regs-only).
// Packs new_lease_tick in low 32 bits and keep_flag (0/1) in bit 32.
__attribute__((used, target("general-regs-only")))
uint64_t DT_WIN_ABI dt_chain_eval_lease_packed(
    const uint8_t* world,
    const uint8_t* machine,
    int32_t stock_timeout_ticks,
    int32_t lease_tick
) {
    const MpChainNetProfile& p = *g_chain_net_prof;
    const int32_t world_tick = world
        ? *reinterpret_cast<const int32_t*>(world + p.off_world_tick)
        : 0;
    const int32_t machine_idx = machine
        ? *reinterpret_cast<const int32_t*>(machine + p.off_machine_idx)
        : -1;

    bool attached = false;
    if (world && machine_idx >= 0) {
        // Builds 27634278+ moved the chains vector behind a heap pointer at World+off_world_chains_beg.
        const bool chains_indirect = (dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27634278
                                   || dt_mp_opt::g_mp_ctx.build == dt_mp_opt::MpGameBuild::Build27700264);
        const uint8_t* vec_hdr = chains_indirect
            ? *reinterpret_cast<const uint8_t* const*>(world + p.off_world_chains_beg)
            : (world + p.off_world_chains_beg);
        if (vec_hdr) {
            const auto* chains_beg = *reinterpret_cast<const uint8_t* const*>(vec_hdr);
            const auto* chains_end = dt_mp_opt::g_mp_ctx.vec_size_abi
                ? (chains_beg ? chains_beg + (*reinterpret_cast<const size_t*>(vec_hdr + 8u) * p.chain_entry_stride) : nullptr)
                : *reinterpret_cast<const uint8_t* const*>(vec_hdr + 8u);
            attached = dt_mp_opt::is_machine_attached_to_active_chain(
                chains_beg, chains_end, machine_idx, p.chain_entry_stride
            );
        }
    }

    const dt_mp_opt::SoftLeaseDecision d = dt_mp_opt::evaluate_soft_lease(
        false, world_tick, lease_tick, stock_timeout_ticks, attached
    );
    return static_cast<uint64_t>(static_cast<uint32_t>(d.new_lease_tick)) |
           (static_cast<uint64_t>(d.keep_flag) << 32u);
}

// Pure integer helper called from dt_chain_line_pull_owner_asm (enforced general-regs-only).
__attribute__((used, target("general-regs-only")))
uint8_t DT_WIN_ABI dt_chain_eval_line_pull_gate(
    const uint8_t* world,
    const uint8_t* chain_end,
    int32_t cur_owner
) {
    if (!world || !chain_end)
        return 0u;
    const MpChainNetProfile& p = *g_chain_net_prof;
    const int32_t sender_slot = *reinterpret_cast<const int32_t*>(chain_end + p.off_chain_sender_slot);
    const int32_t pull_tick = *reinterpret_cast<const int32_t*>(chain_end + p.off_chain_pull_tick);
    const int32_t world_tick = *reinterpret_cast<const int32_t*>(world + p.off_world_tick);
    return g_chain_owner_history.evaluate_line_pull_gate(
        reinterpret_cast<uintptr_t>(chain_end),
        cur_owner,
        sender_slot,
        world_tick,
        pull_tick
    ) ? 1u : 0u;
}

void dt_chain_host_lease_asm();
void dt_chain_host_lease_27267753_asm();
void dt_chain_host_lease_27397682_asm();
void dt_chain_host_lease_27601761_asm();
void dt_chain_host_lease_27535554_asm();
void dt_chain_host_lease_27634278_asm();
void dt_chain_host_lease_27700264_asm();
void dt_chain_line_pull_owner_asm();
void dt_chain_line_pull_owner_27267753_asm();
void dt_chain_line_pull_owner_27601761_asm();
void dt_chain_line_pull_owner_27634278_asm();

// SEH-annotated Win64 trampolines for soft-take lease hysteresis & 0x31 line_pull carryover.
__asm__(
    ".text\n"
    // Replaces the 32-byte soft-take lease timeout comparison (after host_seated check).
    // Entry: %r14 = World*, %rsi = Machine*, %eax = stock_timeout_ticks, %ecx = lease_tick.
    // Preserves %r8..%r11, all callee-saved regs, and volatile XMM0..XMM5; sets %ecx = new_lease_tick,
    // %edx = keep_flag (0/1), %eax = 0xC0000000 (matching stock postconditions).
    ".globl dt_chain_host_lease_asm\n"
    ".def dt_chain_host_lease_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_chain_host_lease_asm\n"
    "dt_chain_host_lease_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x80, %rsp\n"
    "  .seh_stackalloc 0x80\n"
    "  .seh_endprologue\n"
    "  movups %xmm0, 0x20(%rsp)\n"
    "  movups %xmm1, 0x30(%rsp)\n"
    "  movups %xmm2, 0x40(%rsp)\n"
    "  movups %xmm3, 0x50(%rsp)\n"
    "  movups %xmm4, 0x60(%rsp)\n"
    "  movups %xmm5, 0x70(%rsp)\n"
    "  movl %ecx, %r9d\n"
    "  movl %eax, %r8d\n"
    "  movq %rsi, %rdx\n"
    "  movq %r14, %rcx\n"
    "  call dt_chain_eval_lease_packed\n"
    "  movups 0x70(%rsp), %xmm5\n"
    "  movups 0x60(%rsp), %xmm4\n"
    "  movups 0x50(%rsp), %xmm3\n"
    "  movups 0x40(%rsp), %xmm2\n"
    "  movups 0x30(%rsp), %xmm1\n"
    "  movups 0x20(%rsp), %xmm0\n"
    "  addq $0x80, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  movl %eax, %ecx\n"
    "  shrq $32, %rax\n"
    "  movzbl %al, %edx\n"
    "  movl $0xc0000000, %eax\n"
    "  jmp *dt_chain_lease_cont(%rip)\n"
    ".seh_endproc\n"

    // Replaces the 9-byte sender_slot == cur_owner gate in ChainApplyLinePull.
    // Entry: %rax = World*, %r11 = chain + end*4, %ecx = cur_owner.
    // Preserves %rax, %rcx, %r8..%r11, all callee-saved regs, and all XMM/YMM regs; clobbers only %edx.
    ".globl dt_chain_line_pull_owner_asm\n"
    ".def dt_chain_line_pull_owner_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_chain_line_pull_owner_asm\n"
    "dt_chain_line_pull_owner_asm:\n"
    "  pushq %rax\n"
    "  .seh_pushreg %rax\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %ecx, %r8d\n"
    "  movq %r11, %rdx\n"
    "  movq %rax, %rcx\n"
    "  call dt_chain_eval_line_pull_gate\n"
    "  movzbl %al, %edx\n"
    "  addq $0x20, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  popq %rcx\n"
    "  popq %rax\n"
    "  testb %dl, %dl\n"
    "  jne 1f\n"
    "  jmp *dt_chain_line_pull_reject(%rip)\n"
    "1:\n"
    "  jmp *dt_chain_line_pull_accept(%rip)\n"
    ".seh_endproc\n"

    // Lease checks use r14 for the world and r12 (or rdi on Staging 3) for the machine.
    ".macro emit_dt_chain_host_lease symbol, machine\n"
    ".globl \\symbol\n"
    ".def \\symbol; .scl 2; .type 32; .endef\n"
    ".seh_proc \\symbol\n"
    "\\symbol:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x80, %rsp\n"
    "  .seh_stackalloc 0x80\n"
    "  .seh_endprologue\n"
    "  movups %xmm0, 0x20(%rsp)\n"
    "  movups %xmm1, 0x30(%rsp)\n"
    "  movups %xmm2, 0x40(%rsp)\n"
    "  movups %xmm3, 0x50(%rsp)\n"
    "  movups %xmm4, 0x60(%rsp)\n"
    "  movups %xmm5, 0x70(%rsp)\n"
    "  movl %edx, %r9d\n"
    "  movl %eax, %r8d\n"
    "  movq \\machine, %rdx\n"
    "  movq %r14, %rcx\n"
    "  call dt_chain_eval_lease_packed\n"
    "  movups 0x70(%rsp), %xmm5\n"
    "  movups 0x60(%rsp), %xmm4\n"
    "  movups 0x50(%rsp), %xmm3\n"
    "  movups 0x40(%rsp), %xmm2\n"
    "  movups 0x30(%rsp), %xmm1\n"
    "  movups 0x20(%rsp), %xmm0\n"
    "  addq $0x80, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  movl %eax, %edx\n"
    "  shrq $32, %rax\n"
    "  movzbl %al, %ecx\n"
    "  movl $0xc0000000, %eax\n"
    "  jmp *dt_chain_lease_cont(%rip)\n"
    ".seh_endproc\n"
    ".endm\n"
    "emit_dt_chain_host_lease dt_chain_host_lease_27267753_asm, %r12\n"
    "emit_dt_chain_host_lease dt_chain_host_lease_27397682_asm, %rdi\n"

    // Build 27700264 30-byte soft-take lease timeout comparison (@ 0xB7AE16).
    // Entry: %r12 = World*, %rbx = Machine*, %edx = stock_timeout_ticks, %eax = lease_tick.
    // Outputs: %eax = new_lease_tick, %ecx = keep_flag (0/1), %edx = 0xC0000000, ZF/SF/OF for `setg %cl`.
    // Stops before `setg %cl` at 0xB7AE34 (30 bytes <= 32-byte host hook_jump/tx limit).
    ".globl dt_chain_host_lease_27700264_asm\n"
    ".def dt_chain_host_lease_27700264_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_chain_host_lease_27700264_asm\n"
    "dt_chain_host_lease_27700264_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x80, %rsp\n"
    "  .seh_stackalloc 0x80\n"
    "  .seh_endprologue\n"
    "  movups %xmm0, 0x20(%rsp)\n"
    "  movups %xmm1, 0x30(%rsp)\n"
    "  movups %xmm2, 0x40(%rsp)\n"
    "  movups %xmm3, 0x50(%rsp)\n"
    "  movups %xmm4, 0x60(%rsp)\n"
    "  movups %xmm5, 0x70(%rsp)\n"
    "  movl %eax, %r9d\n"
    "  movl %edx, %r8d\n"
    "  movq %rbx, %rdx\n"
    "  movq %r12, %rcx\n"
    "  call dt_chain_eval_lease_packed\n"
    "  movups 0x70(%rsp), %xmm5\n"
    "  movups 0x60(%rsp), %xmm4\n"
    "  movups 0x50(%rsp), %xmm3\n"
    "  movups 0x40(%rsp), %xmm2\n"
    "  movups 0x30(%rsp), %xmm1\n"
    "  movups 0x20(%rsp), %xmm0\n"
    "  addq $0x80, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  movq %rax, %rcx\n"
    "  shrq $32, %rcx\n"
    "  movzbl %cl, %ecx\n"
    "  movl %eax, %eax\n"
    "  movl $0xc0000000, %edx\n"
    "  testl %ecx, %ecx\n"
    "  jmp *dt_chain_lease_cont(%rip)\n"
    ".seh_endproc\n"

    // Build 27634278 32-byte soft-take lease timeout comparison (@ 0xBC83EE).
    // Entry: %r15 = World*, %rdi = Machine*, %edx = stock_timeout_ticks, %eax = lease_tick.
    // Outputs: %eax = new_lease_tick, %ecx = keep_flag (0/1), %edx = 0xC0000000.
    ".globl dt_chain_host_lease_27634278_asm\n"
    ".def dt_chain_host_lease_27634278_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_chain_host_lease_27634278_asm\n"
    "dt_chain_host_lease_27634278_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x80, %rsp\n"
    "  .seh_stackalloc 0x80\n"
    "  .seh_endprologue\n"
    "  movups %xmm0, 0x20(%rsp)\n"
    "  movups %xmm1, 0x30(%rsp)\n"
    "  movups %xmm2, 0x40(%rsp)\n"
    "  movups %xmm3, 0x50(%rsp)\n"
    "  movups %xmm4, 0x60(%rsp)\n"
    "  movups %xmm5, 0x70(%rsp)\n"
    "  movl %eax, %r9d\n"
    "  movl %edx, %r8d\n"
    "  movq %rdi, %rdx\n"
    "  movq %r15, %rcx\n"
    "  call dt_chain_eval_lease_packed\n"
    "  movups 0x70(%rsp), %xmm5\n"
    "  movups 0x60(%rsp), %xmm4\n"
    "  movups 0x50(%rsp), %xmm3\n"
    "  movups 0x40(%rsp), %xmm2\n"
    "  movups 0x30(%rsp), %xmm1\n"
    "  movups 0x20(%rsp), %xmm0\n"
    "  addq $0x80, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  movq %rax, %rcx\n"
    "  shrq $32, %rcx\n"
    "  movzbl %cl, %ecx\n"
    "  movl %eax, %eax\n"
    "  movl $0xc0000000, %edx\n"
    "  jmp *dt_chain_lease_cont(%rip)\n"
    ".seh_endproc\n"

    // Build 27634278 9-byte sender_slot == cur_owner gate in ChainApplyLinePull (@ 0xD779BF).
    // Entry: %rcx = World*, %r10 = chain + end*4, %edx = cur_owner.
    ".globl dt_chain_line_pull_owner_27634278_asm\n"
    ".def dt_chain_line_pull_owner_27634278_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_chain_line_pull_owner_27634278_asm\n"
    "dt_chain_line_pull_owner_27634278_asm:\n"
    "  pushq %rax\n"
    "  .seh_pushreg %rax\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  pushq %rdx\n"
    "  .seh_pushreg %rdx\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x28, %rsp\n"
    "  .seh_stackalloc 0x28\n"
    "  .seh_endprologue\n"
    "  movl %edx, %r8d\n"
    "  movq %r10, %rdx\n"
    "  call dt_chain_eval_line_pull_gate\n"
    "  testb %al, %al\n"
    "  jne 1f\n"
    "  addq $0x28, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  popq %rdx\n"
    "  popq %rcx\n"
    "  popq %rax\n"
    "  jmp *dt_chain_line_pull_reject(%rip)\n"
    "1:\n"
    "  addq $0x28, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  popq %rdx\n"
    "  popq %rcx\n"
    "  popq %rax\n"
    "  jmp *dt_chain_line_pull_accept(%rip)\n"
    ".seh_endproc\n"

    // Build 27535554 31-byte soft-take lease timeout comparison (@ 0xC1916A).
    // Entry: %rsi = World*, %rbp = Machine*, %eax = stock_timeout_ticks, %edx = lease_tick.
    // Outputs: %edx = new_lease_tick, %ecx = keep_flag (0/1).
    ".globl dt_chain_host_lease_27535554_asm\n"
    ".def dt_chain_host_lease_27535554_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_chain_host_lease_27535554_asm\n"
    "dt_chain_host_lease_27535554_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x80, %rsp\n"
    "  .seh_stackalloc 0x80\n"
    "  .seh_endprologue\n"
    "  movups %xmm0, 0x20(%rsp)\n"
    "  movups %xmm1, 0x30(%rsp)\n"
    "  movups %xmm2, 0x40(%rsp)\n"
    "  movups %xmm3, 0x50(%rsp)\n"
    "  movups %xmm4, 0x60(%rsp)\n"
    "  movups %xmm5, 0x70(%rsp)\n"
    "  movl %edx, %r9d\n"
    "  movl %eax, %r8d\n"
    "  movq %rbp, %rdx\n"
    "  movq %rsi, %rcx\n"
    "  call dt_chain_eval_lease_packed\n"
    "  movups 0x70(%rsp), %xmm5\n"
    "  movups 0x60(%rsp), %xmm4\n"
    "  movups 0x50(%rsp), %xmm3\n"
    "  movups 0x40(%rsp), %xmm2\n"
    "  movups 0x30(%rsp), %xmm1\n"
    "  movups 0x20(%rsp), %xmm0\n"
    "  addq $0x80, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  movq %rax, %rcx\n"
    "  shrq $32, %rcx\n"
    "  movzbl %cl, %ecx\n"
    "  movl %eax, %edx\n"
    "  movl $0xc0000000, %eax\n"
    "  jmp *dt_chain_lease_cont(%rip)\n"
    ".seh_endproc\n"

    // Build 27601761 31-byte soft-take lease timeout comparison (@ 0xBC1E6B).
    // Entry: %rsi = World*, %rbp = Machine*, %edx = stock_timeout_ticks, %eax = lease_tick.
    // Outputs: %eax = new_lease_tick, %ecx = keep_flag (0/1), %edx = 0xC0000000.
    ".globl dt_chain_host_lease_27601761_asm\n"
    ".def dt_chain_host_lease_27601761_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_chain_host_lease_27601761_asm\n"
    "dt_chain_host_lease_27601761_asm:\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x80, %rsp\n"
    "  .seh_stackalloc 0x80\n"
    "  .seh_endprologue\n"
    "  movups %xmm0, 0x20(%rsp)\n"
    "  movups %xmm1, 0x30(%rsp)\n"
    "  movups %xmm2, 0x40(%rsp)\n"
    "  movups %xmm3, 0x50(%rsp)\n"
    "  movups %xmm4, 0x60(%rsp)\n"
    "  movups %xmm5, 0x70(%rsp)\n"
    "  movl %eax, %r9d\n"
    "  movl %edx, %r8d\n"
    "  movq %rbp, %rdx\n"
    "  movq %rsi, %rcx\n"
    "  call dt_chain_eval_lease_packed\n"
    "  movups 0x70(%rsp), %xmm5\n"
    "  movups 0x60(%rsp), %xmm4\n"
    "  movups 0x50(%rsp), %xmm3\n"
    "  movups 0x40(%rsp), %xmm2\n"
    "  movups 0x30(%rsp), %xmm1\n"
    "  movups 0x20(%rsp), %xmm0\n"
    "  addq $0x80, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  movq %rax, %rcx\n"
    "  shrq $32, %rcx\n"
    "  movzbl %cl, %ecx\n"
    "  movl %eax, %eax\n"
    "  movl $0xc0000000, %edx\n"
    "  jmp *dt_chain_lease_cont(%rip)\n"
    ".seh_endproc\n"

    // Build 27601761 9-byte sender_slot == cur_owner gate in ChainApplyLinePull (@ 0xDB51FA).
    // Entry: %rcx = World*, %r11 = chain + end*4, %edx = cur_owner.
    ".globl dt_chain_line_pull_owner_27601761_asm\n"
    ".def dt_chain_line_pull_owner_27601761_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_chain_line_pull_owner_27601761_asm\n"
    "dt_chain_line_pull_owner_27601761_asm:\n"
    "  pushq %rax\n"
    "  .seh_pushreg %rax\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  pushq %rdx\n"
    "  .seh_pushreg %rdx\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x28, %rsp\n"
    "  .seh_stackalloc 0x28\n"
    "  .seh_endprologue\n"
    "  movl %edx, %r8d\n"
    "  movq %r11, %rdx\n"
    "  call dt_chain_eval_line_pull_gate\n"
    "  testb %al, %al\n"
    "  jne 1f\n"
    "  addq $0x28, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  popq %rdx\n"
    "  popq %rcx\n"
    "  popq %rax\n"
    "  jmp *dt_chain_line_pull_reject(%rip)\n"
    "1:\n"
    "  addq $0x28, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  popq %rdx\n"
    "  popq %rcx\n"
    "  popq %rax\n"
    "  jmp *dt_chain_line_pull_accept(%rip)\n"
    ".seh_endproc\n"

    // Build 27267753 8-byte sender_slot == cur_owner gate in ChainApplyLinePull (@ 0xD21A71).
    // Entry: %rax = World*, %rbx = chain + end*4, %ecx = cur_owner.
    ".globl dt_chain_line_pull_owner_27267753_asm\n"
    ".def dt_chain_line_pull_owner_27267753_asm; .scl 2; .type 32; .endef\n"
    ".seh_proc dt_chain_line_pull_owner_27267753_asm\n"
    "dt_chain_line_pull_owner_27267753_asm:\n"
    "  pushq %rax\n"
    "  .seh_pushreg %rax\n"
    "  pushq %rcx\n"
    "  .seh_pushreg %rcx\n"
    "  pushq %r8\n"
    "  .seh_pushreg %r8\n"
    "  pushq %r9\n"
    "  .seh_pushreg %r9\n"
    "  pushq %r10\n"
    "  .seh_pushreg %r10\n"
    "  pushq %r11\n"
    "  .seh_pushreg %r11\n"
    "  subq $0x20, %rsp\n"
    "  .seh_stackalloc 0x20\n"
    "  .seh_endprologue\n"
    "  movl %ecx, %r8d\n"
    "  movq %rbx, %rdx\n"
    "  movq %rax, %rcx\n"
    "  call dt_chain_eval_line_pull_gate\n"
    "  movzbl %al, %edx\n"
    "  addq $0x20, %rsp\n"
    "  popq %r11\n"
    "  popq %r10\n"
    "  popq %r9\n"
    "  popq %r8\n"
    "  popq %rcx\n"
    "  popq %rax\n"
    "  testb %dl, %dl\n"
    "  jne 1f\n"
    "  jmp *dt_chain_line_pull_reject(%rip)\n"
    "1:\n"
    "  jmp *dt_chain_line_pull_accept(%rip)\n"
    ".seh_endproc\n"
);

} // extern "C"

namespace dt_mp_opt {

void reset_mp_chain_net_session_caches() {
    g_chain_owner_history.reset();
}

uint32_t init_mp_chain_net_opt(const DtHostApi* api) {
    if (!api || !api->hook_jump)
        return DT_MOD_ERR_INVALID_ARG;

    g_chain_owner_history.reset();

    const bool is_27700264 = (g_mp_ctx.build == MpGameBuild::Build27700264);
    const bool is_27634278 = (g_mp_ctx.build == MpGameBuild::Build27634278);
    const bool is_27535554 = (g_mp_ctx.build == MpGameBuild::Build27535554);
    const bool is_lease_31_bytes = (g_mp_ctx.build == MpGameBuild::Build27535554 || g_mp_ctx.build == MpGameBuild::Build27601761);
    const bool is_27601761 = (g_mp_ctx.build == MpGameBuild::Build27601761);
    const bool is_staging3 = g_mp_ctx.build == MpGameBuild::Build27489676
                          || g_mp_ctx.build == MpGameBuild::Build27427751
                          || g_mp_ctx.build == MpGameBuild::Build27397682;
    const bool uses_staging_abi = is_27700264 || is_27634278 || is_27601761 || is_27535554 || is_staging3
                               || g_mp_ctx.build == MpGameBuild::Build27366926
                               || g_mp_ctx.build == MpGameBuild::Build27314317
                               || g_mp_ctx.build == MpGameBuild::Build27290801
                               || g_mp_ctx.build == MpGameBuild::Build27267753;
    const MpChainNetProfile& p = is_27700264 ? kMpChainNet27700264
                               : is_27634278 ? kMpChainNet27634278
                               : is_27601761 ? kMpChainNet27601761
                               : is_27535554 ? kMpChainNet27535554
                               : (g_mp_ctx.build == MpGameBuild::Build27489676) ? kMpChainNet27489676
                               : (g_mp_ctx.build == MpGameBuild::Build27427751) ? kMpChainNet27427751
                               : (g_mp_ctx.build == MpGameBuild::Build27397682) ? kMpChainNet27397682
                               : (g_mp_ctx.build == MpGameBuild::Build27366926) ? kMpChainNet27366926
                               : (g_mp_ctx.build == MpGameBuild::Build27314317) ? kMpChainNet27314317
                               : (g_mp_ctx.build == MpGameBuild::Build27290801) ? kMpChainNet27290801
                               : uses_staging_abi ? kMpChainNet27267753
                               : (g_mp_ctx.build == MpGameBuild::Build27184849) ? kMpChainNet27184849
                                                                              : kMpChainNet27140130;
    g_chain_net_prof = &p;
    dt_chain_lease_cont = reinterpret_cast<void*>(game_va(p.host_lease_cont));
    dt_chain_line_pull_accept = reinterpret_cast<void*>(game_va(p.line_pull_accept));
    dt_chain_line_pull_reject = reinterpret_cast<void*>(game_va(p.line_pull_reject));

    static constexpr uint8_t kExpHostLease27700264[30] = {
        0x85u, 0xD2u, 0xB9u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x4Eu, 0xD1u, 0x41u,
        0x8Bu, 0x8Cu, 0x24u, 0xE4u, 0x29u, 0x01u, 0x00u, 0x29u, 0xC1u, 0x39u, 0xCAu,
        0xBAu, 0x00u, 0x00u, 0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xC2u,
    };
    void* cont_unused = nullptr;
    uint32_t rc = api->hook_jump(
        p.host_lease_cmp_site,
        is_27700264 ? kExpHostLease27700264 : p.exp_host_lease,
        is_27700264 ? sizeof(kExpHostLease27700264) : (is_lease_31_bytes ? 31u : sizeof(p.exp_host_lease)),
        reinterpret_cast<void*>(is_27700264 ? &dt_chain_host_lease_27700264_asm
                               : is_27634278 ? &dt_chain_host_lease_27634278_asm
                               : is_27535554 ? &dt_chain_host_lease_27535554_asm
                               : is_27601761 ? &dt_chain_host_lease_27601761_asm
                               : is_staging3 ? &dt_chain_host_lease_27397682_asm
                               : uses_staging_abi ? &dt_chain_host_lease_27267753_asm : &dt_chain_host_lease_asm),
        &cont_unused
    );
    if (rc != DT_MOD_OK) {
        mp_warn("mp_chain_net_opt: host_lease_cmp hook_jump failed.");
        return rc;
    }

    rc = api->hook_jump(
        p.line_pull_owner_site,
        p.exp_line_pull,
        p.exp_line_pull_len,
        reinterpret_cast<void*>((is_27634278 || is_27700264) ? &dt_chain_line_pull_owner_27634278_asm
                               : (is_27535554 || is_27601761) ? &dt_chain_line_pull_owner_27601761_asm
                               : uses_staging_abi ? &dt_chain_line_pull_owner_27267753_asm : &dt_chain_line_pull_owner_asm),
        &cont_unused
    );
    if (rc != DT_MOD_OK) {
        mp_warn("mp_chain_net_opt: line_pull_owner hook_jump failed.");
        return rc;
    }

    mp_log("mp_chain_net_opt initialized (3.0 s tow-attached soft-take lease hysteresis, 15-tick 0x31 line_pull handoff carryover)");
    return DT_MOD_OK;
}

} // namespace dt_mp_opt
