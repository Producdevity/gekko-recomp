// The audio DMA delivers the sample rate over time even when the guest takes its interrupts late.
#include "gcrt/devices.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>

namespace {
constexpr std::uint32_t kAiDmaStart = 0xCC005030u, kAiDmaLength = 0xCC005036u, kDspControl = 0xCC00500Au;
constexpr std::uint32_t kAiControl = 0xCC006C00u, kAi32kHz = 0x40, kAiInterrupt = 0x8;
constexpr std::uint32_t kBlocks = 12, kBlockFrames = kBlocks * 32 / 4;
constexpr double kBlockMs = kBlockFrames / 32.0;

unsigned failures = 0;
std::uint64_t frames = 0, blocks = 0, interrupts = 0;

void check(bool ok, const char* what, double got) {
    if (ok) return;
    std::printf("FAIL %s: %.2f\n", what, got);
    ++failures;
}

void pass(double ms) { gcrt::advance_virtual_time(gcrt::now_ns() + static_cast<std::uint64_t>(ms * 1e6)); }

void run(double ms) {
    const std::uint64_t end = gcrt::now_ns() + static_cast<std::uint64_t>(ms * 1e6);
    while (gcrt::now_ns() < end) {
        pass(0.05);
        gcrt::run_due_events();
        if (gcrt::read16(kDspControl) & kAiInterrupt) {
            ++interrupts;
            gcrt::write16(kDspControl, kAiInterrupt);
        }
    }
}

// The sound a player holds, in milliseconds.
double queued = 0, queued_most = 0;
std::uint64_t played_to = 0;
void play() {
    const std::uint64_t now = gcrt::now_ns();
    queued = std::max(0.0, queued - static_cast<double>(now - played_to) / 1e6);
    played_to = now;
}

constexpr double kRequest = 512;
struct DriftingDevice {
    double ppm = 0, queued = 0, lowest = 0, missing = 0;
    std::uint64_t next = 0;
    void run() {
        for (; next <= gcrt::now_ns(); next += static_cast<std::uint64_t>(kRequest / 32000 * 1e9 / (1 + ppm / 1e6))) {
            missing += std::max(0.0, kRequest - queued);
            queued = std::max(0.0, queued - kRequest);
            lowest = std::min(lowest, queued);
        }
    }
} device;
bool device_on = false;

void run_device(double ms) {
    device.lowest = 1e9;
    const std::uint64_t end = gcrt::now_ns() + static_cast<std::uint64_t>(ms * 1e6);
    while (gcrt::now_ns() < end) {
        run(0.25);
        device.run();
    }
}

void steering() {
    device_on = true;
    for (const double ppm : {-1000.0, 0.0, 1000.0}) {
        device = {ppm, 1152, 0, 0, gcrt::now_ns()};
        run_device(60000);
        run_device(60000);
        const double low = device.lowest / 32;
        check(device.missing == 0, "frames missing with the device's clock off", device.missing);
        check(low > 8 && low < 32, "lowest queue, in ms, with the device's clock off", low);
        pass(200);
        device.run();
        run_device(40000);
        device.missing = 0;
        run_device(5000);
        check(device.missing == 0, "frames missing after a long stall", device.missing);
        check(device.lowest / 32 > 8 && device.lowest / 32 < 34, "lowest queue, in ms, after a long stall", device.lowest / 32);
    }
    device_on = false;
}

// Milliseconds of sound missing after the guest was deaf that long, every 50 ms or once.
double missing(double deaf_ms, int times) {
    const std::uint64_t start = gcrt::now_ns(), before = frames;
    for (int i = 0; i < times; ++i) {
        pass(deaf_ms);
        run(50);
    }
    run(200);
    return static_cast<double>(gcrt::now_ns() - start) / 1e6 - static_cast<double>(frames - before) / 32.0;
}
} // namespace

int main() {
    if (!gcrt::memory_init()) return 1;
    gcrt::io_init();
    gcrt::virtual_time = true;
    gcrt::dsp_init([](const std::int16_t*, std::size_t count, unsigned) {
        frames += count;
        ++blocks;
        play();
        queued += static_cast<double>(count) / 32.0;
        queued_most = std::max(queued_most, queued);
        if (!device_on) return -1;
        const int before = static_cast<int>(device.queued);
        device.queued += static_cast<double>(count);
        return before;
    });
    gcrt::write32(kAiControl, kAi32kHz);
    gcrt::write16(kAiDmaStart, 0x0010);
    gcrt::write16(kAiDmaStart + 2, 0);
    gcrt::write16(kAiDmaLength, 0x8000 | kBlocks);
    run(50);

    for (const double deaf : {0.0, 2.0, 4.0, 10.0, 40.0}) {
        const double lost = missing(deaf, 20);
        check(lost > -kBlockMs * 1.1 && lost < kBlockMs * 1.1, "sound lost with a late guest", lost);
    }
    // A long load is not made up for in full.
    const double lost = missing(500, 1);
    check(lost > 430 && lost < 450, "sound lost to a 500 ms stall", lost);
    // The second stall comes after the first is caught up, or before.
    constexpr double kStartMs = 36, kMaxLagMs = 60;
    for (const double apart : {500.0, 10.0}) {
        play();
        queued = queued_most = kStartMs;
        pass(200);
        run(apart);
        pass(200);
        run(500);
        check(queued_most <= kStartMs + kMaxLagMs, "sound queued after two long stalls", queued_most);
        check(queued >= kStartMs, "sound left in the queue after two long stalls", queued);
    }
    steering();
    check(blocks - interrupts <= 1, "blocks without an interrupt of their own", static_cast<double>(blocks - interrupts));
    if (!failures) std::printf("ai dma: ok\n");
    return failures ? 1 : 0;
}
