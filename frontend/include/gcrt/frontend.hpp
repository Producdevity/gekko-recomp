#pragma once

#include "gcrt/devices.hpp"
#include "gcrt/program.hpp"

#include <cstdint>
#include <vector>

namespace gcrt {

// A REL file on the disc, and where the game links it.
struct ModulePlace {
    const char* file;
    std::uint32_t address, bss;
};

struct GameInfo {
    const char* title;
    int efb_height;
    Program program;
    // Without program, the frontend translates the disc's executable at first launch. Without symbols it finds the
    // functions.
    const char* symbols = nullptr;
    const char* config = nullptr;
    // Game thread, after input is polled.
    void (*retrace)(std::uint64_t field) = nullptr;
    // Game thread, at every read of the first controller.
    void (*pad)(PadState&) = nullptr;
    // GL thread, with the overlay's lock held: sbc-port-overlay calls are allowed.
    void (*overlay_ready)() = nullptr;
    unsigned draw_rate = 0;
    std::uint32_t retrace_wait = 0;
    // More tasks absorb slow frames and add input lag; 0 keeps Starlet's default.
    unsigned queued_tasks = 0;
    // Swaps don't block the GL thread, but frames may show late when the GPU is behind.
    bool present_thread = false;
    // In the game's order. Translated at first launch with the executable instead of when the game links them.
    std::vector<ModulePlace> modules = {};
};

// argv: DISC SAVES SHADER_CACHE [options].
int run_frontend(const GameInfo&, int argc, char** argv);

} // namespace gcrt
