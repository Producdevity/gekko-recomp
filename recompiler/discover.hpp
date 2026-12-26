#pragma once

#include "image.hpp"

#include <cstdint>
#include <vector>

namespace gcr {

enum class Found : std::uint8_t {
    entry,
    call,
    tail,
    pointer,    // data word pointing into text (vtables, callback tables)
    code_ref,   // lis/addi or lis/ori pair in code pointing into text
    gap,        // code after a function's end that nothing reaches
};
const char* found_name(Found);

struct Discovered {
    std::uint32_t start = 0, end = 0;
    Found found = Found::entry;
};

struct DiscoveryStats {
    unsigned rounds = 0;
    unsigned jump_tables = 0;
    unsigned unresolved_jumps = 0;
    unsigned rejected = 0;
    unsigned demoted = 0;
};

// Functions that only modules call leave no trace in the DOL.
struct ModuleEntry {
    std::uint32_t address = 0;
    bool call = false;
};

std::vector<Discovered> discover_functions(const Image&, DiscoveryStats* stats = nullptr,
                                           const std::vector<ModuleEntry>& module_entries = {});

// Entries of the EABI save and restore helpers (_savegpr_N, _restfpr_N).
struct Entry {
    std::uint32_t address = 0, end = 0;
};
std::vector<Entry> register_save_entries(const Image&);

std::vector<FunctionSymbol> discovered_symbols(const std::vector<Discovered>&);

} // namespace gcr
