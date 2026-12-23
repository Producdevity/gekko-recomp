// Writes the instruction tests as a DOL and a dtk-style symbols file.
// Usage: gc-ppc-gen OUT.dol OUT.symbols
#include "dol_writer.hpp"
#include "ppc_tests.hpp"

#include <cstdio>
#include <vector>

constexpr ppct::W kText = 0x80003100u;

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    auto tests = ppct::tests();
    std::vector<ppct::W> code;
    std::FILE* symbols = std::fopen(argv[2], "w");
    if (!symbols) return 1;
    ppct::W switch_base = 0;
    for (const auto& t : tests) {
        ppct::W at = kText + static_cast<ppct::W>(code.size() * 4);
        if (t.name == "switch") switch_base = at;
        std::fprintf(symbols, "%s = .text:0x%08X; // type:function size:0x%zX scope:global\n", t.name.c_str(), at,
                     t.code.size() * 4);
        code.insert(code.end(), t.code.begin(), t.code.end());
    }
    std::fclose(symbols);
    auto data = ppct::data_image(switch_base + 16, switch_base + 24);
    return dolw::save(argv[1], dolw::image(kText, code, ppct::kData, data)) ? 0 : 1;
}
