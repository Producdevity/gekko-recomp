// Which functions write back every register, because they pass values in preserved ones.
#include "dol_writer.hpp"
#include "ppc_tests.hpp"
#include "program.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace ppct;

namespace {
constexpr W kText = 0x80003100u;
unsigned failures = 0;

W call(int words) { return b(4 * words, 1); }
W save(W reg, std::int32_t at) { return stw(reg, 1, at); }
W restore(W reg, std::int32_t at) { return lwz(reg, 1, at); }
const W enter = d(37, 1, 1, -32), leave = addi(1, 1, 32);

// Names the functions that do, as their indices.
std::string exact(const std::vector<std::vector<W>>& functions, const gcr::Config& config = {}) {
    std::vector<W> code;
    std::vector<gcr::FunctionSymbol> symbols;
    for (const auto& function : functions) {
        symbols.push_back({kText + 4 * static_cast<W>(code.size()), 4 * static_cast<W>(function.size()), ""});
        code.insert(code.end(), function.begin(), function.end());
    }
    gcr::Image image;
    gcr::Program program;
    std::string error, found;
    if (!image.load_dol_bytes(dolw::image(kText, code, kData, dolw::Bytes(4)), error) ||
        !gcr::build_program(image, symbols, config, {}, program, error))
        return error;
    for (std::size_t n = 0; n < program.functions.size(); ++n)
        if (program.functions[n].exact) found += static_cast<char>('0' + n);
    return found;
}

void check(const std::vector<std::vector<W>>& functions, const char* expected, const char* what) {
    const std::string found = exact(functions);
    if (found == expected) return;
    std::printf("FAIL %s: functions '%s', expected '%s'\n", what, found.c_str(), expected);
    ++failures;
}
} // namespace

int main() {
    const std::vector<W> reads = {addi(3, 20, 1), blr}, sets = {li(21, 5), blr};
    const std::vector<W> ordinary = {enter, save(31, 28), addi(31, 3, 1), addi(3, 31, 2), restore(31, 28), leave, blr};
    check({{enter, save(20, 8), li(20, 7), call(4), restore(20, 8), leave, blr}, reads}, "0", "an argument in r20");
    check({{enter, save(20, 8), li(20, 7), call(4), restore(20, 8), leave, blr}, {b(4)}, reads}, "0",
          "an argument through another function");
    check({{enter, save(21, 8), call(5), addi(3, 21, 0), restore(21, 8), leave, blr}, sets}, "01", "a result in r21");
    check({{enter, stfd(20, 1, 8), lfs(20, 2, 0), call(4), lfd(20, 1, 8), leave, blr}, {stfs(20, 3, 0), blr}}, "0",
          "an argument in f20");
    check({{enter, save(20, 8), li(20, 7), call(4), restore(20, 8), leave, blr}, ordinary}, "", "compiled code");
    check({{enter, save(20, 8), li(20, 7), call(4), restore(20, 8), leave, blr},
           {enter, save(20, 24), save(3, 8), lwz(20, 1, 8), addi(3, 20, 1), restore(20, 24), leave, blr}},
          "", "a register loaded from a spilled argument");
    check(
        {{enter, save(20, 8), li(20, 7), call(4), restore(20, 8), leave, blr},
         {x(1, 12, 1, 444), enter, stw(20, 12, -4), li(20, 1), lwz(10, 1, 0), lwz(20, 10, -4), x(10, 1, 10, 444), blr}},
        "", "a frame reached through a copy of r1");
    const std::vector<std::vector<W>> shares = {
        {addi(11, 1, 0), enter, call(7), li(31, 1), li(30, 2), addi(11, 1, 32), call(6), leave, blr},
        {stw(30, 11, -8), stw(31, 11, -4), blr},
        {lwz(30, 11, -8), lwz(31, 11, -4), blr}};
    check(shares, "", "the compiler's shared save code");
    gcr::Config marked;
    marked.exact[kText] = true;
    if (const std::string found = exact(shares, marked); found != "03") {
        std::printf("FAIL the shared restore code of a marked function: functions '%s', expected '03'\n",
                    found.c_str());
        ++failures;
    }
    check({{addi(11, 1, 0), enter, b(0x100000, 1), li(31, 1), addi(11, 1, 32), b(0x100000, 1), leave, blr},
           {enter, call(-9), leave, blr}},
          "", "shared code outside a module");
    check({{addi(11, 1, 0), enter, b(0x100000, 1), li(20, 7), call(5), addi(11, 1, 32), b(0x100000, 1), leave, blr},
           reads},
          "", "an argument in r20 when shared code outside the module restores it");
    if (failures) return 1;
    std::printf("register flow: ok\n");
    return 0;
}
