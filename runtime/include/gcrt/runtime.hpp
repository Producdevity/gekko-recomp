#pragma once

#include "gcrt/program.hpp"
#include "gcrt/recomp.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>

namespace gcrt {

constexpr std::uint32_t kRamSize = 24u * 1024 * 1024;
constexpr std::uint32_t kAramSize = 16u * 1024 * 1024;
// Wii: mapped at 0x90000000 (cached) and 0xD0000000 (uncached).
constexpr std::uint32_t kMem2Size = 64u * 1024 * 1024;
constexpr std::uint32_t kMem2Physical = 0x10000000u;

// Set at boot from the disc header, before memory_init.
enum class Console : std::uint8_t { GameCube, Wii };
extern Console console;
inline bool wii() { return console == Console::Wii; }

// Reserves the guest address space once, at host address 0 if that range is free and GCRT_NO_ZERO_MEM is
// unset. Translated code depends on which.
bool memory_reserve();
bool memory_zero_based();
bool memory_init();
bool memory_ready();
// A generation number for a range of MEM1 or MEM2: an unchanged nonzero result promises unchanged bytes.
// A query write-protects the pages, so the next write to each faults once. Zero before ram_tracking_enable,
// out of range, or with pages left untracked.
void ram_tracking_enable();
std::uint64_t ram_range_generation(std::uint32_t physical, std::uint32_t size);
// Call before a system call writes guest RAM: a write-protected page would fail it.
void ram_will_write(std::uint32_t physical, std::uint32_t size);
std::uint64_t ram_tracking_faults();
inline std::uint8_t* host(std::uint32_t virtual_address) { return gc_ptr(gc_mem, virtual_address); }
// MEM1 at 0x00000000, Wii MEM2 at 0x10000000.
inline std::uint8_t* phys(std::uint32_t physical) {
    if (wii() && (physical & kMem2Physical)) return host(0x90000000u + (physical & (kMem2Size - 1)));
    return host(0x80000000u + (physical & 0x01FFFFFFu));
}
inline bool phys_ok(std::uint32_t physical, std::uint32_t size) {
    physical &= 0x3FFFFFFFu;
    if (wii() && physical >= kMem2Physical) {
        physical -= kMem2Physical;
        return physical < kMem2Size && size <= kMem2Size - physical;
    }
    return physical < kRamSize && size <= kRamSize - physical;
}
inline std::uint32_t read32(std::uint32_t va) { return gc_ld32(gc_mem, va); }
inline std::uint32_t read16(std::uint32_t va) { return gc_ld16(gc_mem, va); }
inline std::uint32_t read8(std::uint32_t va) { return gc_ld8(gc_mem, va); }
inline void write32(std::uint32_t va, std::uint32_t v) { gc_st32(gc_mem, va, v); }
inline void write16(std::uint32_t va, std::uint32_t v) { gc_st16(gc_mem, va, v); }
inline void write8(std::uint32_t va, std::uint32_t v) { gc_st8(gc_mem, va, v); }
std::uint8_t* aram();

[[noreturn]] void fatal(const char* format, ...);
void log(const char* format, ...);
extern int verbosity;

std::uint64_t now_ns();
// Guest time counted in loop back-edges, for deterministic runs (GCRT_VIRTUAL_TIME).
extern bool virtual_time;
void advance_virtual_time(std::uint64_t to_ns);
void set_virtual_deadline(std::uint64_t when_ns);
std::uint64_t timebase();
void set_timebase(std::uint64_t);
std::uint64_t ns_to_ticks(std::uint64_t);
std::uint64_t ticks_to_ns(std::uint64_t);
// fn runs on the guest thread, at a safepoint at or after the given time.
using EventId = std::uint64_t;
EventId schedule_at(std::uint64_t when_ns, std::function<void()> fn);
EventId schedule_in(std::uint64_t delay_ns, std::function<void()> fn);
void cancel(EventId);
// Guest thread; true if any ran.
bool run_due_events();
// Blocks the guest until the next event or a wakeup, at most max_ns.
void wait_for_event(std::uint64_t max_ns);
// Any thread.
void wake_guest();
// The calling thread's longest wait on host work since the last take_longest_stall.
struct Stall {
    const char* what = nullptr;
    std::uint64_t ns = 0;
};
void note_stall(const char* what, std::uint64_t ns);
Stall take_longest_stall();
// A register that changes with time was read: the spin loop has to keep polling instead of sleeping.
void note_time_poll();
void events_start();
void events_stop();

constexpr std::uint32_t MSR_EE = 0x8000, MSR_FP = 0x2000;
void cpu_init(const Program&);
gc_func lookup(std::uint32_t address);
// Functions in MEM1 added after cpu_init (REL modules), until their module is unlinked.
void register_functions(const gc_func_entry* functions, unsigned count);
void unregister_functions(std::uint32_t start, std::uint32_t end);
// Runs on the guest thread after the game's OSLink or OSUnlink.
void set_module_sync(std::function<void()>);
std::uint32_t& spr(std::uint32_t n);
bool decrementer_pending();
// Any thread: sets gc_attn and the running context's copy of it (gc_ctx::attn).
void raise_attention();
// Guest thread: the context that raise_attention marks.
void set_attention_context(gc_ctx*);
void clear_decrementer();

// Interrupt causes, as PI INTSR bits.
enum : std::uint32_t {
    PI_ERROR = 0x1,
    PI_RSW = 0x2,
    PI_DI = 0x4,
    PI_SI = 0x8,
    PI_EXI = 0x10,
    PI_AI = 0x20,
    PI_DSP = 0x40,
    PI_MEM = 0x80,
    PI_VI = 0x100,
    PI_PE_TOKEN = 0x200,
    PI_PE_FINISH = 0x400,
    PI_CP = 0x800,
    PI_DEBUG = 0x1000,
    PI_HSP = 0x2000,
    PI_HOLLYWOOD = 0x4000,
};
// Devices call this when their interrupt output may have changed.
void interrupts_changed();
// deliver_pending polls the devices only while this is set.
extern std::atomic<bool> interrupt_check;
std::uint32_t pi_cause();
std::uint32_t pi_mask();

gc_ctx* current_context();
std::uint64_t fiber_count();
// False on the thread's own stack.
bool fiber_stack_range(std::uintptr_t& low, std::uintptr_t& high);
// Real time with no runnable guest thread, and the part of it with GX commands still to process.
struct IdleTime {
    std::uint64_t total_ns, gx_busy_ns;
};
IdleTime idle_time();

struct Device {
    virtual ~Device() = default;
    virtual std::uint32_t read16(std::uint32_t offset) {
        (void)offset;
        return 0;
    }
    virtual std::uint32_t read32(std::uint32_t offset) { return (read16(offset) << 16) | read16(offset + 2); }
    virtual void write16(std::uint32_t offset, std::uint32_t value) {
        (void)offset;
        (void)value;
    }
    virtual void write32(std::uint32_t offset, std::uint32_t value) {
        write16(offset, value >> 16);
        write16(offset + 2, value & 0xFFFF);
    }
    virtual std::uint32_t irq() { return 0; } // PI cause bits
    virtual const char* name() const = 0;
};
void register_device(std::uint32_t base, std::uint32_t size, Device*);
// Wii: 0xCD000000, offsets 0x0000-0x7FFF except the legacy 0x6000 block.
void register_hollywood(Device*);

} // namespace gcrt
