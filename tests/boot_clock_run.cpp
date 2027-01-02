// The time base starts at the battery clock's local time, and at 0 in virtual time.
#include "dol_writer.hpp"

#include "gcrt/gcrt.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

namespace {
constexpr std::uint32_t kText = 0x80003100u, kTicksPerSecond = 40500000;
constexpr std::uint32_t kExiStatus = 0xCC006800u, kExiControl = 0xCC00680Cu, kExiData = 0xCC006810u;
constexpr std::uint32_t kSelectIpl = 0x100, kReadWord = 0x31, kWriteWord = 0x35, kClockAt = 0x20000000u;
constexpr std::uint64_t kYear2000 = 946684800, kHoursAhead = 5;

std::uint32_t exi_word(std::uint32_t control, std::uint32_t value) {
    gcrt::write32(kExiData, value);
    gcrt::write32(kExiControl, control);
    return gcrt::read32(kExiData);
}

[[noreturn]] void entry(gc_ctx* c) {
    hle_OSGetTime(c);
    const std::uint64_t seconds = (std::uint64_t(c->r[3]) << 32 | c->r[4]) / kTicksPerSecond;
    bool ok = seconds == 0;
    if (!gcrt::virtual_time) {
        gcrt::write32(kExiStatus, kSelectIpl);
        exi_word(kWriteWord, kClockAt);
        const std::uint64_t clock = exi_word(kReadWord, 0);
        const std::uint64_t local = static_cast<std::uint64_t>(std::time(nullptr)) + kHoursAhead * 3600 - kYear2000;
        ok = clock - seconds <= 2 && local - seconds <= 2;
    }
    if (!ok)
        std::printf("FAIL %s time: starts at %llu s\n", gcrt::virtual_time ? "virtual" : "real",
                    static_cast<unsigned long long>(seconds));
    std::fflush(stdout);
    _exit(ok ? 0 : 1);
}

int boot(const std::string& path) {
    const dolw::Bytes dol = dolw::image(kText, {0x4E800020u}, 0x80004000u, dolw::Bytes(32));
    if (!dolw::save(path.c_str(), dolw::disc(dol))) return 1;
    const gc_func_entry functions[] = {{kText, kText + 4, entry}};
    gcrt::BootOptions options;
    options.disc = path;
    options.program = {functions, 1, dolw::hash(dol)};
    std::string error;
    gcrt::boot(options, error);
    std::printf("FAIL %s\n", error.c_str());
    return 1;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    setenv("TZ", "TST-5", 1);
    unsigned failures = 0;
    for (const bool virtual_time : {false, true}) {
        const pid_t child = fork();
        if (child < 0) return 1;
        if (!child) {
            gcrt::virtual_time = virtual_time;
            const int result = boot(std::string(argv[1]) + "/clock.iso");
            std::fflush(stdout);
            _exit(result);
        }
        int status = 0;
        if (waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status)) ++failures;
    }
    if (failures) return 1;
    std::printf("boot_clock: ok\n");
    return 0;
}
