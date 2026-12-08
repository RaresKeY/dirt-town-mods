/* Win64 x86-64 chainable MeshDraw pre-hook trampolines for Adaptive LOD.
 *
 * Preserves all volatile registers (RAX, RCX, RDX, R8..R11, XMM0..XMM5) and leaves
 * caller stack arguments (0x20..0x48(%rsp)) untouched before tail-jumping into the
 * original MeshDraw (or next chained hook such as dlss.dll / fsr.dll).
 *
 * Frame layout after `subq $0xB8, %rsp` (entry RSP = 8 mod 16 -> aligned 0 mod 16):
 *   0x00..0x1F(%rsp) : Win64 32-byte shadow space for dt_vopt_pre_mesh_draw
 *   0x20..0x7F(%rsp) : XMM0..XMM5 (96 B)
 *   0x80..0xB0(%rsp) : RCX, RDX, R8, R9, R10, R11, RAX (56 B)
 */
.text

.macro MESH_DRAW_TRAMPOLINE fn_name, orig_ptr, site_idx
.globl \fn_name
.seh_proc \fn_name
\fn_name:
    subq $0xB8, %rsp
    .seh_stackalloc 0xB8
    .seh_endprologue

    movups %xmm0, 0x20(%rsp)
    movups %xmm1, 0x30(%rsp)
    movups %xmm2, 0x40(%rsp)
    movups %xmm3, 0x50(%rsp)
    movups %xmm4, 0x60(%rsp)
    movups %xmm5, 0x70(%rsp)
    movq %rcx, 0x80(%rsp)
    movq %rdx, 0x88(%rsp)
    movq %r8,  0x90(%rsp)
    movq %r9,  0x98(%rsp)
    movq %r10, 0xA0(%rsp)
    movq %r11, 0xA8(%rsp)
    movq %rax, 0xB0(%rsp)

    /* dt_vopt_pre_mesh_draw(RCX=Renderer*, RDX=World* [from R9], R8D=site_idx) */
    movq %r9, %rdx
    movl $\site_idx, %r8d
    callq dt_vopt_pre_mesh_draw

    movq 0xB0(%rsp), %rax
    movq 0xA8(%rsp), %r11
    movq 0xA0(%rsp), %r10
    movq 0x98(%rsp), %r9
    movq 0x90(%rsp), %r8
    movq 0x88(%rsp), %rdx
    movq 0x80(%rsp), %rcx
    movups 0x70(%rsp), %xmm5
    movups 0x60(%rsp), %xmm4
    movups 0x50(%rsp), %xmm3
    movups 0x40(%rsp), %xmm2
    movups 0x30(%rsp), %xmm1
    movups 0x20(%rsp), %xmm0

    addq $0xB8, %rsp
    jmp *\orig_ptr(%rip)
.seh_endproc
.endm

MESH_DRAW_TRAMPOLINE dt_vopt_mesh_draw_site0, g_orig_mesh_draw_0, 0
MESH_DRAW_TRAMPOLINE dt_vopt_mesh_draw_site1, g_orig_mesh_draw_1, 1
