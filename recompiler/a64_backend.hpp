// Translates a Program into one relocatable AArch64 code image (gcbe/blob.h).
#pragma once

#include "emit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gcbe {

struct Options {
    bool virtual_time = false;   // count loop back-edges as guest time
    // An access that reaches a hardware register faults and is patched (gcbe_io_access). Off: each access that could is
    // checked.
    bool io_faults = true;
    bool discovered = false;     // functions found in the DOL
    // Guest addresses are host addresses. Off: x28 holds the guest memory base.
    bool zero_mem = true;
    // Sorted addresses a REL module's link rewrites. Their words are read from guest memory at run time, so the
    // translation survives a new link.
    std::vector<std::uint32_t> sites;
};

struct Stats {
    std::size_t functions = 0, instructions = 0, code_bytes = 0, spilled_values = 0, invalid = 0, spin_loops = 0;
};

using Progress = std::function<void(std::size_t done, std::size_t total)>;

bool translate(const gcr::Program& program, const Options& options, std::vector<std::uint8_t>& blob, Stats& stats,
               const Progress& progress, std::string& error);

void sha1(const std::uint8_t* data, std::size_t size, std::uint8_t out[20]);

} // namespace gcbe
