#pragma once

#include "emit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gcbe {

struct Options {
    bool virtual_time = false;
    // Hardware register accesses fault and are patched (gcbe_io_access). Off: each one is checked.
    bool io_faults = true;
    bool discovered = false;
    // Guest addresses are host addresses. Off: x28 holds the guest memory base.
    bool zero_mem = true;
    // Addresses a REL module's link rewrites, sorted. Their words are read at run time, so the translation survives a
    // new link.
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
