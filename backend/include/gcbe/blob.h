/* Translated code image. Little-endian; offsets are from the start of the file unless noted. */
#ifndef GCBE_BLOB_H
#define GCBE_BLOB_H

#include <stdint.h>

#define GCBE_MAGIC 0x45424347u /* "GCBE" */
#define GCBE_VERSION 1u
/* Bump whenever generated code changes: images from another translator are translated again. */
#define GCBE_TRANSLATOR 48u

/* ZERO_MEM: guest addresses are host addresses (gcrt::memory_zero_based). */
enum { GCBE_FLAG_VIRTUAL_TIME = 1u, GCBE_FLAG_DISCOVERED = 2u, GCBE_FLAG_ZERO_MEM = 4u };

typedef struct gcbe_header {
    uint32_t magic, version, flags, translator;
    uint64_t dol_hash;          /* FNV-1a of the DOL, the runtime's gc_dol_hash */
    uint8_t dol_sha1[20];
    uint32_t function_count, import_count, reloc_count, code_size;
    uint32_t functions_offset, imports_offset, relocs_offset, code_offset;
    uint32_t file_size;
} gcbe_header;

/* The parts of functions that lie apart follow the functions, up to imports_offset. */
typedef struct gcbe_function {
    uint32_t start, end, code_offset, code_size;
} gcbe_function;

typedef struct gcbe_reloc {
    uint32_t offset, import;
} gcbe_reloc;

/* import_count NUL-terminated symbol names, concatenated. */

#endif
