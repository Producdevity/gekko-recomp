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
    unsigned samples = 0;
    gcrt::si_init([&](int) { ++samples; return pad; });
    std::vector<std::pair<int, bool>> motors;
    gcrt::si_set_motor_sink([&](int port, bool enabled) { motors.emplace_back(port, enabled); });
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
    auto expect_motors = [&](const char* stage, std::initializer_list<std::pair<int, bool>> expected) {
        if (motors != std::vector<std::pair<int, bool>>(expected)) {
            std::printf("FAIL motor %s: %zu events, expected %zu\n", stage, motors.size(), expected.size());
            ++failures;
        }
        motors.clear();
    };
    gcrt::write32(0xCC006480u, 0x40030100u);
    gcrt::write32(0xCC006434u, 3u << 16 | 8u << 8 | 1u);
    expect_motors("buffer transfer", {});
    const unsigned samples_before_commands = samples;
    constexpr std::uint32_t out = 0xCC006400u, status = 0xCC006438u, wr = 0x80000000u;
    gcrt::write32(out, 0x00400301u);
    gcrt::write32(status, 0x0F0F0F0Fu);
    expect_motors("staged command", {});
    gcrt::write32(status, wr);
    gcrt::write32(status, wr);
    expect_motors("start once", {{0, true}});
    gcrt::write32(out, 0x00400303u);
    gcrt::write32(status, wr);
    gcrt::write32(out, 0x00410000u);
    gcrt::write32(status, wr);
    expect_motors("reserved or non-direct", {});
    gcrt::write32(out + 24, 0x00400101u);
    gcrt::write32(status, wr);
    expect_motors("second port", {{2, true}});
    gcrt::write32(out, 0x00400302u);
    gcrt::write32(out + 24, 0x00400100u);
    gcrt::write32(status, wr);
    expect_motors("hard and soft stop", {{0, false}, {2, false}});
    gcrt::write32(out + 36, 0x00400701u);
    gcrt::write32(status, wr);
    expect_motors("fourth port", {{3, true}});
    gcrt::si_set_motor_sink({});
    expect_motors("remove sink", {{3, false}});
    gcrt::write32(status, wr);
    expect_motors("optional sink", {});
    if (samples != samples_before_commands) {
        std::printf("FAIL motor commands sampled input\n");
        ++failures;
    }
    if (failures) return 1;
    std::printf("si: ok\n");
    return 0;
}
