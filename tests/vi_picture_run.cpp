// The picture follows the part of the XFB that the video registers read, as VIConfigure and VIConfigurePan set them.
#include "gx_stream.hpp"

#include "gcrt/devices.hpp"
#include "gcrt/gx_starlet.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <cstdint>
#include <cstdio>
#include <memory>
#include <utility>

namespace {
constexpr std::uint32_t kXfb = 0x00400000u, kLine = 1280;
unsigned failures = 0;

struct Pan {
    std::uint32_t x = 0, y = 0, width = 640, height = 480;
    bool interlaced = true, odd_line = false;
};

void show(std::uint32_t xfb, const Pan& pan) {
    const auto field = [](std::uint32_t at, std::uint32_t start, std::uint32_t first_pixel) {
        gcrt::write16(0xCC002000u + at, 0x1000 | first_pixel << 8 | start >> 21);
        gcrt::write16(0xCC002002u + at, start >> 5 & 0xFFFF);
    };
    std::uint32_t top = xfb + pan.y * kLine + pan.x / 16 * 32, bottom = pan.interlaced ? top + kLine : top;
    if (pan.odd_line) std::swap(top, bottom);
    field(0x1C, top, pan.x % 16);
    field(0x24, bottom, 0);
    gcrt::write16(0xCC002048u, (pan.x % 16 + pan.width + 15) / 16 << 8 | (pan.interlaced ? 80 : 40));
    gcrt::write16(0xCC002000u, (pan.interlaced ? pan.height / 2 : pan.height) << 4 | 6);
}

void expect(const char* what, std::uint32_t address, int width, int height) {
    gxs::drain();
    const auto view = gcrt::shown_frame(gcrt::vi_picture()).value_or(gcrt::XfbView{});
    if (view.address == address && view.width == width && view.height == height && view.stride == kLine) return;
    std::printf("FAIL %s: %08x %dx%d, expected %08x %dx%d\n", what, view.address, view.width, view.height, address,
                width, height);
    ++failures;
}
} // namespace

int main() {
    if (!gcrt::memory_init()) return 1;
    gcrt::io_init();
    gcrt::vi_init({});
    const std::unique_ptr<gcrt::GxBackend> backend(gcrt::starlet_backend(nullptr, {}));
    gxs::start(*backend);

    gxs::display_copy(kXfb, 640, 480);
    show(kXfb, {});
    expect("a whole frame", kXfb, 640, 480);
    show(kXfb, {0, 0, 640, 480, false});
    expect("a progressive frame", kXfb, 640, 480);
    show(kXfb, {0, 0, 640, 480, true, true});
    expect("the bottom field first", kXfb, 640, 480);
    show(kXfb, {0, 16, 640, 448});
    expect("lines above the picture", kXfb + 16 * kLine, 640, 448);
    show(kXfb, {0, 0, 640, 448});
    expect("lines below the picture", kXfb, 640, 448);
    show(kXfb, {40, 10, 600, 460, false});
    expect("columns beside the picture", kXfb + 10 * kLine + 80, 600, 460);
    constexpr std::uint32_t kParts = kXfb + 0x100000;
    const std::uint64_t frames = gcrt::gx_stats().display_copies;
    show(kParts, {});
    gxs::display_copy(kParts, 640, 242);
    gxs::display_copy(kParts + 240 * kLine, 640, 240, 2);
    expect("a frame in two parts", kParts, 640, 480);
    show(kParts, {0, 40, 640, 400});
    expect("the middle of a frame in two parts", kParts + 40 * kLine, 640, 400);
    show(kParts, {});
    gxs::display_copy(kParts + 480 * kLine, 640, 480);
    expect("the frame above another one", kParts, 640, 480);
    if (gcrt::gx_stats().display_copies != frames + 2) {
        std::printf("FAIL counted %u frames of 2\n", static_cast<unsigned>(gcrt::gx_stats().display_copies - frames));
        ++failures;
    }
    show(kXfb + 0x300000, {});
    if (gcrt::shown_frame(gcrt::vi_picture())) {
        std::printf("FAIL memory without a frame shows one\n");
        ++failures;
    }

    if (failures) return 1;
    std::printf("vi picture: ok\n");
    return 0;
}
