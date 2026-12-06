.text
.globl dt_temporal_graphics_hook, dt_temporal_read_settings_hook, dt_temporal_write_settings_hook

dt_temporal_graphics_hook:
    /* RSI points to the edited machine settings. RSP holds the stock call frame. */
    leaq 0x24(%rsi), %rcx
    vmovss 0x50(%rsp), %xmm1
    call dt_temporal_graphics
    jmp dt_temporal_graphics_continue

dt_temporal_read_settings_hook:
    /* Give the reader the stock TOML end iterator and the scale field. */
    movq %rsi, %r8
    leaq 0x24(%rbx), %r9
    call dt_temporal_read_settings
    jmp dt_temporal_read_continue

dt_temporal_write_settings_hook:
    /* The stock machine-settings writer keeps the open FILE in R12. */
    movq %r12, %rdx
    jmp dt_temporal_write_settings

.section .note.GNU-stack,"",@progbits
