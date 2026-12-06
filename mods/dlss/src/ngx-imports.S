/* Use the game's existing KERNEL32 import slots so the probe shares its loader. */
.text
.globl dt_load_library, dt_get_proc, dt_free_library, dt_module_filename, dt_debug_string
dt_load_library:
    jmp *dt_iat_load_library(%rip)
dt_get_proc:
    jmp *dt_iat_get_proc(%rip)
dt_free_library:
    jmp *dt_iat_free_library(%rip)
dt_module_filename:
    jmp *dt_iat_module_filename(%rip)
dt_debug_string:
    jmp *dt_iat_debug_string(%rip)
.ifdef DT_PRESENT_TEMPORAL
.globl dt_stock_blit, dt_stock_destroy_device, dt_stock_swapchain_params, dt_stock_submit, dt_stock_wait_acquire, dt_stock_allowed_frames
.globl dt_performance_counter, dt_performance_frequency, dt_get_env
dt_stock_blit:
    jmp *dt_sdl_blit(%rip)
dt_stock_destroy_device:
    jmp *dt_sdl_destroy_device(%rip)
dt_stock_swapchain_params:
    jmp *dt_sdl_swapchain_params(%rip)
dt_stock_submit:
    jmp *dt_sdl_submit(%rip)
dt_stock_wait_acquire:
    jmp *dt_sdl_wait_acquire(%rip)
dt_stock_allowed_frames:
    jmp *dt_sdl_allowed_frames(%rip)
dt_performance_counter:
    jmp *dt_iat_performance_counter(%rip)
dt_performance_frequency:
    jmp *dt_iat_performance_frequency(%rip)
dt_get_env:
    jmp *dt_iat_get_env(%rip)
.endif
.section .note.GNU-stack,"",@progbits
