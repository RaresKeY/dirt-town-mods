/* Indirect Win64 jump thunks to runtime-resolved game & chained-hook function pointers.
 * Populated inside dt_mod_init(api) using live ASLR-safe exe_base + RVA addresses.
 */
.text

.macro THUNK name
.globl \name
\name:
    jmp *dt_ptr_\name(%rip)
.endm

/* Continuation and chained-hook targets */
THUNK dt_stock_post
THUNK dt_jitter_continue
THUNK dt_tow_begin_continue
THUNK dt_tow_end_continue
THUNK dt_temporal_graphics_continue
THUNK dt_temporal_read_continue

/* SDL present / swapchain chained hooks */
THUNK dt_stock_blit
THUNK dt_stock_destroy_device
THUNK dt_stock_swapchain_params
THUNK dt_stock_submit
THUNK dt_stock_wait_acquire
THUNK dt_stock_wait_swapchain
THUNK dt_stock_create_sampler
THUNK dt_stock_release_sampler
THUNK dt_stock_bind_fragment_samplers
THUNK dt_stock_fxaa_pass
THUNK dt_stock_screenshot

/* Live SDL dynapi slot jump (reads live *slot even after SDL_InitDynamicAPI) */
.globl dt_stock_allowed_frames
dt_stock_allowed_frames:
    movq dt_ptr_sdl_allowed_frames_slot(%rip), %rax
    jmp *(%rax)

/* Direct SDL_GPU functions */
THUNK dt_create_compute_pipeline
THUNK dt_release_compute_pipeline
THUNK dt_create_texture
THUNK dt_release_texture
THUNK dt_begin_compute
THUNK dt_bind_compute
THUNK dt_bind_compute_samplers
THUNK dt_push_compute_constants
THUNK dt_dispatch_compute
THUNK dt_end_compute
THUNK dt_wait_gpu
THUNK dt_create_gpu_shader
THUNK dt_create_graphics_pipeline
THUNK dt_release_graphics_pipeline
THUNK dt_release_gpu_shader
THUNK dt_end_render
THUNK dt_acquire_cmdbuf
THUNK dt_push_fragment_uniform
THUNK dt_begin_copy_pass
THUNK dt_copy_texture_to_texture
THUNK dt_end_copy_pass
THUNK dt_get_window_flags

/* Game engine, mesh, settings, and UI functions */
THUNK dt_stock_mesh_draw_site0
THUNK dt_stock_mesh_draw_site1
THUNK dt_stock_vertex_uniform
THUNK dt_stock_toml_find
THUNK dt_stock_toml_bool
THUNK dt_stock_toml_integer
THUNK dt_stock_settings_equal
THUNK dt_stock_get_settings
THUNK dt_stock_save_machine_settings
THUNK dt_stock_stream_init
THUNK dt_stock_fprintf
THUNK dt_stock_render_size
THUNK dt_translate
THUNK dt_ui_cursor
THUNK dt_ui_set_cursor
THUNK dt_ui_available
THUNK dt_ui_draw_label
THUNK dt_ui_set_item_width
THUNK dt_ui_begin_combo
THUNK dt_ui_end_combo
THUNK dt_ui_selectable
THUNK dt_ui_default_focus
