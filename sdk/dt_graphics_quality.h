#pragma once

#include <stdint.h>

#ifdef _WIN32
typedef void* (*DtGraphicsSettingsFn)(void);
#else
typedef void* (__attribute__((ms_abi)) *DtGraphicsSettingsFn)(void);
#endif

static inline int32_t dt_read_graphics_quality(
    const void* renderer, uint32_t renderer_offset,
    DtGraphicsSettingsFn get_settings, uint32_t settings_offset) {
    // An early settings lookup can permanently select the offline profile before Steam starts.
    if (!renderer) return 3;
    const void* settings = get_settings ? get_settings() : 0;
    const uint8_t* base = (const uint8_t*)(settings ? settings : renderer);
    return *(const int32_t*)(base + (settings ? settings_offset : renderer_offset));
}
