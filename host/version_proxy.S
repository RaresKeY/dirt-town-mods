/* Win64 assembly trampolines for version.dll proxy exports, entry-point bootstrap,
 * and shared Settings -> Graphics row dispatch. Compiled with clang --target=x86_64-pc-windows-msvc.
 */
.text

.extern dt_version_procs
.extern dt_resolve_version_export
.extern dt_ep_address
.extern dt_host_bootstrap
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

/* Entry-point bootstrap trampoline: runs on the main thread AFTER Windows releases
 * the DLL loader lock and BEFORE dirttown.exe executes its first instruction.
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
    call dt_host_bootstrap
    addq $32, %rsp
    popq %r9
    popq %r8
    popq %rdx
    popq %rcx
    movq %rbp, %rsp
    popq %rbp
    jmp *dt_ep_address(%rip)

/* Shared Settings -> Graphics tail hook (0x12675AE -> 0x1297860).
 * Preserves all arguments for the stock tail call, invokes registered plugin UI rows
 * with (RSI = settings_ptr, [RSP+0x50] = row_height), then tail-calls stock.
 */
.globl dt_host_graphics_row_trampoline
dt_host_graphics_row_trampoline:
    pushq %rcx
    pushq %rdx
    pushq %r8
    pushq %r9
    subq $40, %rsp
    /* Original caller's stack frame sits 72 bytes above current RSP (4 pushes + 40).
     * Inside Settings -> Graphics, row_height is stored at caller_rsp + 0x50. */
    movq %rsi, %rcx
    vmovss 0x98(%rsp), %xmm1
    call dt_host_dispatch_graphics_rows
    addq $40, %rsp
    popq %r9
    popq %r8
    popq %rdx
    popq %rcx
    jmp *dt_host_stock_graphics_tail(%rip)
