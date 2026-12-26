#pragma once

#include "gcrt/recomp.h"

#include <cstdint>

namespace gcrt {

struct Program {
    const gc_func_entry* functions = nullptr;
    unsigned count = 0;
    std::uint64_t dol_hash = 0;
};

Program linked_program();

} // namespace gcrt
