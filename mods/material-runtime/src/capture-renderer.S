/* Windows x64 leaf hook that captures the active renderer pointer without
 * disturbing any register or stack arguments, then tail-chains to the next hook. */
.text
.globl dt_mat_capture_renderer
dt_mat_capture_renderer:
    movq %rcx, g_mat_renderer(%rip)
    jmp *g_mat_stock_post(%rip)
