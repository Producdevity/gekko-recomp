#pragma once

#include "a64_backend.hpp"
#include "discover.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gcbe {

struct Request {
    std::string dol, disc, symbols, config, out;   // without symbols, functions are found in the DOL
    // From tools/layout.py: "dol HASH", then "START [FROM-TO]..." for each function, in hexadecimal.
    std::string layout;
    // Gets the reason when the game cannot be translated with that file, and is then translated without it. Unset: an error.
    std::function<void(const std::string&)> bad_layout;
    std::vector<std::uint8_t> dol_bytes;
    std::vector<gcr::ModuleEntry> module_entries;
    std::vector<std::uint8_t> module_key;
    Options options;
    bool exact = false;
    bool natives = true;
};

// The key gcbe_cache_valid compares: SHA-1 of the DOL, module_key and the contents of the symbols, config and layout files.
void source_sha1(const std::vector<std::uint8_t>& dol, const Request& request, std::uint8_t out[20]);

bool translate_files(const Request& request, Stats& stats, const Progress& progress, std::string& error);

} // namespace gcbe
