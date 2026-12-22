// Controller replies (runtime/src/si.cpp) in each format a game can poll for: how the C stick
// and the triggers share the last four bytes.
#include "gcrt/devices.hpp"
#include "gcrt/input.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <cstdio>

int main() {
    if (!gcrt::memory_init()) return 1;
    gcrt::io_init();
    gcrt::PadState pad;
    pad.connected = true;
    pad.buttons = gcrt::PAD_L;
    pad.cstick_x = 0x12;
    pad.cstick_y = 0x34;
    pad.trigger_l = 0xFF;
    pad.trigger_r = 0x56;
    gcrt::si_init([&pad](int) { return pad; });
    const std::uint32_t expected[8] = {0x1234F500, 0x13FF5600, 0x13F50000, 0x1234FF56, 0x12340000, 0x1234F500, 0x1234F500, 0x1234F500};
    unsigned failures = 0;
    for (std::uint32_t mode = 0; mode < 8; ++mode) {
        gcrt::write32(0xCC006480u, 0x40000000u | mode << 16);
        gcrt::write32(0xCC006434u, 3u << 16 | 8u << 8 | 1u);
        const std::uint32_t sticks = gcrt::read32(0xCC006480u), rest = gcrt::read32(0xCC006484u);
        if (sticks != 0x00C08080u || rest != expected[mode]) {
            std::printf("FAIL format %u: %08x %08x, expected 00c08080 %08x\n", mode, sticks, rest, expected[mode]);
            ++failures;
        }
    }
    if (failures) return 1;
    std::printf("si: ok\n");
    return 0;
}
