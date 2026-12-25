// Addresses in main.dol that the disc's REL modules (*.rel, or *.rel.LZ in LZ10 or LZ11) reach through their
// relocations against module 0.
#pragma once

#include "discover.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace starlet::disc {
class GameVolume;
}

namespace gcr {

// Larger module files, and LZ data that claims to unpack to more, are skipped.
constexpr std::size_t kMaxModuleBytes = 32u << 20;

struct ModuleFile {
    std::string path;
    std::uint64_t offset = 0;
    std::uint32_t length = 0;
    bool packed = false;   // *.rel.LZ
};

// Reads only the disc's file table.
std::vector<ModuleFile> module_files(starlet::disc::GameVolume& volume);
// Paths, offsets and lengths as bytes, for the translation cache's key.
std::vector<std::uint8_t> module_key(const std::vector<ModuleFile>& files);

// Sorted, without repeats. Unreadable files and files that are not RELs are reported on stderr and skipped.
std::vector<ModuleEntry> module_entries(starlet::disc::GameVolume& volume, const std::vector<ModuleFile>& files);
std::vector<ModuleEntry> module_entries(starlet::disc::GameVolume& volume);

// R_PPC_REL24 targets are calls, ADDR32 and ADDR16 targets pointers. False when it is not a REL.
bool rel_module_entries(const std::uint8_t* rel, std::size_t size, std::vector<ModuleEntry>& out);

// First byte 0x10 or 0x11, then the 24-bit size. False when the data is malformed or claims more than kMaxModuleBytes
// or than `size` bytes can hold.
bool lz_decompress(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out);

} // namespace gcr
