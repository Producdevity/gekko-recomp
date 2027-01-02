// Low memory as the IPL and the apploader leave it, after YAGCD and the SDK's OSBootInfo and BI2.
#include "gcrt/bytes.hpp"
#include "gcrt/gcrt.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"
#include "gcrt/sampler.hpp"
#include "starlet/card/card.hpp"
#include "wii/wii.hpp"

#include <cstdlib>
#include <cstring>
#include <vector>

namespace gcrt {
namespace {

constexpr std::uint32_t kDiscHeader = 0x80000000, kBootMagic = 0x80000020, kBootVersion = 0x80000024,
                        kMemorySize = 0x80000028, kConsoleType = 0x8000002C, kArenaLow = 0x80000030,
                        kArenaHigh = 0x80000034, kFstAddress = 0x80000038, kFstMaxSize = 0x8000003C,
                        kTvMode = 0x800000CC, kAramSizeWord = 0x800000D0, kSimulatedMemorySize = 0x800000F0,
                        kBi2Address = 0x800000F4, kBusClock = 0x800000F8, kCoreClock = 0x800000FC;
constexpr std::uint32_t kBi2Region = 0x18;
constexpr std::uint32_t kNormalBoot = 0x0D15EA5E, kRetailGameCube = 1, kRetailWii = 0x23, kNtsc = 0, kPal = 1;

std::uint64_t fnv1a(const std::uint8_t* p, std::size_t n) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

using starlet::card::Region;

// A Wii disc keeps its region outside the partition, so the game ID decides there.
Region disc_region(std::uint32_t bi2_region, char game_region) {
    if (!wii()) switch (bi2_region) {
        case 0:
        case 4: return Region::japan;
        case 1: return Region::usa;
        case 2: return Region::europe;
        }
    return starlet::card::region_of(game_region);
}

using Reader = bool (*)(std::uint64_t, void*, std::size_t);

bool load_dol(Reader disc_read, std::uint64_t dol_offset, const Program& program, std::uint32_t& entry,
              std::string& error) {
    std::uint8_t header[0x100];
    if (!disc_read(dol_offset, header, sizeof header)) {
        error = "cannot read the DOL header";
        return false;
    }
    std::uint32_t size = 0;
    for (int i = 0; i < 18; ++i) {
        std::uint32_t o = be32(header + i * 4), s = be32(header + 0x90 + i * 4);
        if (s) size = std::max(size, o + s);
    }
    std::vector<std::uint8_t> dol(size);
    if (!disc_read(dol_offset, dol.data(), size)) {
        error = "cannot read the DOL";
        return false;
    }
    if (fnv1a(dol.data(), dol.size()) != program.dol_hash) {
        error = "this disc's executable is not the one the port was built from";
        return false;
    }
    std::uint32_t bss = be32(header + 0xD8), bss_size = be32(header + 0xDC);
    std::memset(host(bss), 0, bss_size);
    for (int i = 0; i < 18; ++i) {
        std::uint32_t o = be32(header + i * 4), a = be32(header + 0x48 + i * 4), s = be32(header + 0x90 + i * 4);
        if (!s) continue;
        std::memcpy(host(a), dol.data() + o, s);
    }
    entry = be32(header + 0xE0);
    return true;
}

} // namespace

bool boot(const BootOptions& options, std::string& error) {
    install_fault_handler();
    if (!di_open(options.disc, error)) return false;
    console = disc_is_wii() ? Console::Wii : Console::GameCube;
    if (std::getenv("GCRT_VIRTUAL_TIME")) virtual_time = true;
    if (const char* w = std::getenv("GCRT_WATCH")) { // HEX-ADDR:HEX-SIZE, physical
        gc_watch_lo = static_cast<std::uint32_t>(std::strtoul(w, nullptr, 16)) & 0x01FFFFFF;
        const char* colon = std::strchr(w, ':');
        gc_watch_hi = gc_watch_lo + (colon ? static_cast<std::uint32_t>(std::strtoul(colon + 1, nullptr, 16)) : 4);
    }
    if (!memory_init()) {
        error = "cannot reserve the guest address space";
        return false;
    }
    ram_tracking_enable();
    if (!options.program.functions) {
        error = "no game code";
        return false;
    }
    cpu_init(options.program);
    // The IPL does this. Runs in virtual time start at 0, to stay comparable.
    if (!virtual_time) set_timebase(ns_to_ticks(std::uint64_t(battery_clock()) * 1000000000ull));
    io_init();
    di_init();

    // A Wii disc's DATA partition stores offsets and sizes divided by 4.
    const Reader read = wii() ? partition_read : disc_read;
    const unsigned shift = wii() ? 2 : 0;
    std::uint8_t disc[0x440];
    if (!read(0, disc, sizeof disc)) {
        error = "cannot read the disc header";
        return false;
    }
    std::uint64_t dol_offset = std::uint64_t(be32(disc + 0x420)) << shift;
    std::uint64_t fst_offset = std::uint64_t(be32(disc + 0x424)) << shift;
    std::uint32_t fst_size = be32(disc + 0x428) << shift, fst_max = be32(disc + 0x42C) << shift;
    std::uint32_t entry = 0;
    if (!load_dol(read, dol_offset, options.program, entry, error)) return false;

    std::uint32_t fst = (0x81800000u - fst_max) & ~0x1Fu;
    std::uint32_t bi2 = fst - 0x2000;
    if (!read(fst_offset, host(fst), fst_size) || !read(0x440, host(bi2), 0x2000)) {
        error = "cannot read the file system table";
        return false;
    }
    std::memcpy(host(kDiscHeader), disc, 0x20);
    write32(kBootMagic, kNormalBoot);
    write32(kBootVersion, 1);
    write32(kMemorySize, kRamSize);
    write32(kConsoleType, kRetailGameCube);
    write32(kArenaLow, 0); // OSInit takes the linker's
    write32(kArenaHigh, bi2);
    write32(kFstAddress, fst);
    write32(kFstMaxSize, fst_max);
    const Region region = disc_region(read32(bi2 + kBi2Region), static_cast<char>(disc[3]));
    const bool pal = region == Region::europe;
    write32(kTvMode, pal ? kPal : kNtsc);
    write32(kAramSizeWord, kAramSize);
    write32(kSimulatedMemorySize, kRamSize);
    write32(kBi2Address, bi2);
    write32(kBusClock, 162000000);
    write32(kCoreClock, 486000000);
    if (wii()) {
        write32(kConsoleType, kRetailWii);
        write32(kBusClock, 243000000);
        write32(kCoreClock, 729000000);
        RemoteSource remotes = options.remotes;
        if (!remotes) {
            const char* hold = std::getenv("GCRT_REMOTE");
            const RemoteHold h =
                hold && std::strcmp(hold, "sideways") == 0 ? RemoteHold::sideways : RemoteHold::upright;
            remotes = [pads = options.pads, h](int n) {
                return n == 0 && pads ? remote_from_pad(pads(0), h) : RemoteState{};
            };
        }
        if (!wii_boot(disc, options.saves, std::move(remotes), options.motor, error)) return false;
    }

    vi_init(options.retrace, options.retrace_wait, pal);
    si_init(options.pads, options.motor);
    exi_init(options.saves, region);
    dsp_init(options.audio);
    gx_init(options.gx, options.gx_thread);
    events_start();

    gc_ctx* c = current_context();
    set_attention_context(c);
    c->r[1] = bi2 - 0x100;
    gc_msr = 0x00003032u;
    log("gcrt: booting %.6s, entry %08x, %u functions\n", reinterpret_cast<const char*>(disc), entry,
        options.program.count);
    gc_call(c, entry);
    error = "the game's entry point returned";
    return false;
}

} // namespace gcrt
