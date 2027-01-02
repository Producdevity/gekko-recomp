#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace dolw {

using Bytes = std::vector<std::uint8_t>;
using Words = std::vector<std::uint32_t>;

inline void put32(Bytes& v, std::size_t at, std::uint32_t x) {
    v[at] = x >> 24;
    v[at + 1] = x >> 16;
    v[at + 2] = x >> 8;
    v[at + 3] = x;
}

inline Bytes image(std::uint32_t text, const Words& code, std::uint32_t data, const Bytes& data_bytes) {
    constexpr std::size_t header = 0x100;
    const std::size_t code_bytes = code.size() * 4;
    Bytes dol(header + code_bytes, 0);
    put32(dol, 0x00, header);
    put32(dol, 0x48, text);
    put32(dol, 0x90, static_cast<std::uint32_t>(code_bytes));
    put32(dol, 0x1C, static_cast<std::uint32_t>(header + code_bytes));
    put32(dol, 0x64, data);
    put32(dol, 0xAC, static_cast<std::uint32_t>(data_bytes.size()));
    put32(dol, 0xE0, text);
    for (std::size_t i = 0; i < code.size(); ++i) put32(dol, header + i * 4, code[i]);
    dol.insert(dol.end(), data_bytes.begin(), data_bytes.end());
    return dol;
}

// A GameCube disc image with this executable and no files.
inline Bytes disc(const Bytes& dol, char game_region = 'E', std::uint32_t bi2_region = 1) {
    constexpr std::uint32_t dol_at = 0x2440, fst_at = 0x3000;
    Bytes disc(0x4000);
    std::memcpy(disc.data(), "GTST01", 6);
    disc[3] = static_cast<std::uint8_t>(game_region);
    put32(disc, 0x1C, 0xC2339F3D);
    put32(disc, 0x420, dol_at);
    put32(disc, 0x424, fst_at);
    put32(disc, 0x428, 0x20);
    put32(disc, 0x42C, 0x20);
    put32(disc, 0x458, bi2_region);
    std::memcpy(disc.data() + dol_at, dol.data(), dol.size());
    return disc;
}

inline std::uint64_t hash(const Bytes& dol) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (const std::uint8_t byte : dol) h = (h ^ byte) * 0x100000001b3ull;
    return h;
}

inline bool save(const char* path, const Bytes& bytes) {
    std::FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose(f) == 0 && written;
}

} // namespace dolw
