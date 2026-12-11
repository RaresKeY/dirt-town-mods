/* Win64 COFF thunks, inline NodeContact sort hook, and freestanding __chkstk probe
 * for Dirt Town Tow-Chain Optimization (tow_optimization.dll).
 *
 * Every non-leaf stub carries exact Win64 .seh_proc / .seh_stackalloc / .seh_endprologue
 * unwind metadata so Windows SEH, crash dumpers, and profilers unwind cleanly across hooks.
 */
.text

/* Freestanding Win64 stack guard-page prober (preserves RAX and all argument registers). */
.globl __chkstk
.def __chkstk; .scl 2; .type 32; .endef
.seh_proc __chkstk
__chkstk:
    subq $0x10, %rsp
    .seh_stackalloc 0x10
    .seh_endprologue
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
.seh_endproc

/* Hook jumped to from RVA 0x131844D inside FindContacts.
 * Replaces stock operator new + std::stable_sort + destructor loop + operator delete
 * on [r14 .. rbx) (NodeContact, 0x1e0 B each) with zero-alloc in-place stable sort. */
.globl dt_chain_node_sort_hook
.def dt_chain_node_sort_hook; .scl 2; .type 32; .endef
.extern dt_chain_sort_node_contacts
.extern dt_ptr_stock_node_sort_continue
.seh_proc dt_chain_node_sort_hook
dt_chain_node_sort_hook:
    subq $0x20, %rsp
    .seh_stackalloc 0x20
    .seh_endprologue
    movq %r14, %rcx
    movq %rbx, %rdx
    vzeroupper
    call dt_chain_sort_node_contacts
    addq $0x20, %rsp
    movabsq $0xeeeeeeeeeeeeeeef, %rsi
    jmp *dt_ptr_stock_node_sort_continue(%rip)
.seh_endproc

/* Call hook at ClosestPointToContact caller #1 (0x1310754 on 27140130 / 0x1383954 on 27184849).
 * Preserves all 6 Win64 args (rcx, rdx, r8, r9, [rsp+0x28], [rsp+0x30]) and all callee-saved regs.
 * Reads live callee-saved rbx (NodeContact*), r14 (Line*), r12 (row_idx) to early-skip speculative
 * non-penetrating contacts before GJK / triangle Voronoi projection.
 *
 * Frame layout after `subq $0x28, %rsp`:
 *   0x00..0x1F(%rsp) : Win64 32-byte shadow space for dt_chain_can_skip_spec_contact
 *   0x28(%rsp)       : return address
 *   0x30..0x48(%rsp) : caller's 32-byte home space (used to preserve rcx, rdx, r8, r9)
 */
.globl dt_chain_closest_point_contact0_hook
.def dt_chain_closest_point_contact0_hook; .scl 2; .type 32; .endef
.extern dt_chain_can_skip_spec_contact
.extern dt_chain_closest_point_to_contact
.seh_proc dt_chain_closest_point_contact0_hook
dt_chain_closest_point_contact0_hook:
    subq $0x28, %rsp
    .seh_stackalloc 0x28
    .seh_endprologue
    movq %rcx, 0x30(%rsp)
    movq %rdx, 0x38(%rsp)
    movq %r8,  0x40(%rsp)
    movq %r9,  0x48(%rsp)
    movq %rbx, %rcx
    movq %r14, %rdx
    movq %r12, %r8
    call dt_chain_can_skip_spec_contact
    testb %al, %al
    jnz .Ldt_spec_contact_skip
    movq 0x30(%rsp), %rcx
    movq 0x38(%rsp), %rdx
    movq 0x40(%rsp), %r8
    movq 0x48(%rsp), %r9
    addq $0x28, %rsp
    jmp dt_chain_closest_point_to_contact
.Ldt_spec_contact_skip:
    xorl %eax, %eax
    addq $0x28, %rsp
    ret
.seh_endproc

.macro CHAIN_THUNK name
.globl \name
.extern dt_ptr_\name
\name:
    jmp *dt_ptr_\name(%rip)
.endm

CHAIN_THUNK dt_chain_alloc
CHAIN_THUNK dt_chain_free
CHAIN_THUNK dt_stock_proxy_get_support
CHAIN_THUNK dt_stock_closest_point
CHAIN_THUNK dt_stock_build_and_solve
CHAIN_THUNK dt_stock_solve_velocity_constraint
CHAIN_THUNK dt_stock_collide_shape_vs_hf
