/* Probe entry immediately after building the main View block. RBX is the renderer
 * and R15 is View. The continuation overwrites RAX, R10, R12 and flags.
 */
.text
.globl dt_jitter_view
dt_jitter_view:
    .ifdef DT_TRACK_RIGID
        # The Windows x64 TEB identifies the thread owning this render command.
        movq %gs:0x48, %rax
        movq %rax, dt_rigid_history+64(%rip)
    .endif
    leaq dt_view_history(%rip), %r10
    .ifdef DT_PRESENT_TEMPORAL
        cmpl $0, dt_temporal_present+8(%rip)
        je .Lcopy_unjittered
        movq 0x140(%rbx), %rax
        # A render-size change gets an unjittered first frame before the new provider starts.
        cmpq dt_temporal_present+72(%rip), %rax
        jne .Lcopy_unjittered
    .endif
    movq 360(%r10), %rax
    .ifdef DT_PRESENT_TEMPORAL
        movl dt_temporal_present+120(%rip), %r12d
        cmpq %r12, %rax
        jb .Lphase_ready
        xorl %eax, %eax
.Lphase_ready:
        movq %rax, %r12
    .else
        movq %rax, %r12
        andl $7, %r12d
    .endif
    leaq 1(%rax), %rax
    movq %rax, 360(%r10)
    .ifdef DT_PRESENT_TEMPORAL
        leaq dt_temporal_jitter_points(%rip), %rax
    .else
        leaq .Lhalton(%rip), %rax
    .endif
    movq (%rax,%r12,8), %xmm4
    movq %xmm4, 352(%r10)
    movq 0x140(%rbx), %xmm5
    cvtdq2ps %xmm5, %xmm5
    movhps .Lones(%rip), %xmm5
    divps %xmm5, %xmm4
    mulps .Lclip_scale(%rip), %xmm4

    .irp column,0,16,32,48
        movups \column(%r15), %xmm0
        movups %xmm0, 288+\column(%r10)
        movaps %xmm0, %xmm1
        shufps $0xff, %xmm1, %xmm1
        mulps %xmm4, %xmm1
        addps %xmm1, %xmm0
        movups %xmm0, \column(%r15)
    .endr

    // Applying inverse clip jitter changes only the inverse matrix's last column.
    movups 64(%r15), %xmm0
    movups 80(%r15), %xmm1
    movups 112(%r15), %xmm2
    movaps %xmm4, %xmm3
    shufps $0x00, %xmm3, %xmm3
    shufps $0x55, %xmm4, %xmm4
    mulps %xmm3, %xmm0
    mulps %xmm4, %xmm1
    subps %xmm0, %xmm2
    subps %xmm1, %xmm2
    movups %xmm2, 112(%r15)
    movq 0x8f20(%rbx), %r12
    jmp dt_jitter_continue
    .ifdef DT_PRESENT_TEMPORAL
.Lcopy_unjittered:
    movq $0, 352(%r10)
    movq $0, 360(%r10)
    .irp column,0,16,32,48
        movups \column(%r15), %xmm0
        movups %xmm0, 288+\column(%r10)
    .endr
    movq 0x8f20(%rbx), %r12
    jmp dt_jitter_continue
    .endif
.balign 16
.Lones:
    .float 1.0, 1.0
.balign 16
.Lclip_scale:
    .float 2.0, -2.0, 0.0, 0.0
    .ifndef DT_PRESENT_TEMPORAL
.Lhalton:
    .float 0.0, -0.1666666667
    .float -0.25, 0.1666666667
    .float 0.25, -0.3888888889
    .float -0.375, -0.0555555556
    .float 0.125, 0.2777777778
    .float -0.125, -0.2777777778
    .float 0.375, 0.0555555556
    .float -0.4375, 0.3888888889
    .endif
.section .note.GNU-stack,"",@progbits
