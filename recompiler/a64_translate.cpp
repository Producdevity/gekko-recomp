#include "a64_translate.hpp"

#include "discover.hpp"
#include "gcbe/blob.h"
#include "image.hpp"
#include "program.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <unistd.h>

namespace gcbe {

void source_sha1(const std::vector<std::uint8_t>& dol, const Request& request, std::uint8_t out[20]) {
    std::vector<std::uint8_t> keyed = dol;
    keyed.insert(keyed.end(), request.module_key.begin(), request.module_key.end());
    for (const std::string& path : {request.symbols, request.config, request.layout}) {
        std::ifstream file(path, std::ios::binary);
        keyed.insert(keyed.end(), std::istreambuf_iterator<char>(file), {});
    }
    sha1(keyed.data(), keyed.size(), out);
}

namespace {
bool load_layout(const std::string& path, const gcr::Program& program, Layout& layout, std::string& error) {
    std::ifstream file(path);
    std::string line;
    unsigned long long hash = 0;
    if (!file || !std::getline(file, line) || std::sscanf(line.c_str(), "dol %llx", &hash) != 1) {
        error = path + " is not a layout file";
        return false;
    }
    if (hash != gcr::fnv1a(program.image->bytes())) {
        error = path + " was made for another version of the game";
        return false;
    }
    while (std::getline(file, line)) {
        std::istringstream words(line);
        std::string word;
        unsigned start = 0, from = 0, to = 0;
        char end;
        words >> word;
        const auto known = std::sscanf(word.c_str(), "%x%c", &start, &end) == 1 ? program.by_start.find(start)
                                                                                : program.by_start.end();
        bool ok = known != program.by_start.end() && layout.unused.count(start) == 0;
        auto& ranges = layout.unused[start];
        while (ok && words >> word) {
            ok = std::sscanf(word.c_str(), "%x-%x%c", &from, &to, &end) == 2 && from % 4 == 0 && to % 4 == 0 &&
                 start <= from && from < to && to <= program.functions[known->second].end;
            ranges.push_back({from, to});
        }
        if (!ok) {
            error = path + " does not match the game's functions: " + (word.empty() ? "empty line" : word);
            return false;
        }
        layout.order.push_back(start);
    }
    return true;
}
} // namespace

bool translate_files(const Request& request, Stats& stats, const Progress& progress, std::string& error) {
    gcr::Image image;
    if (!(!request.dol_bytes.empty() ? image.load_dol_bytes(request.dol_bytes, error)
          : request.disc.empty()     ? image.load_dol(request.dol, error)
                                     : image.load_disc(request.disc, error)))
        return false;
    std::vector<gcr::FunctionSymbol> symbols;
    Options options = request.options;
    options.discovered = request.symbols.empty();
    if (options.discovered)
        symbols = gcr::discovered_symbols(gcr::discover_functions(image, nullptr, request.module_entries));
    else if (!gcr::load_dtk_symbols(request.symbols, symbols, error)) return false;
    gcr::Config config;
    if (!request.config.empty() && !gcr::load_config(request.config, config, error)) return false;
    gcr::Program program;
    gcr::ProgramOptions po;
    po.exact = request.exact;
    po.natives = request.natives;
    if (!gcr::build_program(image, symbols, config, po, program, error)) return false;
    std::vector<std::uint8_t> blob;
    bool translated = false;
    if (!request.layout.empty()) {
        translated = load_layout(request.layout, program, options.layout, error) &&
                     translate(program, options, blob, stats, progress, error);
        if (!translated) {
            if (!request.bad_layout) return false;
            request.bad_layout(error);
            error.clear();
            blob.clear();
            options.layout = {};
        }
    }
    if (!translated && !translate(program, options, blob, stats, progress, error)) return false;
    source_sha1(image.bytes(), request, reinterpret_cast<gcbe_header*>(blob.data())->dol_sha1);
    std::string temp = request.out + ".tmp";
    std::FILE* f = std::fopen(temp.c_str(), "wb");
    if (!f) {
        error = "cannot write " + temp;
        return false;
    }
    bool ok = std::fwrite(blob.data(), 1, blob.size(), f) == blob.size();
    // Synced before the rename, so a power loss can't leave a valid header over missing code.
    ok = ok && std::fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = std::fclose(f) == 0 && ok;
    if (!ok || std::rename(temp.c_str(), request.out.c_str()) != 0) {
        std::remove(temp.c_str());
        error = "cannot write " + request.out;
        return false;
    }
    return true;
}

} // namespace gcbe
