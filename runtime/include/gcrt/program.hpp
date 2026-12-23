// Guest code: compiled into the executable (linked_program) or translated on the device (gcbe_load).
#pragma once

#include "gcrt/recomp.h"

#include <cstdint>

namespace gcrt {

struct Program {
    const gc_func_entry* functions = nullptr;
    unsigned count = 0;
    std::uint64_t dol_hash = 0;   // FNV-1a of the DOL the code was made from
};

// The table gekko_recompile compiled into this executable.
Program linked_program();

} // namespace gcrt
