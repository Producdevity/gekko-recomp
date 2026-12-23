#pragma once

#include "gcrt/recomp.h"

#include <cstdint>
#include <pthread.h>
#include <string>

namespace gcrt {

// Samples the calling thread's recompiled call stack.
void sampler_start(unsigned hz);
// The same for another thread of this process.
void sampler_start_thread(pthread_t thread, unsigned hz);
void sampler_report(unsigned top);
void sampler_reset();
// Names translated code, which has no symbols.
void sampler_add_functions(const gc_func_entry* functions, unsigned count);
// One line per sample for offline symbolization: "module+offset" for the PC, LR and callers, the guest
// thread, and the CPU time since the previous sample.
void sampler_dump(const std::string& path);
// The start of the recompiled guest function containing a host code address, or 0.
std::uint32_t guest_function(void* address);
void install_fault_handler();
// Gets a fault's ucontext_t first; true when it resolved the fault and the instruction can run again.
extern bool (*access_fault)(void* context);
void log_guest_stack(const char* why);
// Reports a device write into the watched range (gc_watch_lo, gc_watch_hi).
void watch_dma(const char* what, std::uint32_t physical, std::uint32_t size);

} // namespace gcrt
