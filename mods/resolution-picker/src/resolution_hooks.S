/* Win64 COFF thunk for Dirt Town Resolution Picker settings-capture hook. */
.text
.globl dt_resolution_settings_hook
.extern dt_resolution_settings

dt_resolution_settings_hook:
    /* Stock caller at RVA 0x9E7B0F holds the active SDL_Window* in RBP. */
    movq %rbp, %rcx
    jmp dt_resolution_settings
