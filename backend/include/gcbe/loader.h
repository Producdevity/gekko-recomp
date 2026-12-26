#ifndef GCBE_LOADER_H
#define GCBE_LOADER_H

#include <stddef.h>
#include <stdint.h>

#include "gcrt/recomp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gcbe_program gcbe_program;

/* hle_ and wrap_ replacements are looked up in the executable: link it with exported symbols. */
gcbe_program* gcbe_load(const char* path, char* error, size_t error_size);
unsigned gcbe_function_count(const gcbe_program*);
const gc_func_entry* gcbe_functions(const gcbe_program*);
/* Code of functions that lies apart from their entry point, for sampler_add_functions. */
unsigned gcbe_part_count(const gcbe_program*);
const gc_func_entry* gcbe_parts(const gcbe_program*);
uint64_t gcbe_dol_hash(const gcbe_program*);
uint32_t gcbe_flags(const gcbe_program*);
void gcbe_dol_sha1(const gcbe_program*, uint8_t out[20]);
/* The key is gcbe::source_sha1, or gcbe::sha1 of a REL module's DOL image. */
int gcbe_cache_valid(const char* path, const uint8_t dol_sha1[20], uint32_t flags);
/* Writes /tmp/perf-PID.map. */
void gcbe_write_perf_map(const gcbe_program*);

#ifdef __cplusplus
}
#endif

#endif
