#pragma once

#include "a64_backend.hpp"
#include "discover.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gcbe {

struct Request {
    std::string dol, disc, symbols, config, out;   // without symbols, functions are found in the DOL
    std::vector<std::uint8_t> dol_bytes;   // used instead of dol/disc when not empty
    std::vector<gcr::ModuleEntry> module_entries;   // for discovery (module_entries.hpp)
    std::vector<std::uint8_t> module_key;            // gcr::module_key of the disc's modules
    Options options;
    bool exact = false;   // Function::exact for every function
    bool natives = true;  // replace the functions natives.hpp recognises
};

// The key gcbe_cache_valid compares: SHA-1 of the DOL, module_key and the contents of the symbols
// and config files. Checking it does not read the modules.
void source_sha1(const std::vector<std::uint8_t>& dol, const Request& request, std::uint8_t out[20]);

// Replaces request.out atomically.
bool translate_files(const Request& request, Stats& stats, const Progress& progress, std::string& error);

} // namespace gcbe
