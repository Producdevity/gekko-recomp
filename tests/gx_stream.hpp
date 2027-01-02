// GX commands written to the write-gather pipe, through a FIFO in MEM1.
#pragma once

#include "gcrt/gx.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <cstdint>

namespace gxs {

inline void byte(std::uint32_t value) { gcrt::write8(0xCC008000u, value); }
inline void bp(std::uint32_t value) {
    byte(0x61);
    for (int shift = 24; shift >= 0; shift -= 8) byte(value >> shift & 0xFF);
}
inline void drain() {
    for (int i = 0; i < 32; ++i) byte(0);
    gcrt::gx_drain();
}

inline void start(gcrt::GxBackend& backend) {
    constexpr std::uint32_t base = 0x00100000u, size = 0x10000u;
    gcrt::gx_init(&backend, true);
    gcrt::write32(0xCC00300Cu, base);
    gcrt::write32(0xCC003010u, base + size - 32);
    gcrt::write32(0xCC003014u, base);
    const auto cp_pair = [](std::uint32_t lo, std::uint32_t value) {
        gcrt::write16(0xCC000000u + lo, value & 0xFFFF);
        gcrt::write16(0xCC000002u + lo, value >> 16);
    };
    cp_pair(0x20, base);
    cp_pair(0x24, base + size - 32);
    cp_pair(0x34, base);
    cp_pair(0x38, base);
    gcrt::write16(0xCC000002u, 0x11); // GP read and link enabled
    for (const std::uint32_t value : {0x43000000u, 0x4E000100u, 0x53595000u, 0x54000015u}) bp(value);
}

// The EFB's rows from first on.
inline void display_copy(std::uint32_t xfb, std::uint32_t width, std::uint32_t rows, std::uint32_t first = 0) {
    bp(0x49000000u | first << 10);
    bp(0x4A000000u | (rows - 1) << 10 | (width - 1));
    bp(0x4D000000u | width / 16);
    bp(0x4B000000u | xfb >> 5);
    bp(0x52004000u);
}

} // namespace gxs
