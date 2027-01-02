// Loops that only wait, and the sleep in them.
#include "dol_writer.hpp"
#include "ppc_tests.hpp"
#include "spin_loop.hpp"

#include "gcrt/os_thread.hpp"
#include "gcrt/runtime.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

using namespace ppct;

extern "C" {
void hle_OSSaveContext(gc_ctx*);
void hle_OSLoadContext(gc_ctx*);
}

namespace {
constexpr W kText = 0x80003100u, kYield = kText, kStatus = kText + 8, kCounts = kText + 32, kLoop = kText + 64;
unsigned failures = 0;
void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL %s\n", what);
    ++failures;
}

W call(W at, W to) { return b(static_cast<std::int32_t>(to - at), 1); }

// The loop is the code followed by a branch back to its start while a condition holds.
bool waits(std::vector<W> loop) {
    constexpr W nonzero = 2;
    loop.push_back(bc(4, nonzero, -4 * static_cast<std::int32_t>(loop.size())));
    std::vector<W> code(16, 0);
    code[0] = li(3, 0);
    code[1] = blr;
    const std::vector<W> status = {d(37, 1, 1, -16), lwz(3, 13, 8), addi(1, 1, 16), blr};
    const std::vector<W> counts = {lwz(3, 13, 8), addi(3, 3, 1), stw(3, 13, 8), blr};
    std::copy(status.begin(), status.end(), code.begin() + 2);
    std::copy(counts.begin(), counts.end(), code.begin() + 8);
    const W branch = kLoop + 4 * static_cast<W>(loop.size()) - 4;
    code.insert(code.end(), loop.begin(), loop.end());
    gcr::Image image;
    std::string error;
    if (!image.load_dol_bytes(dolw::image(kText, code, kData, dolw::Bytes(4)), error)) return false;
    const std::vector<gcr::Native> table = {{"OSYieldThread", 2, gcr::code_hash(image, kYield, 2)}};
    return gcr::is_spin_loop(image, kLoop, branch, table);
}

void recognised_loops() {
    const W yield = call(kLoop, kYield);
    check(waits({lwz(0, 13, 8), cmpwi(0, 0, 0)}), "a loop that rereads memory waits");
    check(waits({yield, lwz(0, 13, 8), cmpwi(0, 0, 0)}), "so does one that yields");
    check(waits({yield, addi(3, 31, 0), call(kLoop + 8, kStatus), cmpwi(0, 3, 0)}),
          "or asks a function that only looks");
    check(!waits({yield, call(kLoop + 4, kCounts), cmpwi(0, 3, 0)}), "a function that writes memory does work");
    check(!waits({yield, lwz(0, 13, 8), stw(0, 13, 12), cmpwi(0, 0, 0)}), "a loop that writes memory does work");
    check(!waits({yield, addi(31, 31, -1), cmpwi(0, 31, 0)}), "a loop that counts does work");
    check(!waits({yield, lwz(31, 31, 0), cmpwi(0, 31, 0)}), "a loop that walks a list does work");
    check(!waits({call(kLoop, kStatus), cmpwi(0, 3, 0)}), "without a yield the function decides nothing");
}

constexpr W kMain = 0x80010000u, kOther = 0x80011000u;

void switch_thread(gc_ctx* c, W from, W to) {
    if (gcrt_setjmp(gc_resume_slot(c, from))) return;
    c->r[3] = from;
    hle_OSSaveContext(c);
    c->r[3] = to;
    hle_OSLoadContext(c);
}

void other_thread(gc_ctx* c) {
    for (;;) switch_thread(c, kOther, kMain);
}

// Whether the loop slept until the next event.
bool sleeps(gc_ctx* c) {
    const std::uint64_t before = gcrt::now_ns();
    gc_spin(c);
    return gcrt::now_ns() - before >= 500000;
}

void sleep_while_alone() {
    const gc_func_entry functions[] = {{kText, kText + 4, other_thread}};
    gcrt::cpu_init({functions, 1, 0});
    gcrt::virtual_time = true;
    gc_ctx* c = gcrt::current_context();
    c->mem = gc_mem;
    gcrt::write32(kOther + 0x198, kText);
    check(sleeps(c) && sleeps(c), "a waiting loop sleeps");
    switch_thread(c, kMain, kOther);
    check(!sleeps(c), "it looks again after another thread ran");
    check(sleeps(c), "and sleeps once it is alone");
}
} // namespace

int main() {
    if (!gcrt::memory_init()) return 1;
    recognised_loops();
    sleep_while_alone();
    if (failures) return 1;
    std::printf("spin loop: ok\n");
    return 0;
}
