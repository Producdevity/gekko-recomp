// Usage: gc-gcbe-fuzz-gen OUT.dol OUT.symbols OUT.layout SEED
#include "dol_writer.hpp"
#include "gcbe_fuzz.hpp"
#include "program.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>

int main(int argc, char** argv) {
    if (argc != 5) return 2;
    const auto seed = static_cast<std::uint32_t>(std::strtoul(argv[4], nullptr, 0));
    auto fns = gcbef::program(seed);
    std::vector<gcbef::W> code;
    std::FILE* symbols = std::fopen(argv[2], "w");
    if (!symbols) return 1;
    for (std::size_t n = 0; n < fns.size(); ++n) {
        std::fprintf(symbols, "fn_%zu = .text:0x%08X; // type:function size:0x%zX scope:global\n", n, fns[n].address,
                     fns[n].code.size() * 4);
        code.insert(code.end(), fns[n].code.begin(), fns[n].code.end());
    }
    std::fclose(symbols);
    std::FILE* layout = std::fopen(argv[3], "w");
    if (!layout) return 1;
    const auto dol = dolw::image(gcbef::kText, code, gcbef::kData, dolw::Bytes(0x20));
    std::fprintf(layout, "dol %llx\n", (unsigned long long)gcr::fnv1a(dol));
    std::mt19937 rng(seed);
    std::vector<std::size_t> order(fns.size());
    std::iota(order.begin(), order.end(), 0);
    std::shuffle(order.begin(), order.end(), rng);
    order.resize(order.size() * 3 / 4);
    for (std::size_t n : order) {
        std::fprintf(layout, "%x", fns[n].address);
        for (std::size_t from = 1 + rng() % 12; from < fns[n].code.size(); from += 1 + rng() % 12) {
            const std::size_t to = std::min(fns[n].code.size(), from + 1 + rng() % 16);
            std::fprintf(layout, " %zx-%zx", fns[n].address + 4 * from, fns[n].address + 4 * to);
            from = to;
        }
        std::fputc('\n', layout);
    }
    std::fclose(layout);
    return dolw::save(argv[1], dol) ? 0 : 1;
}
