#include "gcrt/gx.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

namespace {
constexpr std::uint32_t kPipe = 0xCC008000u, kWritePointer = 0xCC003014u, kWrap = 0x04000000u;
unsigned failures = 0;

struct Recorder final : gcrt::GxBackend {
    std::vector<std::uint8_t> bytes;
    void feed(const std::uint8_t* data, std::size_t size) override { bytes.insert(bytes.end(), data, data + size); }
    std::uint32_t peek(bool, int, int) override { return 0; }
};
Recorder gx;

void set_cp_pair(std::uint32_t lo, std::uint32_t value) {
    gcrt::write16(0xCC000000u + lo, value & 0xFFFF);
    gcrt::write16(0xCC000002u + lo, value >> 16);
}
void set_fifo(std::uint32_t base, std::uint32_t last, bool linked) {
    gcrt::write16(0xCC000002u, 0);
    gcrt::write32(0xCC00300Cu, base);
    gcrt::write32(0xCC003010u, last);
    gcrt::write32(kWritePointer, base);
    set_cp_pair(0x20, base);
    set_cp_pair(0x24, last);
    set_cp_pair(0x34, base);
    set_cp_pair(0x38, base);
    if (linked) gcrt::write16(0xCC000002u, 0x11);
}

void run(std::uint32_t base, unsigned bursts, bool linked) {
    const std::uint32_t last = base + 32 * (bursts - 1);
    std::memset(gcrt::phys(base) - 32, 0xEE, 32 * (bursts + 2));
    set_fifo(base, last, linked);
    gx.bytes.clear();
    std::map<std::uint32_t, std::vector<std::uint8_t>> memory;
    std::vector<std::uint8_t> sent;
    std::uint32_t at = base, wrap = 0;
    bool ok = true;
    for (unsigned round = 0; round < 400; ++round) {
        for (unsigned k = 0; k < 8 * (1 + round * 7 % 13); ++k) {
            const std::uint32_t word = round << 16 | k;
            gcrt::write32(kPipe, word);
            for (int shift = 24; shift >= 0; shift -= 8) sent.push_back(static_cast<std::uint8_t>(word >> shift));
        }
        ok = ok && gcrt::read32(0xCC00300Cu) == base; // hands over the complete bursts
        for (std::size_t b = sent.size() - 32 * (1 + round * 7 % 13); b < sent.size(); b += 32) {
            memory[at].assign(sent.begin() + static_cast<std::ptrdiff_t>(b),
                              sent.begin() + static_cast<std::ptrdiff_t>(b) + 32);
            at += 32;
            if (at > last) {
                at = base;
                wrap ^= kWrap;
            }
        }
        ok = ok && gcrt::read32(kWritePointer) == (at | wrap);
        for (const auto& [address, bytes] : memory) ok = ok && !std::memcmp(gcrt::phys(address), bytes.data(), 32);
    }
    const std::vector<std::uint8_t> untouched(32, 0xEE);
    ok = ok && !std::memcmp(gcrt::phys(base) - 32, untouched.data(), 32) &&
         !std::memcmp(gcrt::phys(last) + 32, untouched.data(), 32);
    gcrt::gx_drain();
    ok = ok && gx.bytes == (linked ? sent : std::vector<std::uint8_t>{});
    if (!ok) {
        std::printf("FAIL FIFO at %08x of %u bursts%s\n", base, bursts, linked ? "" : ", not linked");
        ++failures;
    }
}

void restart_pipe() {
    constexpr std::uint32_t kPipeAddressSpr = 921, kBase = 0x00200000u;
    set_fifo(kBase, kBase + 32 * 15, true);
    gx.bytes.clear();
    std::vector<std::uint8_t> sent;
    const auto write_word = [&](std::uint32_t word, bool kept) {
        gcrt::write32(kPipe, word);
        for (int shift = 24; kept && shift >= 0; shift -= 8) sent.push_back(static_cast<std::uint8_t>(word >> shift));
    };
    for (std::uint32_t k = 0; k < 16; ++k) write_word(0x11110000u | k, true);
    for (std::uint32_t k = 0; k < 3; ++k) write_word(0x22220000u | k, false);
    gcrt::write8(kPipe, 0x22);
    gc_ctx context{};
    gc_mtspr(&context, kPipeAddressSpr, 0x0C008000u);
    for (std::uint32_t k = 0; k < 8; ++k) write_word(0x33330000u | k, true);
    const std::uint32_t written = gcrt::read32(kWritePointer);
    gcrt::gx_drain();
    if (gx.bytes != sent || written != kBase + 32 * 3 || gc_mfspr(&context, kPipeAddressSpr) != 0x0C008000u) {
        std::printf("FAIL setting the pipe's address keeps what waits for a full burst\n");
        ++failures;
    }
}
} // namespace

int main() {
    if (!gcrt::memory_init()) return 1;
    gcrt::io_init();
    gcrt::gx_init(&gx, false);
    for (bool linked : {true, false})
        for (unsigned bursts : {1u, 2u, 7u, 8u, 9u, 16u, 67u, 2048u}) run(0x00100000u + 32 * bursts, bursts, linked);
    run(0x01800000u - 32 * 65, 64, true);
    restart_pipe();
    if (!failures) std::printf("gx fifo ok\n");
    return failures != 0;
}
