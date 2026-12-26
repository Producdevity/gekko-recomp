#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gcbe {

using GuestBytes = std::function<const std::uint8_t*(std::uint32_t address, std::uint32_t size)>;

struct ModuleSection {
    std::uint32_t address = 0, size = 0;
    bool exec = false, bss = false;
};

// An instruction that OSLink patches when another module links.
struct RelocSite {
    std::uint32_t address = 0;
    bool branch = false;   // R_PPC_REL24 or R_PPC_ADDR24; otherwise its low half (ADDR16 forms)
};

struct Module {
    std::uint32_t info = 0;
    std::uint32_t id = 0, version = 0;
    std::vector<ModuleSection> sections;
    std::uint32_t prolog = 0, epilog = 0, unresolved = 0;
    std::vector<RelocSite> sites;
};

constexpr std::uint32_t kModuleList = 0x800030C8u;

// Relocation types of OSRel.h that aren't an instruction or data format.
constexpr std::uint8_t kRelocNop = 201, kRelocSection = 202, kRelocEnd = 203;

std::vector<std::uint32_t> module_list(const GuestBytes&);

// The module must be linked: OSLink turns section offsets into addresses and assigns the bss buffer.
bool read_linked_module(const GuestBytes&, std::uint32_t info, Module&, std::string& error);

// The word translated in place of the site's, so that relinking doesn't change the code.
std::uint32_t site_word(const RelocSite&, std::uint32_t word);

void merge_sites(Module& module, const std::vector<RelocSite>& extra);

bool module_dol(const GuestBytes&, const Module&, std::vector<std::uint8_t>& dol, std::string& error);

// Changes only when a link or unlink patches code outside the sites.
std::uint64_t module_code_key(const GuestBytes&, const Module&);

// Links REL files outside the guest as OSLink does in it. Link them in the game's order: a module's data holds
// addresses of the modules linked before it.
class ModuleLinker {
public:
    bool link(std::vector<std::uint8_t> rel, std::uint32_t address, std::uint32_t bss, std::string& error);
    const std::uint8_t* bytes(std::uint32_t address, std::uint32_t size) const;

private:
    struct Placed {
        std::vector<std::uint8_t> rel, zeros;
        std::uint32_t address = 0, bss = 0;
    };
    std::uint32_t section(const Placed&, unsigned index) const;
    bool relocate(const Placed* from, Placed& to);
    std::vector<Placed> modules_;
};

// Code of unlinked modules stays mapped: a guest stack may still return into it.
void enable_module_translation(const std::string& dir);

struct PlacedModule {
    std::vector<std::uint8_t> rel;
    std::uint32_t address = 0, bss = 0;
};

// Fills the cache with the modules the game will link at these addresses, in its order. One that it links elsewhere is
// translated then. Call after enable_module_translation and before the game runs.
bool prepare_modules(const std::vector<PlacedModule>& modules, const std::function<void(double)>& progress,
                     std::string& error);

} // namespace gcbe
