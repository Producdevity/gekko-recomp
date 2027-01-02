// The command processor's breakpoint: what waits behind it, its status and its interrupt.
#include "gcrt/gx.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr std::uint32_t kPipe = 0xCC008000u, kStatus = 0xCC000000u, kControl = 0xCC000002u, kBreakpoint = 0x3C;
constexpr std::uint32_t kBase = 0x00100000u, kBursts = 16, kLast = kBase + 32 * (kBursts - 1);
constexpr std::uint32_t kReadLinked = 0x11, kBreak = 0x22, kReadIdle = 0x4, kCommandIdle = 0x8, kAtBreak = 0x10;
unsigned failures = 0;
std::string mode;
void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL %s: %s\n", mode.c_str(), what);
    ++failures;
}

struct Recorder final : gcrt::GxBackend {
    std::mutex mutex;
    std::vector<std::uint8_t> bytes;
    void feed(const std::uint8_t* data, std::size_t size) override {
        std::lock_guard<std::mutex> lock(mutex);
        for (std::size_t at = 0; at < size; at += 32) bytes.push_back(data[at + 3]);
    }
    std::uint32_t peek(bool, int, int) override { return 0; }
    // The number each burst carries.
    std::vector<std::uint8_t> read() {
        gcrt::gx_drain();
        std::lock_guard<std::mutex> lock(mutex);
        return bytes;
    }
};
Recorder gx;

void set_pair(std::uint32_t lo, std::uint32_t value) {
    gcrt::write16(0xCC000000u + lo, value & 0xFFFF);
    gcrt::write16(0xCC000002u + lo, value >> 16);
}
std::uint32_t pair(std::uint32_t lo) {
    const std::uint32_t high = gcrt::read16(0xCC000002u + lo);
    return high << 16 | gcrt::read16(0xCC000000u + lo);
}
std::uint8_t sent = 0;
std::uint32_t written() { return kBase + 32 * (sent % kBursts); }
void send(unsigned bursts) {
    for (unsigned n = 0; n < bursts; ++n, ++sent)
        for (unsigned word = 0; word < 8; ++word) gcrt::write32(kPipe, sent);
    gcrt::read32(0xCC00300Cu); // hands over the complete bursts
}
std::vector<std::uint8_t> first(unsigned count) {
    std::vector<std::uint8_t> all;
    for (unsigned n = 0; n < count; ++n) all.push_back(static_cast<std::uint8_t>(n));
    return all;
}
// As GXEnableBreakPt does.
void set_breakpoint(std::uint32_t at) {
    gcrt::write16(kControl, kReadLinked & ~1u);
    set_pair(kBreakpoint, at);
    gcrt::write16(kControl, kReadLinked & ~1u);
    gcrt::write16(kControl, (kReadLinked & ~1u) | kBreak);
    gcrt::write16(kControl, kReadLinked | kBreak);
}
bool interrupt() {
    for (int k = 0; k < 200; ++k) {
        gcrt::run_due_events();
        if (gcrt::pi_cause() & gcrt::PI_CP) return true;
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    return false;
}

void run() {
    gcrt::write32(0xCC00300Cu, kBase);
    gcrt::write32(0xCC003010u, kLast);
    gcrt::write32(0xCC003014u, kBase);
    set_pair(0x20, kBase);
    set_pair(0x24, kLast);
    set_pair(0x28, 32 * 8);
    set_pair(0x2C, 32 * 2);
    set_pair(0x34, kBase);
    set_pair(0x38, kBase);
    gcrt::write16(kControl, kReadLinked);

    send(3);
    check(gx.read() == first(3) && !interrupt(), "commands run without a breakpoint");
    set_breakpoint(kBase + 32 * 5);
    send(1);
    check(gx.read() == first(4) && !interrupt(), "and up to it");
    check((gcrt::read16(kStatus) & 0x1C) == (kReadIdle | kCommandIdle), "the processor is idle before it");
    send(4);
    check(gx.read() == first(5), "commands behind it wait");
    check((gcrt::read16(kStatus) & 0x1C) == (kCommandIdle | kAtBreak), "the status shows the stop");
    check(pair(0x38) == kBase + 32 * 5 && pair(0x30) == 32 * 3, "the pointers show what waits");
    check(interrupt(), "it interrupts");
    gcrt::write16(kControl, kReadLinked | 0x2);
    check(!(gcrt::pi_cause() & gcrt::PI_CP) && gx.read() == first(5), "its interrupt can be turned off alone");

    set_breakpoint(kBase + 32 * 7);
    check(gx.read() == first(7) && interrupt(), "the next one lets commands run up to it");
    gcrt::write16(kControl, kReadLinked);
    check(gx.read() == first(8) && !interrupt(), "without one all of them run");
    check((gcrt::read16(kStatus) & 0x1C) == (kReadIdle | kCommandIdle) && pair(0x38) == written(), "and it is idle");

    set_breakpoint(written());
    check(interrupt(), "one at the last command stops at once");
    gcrt::write16(kControl, kReadLinked | 0x2 | 0x4);
    send(8);
    check(!(gcrt::pi_cause() & gcrt::PI_CP), "a FIFO filled to its mark is fine");
    send(1);
    check(gcrt::pi_cause() & gcrt::PI_CP, "a fuller one interrupts the writer");
    gcrt::write16(kControl, kReadLinked | 0x2 | 0x8);
    check(!(gcrt::pi_cause() & gcrt::PI_CP), "which waits");
    gcrt::write16(kControl, kReadLinked | 0x8);
    check(gx.read() == first(17) && (gcrt::pi_cause() & gcrt::PI_CP), "until the commands ran, past the FIFO's end");
    gcrt::write16(kControl, kReadLinked);
    send(20);
    check(gx.read() == first(37) && !interrupt(), "afterwards commands run as before");

    set_breakpoint(written() - 32 * 2);
    check(interrupt(), "one on commands already read stops too");
    gcrt::write16(kControl, kReadLinked | 0x2);
    send(3);
    check(gx.read() == first(37), "and holds what follows");
    set_breakpoint(written() - 32);
    check(gx.read() == first(39) && interrupt(), "until it moves");
    gcrt::write16(kControl, kReadLinked);
    check(gx.read() == first(40), "or is cleared");
}
} // namespace

int main(int argc, char**) {
    if (!gcrt::memory_init()) return 1;
    gcrt::io_init();
    gcrt::events_start();
    const bool threaded = argc > 1;
    mode = threaded ? "GX thread" : "one thread";
    gcrt::gx_init(&gx, threaded);
    run();
    if (!failures) std::printf("gx breakpoint ok\n");
    std::fflush(stdout);
    std::_Exit(failures != 0);
}
