// The stream sample counter keeps its pace while the guest writes the AI control register.
#include "gcrt/devices.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <cstdint>
#include <cstdio>

namespace {
constexpr std::uint32_t kControl = 0xCC006C00u, kSampleCount = 0xCC006C08u;
constexpr std::uint32_t kPlay = 0x1, k48kHz = 0x2, kReset = 0x20;

unsigned failures = 0;
void check(bool ok, const char* what, double got) {
    if (ok) return;
    std::printf("FAIL %s: %.2f\n", what, got);
    ++failures;
}

void pass_ns(double ns) { gcrt::advance_virtual_time(gcrt::now_ns() + static_cast<std::uint64_t>(ns)); }

double samples_in_a_second(std::uint32_t rate) {
    gcrt::write32(kControl, rate | kReset);
    gcrt::write32(kControl, rate | kPlay);
    for (const std::uint64_t end = gcrt::now_ns() + 1000000000ull; gcrt::now_ns() < end; pass_ns(7000))
        gcrt::write32(kControl, rate | kPlay);
    return gcrt::read32(kSampleCount);
}

struct SlowGuest {
    double access_ns;
    std::uint32_t control = 0;
    void set(std::uint32_t value) {
        pass_ns(2 * access_ns);
        gcrt::write32(kControl, control = value);
    }
    std::uint32_t samples() const {
        pass_ns(access_ns);
        return gcrt::read32(kSampleCount);
    }
    std::uint64_t next_sample() const {
        const std::uint32_t before = samples();
        while (samples() == before) {
        }
        return gcrt::now_ns();
    }
    // The time from a 32 kHz sample to the next 48 kHz one.
    double rate_change_us() {
        set(control | kReset);
        set(control & ~(k48kHz | kReset));
        set(control | kPlay);
        const std::uint64_t slow = next_sample();
        set(control | k48kHz);
        set(control | kPlay);
        const std::uint64_t fast = next_sample();
        set(control & ~k48kHz);
        set(control & ~kPlay);
        return static_cast<double>(fast - slow) / 1000;
    }
};

// AIInit repeats the measurement until it is clearly below or clearly above one 32 kHz sample.
bool clear(double us) { return us < 28.5 || (us >= 34.5 && us < 39.0); }
} // namespace

int main() {
    if (!gcrt::memory_init()) return 1;
    gcrt::io_init();
    gcrt::virtual_time = true;
    gcrt::dsp_init({});

    const double slow = samples_in_a_second(0), fast = samples_in_a_second(k48kHz);
    check(slow > 31990 && slow < 32010, "32 kHz samples in a second", slow);
    check(fast > 47990 && fast < 48010, "48 kHz samples in a second", fast);

    gcrt::write32(kControl, 0);
    const std::uint32_t stopped = gcrt::read32(kSampleCount);
    pass_ns(1e6);
    check(gcrt::read32(kSampleCount) == stopped, "samples while stopped", gcrt::read32(kSampleCount) - stopped);
    gcrt::write32(kControl, kReset);
    check(gcrt::read32(kSampleCount) == 0, "samples after a reset", gcrt::read32(kSampleCount));

    for (double access_ns = 50; access_ns <= 3500; access_ns += 25) {
        SlowGuest guest{access_ns};
        int tries = 1;
        while (!clear(guest.rate_change_us()) && tries < 20) ++tries;
        check(tries < 20, "AIInit never ends at this many ns per access", access_ns);
    }
    if (!failures) std::printf("ai clock: ok\n");
    return failures ? 1 : 0;
}
