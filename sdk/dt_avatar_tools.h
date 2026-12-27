#pragma once

#include <stdint.h>

// The tool draw fields move with the riding field. Absolute 27184849 offsets
// overlap a live callback on 27267753 and 27290801.
static inline void dt_hide_avatar_tools(void* avatar, uint32_t riding_offset) {
    if (!avatar || (riding_offset != 0xF20u && riding_offset != 0xF40u && riding_offset != 0x1160u
                    && riding_offset != 0x1180u && riding_offset != 0x11A0u
                    && riding_offset != 0x11E0u && riding_offset != 0x1200u
                    && riding_offset != 0x1204u)) return;

    // Build 27700264 shifted riding +0x04 (0x1200 -> 0x1204) while tool draw fields stayed at 0x1200.
    const uint32_t base_offset = (riding_offset == 0x1204u) ? 0x1200u : riding_offset;
    uint8_t* riding = (uint8_t*)avatar + base_offset;
    for (unsigned i = 0; i < 5; ++i) riding[0x258u + i] = 0;
    for (unsigned i = 0; i < 12; ++i) riding[0x260u + i] = 0;
    for (unsigned i = 0; i < 5; ++i) riding[0x2A0u + i] = 0;
    for (unsigned i = 0; i < 2; ++i) riding[0x3BCu + i] = 0;
    for (unsigned i = 0; i < 4; ++i) riding[0x5ACu + i] = 0;
}
