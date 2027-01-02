// A PAL disc starts with the TV mode, video encoder and 60 Hz setting that a PAL console gives it.
#include "dol_writer.hpp"

#include "gcrt/gcrt.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace {
constexpr std::uint32_t kText = 0x80003100u, kTvMode = 0x800000CCu, kViConfig = 0xCC002002u;
constexpr std::uint32_t kExiStatus = 0xCC006800u, kExiControl = 0xCC00680Cu, kExiData = 0xCC006810u;
constexpr std::uint32_t kSelectIpl = 0x100, kReadWord = 0x31, kWriteWord = 0x35, kSramAt = 0x20000100u;
constexpr std::uint32_t kJapan = 0, kUsa = 1, kPal = 2, kUnknown = 3, kKorea = 4;

bool expect_pal = false;
unsigned retraces = 0;

std::uint32_t exi_word(std::uint32_t control, std::uint32_t value) {
    gcrt::write32(kExiData, value);
    gcrt::write32(kExiControl, control);
    return gcrt::read32(kExiData);
}

bool sram_valid(std::uint8_t& display_flags) {
    gcrt::write32(kExiStatus, kSelectIpl);
    exi_word(kWriteWord, kSramAt);
    std::uint32_t words[5];
    for (auto& word : words) word = exi_word(kReadWord, 0);
    gcrt::write32(kExiStatus, 0);
    std::uint16_t sum = 0, inverse = 0;
    for (const std::uint32_t word : {words[3], words[4]})
        for (const std::uint32_t half : {word >> 16, word & 0xFFFF}) {
            sum = static_cast<std::uint16_t>(sum + half);
            inverse = static_cast<std::uint16_t>(inverse + (half ^ 0xFFFF));
        }
    display_flags = static_cast<std::uint8_t>(words[4] >> 16);
    return words[0] == (std::uint32_t(sum) << 16 | inverse);
}

[[noreturn]] void entry(gc_ctx*) {
    unsigned failures = 0;
    const auto check = [&](bool ok, const char* what, unsigned got) {
        if (ok) return;
        std::printf("FAIL %s disc, %s: %x\n", expect_pal ? "PAL" : "NTSC", what, got);
        ++failures;
    };
    const unsigned tv_mode = gcrt::read32(kTvMode);
    check(tv_mode == (expect_pal ? 1u : 0u), "TV mode", tv_mode);
    const unsigned video = gcrt::read16(kViConfig);
    check(video == (expect_pal ? 0x0101u : 0u), "video encoder", video);
    std::uint8_t display_flags = 0;
    const bool valid = sram_valid(display_flags);
    check(valid, "SRAM checksum", 0);
    check(display_flags == (expect_pal ? 0x40 : 0), "60 Hz setting", display_flags);

    for (const std::uint64_t end = gcrt::now_ns() + 1000000000ull; gcrt::now_ns() < end;) {
        gcrt::advance_virtual_time(gcrt::now_ns() + 100000);
        gcrt::run_due_events();
    }
    check(expect_pal ? retraces >= 49 && retraces <= 51 : retraces == 0, "retraces in a second", retraces);
    std::fflush(stdout);
    _exit(failures ? 1 : 0);
}

int boot(const std::string& path, char game_region, std::uint32_t bi2_region) {
    const bool pal_letter = game_region != 'E' && game_region != 'J' && game_region != 'K';
    expect_pal = bi2_region == kUnknown ? pal_letter : bi2_region == kPal;
    const dolw::Bytes dol = dolw::image(kText, {0x4E800020u}, 0x80004000u, dolw::Bytes(32));
    constexpr std::uint32_t kDol = 0x2440, kFst = 0x3000;
    dolw::Bytes disc(0x4000);
    std::memcpy(disc.data(), "GTST01", 6);
    disc[3] = static_cast<std::uint8_t>(game_region);
    dolw::put32(disc, 0x1C, 0xC2339F3D);
    dolw::put32(disc, 0x420, kDol);
    dolw::put32(disc, 0x424, kFst);
    dolw::put32(disc, 0x428, 0x20);
    dolw::put32(disc, 0x42C, 0x20);
    dolw::put32(disc, 0x458, bi2_region);
    std::memcpy(disc.data() + kDol, dol.data(), dol.size());
    if (!dolw::save(path.c_str(), disc)) return 1;

    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const std::uint8_t byte : dol) hash = (hash ^ byte) * 0x100000001b3ull;
    const gc_func_entry functions[] = {{kText, kText + 4, entry}};
    gcrt::BootOptions options;
    options.disc = path;
    options.program = {functions, 1, hash};
    options.retrace = [](std::uint32_t, std::uint64_t) { ++retraces; };
    gcrt::virtual_time = true;
    std::string error;
    gcrt::boot(options, error);
    std::printf("FAIL %s\n", error.c_str());
    return 1;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    unsigned failures = 0;
    constexpr struct {
        char game_region;
        std::uint32_t bi2_region;
    } discs[] = {{'E', kUsa},     {'J', kJapan},   {'K', kKorea},   {'P', kPal}, {'D', kPal},   {'X', kPal},
                 {'E', kUnknown}, {'P', kUnknown}, {'D', kUnknown}, {'E', kPal}, {'P', kJapan}, {'P', kUsa}};
    for (const auto& disc : discs) {
        const pid_t child = fork();
        if (child < 0) return 1;
        if (!child) {
            const int result = boot(std::string(argv[1]) + "/region.iso", disc.game_region, disc.bi2_region);
            std::fflush(stdout);
            _exit(result);
        }
        int status = 0;
        if (waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status)) ++failures;
    }
    if (failures) return 1;
    std::printf("boot_region: ok\n");
    return 0;
}
