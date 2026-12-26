// Recompiles a GameCube DOL to C.
//
//   gekko-recomp (--dol main.dol | --disc game.iso) [--symbols symbols.txt] [--config game.cfg] --out DIR
//                [--files N] [--check-returns] [--exact]
//
// Without --symbols the functions are found in the DOL.

#include "discover.hpp"
#include "emit.hpp"
#include "image.hpp"
#include "program.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string>

using namespace gcr;

namespace {

[[noreturn]] void die(const std::string& message) {
    std::fprintf(stderr, "gekko-recomp: %s\n", message.c_str());
    std::exit(1);
}

} // namespace

int main(int argc, char** argv) {
    std::string dol, disc, symbols, config_path, out;
    int files = 64;
    bool check_returns = false, exact = false;
    for (int n = 1; n < argc; ++n) {
        std::string a = argv[n];
        auto value = [&]() -> std::string {
            if (n + 1 >= argc) die("missing value for " + a);
            return argv[++n];
        };
        if (a == "--dol") dol = value();
        else if (a == "--disc") disc = value();
        else if (a == "--symbols") symbols = value();
        else if (a == "--config") config_path = value();
        else if (a == "--out") out = value();
        else if (a == "--files") files = std::atoi(value().c_str());
        else if (a == "--check-returns") check_returns = true;
        else if (a == "--exact") exact = true;
        else die("unknown argument " + a);
    }
    if ((dol.empty() && disc.empty()) || out.empty())
        die("usage: gekko-recomp (--dol DOL | --disc ISO) [--symbols SYMBOLS] [--config CFG] --out DIR");

    std::string error;
    Image image;
    if (!(disc.empty() ? image.load_dol(dol, error) : image.load_disc(disc, error))) die(error);
    std::vector<FunctionSymbol> syms;
    if (symbols.empty()) syms = discovered_symbols(discover_functions(image));
    else if (!load_dtk_symbols(symbols, syms, error)) die(error);
    Config config;
    if (!config_path.empty() && !load_config(config_path, config, error)) die(error);

    ProgramOptions options;
    options.check_returns = check_returns;
    options.exact = exact;
    Program program;
    if (!build_program(image, syms, config, options, program, error)) die(error);

    {
        std::ofstream h(out + "/recomp_funcs.h");
        if (!h) die("cannot write to " + out);
        h << "#pragma once\n#include \"gcrt/recomp.h\"\n";
        for (const auto& f : program.functions) {
            char line[64];
            std::snprintf(line, sizeof line, "void f_%08X(gc_ctx*);\n", f.start);
            h << line;
        }
        std::set<std::string> hle;
        for (const auto& f : program.functions)
            if (!f.hle.empty() && !f.hle_takes_start) hle.insert(f.hle);
        for (const auto& name : hle) h << "void hle_" << name << "(gc_ctx*);\n";
        std::set<std::string> entries;
        for (const auto& f : program.functions)
            if (!f.entry.empty()) entries.insert(f.entry);
            else if (f.hle_takes_start) entries.insert(f.hle);
        for (const auto& name : entries) h << "void hle_" << name << "(gc_ctx*, uint32_t);\n";
        std::set<std::string> wraps;
        for (const auto& f : program.functions)
            if (!f.wrap.empty()) wraps.insert(f.wrap);
        for (const auto& name : wraps) h << "void wrap_" << name << "(gc_ctx*, gc_func);\n";
    }
    EmitStats stats;
    std::size_t total = program.functions.size();
    std::size_t per_file = (total + files - 1) / files;
    for (int file = 0; file < files; ++file) {
        char name[64];
        std::snprintf(name, sizeof name, "/recomp_%03d.c", file);
        std::ofstream c(out + name);
        c << "#include \"recomp_funcs.h\"\n#include <math.h>\n\n";
        for (std::size_t n = file * per_file; n < std::min(total, (file + 1) * per_file); ++n)
            c << emit_function(program, program.functions[n], stats) << "\n";
    }
    {
        std::ofstream t(out + "/recomp_table.c");
        t << "#include \"recomp_funcs.h\"\n\nconst gc_func_entry gc_func_table[] = {\n";
        for (const auto& f : program.functions) {
            char line[96];
            std::snprintf(line, sizeof line, "    {0x%08Xu, 0x%08Xu, f_%08X},\n", f.start, f.end, f.start);
            t << line;
        }
        char tail[256];
        std::snprintf(tail, sizeof tail,
                      "};\nconst unsigned gc_func_count = %zu;\nconst unsigned long long gc_dol_hash = 0x%016llxull;\n",
                      total, static_cast<unsigned long long>(fnv1a(image.bytes())));
        t << tail;
    }
    std::printf("functions %zu, instructions %zu, invalid %zu, indirect jumps %zu, unresolved %zu, spin loops %zu\n",
                total, stats.instructions, stats.invalid, stats.indirect_jumps, stats.unresolved, stats.spin_loops);
    return 0;
}
