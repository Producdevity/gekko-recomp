#pragma once

#include "natives.hpp"

#include <cstdint>
#include <vector>

namespace gcr {

// Whether the loop from target to branch only waits for memory to change, perhaps calling OSYieldThread in between. The
// runtime sleeps in it until the next event.
bool is_spin_loop(const Image& image, std::uint32_t target, std::uint32_t branch,
                  const std::vector<Native>& table = natives());

} // namespace gcr
