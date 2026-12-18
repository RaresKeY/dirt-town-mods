.text
.globl dt_upload_rigid, dt_upload_rigid_27184849, dt_upload_rigid_27267753
.seh_proc dt_upload_rigid
dt_upload_rigid:
    # Build 27140130: RDI is the draw record at these callsites.
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %rdi, 32(%rsp)
    call dt_track_mesh_uniform
    addq $40, %rsp
    ret
.seh_endproc

.seh_proc dt_upload_rigid_27184849
dt_upload_rigid_27184849:
    # Build 27184849: RBP is the draw record at these callsites.
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %rbp, 32(%rsp)
    call dt_track_mesh_uniform
    addq $40, %rsp
    ret
.seh_endproc

.seh_proc dt_upload_rigid_27267753
dt_upload_rigid_27267753:
    # Build 27267753: R12 is the draw record at these callsites.
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %r12, 32(%rsp)
    call dt_track_mesh_uniform
    addq $40, %rsp
    ret
.seh_endproc

.ifdef DT_REPLAY_SKIN
.globl dt_upload_skin, dt_upload_skin_27184849, dt_upload_skin_27267753
.seh_proc dt_upload_skin
dt_upload_skin:
    # Build 27140130: Both avatar uniform calls keep the draw record in RDI.
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %rdi, 32(%rsp)
    call dt_track_skin_uniform
    addq $40, %rsp
    ret
.seh_endproc

.seh_proc dt_upload_skin_27184849
dt_upload_skin_27184849:
    # Build 27184849: Both avatar uniform calls keep the draw record in RBP.
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %rbp, 32(%rsp)
    call dt_track_skin_uniform
    addq $40, %rsp
    ret
.seh_endproc

.seh_proc dt_upload_skin_27267753
dt_upload_skin_27267753:
    # Build 27267753: Both avatar uniform calls keep the draw record in R12.
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %r12, 32(%rsp)
    call dt_track_skin_uniform
    addq $40, %rsp
    ret
.seh_endproc
.endif

.ifdef DT_REPLAY_RIGID
    .ifndef DT_PRESENT_TEMPORAL
        .globl dt_stock_destroy_device
dt_stock_destroy_device:
        jmp *dt_sdl_destroy_device(%rip)
    .endif
.endif

.macro stock name
.globl dt_stock_\name
dt_stock_\name:
    jmp *dt_ptr_stock_\name(%rip)
.endm

stock begin_render
stock bind_graphics
stock bind_vertex
stock bind_index
stock draw_indexed
stock draw_primitives

.macro DT_TOW_RANGE_VARIANTS suf, world_reg, idx_rsp, idx_pushed, off_tick, off_draw_beg, off_draw_end, stride, end_magic
.globl dt_begin_tow_range\suf
dt_begin_tow_range\suf:
    # This stock loop walks scene tow records. The draw vector may relocate
    # while building a line, so keep byte offsets relative to its live base.
    imulq $\stride, \idx_rsp(%rsp), %rax
    addq %rdx, %rax
    pushq %r10
    pushq %r11
    leaq dt_tow_ranges(%rip), %r10
    cmpq $0, \idx_pushed(%rsp)
    jne .Ltow_start\suf
    movq \world_reg, (%r10)
    movl $0, 24(%r10)
    movl \off_tick(\world_reg), %r11d
    movl %r11d, 28(%r10)
.Ltow_start\suf:
    movq \off_draw_end(\world_reg), %r11
    subq \off_draw_beg(\world_reg), %r11
    movq %r11, 8(%r10)
    movl 0xd0(%rax), %r11d
    movl %r11d, 16(%r10)
    movl \idx_pushed(%rsp), %r11d
    shll $8, %r11d
    movb (%rax), %r11b
    cmpb $2, (%rax)
    jne .Ltow_store_source\suf
    cmpb $4, 8(%rax)
    jne .Ltow_store_source\suf
    orl $0x80000000, %r11d
.Ltow_store_source\suf:
    movl %r11d, 20(%r10)
    popq %r11
    popq %r10
    jmp dt_tow_begin_continue

.globl dt_end_tow_range\suf
dt_end_tow_range\suf:
    pushq %r10
    pushq %r11
    leaq dt_tow_ranges(%rip), %r10
    movl 24(%r10), %r11d
    cmpl $64, %r11d
    jae .Ltow_continue\suf
    movq \off_draw_end(\world_reg), %r8
    subq \off_draw_beg(\world_reg), %r8
    cmpq 8(%r10), %r8
    jbe .Ltow_continue\suf
    leaq (%r11,%r11,2), %r11
    leaq 32(%r10,%r11,8), %r11
    movq %r8, 8(%r11)
    movq 8(%r10), %r8
    movq %r8, 0(%r11)
    movq 16(%r10), %r8
    movq %r8, 16(%r11)
    incl 24(%r10)
.Ltow_continue\suf:
    popq %r11
    popq %r10
    movabsq $\end_magic, %r8
    jmp dt_tow_end_continue
.endm

DT_TOW_RANGE_VARIANTS , %r15, 0x88, 0x98, 0x164d8, 0x15df8, 0x15e00, 0x3a0, 0x34f72c234f72c235
DT_TOW_RANGE_VARIANTS _27184849, %r12, 0x80, 0x90, 0x16a58, 0x16380, 0x16388, 0x3a0, 0x34f72c234f72c235
DT_TOW_RANGE_VARIANTS _27267753, %r14, 0x48, 0x58, 0x17384, 0x16be0, 0x16be8, 0x420, 0x0f83e0f83e0f83e1
DT_TOW_RANGE_VARIANTS _27290801, %r14, 0x48, 0x58, 0x173a4, 0x16c00, 0x16c08, 0x420, 0x0f83e0f83e0f83e1
DT_TOW_RANGE_VARIANTS _27314317, %r14, 0x48, 0x58, 0x173c4, 0x16c20, 0x16c28, 0x420, 0x0f83e0f83e0f83e1
DT_TOW_RANGE_VARIANTS _27366926, %r14, 0x48, 0x58, 0x16d44, 0x165a0, 0x165a8, 0x420, 0x0f83e0f83e0f83e1
DT_TOW_RANGE_VARIANTS _27397682, %r14, 0x48, 0x58, 0x16f84, 0x16790, 0x16798, 0x420, 0x0f83e0f83e0f83e1
DT_TOW_RANGE_VARIANTS _27427751, %r14, 0x48, 0x58, 0x17144, 0x16950, 0x16958, 0x420, 0x0f83e0f83e0f83e1
DT_TOW_RANGE_VARIANTS _27489676, %r14, 0x68, 0x78, 0x171e4, 0x169f0, 0x169f8, 0x420, 0x0f83e0f83e0f83e1
