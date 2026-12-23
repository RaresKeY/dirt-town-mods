/* Windows x64 leaf hook. The replaced CALL keeps its original return address. */
.text

.macro DT_CAPTURE_VIEW_VARIANT sym, off_scene, off_norm
.globl \sym
\sym:
    leaq dt_view_history(%rip), %r10
    incq 0(%r10)
    movq 0x140(%rcx), %r11
    xorl %eax, %eax
    cmpq %rcx, 8(%r10)
    jne .Lreset_\sym
    cmpq %r11, 16(%r10)
    jne .Lreset_\sym
    movq \off_scene(%rcx), %rax
    cmpq %rax, 32(%r10)
    jne .Lreset_\sym
    movq \off_norm(%rcx), %rax
    cmpq %rax, 40(%r10)
    jne .Lreset_\sym
    movl $1, %eax
    movq %rax, 24(%r10)
    movups 64(%r10), %xmm0
    movups 80(%r10), %xmm1
    movups 96(%r10), %xmm2
    movups 112(%r10), %xmm3
    movups 256(%r10), %xmm4
    jmp .Lprevious_\sym
.Lreset_\sym:
    movq $0, 24(%r10)
    .ifdef DT_JITTER
        leaq 288(%r10), %rax
    .else
        movq %r8, %rax
    .endif
    movups 0(%rax), %xmm0
    movups 16(%rax), %xmm1
    movups 32(%rax), %xmm2
    movups 48(%rax), %xmm3
    movups 256(%r8), %xmm4
.Lprevious_\sym:
    movups %xmm0, 192(%r10)
    movups %xmm1, 208(%r10)
    movups %xmm2, 224(%r10)
    movups %xmm3, 240(%r10)
    movups %xmm4, 272(%r10)
    .ifdef DT_JITTER
        leaq 288(%r10), %rax
    .else
        movq %r8, %rax
    .endif
    movups 0(%rax), %xmm0
    movups 16(%rax), %xmm1
    movups 32(%rax), %xmm2
    movups 48(%rax), %xmm3
    movups %xmm0, 64(%r10)
    movups %xmm1, 80(%r10)
    movups %xmm2, 96(%r10)
    movups %xmm3, 112(%r10)
    movups 64(%r8), %xmm0
    movups 80(%r8), %xmm1
    movups 96(%r8), %xmm2
    movups 112(%r8), %xmm3
    movups %xmm0, 128(%r10)
    movups %xmm1, 144(%r10)
    movups %xmm2, 160(%r10)
    movups %xmm3, 176(%r10)
    movups 256(%r8), %xmm4
    movups %xmm4, 256(%r10)
    movq %rcx, 8(%r10)
    movq %r11, 16(%r10)
    movq \off_scene(%rcx), %rax
    movq %rax, 32(%r10)
    movq \off_norm(%rcx), %rax
    movq %rax, 40(%r10)
    movq 0x138(%rcx), %rax
    movq %rax, 48(%r10)
    .ifdef DT_JITTER
        movq 352(%r10), %rax
        movq %rax, 56(%r10)
    .endif
    incq 0(%r10)
    .ifdef DT_COMPUTE
        jmp dt_emit_motion
    .else
        jmp dt_stock_post
    .endif
.endm

DT_CAPTURE_VIEW_VARIANT dt_capture_view, 0xb38, 0xb40
DT_CAPTURE_VIEW_VARIANT dt_capture_view_27184849, 0xb80, 0xb88
DT_CAPTURE_VIEW_VARIANT dt_capture_view_27267753, 0xb98, 0xba0
DT_CAPTURE_VIEW_VARIANT dt_capture_view_27601761, 0xba0, 0xba8
