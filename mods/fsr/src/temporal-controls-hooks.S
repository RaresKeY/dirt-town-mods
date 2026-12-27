.text
.globl dt_temporal_graphics_hook, dt_temporal_read_settings_hook, dt_temporal_write_settings_hook
.globl dt_temporal_graphics_hook_27184849, dt_temporal_read_settings_hook_27184849, dt_temporal_write_settings_hook_27184849
.globl dt_temporal_graphics_hook_27267753, dt_temporal_graphics_hook_27601761, dt_temporal_graphics_hook_27700264
.globl dt_temporal_read_settings_hook_27601761, dt_temporal_write_settings_hook_27601761, dt_temporal_write_settings_hook_27700264

dt_temporal_graphics_hook:
.seh_proc dt_temporal_graphics_hook
    /* Build 27140130: RSI points to settings (+0x24 = render_scale), 0x50(%rsp) -> 0x70(%rsp) = row_height. */
    subq $0x20, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    leaq 0x24(%rsi), %rcx
    vmovss 0x70(%rsp), %xmm1
    call dt_temporal_graphics
    addq $0x20, %rsp
    jmp dt_temporal_graphics_continue
.seh_endproc

dt_temporal_graphics_hook_27184849:
.seh_proc dt_temporal_graphics_hook_27184849
    /* Build 27184849: RSI points to settings (+0x2C = render_scale), 0xC4(%rsp) -> 0xE4(%rsp) = row_height. */
    subq $0x20, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    leaq 0x2c(%rsi), %rcx
    vmovss 0xe4(%rsp), %xmm1
    call dt_temporal_graphics
    addq $0x20, %rsp
    jmp dt_temporal_graphics_continue
.seh_endproc

dt_temporal_graphics_hook_27267753:
.seh_proc dt_temporal_graphics_hook_27267753
    /* Build 27267753: RBX points to settings (+0x2C = render_scale), 0xBC(%rsp) -> 0xDC(%rsp) = row_height. */
    subq $0x20, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    leaq 0x2c(%rbx), %rcx
    vmovss 0xdc(%rsp), %xmm1
    call dt_temporal_graphics
    addq $0x20, %rsp
    jmp dt_temporal_graphics_continue
.seh_endproc

dt_temporal_graphics_hook_27601761:
.seh_proc dt_temporal_graphics_hook_27601761
    /* Build 27601761: RBX points to settings (+0x2C = render_scale), 0xCC(%rsp) -> 0xEC(%rsp) = row_height. */
    subq $0x20, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    leaq 0x2c(%rbx), %rcx
    vmovss 0xec(%rsp), %xmm1
    call dt_temporal_graphics
    addq $0x20, %rsp
    jmp dt_temporal_graphics_continue
.seh_endproc

dt_temporal_graphics_hook_27700264:
.seh_proc dt_temporal_graphics_hook_27700264
    /* Build 27700264: RBX points to settings (+0x2C = render_scale), 0xD4(%rsp) -> 0xF4(%rsp) = row_height. */
    subq $0x20, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    leaq 0x2c(%rbx), %rcx
    vmovss 0xf4(%rsp), %xmm1
    call dt_temporal_graphics
    addq $0x20, %rsp
    jmp dt_temporal_graphics_continue
.seh_endproc

dt_temporal_read_settings_hook:
.seh_proc dt_temporal_read_settings_hook
    /* Build 27140130: RSI = TOML end iterator, RBX + 0x24 = render_scale. */
    subq $0x20, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    movq %rsi, %r8
    leaq 0x24(%rbx), %r9
    call dt_temporal_read_settings
    addq $0x20, %rsp
    jmp dt_temporal_read_continue
.seh_endproc

dt_temporal_read_settings_hook_27184849:
.seh_proc dt_temporal_read_settings_hook_27184849
    /* Build 27184849: RSI = TOML end iterator, RBX + 0x2C = render_scale. */
    subq $0x20, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    movq %rsi, %r8
    leaq 0x2c(%rbx), %r9
    call dt_temporal_read_settings
    addq $0x20, %rsp
    jmp dt_temporal_read_continue
.seh_endproc

dt_temporal_write_settings_hook:
    /* Build 27140130: stock machine-settings writer keeps open FILE* in R12. */
    movq %r12, %rdx
    jmp dt_temporal_write_settings

dt_temporal_write_settings_hook_27184849:
    /* Build 27184849: stock machine-settings writer keeps open FILE* in R15. */
    movq %r15, %rdx
    jmp dt_temporal_write_settings

dt_temporal_read_settings_hook_27601761:
.seh_proc dt_temporal_read_settings_hook_27601761
    /* Build 27601761: hooked at `call toml_v2_find(rcx=cfg_ctx, rdx=&stock_key)`.
     * Preserve rcx/rdx across dt_temporal_read_settings_v2, then execute the original lookup. */
    pushq %rcx
    .seh_pushreg %rcx
    pushq %rdx
    .seh_pushreg %rdx
    subq $0x20, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    xorl %r8d, %r8d
    leaq 0x2c(%rbx), %r9
    call dt_temporal_read_settings_v2
    addq $0x20, %rsp
    popq %rdx
    popq %rcx
    call dt_stock_toml_find
    jmp dt_temporal_read_continue
.seh_endproc

dt_temporal_write_settings_hook_27601761:
    /* Build 27601761: stock machine-settings writer keeps open FILE* in RDI. */
    movq %rdi, %rdx
    jmp dt_temporal_write_settings

dt_temporal_write_settings_hook_27700264:
    /* Build 27700264: inlined machine-settings writer keeps open FILE* in RSI. */
    movq %rsi, %rdx
    jmp dt_temporal_write_settings
