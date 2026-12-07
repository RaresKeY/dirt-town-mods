.text
.globl dt_temporal_graphics_hook, dt_temporal_read_settings_hook, dt_temporal_write_settings_hook
.globl dt_temporal_graphics_hook_27184849, dt_temporal_read_settings_hook_27184849, dt_temporal_write_settings_hook_27184849

dt_temporal_graphics_hook:
    /* Build 27140130: RSI points to settings (+0x24 = render_scale), 0x50(%rsp) = row_height. */
    leaq 0x24(%rsi), %rcx
    vmovss 0x50(%rsp), %xmm1
    call dt_temporal_graphics
    jmp dt_temporal_graphics_continue

dt_temporal_graphics_hook_27184849:
    /* Build 27184849: RSI points to settings (+0x2C = render_scale), 0xC4(%rsp) = row_height. */
    leaq 0x2c(%rsi), %rcx
    vmovss 0xc4(%rsp), %xmm1
    call dt_temporal_graphics
    jmp dt_temporal_graphics_continue

dt_temporal_read_settings_hook:
    /* Build 27140130: RSI = TOML end iterator, RBX + 0x24 = render_scale. */
    movq %rsi, %r8
    leaq 0x24(%rbx), %r9
    call dt_temporal_read_settings
    jmp dt_temporal_read_continue

dt_temporal_read_settings_hook_27184849:
    /* Build 27184849: RSI = TOML end iterator, RBX + 0x2C = render_scale. */
    movq %rsi, %r8
    leaq 0x2c(%rbx), %r9
    call dt_temporal_read_settings
    jmp dt_temporal_read_continue

dt_temporal_write_settings_hook:
    /* Build 27140130: stock machine-settings writer keeps open FILE* in R12. */
    movq %r12, %rdx
    jmp dt_temporal_write_settings

dt_temporal_write_settings_hook_27184849:
    /* Build 27184849: stock machine-settings writer keeps open FILE* in R15. */
    movq %r15, %rdx
    jmp dt_temporal_write_settings
