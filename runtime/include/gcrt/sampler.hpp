#pragma once

#include "gcrt/recomp.h"

#include <cstdint>
#include <pthread.h>
#include <string>

namespace gcrt {

void sampler_start(unsigned hz);
void sampler_start_thread(pthread_t thread, unsigned hz);
void sampler_report(unsigned top);
void sampler_reset();
void sampler_add_functions(const gc_func_entry* functions, unsigned count);
// One line per sample: "module+offset" for the PC, LR and callers, the guest thread, and the CPU time since the
// previous one.
void sampler_dump(const std::string& path);
std::uint32_t guest_function(void* address);
void install_fault_handler();
// Gets a fault's ucontext_t first; true when it resolved the fault and the instruction can run again.
extern bool (*access_fault)(void* context);
void log_guest_stack(const char* why);
void watch_dma(const char* what, std::uint32_t physical, std::uint32_t size);

} // namespace gcrt
