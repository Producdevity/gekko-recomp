// Compares the linked C code with IMAGE from gcbe: registers, memory and the write-gather pipe.
// Usage: gc-gcbe-fuzz IMAGE SEED [STATES]
#include "gcbe_fuzz.hpp"

#include "gcbe/loader.h"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace {

std::mt19937_64 rng(20261110);

// Fused operations on these often land next to the midpoint of two singles.
double midpoint_value() {
    static const double values[] = {1.5,      -1.5,           0x1.000002p0,   -0x1.000002p0,       0x1p-55,
                                    -0x1p-55, 0x1.000002p-75, 0x1.fffffcp-76, 0x1p-127 + 0x1p-149, 0.0};
    return values[rng() % (sizeof values / sizeof values[0])];
}
double fp_value() {
    static const std::uint64_t specials[] = {
        0x0000000000000000ull, 0x8000000000000000ull, 0x3FF0000000000000ull, 0xBFF0000000000000ull,
        0x7FF0000000000000ull, 0xFFF0000000000000ull, 0x7FF8000000000000ull, 0xFFF8000000000001ull,
        0x7FF0000000000001ull, 0x0000000000000001ull, 0x47EFFFFFE0000000ull, 0x3FE0000000000000ull,
        0x41DFFFFFFFC00000ull, 0xC1E0000000000000ull, 0x41E0000000000000ull, 0x380FFFFFFFFFFFFFull,
    };
    std::uint64_t bits;
    switch (rng() % 6) {
    case 0: bits = specials[rng() % (sizeof specials / sizeof specials[0])]; break;
    case 1: {
        double d = static_cast<double>(static_cast<int>(rng() % 64) - 32);
        std::memcpy(&bits, &d, 8);
        break;
    }
    case 2: {
        std::uint32_t f = static_cast<std::uint32_t>(rng());
        float x;
        std::memcpy(&x, &f, 4);
        double d = x;
        std::memcpy(&bits, &d, 8);
        break;
    }
    case 3: {
        double d = static_cast<double>(static_cast<float>((rng() % 2000000) / 1000.0 - 1000.0));
        std::memcpy(&bits, &d, 8);
        break;
    }
    default: bits = rng(); break;
    }
    double d;
    std::memcpy(&d, &bits, 8);
    return d;
}

std::uint32_t int_value() {
    switch (rng() % 5) {
    case 0: return static_cast<std::uint32_t>(rng() % 64);
    case 1: {
        static const std::uint32_t s[] = {0, 1, 0xFFFFFFFFu, 0x80000000u, 0x7FFFFFFFu, 0xFFFF, 0x10000, 31, 32, 33, 63};
        return s[rng() % 11];
    }
    default: return static_cast<std::uint32_t>(rng());
    }
}

std::uint32_t gqr_value() {
    static const std::uint32_t types[] = {0, 4, 5, 6, 7};
    std::uint32_t ld = types[rng() % 5], st = types[rng() % 5];
    return (static_cast<std::uint32_t>(rng() % 64) << 24) | (ld << 16) | (static_cast<std::uint32_t>(rng() % 64) << 8) |
           st;
}

struct Region {
    std::uint32_t at, size;
};
const Region kRegions[] = {{gcbef::kData, 0x10000}, {gcbef::kStackLow, 0x1100}};

void randomize_memory() {
    static const std::uint32_t fspecials[] = {
        0x00000000u, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x3F000000u, 0x3FC00000u,
        0x3F800001u, 0xC0200000u, 0x1E3CE508u, 0x60AD78ECu, 0x00000001u, 0x00400000u,
        0x007FFFFFu, 0x00800000u, 0x80000001u, 0x7F7FFFFFu, 0x4F000000u, 0xCF000000u,
    };
    auto put_be32 = [](std::uint8_t* p, std::uint32_t x) {
        p[0] = static_cast<std::uint8_t>(x >> 24);
        p[1] = static_cast<std::uint8_t>(x >> 16);
        p[2] = static_cast<std::uint8_t>(x >> 8);
        p[3] = static_cast<std::uint8_t>(x);
    };
    for (auto& r : kRegions)
        for (std::uint32_t o = 0; o < r.size; o += 8) {
            std::uint64_t mode = rng() % 5;
            if (mode == 0) {
                std::uint64_t v = 0;
                std::memcpy(gcrt::host(r.at + o), &v, 8);
            } else if (mode == 1) {
                put_be32(gcrt::host(r.at + o), fspecials[rng() % (sizeof fspecials / sizeof fspecials[0])]);
                put_be32(gcrt::host(r.at + o + 4), fspecials[rng() % (sizeof fspecials / sizeof fspecials[0])]);
            } else {
                std::uint64_t v = rng();
                std::memcpy(gcrt::host(r.at + o), &v, 8);
            }
        }
}

std::vector<std::uint8_t> snapshot() {
    std::vector<std::uint8_t> s;
    for (auto& r : kRegions) s.insert(s.end(), gcrt::host(r.at), gcrt::host(r.at) + r.size);
    return s;
}

void restore(const std::vector<std::uint8_t>& s) {
    std::size_t o = 0;
    for (auto& r : kRegions) {
        std::memcpy(gcrt::host(r.at), s.data() + o, r.size);
        o += r.size;
    }
}

// NaN sign and payload depend on how the C compiler folded the expression (fma(1.0, c, -b) may become c - b).
bool is_nan64(std::uint64_t v) {
    return (v & 0x7FF0000000000000ull) == 0x7FF0000000000000ull && (v & 0xFFFFFFFFFFFFFull);
}
bool is_nan32(std::uint32_t v) { return (v & 0x7F800000u) == 0x7F800000u && (v & 0x7FFFFFu); }
bool same_fp(double x, double y) {
    std::uint64_t a = gc_d2u(x), b = gc_d2u(y);
    return a == b || (is_nan64(a) && is_nan64(b));
}
void default_nans(bool on) {
#if defined(__aarch64__)
    std::uint64_t fpcr;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    fpcr = on ? fpcr | (1u << 25) : fpcr & ~std::uint64_t{1u << 25};
    __asm__ volatile("msr fpcr, %0" : : "r"(fpcr));
#else
    (void)on;
#endif
}

// The C code stores every volatile value at its calls, the backend only those that something may read.
void contract_view(gc_ctx& backend, const gc_ctx& c) {
#ifndef GCBE_FUZZ_EXACT
    backend.r[0] = c.r[0];
    for (unsigned n = 5; n <= 12; ++n) backend.r[n] = c.r[n];
    for (unsigned n = 0; n <= 13; ++n) {
        if (n == 1 || n == 2) continue;
        backend.f[n] = c.f[n];
        backend.ps1[n] = c.ps1[n];
    }
    for (unsigned n = 0; n < 32; ++n)
        if (n < 8 || n >= 20) backend.cr[n] = c.cr[n];
    backend.lr = c.lr;
    backend.ctr = c.ctr;
    backend.ca = c.ca;
#else
    (void)backend;
    (void)c;
#endif
}

bool same_ctx(const gc_ctx& a, const gc_ctx& b) {
    gc_ctx x = a, y = b;
    contract_view(y, x);
    for (unsigned n = 0; n < 32; ++n) {
        if (same_fp(x.f[n], y.f[n])) y.f[n] = x.f[n];
        if (same_fp(x.ps1[n], y.ps1[n])) y.ps1[n] = x.ps1[n];
    }
    return std::memcmp(&x, &y, sizeof x) == 0;
}
bool same_memory(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, std::size_t& mismatch) {
    for (std::size_t o = 0; o + 8 <= a.size(); o += 4) {
        if (!std::memcmp(&a[o], &b[o], 4)) continue;
        auto be32 = [](const std::uint8_t* p) {
            return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
        };
        std::uint32_t x = be32(&a[o]), y = be32(&b[o]);
        if (is_nan32(x) && is_nan32(y)) continue;
        auto nan64_at = [&](const std::vector<std::uint8_t>& m, std::size_t at) {
            return is_nan64((std::uint64_t(be32(&m[at])) << 32) | be32(&m[at + 4]));
        };
        if (nan64_at(a, o) && nan64_at(b, o)) {
            o += 4;
            continue;
        }
        if (o >= 4 && nan64_at(a, o - 4) && nan64_at(b, o - 4)) continue;
        mismatch = o;
        return false;
    }
    return true;
}

struct Pipe final : gcrt::GatherPipe {
    std::vector<std::uint8_t> bytes;
    void burst(const std::uint8_t* b, std::size_t count) override { bytes.insert(bytes.end(), b, b + count * 32); }
    void set_cpu_fifo(std::uint32_t, std::uint32_t, std::uint32_t) override {}
    std::uint32_t write_pointer() override { return 0; }
    std::vector<std::uint8_t> take() {
        bytes.insert(bytes.end(), gc_gp.bytes, gc_gp.bytes + gc_gp.fill);
        gc_gp.fill = 0;
        return std::move(bytes);
    }
} pipe;

bool same_pipe(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
    if (a.size() != b.size()) return false;
    auto nan_at = [](const std::vector<std::uint8_t>& m, std::size_t at, std::size_t size) {
        if (at + size > m.size()) return false;
        std::uint64_t v = 0;
        for (std::size_t n = 0; n < size; ++n) v = v << 8 | m[at + n];
        return size == 8 ? is_nan64(v) : is_nan32(static_cast<std::uint32_t>(v));
    };
    for (std::size_t o = 0; o < a.size(); ++o) {
        if (a[o] == b[o]) continue;
        bool nan = false;
        for (std::size_t size : {4, 8})
            for (std::size_t back = 0; back < size && back <= o; ++back)
                nan |= nan_at(a, o - back, size) && nan_at(b, o - back, size);
        if (!nan) return false;
    }
    return true;
}

void report(const gc_ctx& a, const gc_ctx& backend) {
    gc_ctx b = backend;
    contract_view(b, a);
    for (unsigned n = 0; n < 32; ++n)
        if (a.r[n] != b.r[n]) std::printf("    r%u: c %08x backend %08x\n", n, a.r[n], b.r[n]);
    for (unsigned n = 0; n < 32; ++n)
        if (std::memcmp(&a.f[n], &b.f[n], 8))
            std::printf("    f%u: c %016llx backend %016llx\n", n, (unsigned long long)gc_d2u(a.f[n]),
                        (unsigned long long)gc_d2u(b.f[n]));
    for (unsigned n = 0; n < 32; ++n)
        if (std::memcmp(&a.ps1[n], &b.ps1[n], 8))
            std::printf("    ps1_%u: c %016llx backend %016llx\n", n, (unsigned long long)gc_d2u(a.ps1[n]),
                        (unsigned long long)gc_d2u(b.ps1[n]));
    for (unsigned n = 0; n < 32; ++n)
        if (a.cr[n] != b.cr[n]) std::printf("    cr bit %u: c %u backend %u\n", n, a.cr[n], b.cr[n]);
    if (a.lr != b.lr) std::printf("    lr: c %08x backend %08x\n", a.lr, b.lr);
    if (a.ctr != b.ctr) std::printf("    ctr: c %08x backend %08x\n", a.ctr, b.ctr);
    if (a.ca != b.ca || a.so != b.so || a.ov != b.ov || a.bc != b.bc)
        std::printf("    xer: c ca %u so %u ov %u bc %u, backend ca %u so %u ov %u bc %u\n", a.ca, a.so, a.ov, a.bc,
                    b.ca, b.so, b.ov, b.bc);
    if (a.fpscr != b.fpscr) std::printf("    fpscr: c %08x backend %08x\n", a.fpscr, b.fpscr);
    for (unsigned n = 0; n < 8; ++n)
        if (a.gqr[n] != b.gqr[n]) std::printf("    gqr%u: c %08x backend %08x\n", n, a.gqr[n], b.gqr[n]);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s IMAGE SEED [STATES]\n", argv[0]);
        return 2;
    }
    unsigned states = argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 8;
    if (!gcrt::memory_init()) return 1;
    gcrt::cpu_init(gcrt::linked_program());
    auto fns = gcbef::program(static_cast<std::uint32_t>(std::strtoul(argv[2], nullptr, 0)));
    char error[256];
    gcbe_program* p = gcbe_load(argv[1], error, sizeof error);
    if (!p) {
        std::fprintf(stderr, "%s\n", error);
        return 1;
    }
    std::map<std::uint32_t, gc_func> c_funcs, b_funcs;
    for (unsigned i = 0; i < gc_func_count; ++i) c_funcs[gc_func_table[i].start] = gc_func_table[i].func;
    for (unsigned i = 0; i < gcbe_function_count(p); ++i)
        b_funcs[gcbe_functions(p)[i].start] = gcbe_functions(p)[i].func;
    gcrt::set_gather_pipe(&pipe);
    unsigned failures = 0, runs = 0, undecided = 0;
    std::size_t piped = 0;
    // GCBE_FUZZ_ONLY=N[:S] runs one function (and state).
    long only = -1, only_state = -1;
    if (const char* o = std::getenv("GCBE_FUZZ_ONLY")) {
        only = std::strtol(o, nullptr, 0);
        if (const char* colon = std::strchr(o, ':')) only_state = std::strtol(colon + 1, nullptr, 0);
    }
    for (std::size_t n = 0; n < fns.size(); ++n) {
        gc_func cf = c_funcs[fns[n].address], bf = b_funcs[fns[n].address];
        if (!cf || !bf) {
            std::printf("function %zu (%08x) missing\n", n, fns[n].address);
            return 1;
        }
        if (fns[n].helper) continue;
        for (unsigned s = 0; s < states; ++s) {
            gc_ctx init{};
            init.mem = gc_mem;
            for (unsigned r = 0; r < 32; ++r) init.r[r] = int_value();
            init.r[1] = gcbef::kStack;
            init.r[10] = gcbef::kData + 0x1000;
            init.r[11] = static_cast<std::uint32_t>(rng() % 0x40) * 4;
            for (unsigned r = 0; r < 32; ++r) {
                init.f[r] = s % 4 == 3 ? midpoint_value() : fp_value();
                init.ps1[r] = s % 4 == 3 ? midpoint_value() : rng() % 4 ? fp_value() : init.f[r];
                init.cr[r] = rng() & 1;
            }
            init.lr = int_value();
            init.ctr = int_value();
            init.ca = rng() & 1;
            init.so = rng() & 1;
            init.ov = rng() & 1;
            init.bc = rng() & 0x7F;
            init.fpscr = static_cast<std::uint32_t>(rng());
            for (unsigned g = 1; g < 8; ++g) init.gqr[g] = gqr_value(); // GQR0 stays zero (EABI)
            if (s & 1)
                for (unsigned g = 2; g < 6; ++g) init.gqr[g] = (g + 2) * 0x10001u;
            randomize_memory();
            if (only >= 0 && (static_cast<long>(n) != only || (only_state >= 0 && static_cast<long>(s) != only_state)))
                continue;
            if (only >= 0) {
                std::printf("state %u:\n", s);
                for (unsigned r = 0; r < 32; ++r)
                    std::printf("  r%u %08x f%u %016llx ps1_%u %016llx cr%u %u\n", r, init.r[r], r,
                                (unsigned long long)gc_d2u(init.f[r]), r, (unsigned long long)gc_d2u(init.ps1[r]), r,
                                init.cr[r]);
                std::printf("  lr %08x ctr %08x ca %u so %u ov %u fpscr %08x\n", init.lr, init.ctr, init.ca, init.so,
                            init.ov, init.fpscr);
                for (unsigned g = 0; g < 8; ++g) std::printf("  gqr%u %08x\n", g, init.gqr[g]);
            }
            auto before = snapshot();
            gc_ctx a = init, b = init;
            std::vector<std::uint8_t> pipe_c, pipe_b;
            auto run_c = [&](gc_ctx& c) {
                restore(before);
                cf(&c);
                pipe_c = pipe.take();
                return snapshot();
            };
            auto run_backend = [&](gc_ctx& c) {
                restore(before);
                if (!fns[n].leaf) gcrt::register_functions(gcbe_functions(p), gcbe_function_count(p));
                bf(&c);
                if (!fns[n].leaf) gcrt::register_functions(gc_func_table, gc_func_count);
                pipe_b = pipe.take();
                return snapshot();
            };
            const auto mem_c = run_c(a), mem_b = run_backend(b);
            const auto piped_c = pipe_c, piped_b = pipe_b;
            piped += pipe_c.size();
            ++runs;
            std::size_t o = 0;
            bool ctx_ok = same_ctx(a, b), mem_ok = same_memory(mem_c, mem_b, o);
            const bool pipe_ok = same_pipe(pipe_c, pipe_b);
            if (ctx_ok && mem_ok && pipe_ok) continue;
            // A NaN's bits depend on the operand order and may have reached other values. If so, a path differs from
            // itself with default NaNs.
            gc_ctx c = init, d = init;
            default_nans(true);
            const auto nan_c = run_c(c), nan_b = run_backend(d);
            default_nans(false);
            if (!same_ctx(a, c) || !same_ctx(b, d) || !same_memory(mem_c, nan_c, o) || !same_memory(mem_b, nan_b, o) ||
                !same_pipe(piped_c, pipe_c) || !same_pipe(piped_b, pipe_b)) {
                ++undecided;
                continue;
            }
            same_memory(mem_c, mem_b, o);
            if (++failures <= 12) {
                std::printf("MISMATCH function %zu at %08x, state %u%s%s\n", n, fns[n].address, s,
                            mem_ok ? "" : " (memory)", pipe_ok ? "" : " (pipe)");
                report(a, b);
                if (!mem_ok) {
                    std::uint32_t at =
                        o < kRegions[0].size ? kRegions[0].at + o : kRegions[1].at + (o - kRegions[0].size);
                    std::printf("    mem %08x: c %02x%02x%02x%02x backend %02x%02x%02x%02x\n", at, mem_c[o],
                                mem_c[o + 1], mem_c[o + 2], mem_c[o + 3], mem_b[o], mem_b[o + 1], mem_b[o + 2],
                                mem_b[o + 3]);
                }
            }
        }
    }
    std::printf("%u runs over %zu functions, %zu bytes piped, %u mismatches, %u undecided (%s)\n", runs, fns.size(),
                piped, failures, undecided, gcrt::memory_zero_based() ? "zero-based" : "base-register");
    return failures ? 1 : 0;
}
