// Games reuse display lists, vertex arrays and textures once the GP reports it has read them.
#include "gcrt/gx.hpp"
#include "gcrt/gx_starlet.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <memory>
#include <thread>

namespace {
unsigned failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

// Starlet's decoder, stopped before a feed while closed.
struct GatedBackend final : gcrt::GxBackend {
    std::unique_ptr<gcrt::GxBackend> decoder{gcrt::starlet_backend(nullptr, {})};
    // Feeds that may still pass.
    std::atomic<int> allowed{1 << 30};
    void feed(const std::uint8_t* bytes, std::size_t size) override {
        while (allowed <= 0) std::this_thread::yield();
        --allowed;
        decoder->feed(bytes, size);
    }
};
GatedBackend gx;

constexpr std::uint32_t kPipe = 0xCC008000u, kPeStatus = 0xCC00100Au, kPeToken = 0xCC00100Eu;
constexpr std::uint32_t kFinishEnable = 0x2, kFinish = 0x8;
constexpr std::uint32_t kFifo = 0x00100000u, kFifoEnd = 0x00110000u - 32, kList = 0x80200000u, kInner = 0x80200100u;

void bp(std::uint32_t word) {
    gcrt::write8(kPipe, 0x61);
    gcrt::write32(kPipe, word);
}
void flush() { for (int i = 0; i < 8; ++i) gcrt::write32(kPipe, 0); }   // GXFlush
void set_draw_done() {
    bp(0x45000002u);
    flush();
}
void call_list(std::uint32_t address) {
    gcrt::write8(kPipe, 0x40);
    gcrt::write32(kPipe, address & 0x3FFFFFFFu);
    gcrt::write32(kPipe, 32);
}
// A list that sets the PE token, which shows the bytes the GP read.
void write_token_list(std::uint32_t address, std::uint16_t token) {
    for (int i = 0; i < 32; i += 4) gcrt::write32(address + i, 0);
    gcrt::write8(address, 0x61);
    gcrt::write32(address + 1, 0x47000000u | token);
}
std::uint32_t token() {
    gcrt::gx_drain();
    gcrt::run_due_events();
    return gcrt::read16(kPeToken);
}
bool run_until(const std::function<bool()>& pred, int ms) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    do {
        gcrt::run_due_events();
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    } while (std::chrono::steady_clock::now() < end);
    return false;
}
bool finished() { return gcrt::read16(kPeStatus) & kFinish; }
// Without the PE read that hands over queued commands.
bool finish_interrupt() { return gcrt::read32(0xCC003000u) & gcrt::PI_PE_FINISH; }
void acknowledge() { gcrt::write16(kPeStatus, kFinish | kFinishEnable); }
std::uint32_t cp_pair(std::uint32_t lo) { return gcrt::read16(0xCC000002u + lo) << 16 | gcrt::read16(0xCC000000u + lo); }
void set_cp_pair(std::uint32_t lo, std::uint32_t value) {
    gcrt::write16(0xCC000000u + lo, value & 0xFFFF);
    gcrt::write16(0xCC000002u + lo, value >> 16);
}
void link_fifo() {
    gcrt::write32(0xCC00300Cu, kFifo);
    gcrt::write32(0xCC003010u, kFifoEnd);
    gcrt::write32(0xCC003014u, kFifo);
    set_cp_pair(0x20, kFifo);
    set_cp_pair(0x24, kFifoEnd | 28);
    set_cp_pair(0x34, kFifo);
    set_cp_pair(0x38, kFifo);
    gcrt::write16(0xCC000002u, 0x11);
}
// Enough commands that the next ones reach the GX thread in a later feed.
void fill_feed() { for (int i = 0; i < 0x1400; i += 4) gcrt::write32(kPipe, 0); }
} // namespace

int main() {
    if (!gcrt::memory_init()) return 1;
    gcrt::io_init();
    gcrt::gx_init(&gx, true);
    gcrt::write16(kPeStatus, kFinishEnable);
    link_fifo();

    // Around the FIFO's end twice, so the calls and their operands cross bursts, feeds and the wrap.
    bool intact = true;
    for (unsigned i = 1; i <= 1500; ++i) {
        write_token_list(kInner, static_cast<std::uint16_t>(i));
        for (int j = 0; j < 32; j += 4) gcrt::write32(kList + j, 0);
        gcrt::write8(kList, 0x40);
        gcrt::write32(kList + 1, kInner & 0x3FFFFFFFu);
        gcrt::write32(kList + 5, 32);
        for (unsigned k = 0; k < i % 41; ++k) gcrt::write8(kPipe, 0);
        call_list(kList);
        if (i % 3 == 0) {
            set_draw_done();
            intact = intact && run_until([] { gcrt::gx_flush(); return finished(); }, 1000);
            acknowledge();
        } else {
            flush();
            while (cp_pair(0x38) != (gcrt::read32(0xCC003014u) & 0x03FFFFE0u) || cp_pair(0x30)) std::this_thread::yield();
        }
        write_token_list(kInner, 0xDEAD);
        write_token_list(kList, 0xDEAD);
        intact = intact && token() == i;
    }
    check(intact, "a nested list reused after draw done or an empty FIFO is read as submitted");

    // JFWDisplay: a draw done after the display copy, and GXDrawDone at the end of the frame.
    set_draw_done();
    check(run_until(finish_interrupt, 1000), "a draw done is read before more commands follow");
    acknowledge();

    // The first one is read late, as when the GX thread did not get to run.
    write_token_list(kList, 17);
    gx.allowed = 0;
    set_draw_done();
    fill_feed();
    call_list(kList);
    set_draw_done();
    gx.allowed = 1;
    const bool early = run_until(finished, 50);
    if (early) write_token_list(kList, 43);
    gx.allowed = 1 << 30;
    check(!early, "an earlier draw done does not end the wait for a later one");
    check(token() == 17, "the list is read as submitted");
    unsigned finishes = 0;
    while (run_until(finished, 50)) {
        ++finishes;
        acknowledge();
    }
    check(finishes == 2, "both draw dones raise their interrupt");

    if (failures) return 1;
    std::printf("gx lifetime: ok\n");
    return 0;
}
