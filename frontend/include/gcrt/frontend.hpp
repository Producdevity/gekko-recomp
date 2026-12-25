#pragma once

#include "gcrt/devices.hpp"
#include "gcrt/program.hpp"

#include <cstdint>

namespace gcrt {

struct GameInfo {
    const char* title;      // also the name in the log
    int efb_height;
    Program program;
    // Without program, the frontend translates the disc's executable at first launch with these files. Without symbols
    // it finds the functions itself.
    const char* symbols = nullptr;
    const char* config = nullptr;
    // Game thread, at every retrace, after input is polled.
    void (*retrace)(std::uint64_t field) = nullptr;
    // Game thread, at every read of the first controller; may change it.
    void (*pad)(PadState&) = nullptr;
    // GL thread, with the overlay's lock held: sbc-port-overlay calls are allowed.
    void (*overlay_ready)() = nullptr;
    // StarletOptions::draw_rate; --draw-rate N overrides it.
    unsigned draw_rate = 0;
    // BootOptions::retrace_wait; GCRT_VI=lock turns it off.
    std::uint32_t retrace_wait = 0;
    // GlesLimits::queued_tasks; 0 keeps Starlet's default. More tasks absorb slow frames and add input lag.
    unsigned queued_tasks = 0;
    // GlesRenderer::start_presentation: swaps don't block the GL thread, but frames may show late when the GPU is
    // behind. GCRT_PRESENT_INLINE=1 turns it off.
    bool present_thread = false;
};

// Command line: DISC SAVES SHADER_CACHE [options]; run_frontend parses the options. Returns the exit status.
int run_frontend(const GameInfo&, int argc, char** argv);

} // namespace gcrt
