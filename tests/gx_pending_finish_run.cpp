#include "gcrt/gx.hpp"
#include "gcrt/gx_starlet.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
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

struct GatedBackend final : gcrt::GxBackend {
    std::unique_ptr<gcrt::GxBackend> decoder{gcrt::starlet_backend(nullptr, {})};
    std::atomic<int> allowed{0};
    std::atomic<unsigned> entered{0}, decoded{0};
    void feed(const std::uint8_t* bytes, std::size_t size) override {
        ++entered;
        while (allowed <= 0) std::this_thread::yield();
        --allowed;
        decoder->feed(bytes, size);
        ++decoded;
    }
};
GatedBackend gx;

constexpr std::uint32_t kPipe = 0xCC008000u, kPeStatus = 0xCC00100Au, kPeToken = 0xCC00100Eu;
constexpr std::uint32_t kFinishEnable = 0x2, kFinish = 0x8;
constexpr std::uint32_t kFifo = 0x00100000u, kFifoEnd = 0x00110000u - 32, kList = 0x80200000u;

void bp(std::uint32_t word) {
    gcrt::write8(kPipe, 0x61);
    gcrt::write32(kPipe, word);
}
void pad(unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) gcrt::write8(kPipe, 0);
}
void call_list() {
    gcrt::write8(kPipe, 0x40);
    gcrt::write32(kPipe, kList & 0x3FFFFFFFu);
    gcrt::write32(kPipe, 32);
}
void write_token_list(std::uint16_t token) {
    for (int i = 0; i < 32; i += 4) gcrt::write32(kList + i, 0);
    gcrt::write8(kList, 0x61);
    gcrt::write32(kList + 1, 0x47000000u | token);
}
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
template <class Predicate> bool wait_until(Predicate pred) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!pred() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    return pred();
}
void acknowledge() { gcrt::write16(kPeStatus, kFinish | kFinishEnable); }
} // namespace

int main() {
    if (!gcrt::memory_init()) return 2;
    gcrt::io_init();
    gcrt::gx_init(&gx, true);
    gcrt::write16(kPeStatus, kFinishEnable);
    link_fifo();
    write_token_list(17);

    bp(0x45000002u);
    pad(27);
    check(gc_gp.fill == 32, "first finish is one complete gather");
    gcrt::gx_flush();
    check(gc_gp.fill == 0, "first finish submitted");
    if (!wait_until([] { return gx.entered == 1; })) {
        std::puts("first worker did not enter gate");
        gx.allowed = 1 << 30;
        return 2;
    }

    // One complete hardware gather fits below the runtime's batch threshold.
    call_list();
    bp(0x45000002u);
    pad(18);
    if (gc_gp.fill != 32 || gx.decoded != 0 || gx.entered != 1) {
        std::printf("later gather invalid: bytes=%u entered=%u decoded=%u\n", gc_gp.fill, gx.entered.load(),
                    gx.decoded.load());
        gx.allowed = 1 << 30;
        return 2;
    }

    gx.allowed = 1;
    if (!wait_until([] { return gx.decoded == 1 && !gcrt::gx_busy(); })) {
        std::puts("first worker did not finish");
        gx.allowed = 1 << 30;
        return 2;
    }
    check(gc_gp.fill == 32, "later gather pending before callback");
    check(gcrt::run_due_events(), "earlier finish callback delivered");
    // pi_cause does not flush the gather as an MMIO read would.
    const bool early = (gcrt::pi_cause() & gcrt::PI_PE_FINISH) != 0;
    std::printf("early finish=%d pending gather=%u\n", int(early), gc_gp.fill);
    check(!early, "earlier finish does not end later wait");
    check(gc_gp.fill == 0, "callback accounts for complete gather");

    unsigned finishes = 0;
    if (early) {
        write_token_list(43);
        acknowledge();
        ++finishes;
    }
    gx.allowed = 1 << 30;
    gcrt::gx_drain();
    gcrt::run_due_events();
    const auto observed = gcrt::read16(kPeToken);
    std::printf("later list token=%u\n", observed);
    check(observed == 17, "later display list read as submitted");
    while (gcrt::pi_cause() & gcrt::PI_PE_FINISH) {
        ++finishes;
        acknowledge();
        gcrt::run_due_events();
        if (finishes > 2) break;
    }
    check(finishes == 2, "both finish interrupts delivered");
    if (failures) return 1;
    std::puts("pending gather finish: ok");
    return 0;
}
