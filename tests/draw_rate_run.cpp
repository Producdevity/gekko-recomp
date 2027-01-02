#include "gx_stream.hpp"

#include "gcrt/gx.hpp"
#include "gcrt/devices.hpp"
#include "gcrt/gx_starlet.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <cstdint>
#include <cstdio>
#include <memory>

namespace {
unsigned failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

void display_copy() { gxs::display_copy(0x00200000u, 640, 480); }
unsigned drawn() {
    static std::uint64_t before = 0;
    gxs::drain();
    const std::uint64_t now = gcrt::gx_stats().drawn_frames, count = now - before;
    before = now;
    return static_cast<unsigned>(count);
}
} // namespace

int main() {
    if (!gcrt::memory_init()) return 1;
    gcrt::io_init();

    const std::unique_ptr<gcrt::GxBackend> every_frame(gcrt::starlet_backend(nullptr, {}));
    check(gcrt::begin_draw_pass() && gcrt::begin_draw_pass(), "without a rate every pass runs");

    gcrt::StarletOptions options;
    options.draw_rate = 1000000000;
    const std::unique_ptr<gcrt::GxBackend> backend(gcrt::starlet_backend(nullptr, options));
    gxs::start(*backend);

    for (int i = 0; i < 7; ++i) display_copy();
    check(drawn() == 4, "frames without a pass draw every second one");

    unsigned passes = 0;
    for (int i = 0; i < 20; ++i) {
        const bool run = gcrt::begin_draw_pass();
        passes += run;
        display_copy();
        check(drawn() == run, "a frame with a pass draws as the game was told");
        if (i % 5 == 4) {
            display_copy();
            drawn();
        }
    }
    check(passes == 10, "every second pass runs");

    passes = 0;
    for (int i = 0; i < 9; ++i) {
        passes += gcrt::begin_draw_pass();
        display_copy();
    }
    check(drawn() == passes, "queued frames keep their answers");

    while (!gcrt::begin_draw_pass()) display_copy();
    display_copy();
    drawn();
    gcrt::request_draw_pass();
    for (const bool run : {true, false, true, false}) {
        check(gcrt::begin_draw_pass() == run, "a requested pass runs, then every second one");
        display_copy();
        check(drawn() == run, "a requested frame draws");
    }
    gcrt::request_draw_pass();
    display_copy();
    display_copy();
    drawn();
    check(gcrt::begin_draw_pass(), "a request outlives frames without a pass");
    display_copy();
    check(drawn() == 1, "a frame requested earlier draws");

    gcrt::vi_init({});
    gcrt::write16(0xCC002048u, 40 << 8 | 40);
    gcrt::write16(0xCC002000u, 480 << 4);
    while (gcrt::gx_stats().drawn_frames % 2) display_copy(), drawn();
    drawn();
    const auto frames_drawn = [](int frames, std::uint32_t rows, int parts) {
        for (int i = 0; i < frames * parts; ++i)
            gxs::display_copy(0x00200000u + static_cast<std::uint32_t>(i % parts) * rows * 1280, 640, rows);
        return drawn();
    };
    check(frames_drawn(20, 240, 2) == 10, "a frame in two parts is drawn or skipped as one");
    frames_drawn(2, 448, 1);
    check(frames_drawn(20, 448, 1) == 10, "frames shorter than the display's picture count one by one");

    options.draw_rate = 1;
    const std::unique_ptr<gcrt::GxBackend> slow(gcrt::starlet_backend(nullptr, options));
    check(!gcrt::begin_draw_pass() && !gcrt::begin_draw_pass(), "passes wait for the gap");
    gcrt::request_draw_pass();
    check(gcrt::begin_draw_pass() && !gcrt::begin_draw_pass(), "a requested pass does not wait for the gap");

    if (failures) return 1;
    std::printf("draw rate: ok\n");
    return 0;
}
