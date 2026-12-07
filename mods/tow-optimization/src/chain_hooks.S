/* Win64 COFF thunks, inline NodeContact sort hook, and freestanding __chkstk probe
 * for Dirt Town Tow-Chain Optimization (tow_optimization.dll).
 */
.text

/* Freestanding Win64 stack guard-page prober (preserves RAX and all argument registers). */
.globl __chkstk
__chkstk:
    subq $0x10, %rsp
    movq %r10, (%rsp)
    movq %r11, 8(%rsp)
    xorq %r11, %r11
    leaq 0x18(%rsp), %r10
    subq %rax, %r10
    cmovbq %r11, %r10
    movq %gs:0x10, %r11
    cmpq %r11, %r10
    jnb .Lchkstk_done
    andq $-4096, %r10
.Lchkstk_loop:
    leaq -4096(%r11), %r11
    testb $0, (%r11)
    cmpq %r11, %r10
    jne .Lchkstk_loop
.Lchkstk_done:
    movq (%rsp), %r10
    movq 8(%rsp), %r11
    addq $0x10, %rsp
    ret

/* Hook jumped to from RVA 0x131844D inside FindContacts.
 * Replaces stock operator new + std::stable_sort + destructor loop + operator delete
 * on [r14 .. rbx) (NodeContact, 0x1e0 B each) with zero-alloc in-place stable sort. */
.globl dt_chain_node_sort_hook
.extern dt_chain_sort_node_contacts
.extern dt_ptr_stock_node_sort_continue
dt_chain_node_sort_hook:
    subq $0x20, %rsp
    movq %r14, %rcx
    movq %rbx, %rdx
    vzeroupper
    call dt_chain_sort_node_contacts
    addq $0x20, %rsp
    movabsq $0xeeeeeeeeeeeeeeef, %rsi
    jmp *dt_ptr_stock_node_sort_continue(%rip)

.macro CHAIN_THUNK name
.globl \name
.extern dt_ptr_\name
\name:
    jmp *dt_ptr_\name(%rip)
.endm

CHAIN_THUNK dt_chain_alloc
CHAIN_THUNK dt_chain_free
CHAIN_THUNK dt_stock_proxy_get_support
CHAIN_THUNK dt_stock_build_base
CHAIN_THUNK dt_stock_closest_point
CHAIN_THUNK dt_stock_build_and_solve
CHAIN_THUNK dt_stock_solve_velocity_constraint
