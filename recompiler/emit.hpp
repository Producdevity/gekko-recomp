#pragma once

#include "image.hpp"
#include "ppc.hpp"

#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace gcr {

struct Function {
    std::uint32_t start = 0, end = 0;
    std::string name;
    std::string hle;          // Replaced by the runtime's hle_<hle>.
    std::string wrap;         // Replaced by the runtime's wrap_<wrap>, which gets the original as a gc_func.
    bool exact = false;       // Write back every written register at calls and returns.
    std::string entry;        // hle_<entry>(c, start) runs before the function's own code.
};

struct Program {
    const Image* image = nullptr;
    std::vector<Function> functions;                  // Sorted by start.
    std::unordered_map<std::uint32_t, std::size_t> by_start;
    std::set<std::uint32_t> save_context;             // Callees with OSSaveContext semantics.
    std::vector<std::uint32_t> code_pointers;         // Sorted data words that point into text: jump tables, callbacks.
    bool check_returns = false;

    const Function* function_at(std::uint32_t start) const {
        auto it = by_start.find(start);
        return it == by_start.end() ? nullptr : &functions[it->second];
    }
};

struct EmitStats {
    std::size_t instructions = 0, invalid = 0, indirect_jumps = 0, unresolved = 0, spin_loops = 0;
};

// A loop that only rereads memory through unchanged address registers waits for an interrupt or a
// device; the runtime sleeps until the next event.
bool is_spin_loop(const Image& image, std::uint32_t target, std::uint32_t branch);

std::string emit_function(const Program&, const Function&, EmitStats&);

} // namespace gcr
