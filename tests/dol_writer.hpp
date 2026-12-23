// Builds a DOL with one text and one data section, entered at the start of the text.
#pragma once

#include <cstdint>
#include <cstdio>
#include <vector>

namespace dolw {

using Bytes = std::vector<std::uint8_t>;
using Words = std::vector<std::uint32_t>;

inline void put32(Bytes& v, std::size_t at, std::uint32_t x) {
    v[at] = x >> 24; v[at + 1] = x >> 16; v[at + 2] = x >> 8; v[at + 3] = x;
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

inline bool save(const char* path, const Bytes& bytes) {
    std::FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose(f) == 0 && written;
}

} // namespace dolw
