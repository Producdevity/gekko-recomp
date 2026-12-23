// Mails from a DSP thread arrive through an event, and an SDK poll loop may never reach a safepoint, so polling the empty
// mailbox has to run due events.
#include "gcrt/devices.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <cstdio>

int main() {
    if (!gcrt::memory_init()) return 1;
    gcrt::io_init();
    gcrt::dsp_init({});
    bool ran = false;
    gcrt::schedule_at(gcrt::now_ns(), [&ran] { ran = true; });
    const std::uint32_t hi = gcrt::read16(0xCC005004u);
    if (!ran || (hi & 0x8000)) {
        std::printf("FAIL an empty mailbox poll runs due events (ran %d, mail %04x)\n", ran, hi);
        return 1;
    }
    std::printf("dsp poll: ok\n");
    return 0;
}
