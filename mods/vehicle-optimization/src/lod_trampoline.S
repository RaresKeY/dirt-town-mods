/* Win64 x86-64 chainable MeshDraw trampolines for Adaptive LOD & cab-mirror safeguard.
 *
 * MESH_DRAW_TRAMPOLINE (shadow & main sites):
 *   Preserves all volatile registers (RAX, RCX, RDX, R8..R11, XMM0..XMM5) and leaves
 *   caller stack arguments (0x20..0x48(%rsp)) untouched before tail-jumping into the
 *   original MeshDraw (or next chained hook such as dlss.dll / fsr.dll).
 *
 *   Frame layout after `subq $0xB8, %rsp` (entry RSP = 8 mod 16 -> aligned 0 mod 16):
 *     0x00..0x1F(%rsp) : Win64 32-byte shadow space for dt_vopt_pre_mesh_draw
 *     0x20..0x7F(%rsp) : XMM0..XMM5 (96 B)
 *     0x80..0xB0(%rsp) : RCX, RDX, R8, R9, R10, R11, RAX (56 B)
 *     0xB8(%rsp)       : return address
 *     0xC0..0xDF(%rsp) : caller 32-byte shadow space
 *     0xE0..0x108(%rsp): caller stack args 5..10 (arg 7 = is_shadow at 0xF0(%rsp))
 *
 * dt_vopt_mesh_draw_mirror (cab-mirror site):
 *   Wraps MeshDraw with pre/post hooks to temporarily guard Renderer::debug_flags bit 19
 *   (Force LOD0) when Enabled = Off or Stock (LOD0 Only) with multi-LOD meshes loaded.
 *
 *   Frame layout after `subq $0xF8, %rsp` (entry RSP = 8 mod 16 -> aligned 0 mod 16):
 *     0x00..0x1F(%rsp) : Win64 32-byte shadow space for callees
 *     0x20..0x4F(%rsp) : copied stack args 5..10 for g_orig_mesh_draw_mirror (48 B)
 *     0x50..0xAF(%rsp) : XMM0..XMM5 (96 B)
 *     0xB0..0xDF(%rsp) : RCX, RDX, R8, R9, R10, R11 (48 B)
 *     0xE0(%rsp)       : saved guard_token from dt_vopt_mirror_pre (8 B)
 *     0xF8(%rsp)       : return address
 *     0x120..0x148(%rsp): caller stack args 5..10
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

    /* dt_vopt_pre_mesh_draw(RCX=Renderer*, RDX=World* [from R9], R8D=site_idx, R9D=is_shadow) */
    movq %r9, %rdx
    movl $\site_idx, %r8d
    movzbl 0xF0(%rsp), %r9d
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

.globl dt_vopt_mesh_draw_mirror
.seh_proc dt_vopt_mesh_draw_mirror
dt_vopt_mesh_draw_mirror:
    subq $0xF8, %rsp
    .seh_stackalloc 0xF8
    .seh_endprologue

    movups %xmm0, 0x50(%rsp)
    movups %xmm1, 0x60(%rsp)
    movups %xmm2, 0x70(%rsp)
    movups %xmm3, 0x80(%rsp)
    movups %xmm4, 0x90(%rsp)
    movups %xmm5, 0xA0(%rsp)
    movq %rcx, 0xB0(%rsp)
    movq %rdx, 0xB8(%rsp)
    movq %r8,  0xC0(%rsp)
    movq %r9,  0xC8(%rsp)
    movq %r10, 0xD0(%rsp)
    movq %r11, 0xD8(%rsp)

    /* token = dt_vopt_mirror_pre(RCX=Renderer*, RDX=World* [from R9]) */
    movq %r9, %rdx
    callq dt_vopt_mirror_pre
    movzbl %al, %eax
    movq %rax, 0xE0(%rsp)

    /* Forward all 6 stack arguments (args 5..10) to MeshDraw. */
    movq 0x120(%rsp), %rax
    movq %rax, 0x20(%rsp)
    movq 0x128(%rsp), %rax
    movq %rax, 0x28(%rsp)
    movq 0x130(%rsp), %rax
    movq %rax, 0x30(%rsp)
    movq 0x138(%rsp), %rax
    movq %rax, 0x38(%rsp)
    movq 0x140(%rsp), %rax
    movq %rax, 0x40(%rsp)
    movq 0x148(%rsp), %rax
    movq %rax, 0x48(%rsp)

    movq 0xD8(%rsp), %r11
    movq 0xD0(%rsp), %r10
    movq 0xC8(%rsp), %r9
    movq 0xC0(%rsp), %r8
    movq 0xB8(%rsp), %rdx
    movq 0xB0(%rsp), %rcx
    movups 0xA0(%rsp), %xmm5
    movups 0x90(%rsp), %xmm4
    movups 0x80(%rsp), %xmm3
    movups 0x70(%rsp), %xmm2
    movups 0x60(%rsp), %xmm1
    movups 0x50(%rsp), %xmm0

    callq *g_orig_mesh_draw_mirror(%rip)

    /* dt_vopt_mirror_post(RCX=Renderer*, EDX=guard_token) */
    movq 0xB0(%rsp), %rcx
    movl 0xE0(%rsp), %edx
    callq dt_vopt_mirror_post

    addq $0xF8, %rsp
    ret
.seh_endproc
