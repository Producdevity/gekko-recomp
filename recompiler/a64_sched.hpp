#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace a64 {

enum RefKind : std::uint8_t {
    kHostRef = 1,      // through the host address of a guest base
    kUnknownRef = 2,   // might be a hardware register: kept in order
};

// Reorders code[0, end) within basic blocks and returns each instruction's new position. leader[k]: branches or entries
// reach k. target[k]: where the branch at k goes, -1 when outside the function. refs[k]: RefKind bits.
std::vector<std::uint32_t> schedule_a53(std::vector<std::uint32_t>& code, std::size_t end, const std::vector<bool>& leader,
                                        const std::vector<int>& target, const std::vector<std::uint8_t>& refs,
                                        bool zero_mem = false);

// Folds copies into their producers and shares repeated guest address computations. Returns the new position of each
// instruction, and of the end.
std::vector<std::uint32_t> compact_a53(std::vector<std::uint32_t>& code, const std::vector<bool>& leader,
                                       const std::vector<int>& target, bool zero_mem = false);

} // namespace a64
