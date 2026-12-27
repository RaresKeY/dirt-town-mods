#include "dt_avatar_tools.h"

#include <array>
#include <cassert>
#include <cstring>

using Walker = std::array<uint8_t, 0x7260>;

static void check_layout(uint32_t riding, uint32_t first, uint32_t second,
                         uint32_t third, uint32_t fourth, uint32_t fifth) {
    Walker avatar;
    avatar.fill(0xAD);
    // A partial pointer clear used to leave 0x7f0000000000 in the newer layout.
    constexpr uint64_t callback = 0x7ff612345678ull;
    if (riding == 0x1160) std::memcpy(&avatar[0x1198], &callback, sizeof(callback));
    if (riding == 0x1180) std::memcpy(&avatar[0x11B8], &callback, sizeof(callback));
    if (riding == 0x11A0) std::memcpy(&avatar[0x11D8], &callback, sizeof(callback));
    if (riding == 0x11E0) std::memcpy(&avatar[0x1218], &callback, sizeof(callback));
    if (riding == 0x1200) std::memcpy(&avatar[0x1238], &callback, sizeof(callback));
    Walker expected = avatar;
    std::memset(&expected[first], 0, 5);
    std::memset(&expected[second], 0, 12);
    std::memset(&expected[third], 0, 5);
    std::memset(&expected[fourth], 0, 2);
    std::memset(&expected[fifth], 0, 4);
    for (int frame = 0; frame < 2; ++frame) {
        dt_hide_avatar_tools(avatar.data(), riding);
        assert(avatar == expected);
    }
}

int main() {
    check_layout(0xF20, 0x1178, 0x1180, 0x11C0, 0x12DC, 0x14CC);
    check_layout(0xF40, 0x1198, 0x11A0, 0x11E0, 0x12FC, 0x14EC);
    check_layout(0x1160, 0x13B8, 0x13C0, 0x1400, 0x151C, 0x170C);
    check_layout(0x1180, 0x13D8, 0x13E0, 0x1420, 0x153C, 0x172C);
    check_layout(0x11A0, 0x13F8, 0x1400, 0x1440, 0x155C, 0x174C);
    check_layout(0x11E0, 0x1438, 0x1440, 0x1480, 0x159C, 0x178C);
    check_layout(0x1200, 0x1458, 0x1460, 0x14A0, 0x15BC, 0x17AC);
    check_layout(0x1204, 0x1458, 0x1460, 0x14A0, 0x15BC, 0x17AC);
    Walker avatar;
    avatar.fill(0xFF);
    const Walker before = avatar;
    dt_hide_avatar_tools(nullptr, 0x1160);
    dt_hide_avatar_tools(avatar.data(), 0);
    dt_hide_avatar_tools(avatar.data(), 0x11C0);
    dt_hide_avatar_tools(avatar.data(), UINT32_MAX);
    assert(avatar == before);
}
