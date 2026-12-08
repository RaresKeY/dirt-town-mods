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

/* Call hook at ClosestPointToContact caller #1 (0x1310754 on 27140130 / 0x1383954 on 27184849).
 * Preserves all 6 Win64 args (rcx, rdx, r8, r9, [rsp+0x28], [rsp+0x30]) and all callee-saved regs.
 * Reads live callee-saved rbx (NodeContact*), r14 (Line*), r12 (row_idx) to early-skip speculative
 * non-penetrating contacts before GJK / triangle Voronoi projection. */
.globl dt_chain_closest_point_contact0_hook
.extern dt_chain_can_skip_spec_contact
.extern dt_chain_closest_point_to_contact
dt_chain_closest_point_contact0_hook:
    movq %rcx, 0x08(%rsp)
    movq %rdx, 0x10(%rsp)
    movq %r8,  0x18(%rsp)
    movq %r9,  0x20(%rsp)
    subq $0x28, %rsp
    movq %rbx, %rcx
    movq %r14, %rdx
    movq %r12, %r8
    call dt_chain_can_skip_spec_contact
    addq $0x28, %rsp
    testb %al, %al
    jnz .Ldt_spec_contact_skip
    movq 0x08(%rsp), %rcx
    movq 0x10(%rsp), %rdx
    movq 0x18(%rsp), %r8
    movq 0x20(%rsp), %r9
    jmp dt_chain_closest_point_to_contact
.Ldt_spec_contact_skip:
    xorl %eax, %eax
    ret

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
CHAIN_THUNK dt_stock_collide_shape_vs_hf
CHAIN_THUNK dt_stock_has_active_hf_edge
