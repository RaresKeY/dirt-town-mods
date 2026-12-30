/* Probe entry immediately after building the main View block.
 * Build 27140130: RBX is Renderer, R15 is View, continuation reloads R12 from 0x8f20(%rbx).
 * Build 27184849: RBX is Renderer, R14 is View, continuation reloads R8 from 0x8f80(%rbx).
 * Builds 27267753 through 27366926: RBX is Renderer, RDI is View, continuation reloads R12 from 0x9050(%rbx).
 * Build 27397682: RBX is Renderer, RBP is View, continuation reloads R8 from 0x9050(%rbx).
 */
.text

.macro DT_JITTER_VIEW_VARIANT sym, view_reg, scratch_q, scratch_d, reload_off, reload_reg
.globl \sym
\sym:
    .ifdef DT_TRACK_RIGID
        # The Windows x64 TEB identifies the thread owning this render command.
        movq %gs:0x48, %rax
        movq %rax, dt_rigid_render_thread(%rip)
    .endif
    leaq dt_view_history(%rip), %r10
    .ifdef DT_PRESENT_TEMPORAL
        cmpl $0, dt_temporal_present+8(%rip)
        je .Lcopy_unjittered_\sym
        movq 0x140(%rbx), %rax
        # A render-size change gets an unjittered first frame before the new provider starts.
        cmpq dt_temporal_present+72(%rip), %rax
        jne .Lcopy_unjittered_\sym
        movb $1, dt_mip_bias_in_scene(%rip)
    .endif
    movq 360(%r10), %rax
    .ifdef DT_PRESENT_TEMPORAL
        movl dt_temporal_present+120(%rip), \scratch_d
        cmpq \scratch_q, %rax
        jb .Lphase_ready_\sym
        xorl %eax, %eax
.Lphase_ready_\sym:
        movq %rax, \scratch_q
    .else
        movq %rax, \scratch_q
        andl $7, \scratch_d
    .endif
    leaq 1(%rax), %rax
    movq %rax, 360(%r10)
    .ifdef DT_PRESENT_TEMPORAL
        leaq dt_temporal_jitter_points(%rip), %rax
    .else
        leaq .Lhalton(%rip), %rax
    .endif
    movq (%rax,\scratch_q,8), %xmm4
    movq %xmm4, 352(%r10)
    movq 0x140(%rbx), %xmm5
    cvtdq2ps %xmm5, %xmm5
    movhps .Lones(%rip), %xmm5
    divps %xmm5, %xmm4
    mulps .Lclip_scale(%rip), %xmm4

    .irp column,0,16,32,48
        movups \column(\view_reg), %xmm0
        movups %xmm0, 288+\column(%r10)
        movaps %xmm0, %xmm1
        shufps $0xff, %xmm1, %xmm1
        mulps %xmm4, %xmm1
        addps %xmm1, %xmm0
        movups %xmm0, \column(\view_reg)
    .endr

    // Applying inverse clip jitter changes only the inverse matrix's last column.
    movups 64(\view_reg), %xmm0
    movups 80(\view_reg), %xmm1
    movups 112(\view_reg), %xmm2
    movaps %xmm4, %xmm3
    shufps $0x00, %xmm3, %xmm3
    shufps $0x55, %xmm4, %xmm4
    mulps %xmm3, %xmm0
    mulps %xmm4, %xmm1
    subps %xmm0, %xmm2
    subps %xmm1, %xmm2
    movups %xmm2, 112(\view_reg)
    movq \reload_off(%rbx), \reload_reg
    jmp dt_jitter_continue
    .ifdef DT_PRESENT_TEMPORAL
.Lcopy_unjittered_\sym:
    movb $0, dt_mip_bias_in_scene(%rip)
    movq $0, 352(%r10)
    movq $0, 360(%r10)
    .irp column,0,16,32,48
        movups \column(\view_reg), %xmm0
        movups %xmm0, 288+\column(%r10)
    .endr
    movq \reload_off(%rbx), \reload_reg
    jmp dt_jitter_continue
    .endif
.endm

DT_JITTER_VIEW_VARIANT dt_jitter_view, %r15, %r12, %r12d, 0x8f20, %r12
DT_JITTER_VIEW_VARIANT dt_jitter_view_27184849, %r14, %r8, %r8d, 0x8f80, %r8
DT_JITTER_VIEW_VARIANT dt_jitter_view_27267753, %rdi, %r12, %r12d, 0x9050, %r12
DT_JITTER_VIEW_VARIANT dt_jitter_view_27397682, %rbp, %r8, %r8d, 0x9050, %r8
DT_JITTER_VIEW_VARIANT dt_jitter_view_27535554, %rdi, %r8, %r8d, 0x9050, %rax

/* Build 27601761: RBX is Renderer, View is at 0x3b0(%rsp), continuation reloads RAX from 0x9050(%rbx). */
.globl dt_jitter_view_27601761
dt_jitter_view_27601761:
    .ifdef DT_TRACK_RIGID
        movq %gs:0x48, %rax
        movq %rax, dt_rigid_render_thread(%rip)
    .endif
    leaq 0x3b0(%rsp), %r9
    leaq dt_view_history(%rip), %r10
    .ifdef DT_PRESENT_TEMPORAL
        cmpl $0, dt_temporal_present+8(%rip)
        je .Lcopy_unjittered_27601761
        movq 0x140(%rbx), %rax
        cmpq dt_temporal_present+72(%rip), %rax
        jne .Lcopy_unjittered_27601761
        movb $1, dt_mip_bias_in_scene(%rip)
    .endif
    movq 360(%r10), %rax
    .ifdef DT_PRESENT_TEMPORAL
        movl dt_temporal_present+120(%rip), %r11d
        cmpq %r11, %rax
        jb .Lphase_ready_27601761
        xorl %eax, %eax
.Lphase_ready_27601761:
        movq %rax, %r11
    .else
        movq %rax, %r11
        andl $7, %r11d
    .endif
    leaq 1(%rax), %rax
    movq %rax, 360(%r10)
    .ifdef DT_PRESENT_TEMPORAL
        leaq dt_temporal_jitter_points(%rip), %rax
    .else
        leaq .Lhalton(%rip), %rax
    .endif
    movq (%rax,%r11,8), %xmm4
    movq %xmm4, 352(%r10)
    movq 0x140(%rbx), %xmm5
    cvtdq2ps %xmm5, %xmm5
    movhps .Lones(%rip), %xmm5
    divps %xmm5, %xmm4
    mulps .Lclip_scale(%rip), %xmm4

    .irp column,0,16,32,48
        movups \column(%r9), %xmm0
        movups %xmm0, 288+\column(%r10)
        movaps %xmm0, %xmm1
        shufps $0xff, %xmm1, %xmm1
        mulps %xmm4, %xmm1
        addps %xmm1, %xmm0
        movups %xmm0, \column(%r9)
    .endr

    movups 64(%r9), %xmm0
    movups 80(%r9), %xmm1
    movups 112(%r9), %xmm2
    movaps %xmm4, %xmm3
    shufps $0x00, %xmm3, %xmm3
    shufps $0x55, %xmm4, %xmm4
    mulps %xmm3, %xmm0
    mulps %xmm4, %xmm1
    subps %xmm0, %xmm2
    subps %xmm1, %xmm2
    movups %xmm2, 112(%r9)
    movq 0x9050(%rbx), %rax
    jmp dt_jitter_continue
    .ifdef DT_PRESENT_TEMPORAL
.Lcopy_unjittered_27601761:
    movb $0, dt_mip_bias_in_scene(%rip)
    movq $0, 352(%r10)
    movq $0, 360(%r10)
    .irp column,0,16,32,48
        movups \column(%r9), %xmm0
        movups %xmm0, 288+\column(%r10)
    .endr
    movq 0x9050(%rbx), %rax
    jmp dt_jitter_continue
    .endif

/* Build 27634278: RBX is Renderer, View is at 0x360(%rsp), continuation reloads RAX from 0x9050(%rbx). */
.globl dt_jitter_view_27634278
dt_jitter_view_27634278:
    .ifdef DT_TRACK_RIGID
        movq %gs:0x48, %rax
        movq %rax, dt_rigid_render_thread(%rip)
    .endif
    leaq 0x360(%rsp), %r9
    leaq dt_view_history(%rip), %r10
    .ifdef DT_PRESENT_TEMPORAL
        cmpl $0, dt_temporal_present+8(%rip)
        je .Lcopy_unjittered_27634278
        movq 0x140(%rbx), %rax
        cmpq dt_temporal_present+72(%rip), %rax
        jne .Lcopy_unjittered_27634278
        movb $1, dt_mip_bias_in_scene(%rip)
    .endif
    movq 360(%r10), %rax
    .ifdef DT_PRESENT_TEMPORAL
        movl dt_temporal_present+120(%rip), %r11d
        cmpq %r11, %rax
        jb .Lphase_ready_27634278
        xorl %eax, %eax
.Lphase_ready_27634278:
        movq %rax, %r11
    .else
        movq %rax, %r11
        andl $7, %r11d
    .endif
    leaq 1(%rax), %rax
    movq %rax, 360(%r10)
    .ifdef DT_PRESENT_TEMPORAL
        leaq dt_temporal_jitter_points(%rip), %rax
    .else
        leaq .Lhalton(%rip), %rax
    .endif
    movq (%rax,%r11,8), %xmm4
    movq %xmm4, 352(%r10)
    movq 0x140(%rbx), %xmm5
    cvtdq2ps %xmm5, %xmm5
    movhps .Lones(%rip), %xmm5
    divps %xmm5, %xmm4
    mulps .Lclip_scale(%rip), %xmm4

    .irp column,0,16,32,48
        movups \column(%r9), %xmm0
        movups %xmm0, 288+\column(%r10)
        movaps %xmm0, %xmm1
        shufps $0xff, %xmm1, %xmm1
        mulps %xmm4, %xmm1
        addps %xmm1, %xmm0
        movups %xmm0, \column(%r9)
    .endr

    movups 64(%r9), %xmm0
    movups 80(%r9), %xmm1
    movups 112(%r9), %xmm2
    movaps %xmm4, %xmm3
    shufps $0x00, %xmm3, %xmm3
    shufps $0x55, %xmm4, %xmm4
    mulps %xmm3, %xmm0
    mulps %xmm4, %xmm1
    subps %xmm0, %xmm2
    subps %xmm1, %xmm2
    movups %xmm2, 112(%r9)
    movq 0x9050(%rbx), %rax
    jmp dt_jitter_continue
    .ifdef DT_PRESENT_TEMPORAL
.Lcopy_unjittered_27634278:
    movb $0, dt_mip_bias_in_scene(%rip)
    movq $0, 352(%r10)
    movq $0, 360(%r10)
    .irp column,0,16,32,48
        movups \column(%r9), %xmm0
        movups %xmm0, 288+\column(%r10)
    .endr
    movq 0x9050(%rbx), %rax
    jmp dt_jitter_continue
    .endif

/* Build 27700264: RBX is Renderer, View is at 0x380(%rsp), continuation reloads RAX from 0x9050(%rbx). */
.globl dt_jitter_view_27700264
dt_jitter_view_27700264:
    .ifdef DT_TRACK_RIGID
        movq %gs:0x48, %rax
        movq %rax, dt_rigid_render_thread(%rip)
    .endif
    leaq 0x380(%rsp), %r9
    leaq dt_view_history(%rip), %r10
    .ifdef DT_PRESENT_TEMPORAL
        cmpl $0, dt_temporal_present+8(%rip)
        je .Lcopy_unjittered_27700264
        movq 0x140(%rbx), %rax
        cmpq dt_temporal_present+72(%rip), %rax
        jne .Lcopy_unjittered_27700264
        movb $1, dt_mip_bias_in_scene(%rip)
    .endif
    movq 360(%r10), %rax
    .ifdef DT_PRESENT_TEMPORAL
        movl dt_temporal_present+120(%rip), %r11d
        cmpq %r11, %rax
        jb .Lphase_ready_27700264
        xorl %eax, %eax
.Lphase_ready_27700264:
        movq %rax, %r11
    .else
        movq %rax, %r11
        andl $7, %r11d
    .endif
    leaq 1(%rax), %rax
    movq %rax, 360(%r10)
    .ifdef DT_PRESENT_TEMPORAL
        leaq dt_temporal_jitter_points(%rip), %rax
    .else
        leaq .Lhalton(%rip), %rax
    .endif
    movq (%rax,%r11,8), %xmm4
    movq %xmm4, 352(%r10)
    movq 0x140(%rbx), %xmm5
    cvtdq2ps %xmm5, %xmm5
    movhps .Lones(%rip), %xmm5
    divps %xmm5, %xmm4
    mulps .Lclip_scale(%rip), %xmm4

    .irp column,0,16,32,48
        movups \column(%r9), %xmm0
        movups %xmm0, 288+\column(%r10)
        movaps %xmm0, %xmm1
        shufps $0xff, %xmm1, %xmm1
        mulps %xmm4, %xmm1
        addps %xmm1, %xmm0
        movups %xmm0, \column(%r9)
    .endr

    movups 64(%r9), %xmm0
    movups 80(%r9), %xmm1
    movups 112(%r9), %xmm2
    movaps %xmm4, %xmm3
    shufps $0x00, %xmm3, %xmm3
    shufps $0x55, %xmm4, %xmm4
    mulps %xmm3, %xmm0
    mulps %xmm4, %xmm1
    subps %xmm0, %xmm2
    subps %xmm1, %xmm2
    movups %xmm2, 112(%r9)
    movq 0x9050(%rbx), %rax
    jmp dt_jitter_continue
    .ifdef DT_PRESENT_TEMPORAL
.Lcopy_unjittered_27700264:
    movb $0, dt_mip_bias_in_scene(%rip)
    movq $0, 352(%r10)
    movq $0, 360(%r10)
    .irp column,0,16,32,48
        movups \column(%r9), %xmm0
        movups %xmm0, 288+\column(%r10)
    .endr
    movq 0x9050(%rbx), %rax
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
