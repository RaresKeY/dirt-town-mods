/* Win64 assembly trampolines for version.dll proxy exports, entry-point bootstrap,
 * and shared Settings -> Graphics row dispatch. Compiled with clang --target=x86_64-pc-windows-msvc.
 */
.text

.extern dt_version_procs
.extern dt_resolve_version_export
.extern dt_ep_address
.extern dt_host_bootstrap_phase1
.extern dt_host_bootstrap_phase2
.extern dt_host_dispatch_graphics_rows
.extern dt_host_stock_graphics_tail

.macro VERSION_PROXY idx
.globl dt_proxy_\idx
dt_proxy_\idx:
    movq dt_version_procs + (\idx * 8)(%rip), %rax
    testq %rax, %rax
    jnz .Lgo_\idx
    pushq %rcx
    pushq %rdx
    pushq %r8
    pushq %r9
    subq $40, %rsp
    movl $\idx, %ecx
    call dt_resolve_version_export
    addq $40, %rsp
    popq %r9
    popq %r8
    popq %rdx
    popq %rcx
    testq %rax, %rax
    jz .Lfail_\idx
.Lgo_\idx:
    jmp *%rax
.Lfail_\idx:
    xorl %eax, %eax
    ret
.endm

VERSION_PROXY 0
VERSION_PROXY 1
VERSION_PROXY 2
VERSION_PROXY 3
VERSION_PROXY 4
VERSION_PROXY 5
VERSION_PROXY 6
VERSION_PROXY 7
VERSION_PROXY 8
VERSION_PROXY 9
VERSION_PROXY 10
VERSION_PROXY 11
VERSION_PROXY 12
VERSION_PROXY 13
VERSION_PROXY 14
VERSION_PROXY 15
VERSION_PROXY 16

/* Entry-point bootstrap phase 1: runs on the main thread AFTER Windows releases
 * the DLL loader lock and BEFORE dirttown.exe executes its first instruction.
 * Loads pre-chainloaded third-party DLLs on pristine .text; if any chainloaded DLL
 * hooked dirttown.exe's PE EntryPoint, bounces through dt_ep_address and re-enters
 * dt_host_ep_phase2_trampoline before jumping to the restored game entry point.
 */
.globl dt_host_ep_trampoline
dt_host_ep_trampoline:
    pushq %rbp
    movq %rsp, %rbp
    andq $-16, %rsp
    pushq %rcx
    pushq %rdx
    pushq %r8
    pushq %r9
    subq $32, %rsp
    call dt_host_bootstrap_phase1
    testl %eax, %eax
    jnz .Lep_bounce_to_chainload
    call dt_host_bootstrap_phase2
.Lep_bounce_to_chainload:
    addq $32, %rsp
    popq %r9
    popq %r8
    popq %rdx
    popq %rcx
    movq %rbp, %rsp
    popq %rbp
    jmp *dt_ep_address(%rip)

.globl dt_host_ep_phase2_trampoline
dt_host_ep_phase2_trampoline:
    pushq %rbp
    movq %rsp, %rbp
    andq $-16, %rsp
    pushq %rcx
    pushq %rdx
    pushq %r8
    pushq %r9
    subq $32, %rsp
    call dt_host_bootstrap_phase2
    addq $32, %rsp
    popq %r9
    popq %r8
    popq %rdx
    popq %rcx
    movq %rbp, %rsp
    popq %rbp
    jmp *dt_ep_address(%rip)

/* Shared Settings -> Graphics tail hook:
 *   - 27184849 (0x12D99E7 -> 0x130A2A0) & 27140130 (0x12675AE -> 0x1297860): settings_ptr in RSI
 *   - 27267753 (0x1222C57 -> 0x124E650): settings_ptr in RBX
 *   - 27290801 (0x1265017 -> 0x128EE50): settings_ptr in RBX
 * Preserves all volatile Win64 argument registers (rcx, rdx, r8, r9, xmm0..xmm5) for the
 * stock tail call, invokes registered plugin UI rows with (settings_ptr, caller_rsp),
 * then tail-calls stock.
 */
.macro GRAPHICS_ROW_TRAMPOLINE sym, settings_reg
.globl \sym
\sym:
    pushq %rcx
    pushq %rdx
    pushq %r8
    pushq %r9
    /* Allocate 0x20 shadow + 0x60 for xmm0..xmm5 + 0x08 alignment = 0x88 (136 bytes).
     * Original caller's stack frame sits 8 (retaddr) + 32 (4 pushes) + 136 = 176 (0xB0) bytes above RSP. */
    subq $0x88, %rsp
    movups %xmm0, 0x20(%rsp)
    movups %xmm1, 0x30(%rsp)
    movups %xmm2, 0x40(%rsp)
    movups %xmm3, 0x50(%rsp)
    movups %xmm4, 0x60(%rsp)
    movups %xmm5, 0x70(%rsp)
    movq \settings_reg, %rcx
    leaq 0xB0(%rsp), %rdx
    call dt_host_dispatch_graphics_rows
    movups 0x70(%rsp), %xmm5
    movups 0x60(%rsp), %xmm4
    movups 0x50(%rsp), %xmm3
    movups 0x40(%rsp), %xmm2
    movups 0x30(%rsp), %xmm1
    movups 0x20(%rsp), %xmm0
    addq $0x88, %rsp
    popq %r9
    popq %r8
    popq %rdx
    popq %rcx
    jmp *dt_host_stock_graphics_tail(%rip)
.endm

GRAPHICS_ROW_TRAMPOLINE dt_host_graphics_row_trampoline, %rsi
GRAPHICS_ROW_TRAMPOLINE dt_host_graphics_row_trampoline_rbx, %rbx
