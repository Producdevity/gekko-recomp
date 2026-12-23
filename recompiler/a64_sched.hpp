// Instruction scheduling of emitted A64 code for the in-order, dual-issue Cortex-A53.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace a64 {

enum RefKind : std::uint8_t {
    kHostRef = 1,      // through the host address of a guest base
    kUnknownRef = 2,   // unchecked, might be a hardware register: kept in order
};

// Reorders code[0, end) within basic blocks and returns each instruction's new position.
// leader[k]: branches or entries reach k. target[k]: where the branch at k goes, -1 when outside
// the function. refs[k]: RefKind bits of the guest access at k. Branches and instructions the
// pass does not decode keep their positions.
std::vector<std::uint32_t> schedule_a53(std::vector<std::uint32_t>& code, std::size_t end, const std::vector<bool>& leader,
                                        const std::vector<int>& target, const std::vector<std::uint8_t>& refs,
                                        bool zero_mem = false);

// Folds copies into their producers and shares repeated guest address computations within
// straight-line code. Returns the new position of each instruction, and of the end.
std::vector<std::uint32_t> compact_a53(std::vector<std::uint32_t>& code, const std::vector<bool>& leader,
                                       const std::vector<int>& target, bool zero_mem = false);

} // namespace a64
