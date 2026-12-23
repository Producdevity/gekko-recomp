#pragma once

#include "gcrt/devices.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gcrt {

enum PadButton : std::uint16_t {
    PAD_LEFT = 0x0001, PAD_RIGHT = 0x0002, PAD_DOWN = 0x0004, PAD_UP = 0x0008, PAD_Z = 0x0010, PAD_R = 0x0020,
    PAD_L = 0x0040, PAD_A = 0x0100, PAD_B = 0x0200, PAD_X = 0x0400, PAD_Y = 0x0800, PAD_START = 0x1000,
};

// The console's L and R buttons click at the end of their travel.
inline void press_triggers(PadState& pad) {
    if (pad.buttons & PAD_L) pad.trigger_l = 255;
    if (pad.buttons & PAD_R) pad.trigger_r = 255;
}

// "SECONDS:buttons[,SECONDS:buttons...]", each entry held until the next: names joined by '+' from
// a b x y start z l r up down left right, sleft sright sup sdown (main stick), cleft cright cup cdown
// (C stick), or '-' for none.
class InputScript {
public:
    bool parse(const std::string& text, std::string& error);
    bool active() const { return !steps_.empty(); }
    // Times are seconds since boot.
    std::uint16_t buttons(double seconds) const;
    // Adds the scripted buttons and, while the script pushes them, the sticks.
    void apply(double seconds, PadState& pad) const;

private:
    struct Step {
        double at;
        std::uint16_t buttons;
        std::uint8_t stick_x = 128, stick_y = 128, cstick_x = 128, cstick_y = 128;
    };
    const Step* at(double seconds) const;
    std::vector<Step> steps_;
};

} // namespace gcrt
