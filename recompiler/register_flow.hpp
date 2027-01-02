#pragma once

#include "emit.hpp"
#include "image.hpp"

#include <cstdint>
#include <vector>

namespace gcr {

// The functions that hand values to each other in r14-r31 or f14-f31, as hand-written assembly does. The calling
// convention keeps those registers for the caller, so translated calls and returns leave them out.
// Includes the compiler's shared restore code that these functions and those already marked exact call.
std::vector<std::uint32_t> register_passing_functions(const Image& image, const std::vector<Function>& functions);

} // namespace gcr
