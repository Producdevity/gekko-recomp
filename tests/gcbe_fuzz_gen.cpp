// Writes the differential test's program as a DOL and a dtk-style symbols file.
// Usage: gc-gcbe-fuzz-gen OUT.dol OUT.symbols SEED
#include "dol_writer.hpp"
#include "gcbe_fuzz.hpp"

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    auto fns = gcbef::program(static_cast<std::uint32_t>(std::strtoul(argv[3], nullptr, 0)));
    std::vector<gcbef::W> code;
    std::FILE* symbols = std::fopen(argv[2], "w");
    if (!symbols) return 1;
    for (std::size_t n = 0; n < fns.size(); ++n) {
        std::fprintf(symbols, "fn_%zu = .text:0x%08X; // type:function size:0x%zX scope:global\n", n, fns[n].address,
                     fns[n].code.size() * 4);
        code.insert(code.end(), fns[n].code.begin(), fns[n].code.end());
    }
    std::fclose(symbols);
    return dolw::save(argv[1], dolw::image(gcbef::kText, code, gcbef::kData, dolw::Bytes(0x20))) ? 0 : 1;
}
