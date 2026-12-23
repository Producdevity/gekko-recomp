// What the system menu, the apploader and IOS leave before the DOL's entry point, after WiiBrew's Memory Map page.
// IOS is starlet::ios, reached through Hollywood's IPC registers.
#include "wii/wii.hpp"

#include "gcrt/devices.hpp"
#include "gcrt/gx.hpp"
#include "gcrt/runtime.hpp"
#include "starlet/ios/ios.hpp"
#include "wii/hollywood.hpp"

#include <cerrno>
#include <cstdlib>
#include <stdexcept>
#include <sys/stat.h>

namespace gcrt {
namespace {

namespace globals {
constexpr std::uint32_t kDiscMagic = 0x80000018, kMem1Size = 0x80003100, kMem1SimulatedSize = 0x80003104, kMem1End = 0x80003108,
                        kMem1ArenaLow = 0x8000310C, kMem1ArenaHigh = 0x80003110, kMem2PhysicalSize = 0x80003118,
                        kMem2SimulatedSize = 0x8000311C, kMem2End = 0x80003120, kMem2ArenaLow = 0x80003124,
                        kMem2ArenaHigh = 0x80003128, kIpcHeapLow = 0x80003130, kIpcHeapHigh = 0x80003134,
                        kHollywoodRevision = 0x80003138, kIosVersion = 0x80003140, kIosBuildDate = 0x80003144,
                        kGddrVendor = 0x80003158, kLegacyDi = 0x8000315C, kGameId = 0x80003180, kLaunchedFrom = 0x80003184,
                        kExpectedIosVersion = 0x80003188, kDiscLayers = 0x8000319C;
}

std::uint32_t be32(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

class IosHost final : public starlet::ios::Host {
public:
    RemoteSource remotes;

    std::uint8_t* memory(std::uint32_t physical, std::uint32_t size) override {
        return phys_ok(physical, size) ? phys(physical) : nullptr;
    }
    void before_write(std::uint32_t physical, std::uint32_t size) override {
        physical &= 0x3FFFFFFFu;
        gx_before_dma(physical, size, true);
        ram_will_write(physical, size);
    }
    void schedule(std::uint64_t delay_ns, std::function<void()> run) override { schedule_in(delay_ns, std::move(run)); }
    void reply(std::uint32_t request) override { hollywood::reply(request); }
    starlet::ios::Remote remote(int n) override { return remotes ? remotes(n) : RemoteState{}; }
    void log(const char* line) override { gcrt::log("%s\n", line); }
};
IosHost ios_host;

} // namespace

constexpr std::uint64_t kSingleLayerSize = 0x118240000ull;

bool wii_boot(const std::uint8_t* boot_bin, const std::string& saves, RemoteSource remotes, std::string& error) {
    starlet::ios::Config config;
    try {
        config.title = starlet::ios::read_title(*disc_image());
    } catch (const starlet::disc::DiscError& e) {
        error = e.what();
        return false;
    }
    const std::uint32_t ios_version = config.title.ios();

    write32(globals::kDiscMagic, 0x5D1C9EA3);
    write32(globals::kMem1Size, kRamSize);
    write32(globals::kMem1SimulatedSize, kRamSize);
    write32(globals::kMem1End, 0x81800000);
    write32(globals::kMem1ArenaLow, 0);   // with zeros OSInit takes the linker's and the one at 0x80000034
    write32(globals::kMem1ArenaHigh, 0);
    write32(globals::kMem2PhysicalSize, kMem2Size);
    write32(globals::kMem2SimulatedSize, kMem2Size);
    write32(globals::kMem2End, 0x93400000);
    write32(globals::kMem2ArenaLow, 0x90000800);
    write32(globals::kMem2ArenaHigh, 0x933E0000);
    write32(globals::kIpcHeapLow, 0x933E0000);
    write32(globals::kIpcHeapHigh, 0x93400000);
    write32(globals::kHollywoodRevision, 0x00000011);
    write32(globals::kIosVersion, ios_version << 16 | 0xFFFF);   // version, revision
    write32(globals::kIosBuildDate, 0x00062507);
    write32(globals::kGddrVendor, 0x0000FF16);
    write32(globals::kLegacyDi, 0x80);   // off
    write32(globals::kGameId, be32(boot_bin));
    write32(globals::kLaunchedFrom, 0x80000000u);   // a disc
    write32(globals::kExpectedIosVersion, ios_version << 16 | 0xFFFF);
    write8(globals::kDiscLayers, disc_size() > kSingleLayerSize ? 0x81 : 0x80);

    std::string nand = (saves.empty() ? std::string("saves") : saves);
    mkdir(nand.c_str(), 0755);
    nand += "/nand";
    if (mkdir(nand.c_str(), 0755) != 0 && errno != EEXIST) {
        error = "cannot create the NAND folder " + nand;
        return false;
    }
    hollywood::init();
    log("gcrt: Wii title %016llx, IOS%u, NAND in %s\n", (unsigned long long)config.title.id, ios_version, nand.c_str());
    config.nand = nand;
    config.disc = disc_image();
    config.volume = disc_volume();
    if (const char* v = std::getenv("GCRT_IOS_TRACE")) config.verbosity = std::atoi(v);
    config.trace_bluetooth = std::getenv("GCRT_BT_TRACE") != nullptr;
    ios_host.remotes = std::move(remotes);
    try {
        starlet::ios::start(ios_host, std::move(config));
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    return true;
}

} // namespace gcrt
