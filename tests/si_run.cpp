#include "gcrt/devices.hpp"
#include "gcrt/input.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <cstdio>
#include <utility>
#include <vector>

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
    std::vector<std::pair<int, bool>> motor;
    gcrt::si_init([&pad](int) { return pad; }, [&motor](int port, bool on) { motor.emplace_back(port, on); });
    const std::uint32_t expected[8] = {0x1234F500, 0x13FF5600, 0x13F50000, 0x1234FF56,
                                       0x12340000, 0x1234F500, 0x1234F500, 0x1234F500};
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

    const auto command = [](unsigned port, std::uint32_t value) { gcrt::write32(0xCC006400u + port * 12, value); };
    const auto send = [] { gcrt::write32(0xCC006438u, 0x80000000u); };
    command(0, 0x00400301u);
    gcrt::write32(0xCC006438u, 0x0F0F0F0Fu);
    if (!motor.empty()) std::printf("FAIL motor started before the command was sent\n"), ++failures;
    send();
    send();
    command(0, 0x00400303u); // Not a motor state.
    command(2, 0x00400301u);
    send();
    command(0, 0x00400302u);
    command(2, 0x00400300u);
    send();
    if (motor != std::vector<std::pair<int, bool>>{{0, true}, {2, true}, {0, false}, {2, false}})
        std::printf("FAIL motor: %zu changes\n", motor.size()), ++failures;

    if (failures) return 1;
    std::printf("si: ok\n");
    return 0;
}
