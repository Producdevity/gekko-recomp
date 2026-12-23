#pragma once

#include "gcrt/devices.hpp"
#include "gcrt/program.hpp"

#include <cstdint>

namespace gcrt {

struct GameInfo {
    const char* title;      // also the name in the log
    int efb_height;         // render mode efbHeight
    Program program;        // the game's code (linked_program() in compiled builds)
    // Without program, the frontend translates the disc's executable at first launch with these files
    // (relative to the working directory). Without symbols the functions are found in the executable.
    const char* symbols = nullptr;
    const char* config = nullptr;
    // Game thread, at every retrace after input is polled; guest RAM is consistent here.
    void (*retrace)(std::uint64_t field) = nullptr;
    // Game thread, at every read of the first controller; may change what the game sees.
    void (*pad)(PadState&) = nullptr;
    // GL thread, once the overlay is up, with its lock held: sbc-port-overlay calls are allowed.
    void (*overlay_ready)() = nullptr;
    // StarletOptions::draw_rate; --draw-rate N overrides it.
    unsigned draw_rate = 0;
    // BootOptions::retrace_wait; GCRT_VI=lock turns it off.
    std::uint32_t retrace_wait = 0;
    // GlesLimits::queued_tasks; 0 keeps Starlet's default. Deeper queues ride out slow frames and add input lag.
    unsigned queued_tasks = 0;
    // GlesRenderer::start_presentation: a blocking swap no longer holds up the GL thread, but a frame may show
    // one later when the GPU is behind. GCRT_PRESENT_INLINE=1 turns it off.
    bool present_thread = false;
};

// Command line: DISC SAVES SHADER_CACHE [options]; the options are in run_frontend. Returns the exit status.
int run_frontend(const GameInfo&, int argc, char** argv);

} // namespace gcrt
