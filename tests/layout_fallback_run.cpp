// A layout the game cannot be translated with is reported, and the game is translated without it.
// Usage: gc-layout-fallback WORK_PREFIX
#include "a64_translate.hpp"
#include "dol_writer.hpp"
#include "gcbe/blob.h"
#include "program.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

namespace {
constexpr std::uint32_t kText = 0x80003100u, kBlr = 0x4E800020u;
constexpr std::size_t kLength = 300000; // over 1 MB of AArch64 code, the reach of a conditional branch
int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) std::printf("FAIL %s\n", what), ++failures;
}

std::vector<std::uint8_t> contents(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::string prefix = argv[1];
    dolw::Words code{0x2C030000u, 0x4182000Cu, 0x38630001u, 0x48000008u,
                     0x38630002u}; // cmpwi r3,0; beq +12; addi; b +8; addi
    while (code.size() < kLength)
        code.push_back(0x7C632214u + (code.size() % 2 ? 0x00000800u : 0)); // add r3,r3,r4 or r5
    code.push_back(kBlr);
    gcbe::Request request;
    request.dol_bytes = dolw::image(kText, code, 0x80800000u, dolw::Bytes(0x20));
    request.symbols = prefix + ".symbols.txt";
    std::ofstream(request.symbols) << std::hex << "far = .text:0x" << kText << "; // type:function size:0x"
                                   << 4 * code.size() << "\n";

    gcbe::Stats stats;
    std::string error, reason;
    request.out = prefix + ".plain.gcbe";
    check(gcbe::translate_files(request, stats, {}, error), "translates without a layout");
    check(stats.code_bytes > (1u << 20), "the function is longer than a conditional branch reaches");

    request.layout = prefix + ".list";
    request.out = prefix + ".gcbe";
    std::remove(request.out.c_str());
    std::ofstream(request.layout) << std::hex << "dol " << gcr::fnv1a(request.dol_bytes) << "\n"
                                  << kText << ' ' << kText + 16 << '-' << kText + 20 << "\n";
    check(!gcbe::translate_files(request, stats, {}, error) && error.find("out of range") != std::string::npos,
          "the layout moves the target too far");
    check(contents(request.out).empty(), "a failed translation writes nothing");

    request.bad_layout = [&](const std::string& why) { reason = why; };
    check(gcbe::translate_files(request, stats, {}, error) && error.empty(), "translates after dropping the layout");
    check(reason.find("out of range") != std::string::npos, "the reason is reported");
    auto plain = contents(prefix + ".plain.gcbe"), fallback = contents(request.out);
    check(plain.size() > sizeof(gcbe_header) && fallback.size() == plain.size(), "same size as without a layout");
    // The headers differ in the cache key, which covers the layout file.
    check(std::equal(plain.begin() + sizeof(gcbe_header), plain.end(), fallback.begin() + sizeof(gcbe_header)),
          "same code as without a layout");

    reason.clear();
    std::ofstream(request.layout) << "dol 1\n";
    check(gcbe::translate_files(request, stats, {}, error) && reason.find("another version") != std::string::npos,
          "a file for another game is dropped");
    std::printf("layout fallback: %d failures, reason was \"%s\"\n", failures, reason.c_str());
    return failures != 0;
}
