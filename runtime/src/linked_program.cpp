// Compiled into each gekko_recompile library, whose generated sources define the table.
#include "gcrt/program.hpp"

namespace gcrt {
Program linked_program() { return {gc_func_table, gc_func_count, gc_dol_hash}; }
} // namespace gcrt
