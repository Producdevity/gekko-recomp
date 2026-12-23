#pragma once

#include "emit.hpp"
#include "image.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gcr {

struct ProgramOptions {
    bool check_returns = false;
    bool exact = false;
    bool natives = true;   // replace the functions natives.hpp recognises
};

bool build_program(const Image& image, const std::vector<FunctionSymbol>& symbols, const Config& config,
                   const ProgramOptions& options, Program& program, std::string& error);

std::uint64_t fnv1a(const std::vector<std::uint8_t>& bytes);

} // namespace gcr
