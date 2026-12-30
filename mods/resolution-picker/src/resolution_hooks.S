/* Win64 COFF thunk for Dirt Town Resolution Picker settings-capture hook. */
.text
.globl dt_resolution_settings_hook
.extern dt_resolution_settings

dt_resolution_settings_hook:
    /* Each profile must select a settings caller with SDL_Window* live in RBP. */
    movq %rbp, %rcx
    jmp dt_resolution_settings
