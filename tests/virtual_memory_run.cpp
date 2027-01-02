// The memory of the SDK's VM library at 0x7E000000.
#include "gcrt/runtime.hpp"

#include <csignal>
#include <cstdio>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <vector>

extern "C" void hle_PSMTXConcat(gc_ctx*);

namespace {
unsigned failures = 0;
void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL %s\n", what);
    ++failures;
}

std::size_t used_pages() {
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#ifdef __APPLE__
    std::vector<char> resident(GC_VIRTUAL_SIZE / page);
#else
    std::vector<unsigned char> resident(GC_VIRTUAL_SIZE / page);
#endif
    if (mincore(gcrt::host(GC_VIRTUAL_BASE), GC_VIRTUAL_SIZE, resident.data()) != 0) return ~std::size_t{0};
    return static_cast<std::size_t>(std::count_if(resident.begin(), resident.end(), [](auto r) { return r & 1; }));
}

bool a_wii_stops() {
    std::fflush(nullptr);
    const pid_t child = fork();
    if (child == 0) {
        const rlimit no_core{0, 0};
        setrlimit(RLIMIT_CORE, &no_core);
        close(2);
        gcrt::console = gcrt::Console::Wii;
        if (gcrt::memory_init()) gcrt::write32(GC_VIRTUAL_BASE, 1);
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return !WIFEXITED(status) || WEXITSTATUS(status) != 0;
}
} // namespace

int main() {
    check(a_wii_stops(), "a Wii has nothing there");
    if (!gcrt::memory_init()) return 1;
    check(used_pages() == 0, "it takes no memory before its first use");
    const std::uint32_t last = GC_VIRTUAL_BASE + GC_VIRTUAL_SIZE - 4;
    gcrt::write32(last, 0x12345678u);
    check(gcrt::read32(last) == 0x12345678u && gcrt::read8(last) == 0x12, "its last word holds a value");
    gc_ctx c{};
    c.mem = gc_mem;
    c.r[1] = 0x80100000u;
    c.r[3] = c.r[4] = GC_VIRTUAL_BASE + 0x1000;
    c.r[5] = c.r[3] + 48;
    for (const std::uint32_t at : {0u, 20u, 40u}) gcrt::write32(c.r[3] + at, 0x40000000u);
    hle_PSMTXConcat(&c);
    check(gcrt::read32(c.r[5] + 40) == 0x40800000u, "replaced functions reach it");
    if (failures) return 1;
    std::printf("virtual memory: ok\n");
    return 0;
}
