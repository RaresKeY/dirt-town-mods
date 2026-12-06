/* Windows x64 leaf hook. The replaced CALL keeps its original return address. */
.text
.globl dt_capture_view
dt_capture_view:
    leaq dt_view_history(%rip), %r10
    incq 0(%r10)
    movq 0x140(%rcx), %r11
    xorl %eax, %eax
    cmpq %rcx, 8(%r10)
    jne .Lreset
    cmpq %r11, 16(%r10)
    jne .Lreset
    movq 0xb38(%rcx), %rax
    cmpq %rax, 32(%r10)
    jne .Lreset
    movq 0xb40(%rcx), %rax
    cmpq %rax, 40(%r10)
    jne .Lreset
    movl $1, %eax
    movq %rax, 24(%r10)
    movups 64(%r10), %xmm0
    movups 80(%r10), %xmm1
    movups 96(%r10), %xmm2
    movups 112(%r10), %xmm3
    movups 256(%r10), %xmm4
    jmp .Lprevious
.Lreset:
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
.Lprevious:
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
    movq 0xb38(%rcx), %rax
    movq %rax, 32(%r10)
    movq 0xb40(%rcx), %rax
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
.section .note.GNU-stack,"",@progbits
