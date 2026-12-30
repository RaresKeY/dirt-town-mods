.text
.globl dt_upload_rigid, dt_upload_rigid_27184849, dt_upload_rigid_27267753, dt_upload_rigid_27601761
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

.globl dt_upload_rigid_27535554
.seh_proc dt_upload_rigid_27535554
dt_upload_rigid_27535554:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %rsi, 32(%rsp)
    call dt_track_mesh_uniform
    addq $40, %rsp
    ret
.seh_endproc

.seh_proc dt_upload_rigid_27601761
dt_upload_rigid_27601761:
    # Build 27601761: RBX is the draw record at the merged uniform callsite.
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %rbx, 32(%rsp)
    call dt_track_mesh_uniform
    addq $40, %rsp
    ret
.seh_endproc

.ifdef DT_REPLAY_SKIN
.globl dt_upload_skin, dt_upload_skin_27184849, dt_upload_skin_27267753, dt_upload_skin_27601761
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

.globl dt_upload_skin_27535554
.seh_proc dt_upload_skin_27535554
dt_upload_skin_27535554:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %rsi, 32(%rsp)
    call dt_track_skin_uniform
    addq $40, %rsp
    ret
.seh_endproc

.seh_proc dt_upload_skin_27601761
dt_upload_skin_27601761:
    # Build 27601761: Both avatar uniform calls keep the draw record in RBX.
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %rbx, 32(%rsp)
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

# The stock continuation adds the tow vector base to RAX. Counted draw vectors
# need byte offsets for replay, even when the vector relocates while drawing.
.macro DT_COUNTED_TOW build, world, idx_rsp, idx_pushed, tow_data, tick, draw_count
.globl dt_begin_tow_range_\build, dt_end_tow_range_\build
dt_begin_tow_range_\build:
    imulq $0x420, \idx_rsp(%rsp), %rax
    pushq %r10
    pushq %r11
    pushq %rcx
    movq \tow_data(\world), %r11
    addq %rax, %r11
    leaq dt_tow_ranges(%rip), %r10
    cmpq $0, \idx_pushed(%rsp)
    jne .Ltow_start_\build
    movq \world, (%r10)
    movl $0, 24(%r10)
    movl \tick(\world), %ecx
    movl %ecx, 28(%r10)
.Ltow_start_\build:
    movq \draw_count(\world), %rcx
    movq %rcx, 8(%r10)
    movl 0xd0(%r11), %ecx
    movl %ecx, 16(%r10)
    movl \idx_pushed(%rsp), %ecx
    shll $8, %ecx
    movb (%r11), %cl
    cmpb $2, (%r11)
    jne .Ltow_store_source_\build
    cmpb $4, 8(%r11)
    jne .Ltow_store_source_\build
    orl $0x80000000, %ecx
.Ltow_store_source_\build:
    movl %ecx, 20(%r10)
    popq %rcx
    popq %r11
    popq %r10
    jmp dt_tow_begin_continue

dt_end_tow_range_\build:
    pushq %r10
    pushq %r11
    pushq %r9
    leaq dt_tow_ranges(%rip), %r10
    movl 24(%r10), %r11d
    cmpl $64, %r11d
    jae .Ltow_continue_\build
    movq \draw_count(\world), %r8
    movq 8(%r10), %r9
    cmpq %r9, %r8
    jbe .Ltow_continue_\build
    leaq (%r11,%r11,2), %r11
    leaq 32(%r10,%r11,8), %r11
    leaq (%r9,%r9,8), %r9
    shlq $5, %r9
    leaq (%r8,%r8,8), %r8
    shlq $5, %r8
    movq %r9, 0(%r11)
    movq %r8, 8(%r11)
    movq 16(%r10), %r8
    movq %r8, 16(%r11)
    incl 24(%r10)
.Ltow_continue_\build:
    # A skipped tow can reach this hook again without a new begin.
    movq $-1, 8(%r10)
    popq %r9
    popq %r11
    popq %r10
    addq $1, \idx_rsp(%rsp)
    jmp dt_tow_end_continue
.endm

DT_COUNTED_TOW 27535554, %r12, 0xb8, 0xd0, 0x10f70, 0x174bc, 0x16cb8
DT_COUNTED_TOW 27601761, %rbp, 0x80, 0x98, 0xf6b0, 0x14e44, 0x14608

/* Build 27634278: World vectors use {data, count, cap} and tow vector lives behind World+0xDFA0.
 * tow_begin hooks `imul rax, [rsp+0x90], 0x420` (12B) at 0xD86BE8, uses live RCX ([rsp+0xf8]),
 * leaves rax = idx*0x420, and continues at `add rax, [rcx]` (0xD86BF4).
 * tow_end hooks `add qword ptr [rsp+0x90], 1` (9B) at 0xD87297, preserves rdx (tow count),
 * converts draw count deltas to byte offsets (* 0x120), and resets the sentinel to avoid
 * double-recording when the `r12 <= 1` shortcut jumps directly to 0xD87297. */
.globl dt_begin_tow_range_27634278, dt_end_tow_range_27634278
dt_begin_tow_range_27634278:
    imulq $0x420, 0x90(%rsp), %rax
    pushq %r10
    pushq %r11
    pushq %rcx
    movq (%rcx), %r11
    addq %rax, %r11
    leaq dt_tow_ranges(%rip), %r10
    cmpq $0, 0xa8(%rsp)
    jne .Ltow_start_27634278
    movq %rbp, (%r10)
    movl $0, 24(%r10)
    movl 0x12c04(%rbp), %ecx
    movl %ecx, 28(%r10)
.Ltow_start_27634278:
    movq 0x124e0(%rbp), %rcx
    movq %rcx, 8(%r10)
    movl 0xd0(%r11), %ecx
    movl %ecx, 16(%r10)
    movl 0xa8(%rsp), %ecx
    shll $8, %ecx
    movb (%r11), %cl
    cmpb $2, (%r11)
    jne .Ltow_store_source_27634278
    cmpb $4, 8(%r11)
    jne .Ltow_store_source_27634278
    orl $0x80000000, %ecx
.Ltow_store_source_27634278:
    movl %ecx, 20(%r10)
    popq %rcx
    popq %r11
    popq %r10
    jmp dt_tow_begin_continue

dt_end_tow_range_27634278:
    pushq %r10
    pushq %r11
    pushq %r9
    leaq dt_tow_ranges(%rip), %r10
    movl 24(%r10), %r11d
    cmpl $64, %r11d
    jae .Ltow_continue_27634278
    movq 0x124e0(%rbp), %r8
    movq 8(%r10), %r9
    cmpq %r9, %r8
    jbe .Ltow_continue_27634278
    leaq (%r11,%r11,2), %r11
    leaq 32(%r10,%r11,8), %r11
    leaq (%r9,%r9,8), %r9
    shlq $5, %r9
    leaq (%r8,%r8,8), %r8
    shlq $5, %r8
    movq %r9, 0(%r11)
    movq %r8, 8(%r11)
    movq 16(%r10), %r8
    movq %r8, 16(%r11)
    incl 24(%r10)
.Ltow_continue_27634278:
    movq $-1, 8(%r10)
    popq %r9
    popq %r11
    popq %r10
    addq $1, 0x90(%rsp)
    jmp dt_tow_end_continue

/* Build 27700264: World vectors use {data, count, cap} and tow vector lives behind World+0xDF60.
 * tow_begin hooks `imul rdx, r13, 0x420` (7B) at 0xD18A08, uses live RBX ([rsp+0xa8]),
 * R13 (loop index), and R14 (World*), leaves rdx = r13*0x420, and continues at `add rdx, [rbx]` (0xD18A0F).
 * tow_end hooks `add r13, 1; cmp r13, rax` (7B) at 0xD190D9, preserves rax (tow count) and r8..r11,
 * converts draw count deltas to byte offsets (* 0x120), resets the sentinel to avoid double-recording
 * when the `rsi <= 1` shortcut jumps directly to 0xD190D9, and restores CF before `jb 0xD18A00`. */
.globl dt_begin_tow_range_27700264, dt_end_tow_range_27700264
dt_begin_tow_range_27700264:
    imulq $0x420, %r13, %rdx
    pushq %r10
    pushq %r11
    pushq %rcx
    movq (%rbx), %r11
    addq %rdx, %r11
    leaq dt_tow_ranges(%rip), %r10
    testq %r13, %r13
    jne .Ltow_start_27700264
    movq %r14, (%r10)
    movl $0, 24(%r10)
    movl 0x129e4(%r14), %ecx
    movl %ecx, 28(%r10)
.Ltow_start_27700264:
    movq 0x124a8(%r14), %rcx
    movq %rcx, 8(%r10)
    movl 0xd0(%r11), %ecx
    movl %ecx, 16(%r10)
    movl %r13d, %ecx
    shll $8, %ecx
    movb (%r11), %cl
    cmpb $2, (%r11)
    jne .Ltow_store_source_27700264
    cmpb $4, 8(%r11)
    jne .Ltow_store_source_27700264
    orl $0x80000000, %ecx
.Ltow_store_source_27700264:
    movl %ecx, 20(%r10)
    popq %rcx
    popq %r11
    popq %r10
    jmp dt_tow_begin_continue

dt_end_tow_range_27700264:
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    leaq dt_tow_ranges(%rip), %r10
    movl 24(%r10), %r11d
    cmpl $64, %r11d
    jae .Ltow_continue_27700264
    movq 0x124a8(%r14), %r8
    movq 8(%r10), %r9
    cmpq %r9, %r8
    jbe .Ltow_continue_27700264
    leaq (%r11,%r11,2), %r11
    leaq 32(%r10,%r11,8), %r11
    leaq (%r9,%r9,8), %r9
    shlq $5, %r9
    leaq (%r8,%r8,8), %r8
    shlq $5, %r8
    movq %r9, 0(%r11)
    movq %r8, 8(%r11)
    movq 16(%r10), %r8
    movq %r8, 16(%r11)
    incl 24(%r10)
.Ltow_continue_27700264:
    movq $-1, 8(%r10)
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    addq $1, %r13
    cmpq %rax, %r13
    jmp dt_tow_end_continue
