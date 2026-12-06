.text
.globl dt_upload_rigid
dt_upload_rigid:
    # RDI is the draw record at these callsites. Preserve all stock arguments.
    subq $40, %rsp
    movq %rdi, 32(%rsp)
    call dt_track_mesh_uniform
    addq $40, %rsp
    ret

.ifdef DT_REPLAY_SKIN
.globl dt_upload_skin
dt_upload_skin:
    # Both avatar uniform calls keep the corresponding draw record in RDI.
    subq $40, %rsp
    movq %rdi, 32(%rsp)
    call dt_track_skin_uniform
    addq $40, %rsp
    ret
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
    jmp *dt_slot_\name(%rip)
.endm

stock begin_render
stock bind_graphics
stock bind_vertex
stock bind_index
stock draw_indexed
stock draw_primitives

.globl dt_begin_tow_range
dt_begin_tow_range:
    # This stock loop walks scene tow records. The draw vector may relocate
    # while building a line, so keep byte offsets relative to its live base.
    imulq $0x3a0, 0x88(%rsp), %rax
    addq %rdx, %rax
    pushq %r10
    pushq %r11
    leaq dt_tow_ranges(%rip), %r10
    cmpq $0, 0x98(%rsp)
    jne .Ltow_start
    movq %r15, (%r10)
    movl $0, 24(%r10)
    movl 0x164d8(%r15), %r11d
    movl %r11d, 28(%r10)
.Ltow_start:
    movq 0x15e00(%r15), %r11
    subq 0x15df8(%r15), %r11
    movq %r11, 8(%r10)
    movl 0xd0(%rax), %r11d
    movl %r11d, 16(%r10)
    movl 0x98(%rsp), %r11d
    shll $8, %r11d
    movb (%rax), %r11b
    cmpb $2, (%rax)
    jne .Ltow_store_source
    cmpb $4, 8(%rax)
    jne .Ltow_store_source
    orl $0x80000000, %r11d
.Ltow_store_source:
    movl %r11d, 20(%r10)
    popq %r11
    popq %r10
    jmp dt_tow_begin_continue

.globl dt_end_tow_range
dt_end_tow_range:
    pushq %r10
    pushq %r11
    leaq dt_tow_ranges(%rip), %r10
    movl 24(%r10), %r11d
    cmpl $64, %r11d
    jae .Ltow_continue
    movq 0x15e00(%r15), %r8
    subq 0x15df8(%r15), %r8
    cmpq 8(%r10), %r8
    jbe .Ltow_continue
    leaq (%r11,%r11,2), %r11
    leaq 32(%r10,%r11,8), %r11
    movq %r8, 8(%r11)
    movq 8(%r10), %r8
    movq %r8, 0(%r11)
    movq 16(%r10), %r8
    movq %r8, 16(%r11)
    incl 24(%r10)
.Ltow_continue:
    popq %r11
    popq %r10
    movabsq $0x34f72c234f72c235, %r8
    jmp dt_tow_end_continue

.section .note.GNU-stack,"",@progbits
