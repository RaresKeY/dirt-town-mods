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
    uint8_t exp_host_lease[32];
    uint8_t exp_line_pull[9];
};

constexpr MpChainNetProfile kMpChainNet27184849 = {
    0xB907DAu, 0xB907FAu,
    0xD97372u, 0xD973E0u, 0xD97380u,
    0x16A58u, 0x10E70u, 0xDA4u,
    {
        0x85u, 0xC0u, 0xBAu, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu,
        0x4Eu, 0xC2u, 0x41u, 0x8Bu, 0x96u, 0x58u, 0x6Au, 0x01u,
        0x00u, 0x29u, 0xCAu, 0x39u, 0xD0u, 0xB8u, 0x00u, 0x00u,
        0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xC8u, 0x0Fu, 0x9Fu, 0xC2u,
    },
    {0x41u, 0x39u, 0x8Bu, 0x94u, 0x02u, 0x00u, 0x00u, 0x74u, 0x65u},
};

constexpr MpChainNetProfile kMpChainNet27140130 = {
    0xB5027Du, 0xB5029Du,
    0xD4D432u, 0xD4D4A0u, 0xD4D440u,
    0x164D8u, 0x10CD0u, 0xD84u,
    {
        0x85u, 0xC0u, 0xBAu, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Fu,
        0x4Eu, 0xC2u, 0x41u, 0x8Bu, 0x96u, 0xD8u, 0x64u, 0x01u,
        0x00u, 0x29u, 0xCAu, 0x39u, 0xD0u, 0xB8u, 0x00u, 0x00u,
        0x00u, 0xC0u, 0x0Fu, 0x4Eu, 0xC8u, 0x0Fu, 0x9Fu, 0xC2u,
    },
    {0x41u, 0x39u, 0x8Bu, 0x94u, 0x02u, 0x00u, 0x00u, 0x74u, 0x65u},
};

const MpChainNetProfile* g_chain_net_prof = &kMpChainNet27184849;
dt_mp_opt::ChainOwnerHistory g_chain_owner_history{};

} // namespace

extern "C" {

void* dt_chain_lease_cont = nullptr;
void* dt_chain_line_pull_accept = nullptr;
void* dt_chain_line_pull_reject = nullptr;
uint64_t dt_chain_world_tick_off = 0x16A58ull;

// Pure integer helper called from dt_chain_host_lease_asm (enforced general-regs-only).
// Packs new_lease_tick in low 32 bits and keep_flag (0/1) in bit 32.
__attribute__((target("general-regs-only")))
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
        const auto* chains_beg = *reinterpret_cast<const uint8_t* const*>(world + p.off_world_chains_beg);
        const auto* chains_end = *reinterpret_cast<const uint8_t* const*>(world + p.off_world_chains_beg + 8u);
        attached = dt_mp_opt::is_machine_attached_to_active_chain(chains_beg, chains_end, machine_idx);
    }

    const dt_mp_opt::SoftLeaseDecision d = dt_mp_opt::evaluate_soft_lease(
        false, world_tick, lease_tick, stock_timeout_ticks, attached
    );
    return static_cast<uint64_t>(static_cast<uint32_t>(d.new_lease_tick)) |
           (static_cast<uint64_t>(d.keep_flag) << 32u);
}

// Replaces the 32-byte soft-take lease timeout comparison (after host_seated check).
// Entry: %r14 = World*, %rsi = Machine*, %eax = stock_timeout_ticks, %ecx = lease_tick.
// Preserves %r8..%r11, all callee-saved regs, and volatile XMM0..XMM5; sets %ecx = new_lease_tick,
// %edx = keep_flag (0/1), %eax = 0xC0000000 (matching stock postconditions).
__attribute__((naked)) void dt_chain_host_lease_asm() {
    __asm__ __volatile__(
        "pushq %%r8\n\t"
        "pushq %%r9\n\t"
        "pushq %%r10\n\t"
        "pushq %%r11\n\t"
        "subq $0x80, %%rsp\n\t"
        "movups %%xmm0, 0x20(%%rsp)\n\t"
        "movups %%xmm1, 0x30(%%rsp)\n\t"
        "movups %%xmm2, 0x40(%%rsp)\n\t"
        "movups %%xmm3, 0x50(%%rsp)\n\t"
        "movups %%xmm4, 0x60(%%rsp)\n\t"
        "movups %%xmm5, 0x70(%%rsp)\n\t"
        "movl %%ecx, %%r9d\n\t"
        "movl %%eax, %%r8d\n\t"
        "movq %%rsi, %%rdx\n\t"
        "movq %%r14, %%rcx\n\t"
        "call dt_chain_eval_lease_packed\n\t"
        "movups 0x70(%%rsp), %%xmm5\n\t"
        "movups 0x60(%%rsp), %%xmm4\n\t"
        "movups 0x50(%%rsp), %%xmm3\n\t"
        "movups 0x40(%%rsp), %%xmm2\n\t"
        "movups 0x30(%%rsp), %%xmm1\n\t"
        "movups 0x20(%%rsp), %%xmm0\n\t"
        "addq $0x80, %%rsp\n\t"
        "popq %%r11\n\t"
        "popq %%r10\n\t"
        "popq %%r9\n\t"
        "popq %%r8\n\t"
        "movl %%eax, %%ecx\n\t"
        "shrq $32, %%rax\n\t"
        "movzbl %%al, %%edx\n\t"
        "movl $0xc0000000, %%eax\n\t"
        "jmp *dt_chain_lease_cont(%%rip)\n\t"
        ::: "memory"
    );
}

// Pure integer helper called from dt_chain_line_pull_owner_asm (enforced general-regs-only).
__attribute__((target("general-regs-only")))
uint8_t DT_WIN_ABI dt_chain_eval_line_pull_gate(
    const uint8_t* world,
    const uint8_t* chain_end,
    int32_t cur_owner
) {
    if (!world || !chain_end)
        return 0u;
    const int32_t sender_slot = *reinterpret_cast<const int32_t*>(chain_end + 0x294u);
    const int32_t pull_tick = *reinterpret_cast<const int32_t*>(chain_end + 0x29Cu);
    const int32_t world_tick = *reinterpret_cast<const int32_t*>(world + g_chain_net_prof->off_world_tick);
    return g_chain_owner_history.evaluate_line_pull_gate(
        reinterpret_cast<uintptr_t>(chain_end),
        cur_owner,
        sender_slot,
        world_tick,
        pull_tick
    ) ? 1u : 0u;
}

// Replaces the 9-byte sender_slot == cur_owner gate in ChainApplyLinePull.
// Entry: %rax = World*, %r11 = chain + end*4, %ecx = cur_owner.
// Preserves %rax, %rcx, %r8..%r11, all callee-saved regs, and all XMM/YMM regs; clobbers only %edx.
__attribute__((naked)) void dt_chain_line_pull_owner_asm() {
    __asm__ __volatile__(
        "pushq %%rax\n\t"
        "pushq %%rcx\n\t"
        "pushq %%r8\n\t"
        "pushq %%r9\n\t"
        "pushq %%r10\n\t"
        "pushq %%r11\n\t"
        "subq $0x20, %%rsp\n\t"
        "movl %%ecx, %%r8d\n\t"
        "movq %%r11, %%rdx\n\t"
        "movq %%rax, %%rcx\n\t"
        "call dt_chain_eval_line_pull_gate\n\t"
        "movzbl %%al, %%edx\n\t"
        "addq $0x20, %%rsp\n\t"
        "popq %%r11\n\t"
        "popq %%r10\n\t"
        "popq %%r9\n\t"
        "popq %%r8\n\t"
        "popq %%rcx\n\t"
        "popq %%rax\n\t"
        "testb %%dl, %%dl\n\t"
        "jne 1f\n\t"
        "jmp *dt_chain_line_pull_reject(%%rip)\n\t"
        "1:\n\t"
        "jmp *dt_chain_line_pull_accept(%%rip)\n\t"
        ::: "memory"
    );
}

} // extern "C"

namespace dt_mp_opt {

void reset_mp_chain_net_session_caches() {
    g_chain_owner_history.reset();
}

uint32_t init_mp_chain_net_opt(const DtHostApi* api) {
    if (!api || !api->hook_jump)
        return DT_MOD_ERR_INVALID_ARG;

    g_chain_owner_history.reset();

    const MpChainNetProfile& p = g_mp_ctx.is_27184849 ? kMpChainNet27184849 : kMpChainNet27140130;
    g_chain_net_prof = &p;
    dt_chain_world_tick_off = static_cast<uint64_t>(p.off_world_tick);
    dt_chain_lease_cont = reinterpret_cast<void*>(game_va(p.host_lease_cont));
    dt_chain_line_pull_accept = reinterpret_cast<void*>(game_va(p.line_pull_accept));
    dt_chain_line_pull_reject = reinterpret_cast<void*>(game_va(p.line_pull_reject));

    void* cont_unused = nullptr;
    uint32_t rc = api->hook_jump(
        p.host_lease_cmp_site,
        p.exp_host_lease,
        sizeof(p.exp_host_lease),
        reinterpret_cast<void*>(&dt_chain_host_lease_asm),
        &cont_unused
    );
    if (rc != DT_MOD_OK) {
        mp_warn("mp_chain_net_opt: host_lease_cmp hook_jump failed.");
        return rc;
    }

    rc = api->hook_jump(
        p.line_pull_owner_site,
        p.exp_line_pull,
        sizeof(p.exp_line_pull),
        reinterpret_cast<void*>(&dt_chain_line_pull_owner_asm),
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
